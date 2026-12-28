// Engine, the polyphonic voice pool and the Monomachine POLY allocation (split from fnaEngine.cpp 2026-10-28, refactor 5; every function moved verbatim).
#include "fnaEngineInternal.h"

namespace fna
{
    using namespace engineDetail;
    namespace
    {
        constexpr uint8_t declickFrames = 32;
        constexpr float releaseSeconds = 0.010f;
        constexpr float silenceThreshold = 1.0e-6f;
        constexpr uint32_t silenceFrames = 8192;
    }

    size_t Engine::poolVoiceCount(const size_t track) const
    {
        size_t count = 0;
        for(const auto& voice : m_pool) count += voice.source.active && !voice.stolen && voice.track == track;
        return count;
    }

    size_t Engine::activeVoices() const
    {
        size_t count = 0;
        for(const auto& voice : m_pool) count += voice.source.active && !voice.stolen;   // a voice in its steal fade is already gone (it only empties its slot)
        return count;
    }

    size_t Engine::activeNotes(const size_t track, int16_t* const out, const size_t capacity) const
    {
        size_t count = 0;
        for(const auto& voice : m_pool)
            if(voice.source.active && !voice.stolen && voice.track == track)
            {
                if(count < capacity && out) out[count] = voice.note;
                ++count;
            }
        return count;
    }

    // The delay lines a Monomachine voice borrows: the track voice's own region, or the region of its pool slot; nullptr for any other voice (the send is ignored).
    int32_t* Engine::mmDelayMemory(const SourceVoice& voice, const size_t track)
    {
        if(track < m_trackCount && &voice == &m_voices[track]) return m_mmDelayTracks.data() + track * MmMachineCandidate::delayRamWords;
        if(m_pool.empty() || &voice < &m_pool.front().source || &voice > &m_pool.back().source) return nullptr;
        const size_t index = size_t(reinterpret_cast<const PoolVoice*>(&voice) - m_pool.data());
        return index < voicePoolCapacity ? m_mmDelayPool.data() + index * MmMachineCandidate::delayRamWords : nullptr;
    }

    // A kit page edit of a polyphonic Monomachine-chain track (AMP, FLT, EFX page, SYN words, multi envelope) reaches every voice that still sounds, at once, as on
    // the monophonic track: before 2026-11-01 a sounding pool voice kept the page of its own trig until it ended, so a Feedback turned down never reached a voice
    // whose delay rang on (staging report: "Feedback does nothing"). A word the voice holds away from the old kit value (a parameter lock of its trig) keeps
    // its lock; the voice's LFOs and Mod 4 stay its own (docs/POLYPHONY-AUDIT-2026-10-31.md section 8). The Para / Poly track chain takes the track's runtime page
    // with its current key tracking. Control side only, a fixed loop over the pool slots, no allocation.
    void Engine::mmPageEditReachesVoices(const size_t track, const MmMachineCandidate::Raw& before)
    {
        if(track >= m_trackCount) return;
        const auto& runtime = m_runtimeTracks[track];
        if(!hasMmChain(runtime.machine)) return;
        const auto& after = m_tracks[track].mdGndFamily.mm;
        if(after.page == before.page && after.words == before.words && after.multi == before.multi && after.noise == before.noise) return;
        for(auto& voice : m_pool)
        {
            if(!voice.source.active || voice.track != track || voice.parameters.machine != runtime.machine) continue;
            auto& mm = voice.parameters.mdGndFamily.mm;
            for(size_t i = 0; i < mm.page.size(); ++i) if(after.page[i] != before.page[i] && mm.page[i] == before.page[i]) mm.page[i] = after.page[i];
            for(size_t i = 0; i < mm.words.size(); ++i) if(after.words[i] != before.words[i] && mm.words[i] == before.words[i]) mm.words[i] = after.words[i];
            for(size_t i = 0; i < mm.multi.size(); ++i) if(after.multi[i] != before.multi[i] && mm.multi[i] == before.multi[i]) mm.multi[i] = after.multi[i];
            if(after.noise != before.noise) mm.noise = after.noise;   // source noise: a held pad's voices hear a knob move
        }
        const auto mode = m_poolMode[track];
        if((mode == PoolMode::Para || mode == PoolMode::Poly) && m_voices[track].active)
            if(auto* chain = ownChain(track)) chain->setControls(runtime.mdGndFamily.mm, chain->pitchRatio());
    }

    void Engine::resetPool()
    {
        for(auto& voice : m_pool) reinit(voice);
        m_poolSerial = 0;
        reinit(m_poolTrackMask);
        reinit(m_polyVoices);
        reinit(m_polyTailLeft);
        reinit(m_polyTailRight);
        reinit(m_polyTailFrames);
        reinit(m_polyIn);
        reinit(m_polyLast);
        reinit(m_polyChainDue);
    }

    // The voices a track may hold (docs/POLYPHONY-AUDIT-2026-10-31.md section 8): 1 in Mono, for an audio input and without a pool; an explicit count is
    // clamped to the budget; the default count (1) means the track budget for an own poly machine (polyphonic out of the box) and the monophonic voice for
    // every other machine (bit-exact, as before).
    uint8_t Engine::effectiveVoices(const MachineType machine, const PolyphonyParameters& requested, const bool layered) const
    {
        if(layered)
        {
            // A Layers track (docs/MULTI.md): the pool is its voice source in Whole mode, one voice per layer per note; Mono keeps one voice per layer.
            if(m_pool.empty() || isInpMachine(machine)) return 1;
            const int cap = std::max(1, std::min<int>(m_voiceBudget.trackVoices, m_voiceBudget.poolVoices));
            if(requested.mode == VoiceMode::Mono) return uint8_t(std::min<int>(cap, int(maxLayers)));
            return requested.voices > 1 ? uint8_t(std::min<int>(requested.voices, cap)) : uint8_t(cap);
        }
        if(m_pool.empty() || isInpMachine(machine) || requested.mode == VoiceMode::Mono) return 1;
        const int budget = std::max(1, std::min<int>(m_voiceBudget.trackVoices, m_voiceBudget.poolVoices));
        if(requested.voices > 1) return uint8_t(std::min<int>(requested.voices, budget));
        return ownPolyMachine(machine) ? uint8_t(budget) : uint8_t(1);
    }

    // The voice budget (data): re-applies every track's cap. Allocates nothing; the surplus voices end with a declick tail.
    void Engine::setVoiceBudget(const VoiceBudget& budget)
    {
        m_voiceBudget.trackVoices = uint8_t(std::clamp<int>(budget.trackVoices, 1, int(voicePoolCapacity)));
        m_voiceBudget.poolVoices = uint8_t(std::clamp<int>(budget.poolVoices, 1, int(voicePoolCapacity)));
        for(size_t track = 0; track < m_trackCount; ++track) updatePolyphony(track, m_tracks[track].polyphony);
        for(size_t i = m_voiceBudget.poolVoices; i < m_pool.size(); ++i) endPoolVoice(m_pool[i], true);   // the slots above the pool budget empty
    }

    // A track's polyphony setting. Going monophonic (or changing the mode) ends the pool voices (with a declick tail); lowering the cap
    // ends the surplus oldest voices.
    void Engine::updatePolyphony(const size_t track, const PolyphonyParameters& requested)
    {
        const auto machine = m_tracks[track].machine;
        const bool layered = m_tracks[track].layers.layered();
        // a CIRCUIT track on a `mono` library row (a dear circuit, docs/PHYSICS-MACHINES.md P6) keeps one voice; the pool steals
        const bool monoCircuit = !layered && machine == MachineType::MdCircuitCandidate && CircuitCandidate::monoOf(m_tracks[track].mdGndFamily.circuit);
        const auto cap = monoCircuit ? uint8_t(1) : effectiveVoices(machine, requested, layered);
        const auto previous = m_polyVoices[track];
        const auto previousMode = m_poolMode[track];
        m_polyVoices[track] = cap;
        m_poolMode[track] = cap <= 1 ? PoolMode::Mono : (layered || !ownPolyMachine(machine)) ? PoolMode::Whole : requested.mode == VoiceMode::Para ? PoolMode::Para : PoolMode::Poly;
        monoClear(track);
        if(previous <= 1) return;
        if(cap <= 1 || m_poolMode[track] != previousMode) { endTrackVoices(track, true); return; }
        for(size_t count = poolVoiceCount(track); count > cap; --count)
        {
            PoolVoice* oldest = nullptr;
            for(auto& voice : m_pool)
                if(voice.source.active && voice.track == track && (!oldest || voice.serial < oldest->serial)) oldest = &voice;
            if(!oldest) break;
            endPoolVoice(*oldest, true);
        }
    }

    // Ends one voice. With declick its last output is added to the track's tail, which fades over 32 frames.
    void Engine::endPoolVoice(PoolVoice& voice, const bool declick)
    {
        if(!voice.source.active) return;
        voice.source.active = false;
        voice.stolen = false;
        if(!declick) return;
        const auto track = voice.track;
        const auto ramp = float(m_polyTailFrames[track]) / float(declickFrames);
        m_polyTailLeft[track] = m_polyTailLeft[track] * ramp + voice.lastLeft;
        m_polyTailRight[track] = m_polyTailRight[track] * ramp + voice.lastRight;
        m_polyTailFrames[track] = declickFrames;
    }

    void Engine::endTrackVoices(const size_t track, const bool declick)
    {
        m_mmPoly[track].count = 0;
        for(auto& voice : m_pool)
            if(voice.source.active && voice.track == track) endPoolVoice(voice, declick);
        m_voices[track].active = m_polyTailFrames[track] != 0;
    }

    void Engine::endAllVoices()
    {
        for(auto& poly : m_mmPoly) poly.count = 0;
        for(auto& stack : m_monoStack) { stack.count = 0; stack.sounding = -1; }
        for(auto& voice : m_voices) voice.active = false;
        m_pendingNoteCount = 0;
        for(auto& voice : m_pool) endPoolVoice(voice, true);
        for(size_t track = 0; track < m_trackCount; ++track)
            if(m_polyVoices[track] > 1) m_voices[track].active = m_polyTailFrames[track] != 0;
    }

    // True while a voice of the track sounds (not in its note-off release) or one of its notes is waiting to start: the first-note rule of the
    // modulator retrigger. A monophonic track always counts as having none, so its trigger service is the one it always had.
    bool Engine::polySounding(const size_t track) const
    {
        if(track >= m_trackCount || m_polyVoices[track] <= 1) return false;
        for(const auto& voice : m_pool)
            if(voice.source.active && voice.track == track && !voice.releasing) return true;
        if(m_mmPoly[track].pendingCount != 0) return true;
        for(size_t i = 0; i < m_pendingNoteCount; ++i)
            if(m_pendingNotes[i].track == track) return true;
        return false;
    }

    // Note-off: the voices of the track that started with this note id (a noteless NoteOff or trigger matches nothing). A sustained machine's voice
    // enters a 10 ms linear release and becomes the preferred steal victim; a percussive voice ignores it. No allocation, fixed O(64) loop.
    void Engine::releasePoolNote(const size_t track, const int16_t note)
    {
        if(note < 0 || track >= m_trackCount) return;
        const auto step = 1.0f / std::max(1.0f, releaseSeconds * float(m_sampleRate));
        for(auto& voice : m_pool)
        {
            if(!voice.source.active || voice.track != track || voice.note != note || voice.releasing) continue;
            if(ampNoteOff(voice)) continue;   // 11c: a voice fully gated by its Amp envelope ends with the envelope's release
            if(const auto off = machineHooks(voice.parameters.machine).noteOff)   // P12b: a machine that releases by itself (CIRCUIT's held rows)
                if(voice.source.holds(voice.parameters.machine) && (this->*off)(voice.source)) continue;
            if(!poolVoiceSustains(voice.parameters.machine)) continue;
            voice.releasing = true;
            voice.releaseGain = 1.0f;
            voice.releaseStep = step;
        }
    }

    // The firmware's POLY allocation (docs/MACHINES.md (Monomachine note sequencer), recorded on OS 1.32b, 179 and 26 chords): a trig of the poly track releases the voices of the last trig, in the
    // reverse of the order they were allocated, to the end of the free queue (initially voice n-1 first, down to 0); then each note of the trig, base note first and the
    // chord entries in their order, takes the unused voice that last played that pitch (the earliest in the queue if two did), else the head of the queue.
    void Engine::mmPolyRelease(const size_t track)
    {
        auto& s = m_mmPoly[track];
        for(size_t i = s.prevCount; i-- > 0;)
        {
            const auto v = s.prev[i];
            for(auto& voice : m_pool)
                if(voice.source.active && voice.track == track && voice.polyIndex == int16_t(v) && voice.source.holdsMm()) { voice.source.mdMm().noteOff(); ampNoteOff(voice); }
            s.queue[s.queueSize++] = v;
        }
        s.prevCount = 0;
        s.used.fill(false);
    }

    namespace
    {
        // Where each voice track's note is written within a trig of the original (docs/MACHINES.md (Monomachine POLY: what tracks 1..5 get, and when the notes of a chord start), recorded on OS 1.32b, 44 chords): the CPU writes a voice's
        // note at a pass of a ring of six (a pass is 16/3 frames; two passes make 10.67 frames, six make 32). The slot of voice (track) 0..5; the earliest voice
        // of a trig starts at the trig's frame and the others by their distance on the ring. Voices above 5 (the product's pools are larger) start with the first.
        constexpr uint8_t mmPolySlot[6] = {0, 1, 5, 2, 0, 1};
        constexpr uint64_t mmPolyOffset(const unsigned slot, const unsigned first) { return (uint64_t(slot) - first) * 16u / 3u + ((uint64_t(slot) - first) * 16u % 3u >= 2u ? 1u : 0u); }
    }

    // A trig of the poly track writes the poly track's kit page on every voice track: the words a parameter lock moved at this trig, and the ones the previous trig's locks moved
    // (restored to the kit), jump at once on every voice, also on the ones still ringing from the last chord (recorded: a lock reaches all six tracks at the trig, one note or six).
    // The kit words of a fresh voice are settled when it starts anyway; the ringing voices and the retriggered ones need the jump.
    void Engine::mmPolyTrigWords(const size_t track)
    {
        auto& s = m_mmPoly[track];
        m_mmRestoreWords[track] = 0;
        const auto& runtime = m_runtimeTracks[track];
        for(auto& voice : m_pool)
        {
            if(!voice.source.active || voice.track != track || !isMmMachine(voice.parameters.machine) || voice.parameters.machine != runtime.machine) continue;
            voice.parameters = runtime;
            if(!voice.source.holdsMm()) continue;
            voice.source.mdMm().setControls(voice.parameters.mdGndFamily.mm, voice.source.pitchRatio);
            voice.source.mdMm().settleWords(0xffffffffu);
        }
    }

    void Engine::mmPolyNote(const size_t track, const float velocity, const int16_t note, const float semitones, const bool newTrig)
    {
        auto& s = m_mmPoly[track];
        const uint8_t n = uint8_t(std::min<size_t>(m_polyVoices[track], 64));
        if(s.count != n)
        {
            s = MmPoly{};
            s.count = n;
            s.queueSize = n;
            for(uint8_t i = 0; i < n; ++i) { s.queue[i] = uint8_t(n - 1 - i); s.last[i] = -1; }
        }
        if(newTrig)
        {
            // the notes of the last trig that have not started yet start now (a trig comes after the offsets, at the earliest 16 frames later)
            for(uint8_t i = 0; i < s.pendingCount; ++i)
                { s.startFrame[s.pending[i].voice] = m_frame; startPoolVoice(track, s.pending[i].velocity, s.pending[i].note, s.pending[i].semitones, s.pending[i].voice); }
            s.pendingCount = 0;
            mmPolyRelease(track);
            mmPolyTrigWords(track);
        }
        if(s.prevCount >= n) return;   // more notes than voices
        const int16_t pitch = note >= 0 ? note : 60;
        size_t at = s.queueSize;
        for(size_t i = 0; i < s.queueSize; ++i)
            if(s.last[s.queue[i]] == pitch && !s.used[s.queue[i]]) { at = i; break; }
        if(at == s.queueSize) at = 0;
        const uint8_t v = s.queue[at];
        for(size_t i = at + 1; i < s.queueSize; ++i) s.queue[i - 1] = s.queue[i];
        --s.queueSize;
        s.used[v] = true;
        s.last[v] = pitch;
        s.prev[s.prevCount++] = v;
        if(s.pendingCount >= s.pending.size()) { s.startFrame[v] = m_frame; startPoolVoice(track, velocity, note, semitones, v); return; }
        s.pending[s.pendingCount++] = {0, velocity, semitones, note, v, false};
        m_mmPolyPending = true;
    }

    // After the events of a frame: the notes of a trig get their frame offsets from the earliest voice of the trig (the base note and the chord notes are separate events of one
    // frame), and the notes that are due start. Nothing is allocated; the lists are fixed arrays.
    void Engine::servicePolyStarts()
    {
        bool any = false;
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            auto& s = m_mmPoly[track];
            if(s.pendingCount == 0) continue;
            if(s.count == 0) { s.pendingCount = 0; continue; }   // the voices were ended
            unsigned first = 99;
            bool unscheduled = false;
            for(uint8_t i = 0; i < s.pendingCount; ++i)
                if(!s.pending[i].scheduled) { unscheduled = true; first = std::min<unsigned>(first, s.pending[i].voice < 6 ? mmPolySlot[s.pending[i].voice] : 0u); }
            if(unscheduled)
                for(uint8_t i = 0; i < s.pendingCount; ++i)
                    if(!s.pending[i].scheduled)
                    {
                        const unsigned slot = s.pending[i].voice < 6 ? mmPolySlot[s.pending[i].voice] : first;
                        s.pending[i].due = m_frame + mmPolyOffset(slot, first);
                        s.pending[i].scheduled = true;
                    }
            uint8_t kept = 0;
            for(uint8_t i = 0; i < s.pendingCount; ++i)
            {
                const auto p = s.pending[i];
                if(p.due <= m_frame) { s.startFrame[p.voice] = m_frame; startPoolVoice(track, p.velocity, p.note, p.semitones, p.voice); }
                else s.pending[kept++] = p;
            }
            s.pendingCount = kept;
            any = any || kept != 0;
        }
        m_mmPolyPending = any;
    }

    void Engine::noteOffMm(const size_t track, const Event& event)
    {
        if(event.note >= 0 && !(event.flags & Event::releaseTrig) && m_polyVoices[track] > 1)
        {
            // a played note ends: its pool voices (the sequencer's NOTE OFF carries no note)
            for(auto& voice : m_pool)
                if(voice.source.active && voice.track == track && voice.note == event.note && voice.source.holdsMm()) { voice.source.mdMm().noteOff(); ampNoteOff(voice); }
        }
        else releaseMmNote(track, (event.flags & Event::releaseTrig) != 0 && event.note >= 0, event.semitones);
    }

    // The multi envelope (docs/MACHINES.md (MM envelopes (review record)) S0) of a Monomachine track's voice(s): a multi-trig note on starts it (attack, decay to SUS squared, hold), the note off releases it.
    void Engine::multiEnvelopeNote(const size_t track, const bool on)
    {
        if(track >= m_trackCount || !isMmMachine(m_runtimeTracks[track].machine)) return;
        if(m_voices[track].holdsMm()) m_voices[track].mdMm().multiNote(on);
        if(m_polyVoices[track] > 1)
            for(auto& voice : m_pool)
                if(voice.source.active && voice.track == track && voice.source.holdsMm()) voice.source.mdMm().multiNote(on);
    }

    // NOTE OFF of a Monomachine track (docs/MACHINES.md (Monomachine note sequencer)): the amplifier envelope's release command (mailbox 2), on the track's voice or on every pool voice of a polyphonic track.
    void Engine::releaseMmNote(const size_t track, const bool trig, const float semitones)
    {
        if(track >= m_trackCount || !isMmMachine(m_runtimeTracks[track].machine)) return;
        if(m_polyVoices[track] > 1)
        {
            if(m_mmPoly[track].count != 0) mmPolyRelease(track);   // the sequencer's NOTE OFF: the voices of the last trig, in the firmware's order
            else for(auto& voice : m_pool)
                if(voice.source.active && voice.track == track && voice.source.holdsMm()) { voice.source.mdMm().noteOff(); ampNoteOff(voice); }
            return;
        }
        auto& voice = m_voices[track];
        if(trig)
        {
            const auto offset = std::isfinite(semitones) ? std::clamp(semitones, -96.0f, 96.0f) : 0.0f;
            voice.noteRatio = offset == 0.0f ? 1.0 : std::exp2(double(offset) / 12.0);
            voice.pitchRatio = m_bendRatio[track] == 1.0 ? voice.noteRatio : voice.noteRatio * m_bendRatio[track];
            if(!voice.holdsMm()) return;
            voice.mdMm().setControls(m_runtimeTracks[track].mdGndFamily.mm, voice.pitchRatio);
            voice.mdMm().releaseTrig();
        }
        else if(voice.holdsMm()) voice.mdMm().noteOff();
    }

    // Free slot (lowest index) or a deterministic victim, see docs/SEQUENCER.md (Polyphonic voice pool) section 4 and docs/POLYPHONY-AUDIT-2026-10-31.md
    // section 8. A track at its cap gives up one of its sounding voices (releasing first, then the policy: oldest, or quietest, then oldest, then lowest slot):
    // with a free slot in the pool the victim fades out over stealFadeSeconds in its own slot (no click, no allocation) and the new note takes the free slot;
    // without one, the oldest fading voice anywhere is cut (declick tail) and its slot taken, else the victim itself is cut. Below the cap, a free slot, else
    // the oldest fading voice's slot, else the pool is full and the victim of the same order over every track is cut. Fixed loops over the budgeted slots.
    Engine::PoolVoice& Engine::allocatePoolVoice(const size_t track)
    {
        const auto cap = m_polyVoices[track];
        const size_t slots = std::max<size_t>(1, std::min<size_t>(m_pool.size(), m_voiceBudget.poolVoices));
        size_t own = 0, freeSlot = slots;
        PoolVoice* fading = nullptr;
        for(size_t i = 0; i < slots; ++i)
        {
            auto& v = m_pool[i];
            if(!v.source.active) { if(freeSlot == slots) freeSlot = i; continue; }
            if(v.stolen) { if(!fading || v.serial < fading->serial) fading = &v; continue; }
            own += v.track == track;
        }
        const auto quietest = m_tracks[track].polyphony.steal == StealPolicy::Quietest;
        const auto pick = [&](const bool ownOnly) -> PoolVoice* {
            PoolVoice* victim = nullptr;
            for(size_t i = 0; i < slots; ++i)
            {
                auto& candidate = m_pool[i];
                if(!candidate.source.active || candidate.stolen || (ownOnly && candidate.track != track)) continue;
                if(victim)
                {
                    // Total order: releasing first, then policy, then oldest, then lowest slot (iteration order).
                    if(candidate.releasing != victim->releasing) { if(!candidate.releasing) continue; }
                    else
                    {
                        if(quietest && candidate.level != victim->level) { if(candidate.level > victim->level) continue; }
                        else if(candidate.serial >= victim->serial) continue;
                    }
                }
                victim = &candidate;
            }
            return victim;
        };
        const auto fadeOut = [&](PoolVoice& v) {
            const auto step = 1.0f / std::max(1.0f, stealFadeSeconds * float(m_sampleRate));
            if(!v.releasing) { v.releasing = true; v.releaseGain = 1.0f; v.releaseStep = step; }
            else v.releaseStep = std::max(v.releaseStep, step);   // a note-off release in progress goes on from its level, faster
            v.stolen = true;
        };
        if(own >= cap)
        {
            if(PoolVoice* victim = pick(true))
            {
                if(freeSlot != slots) { fadeOut(*victim); return m_pool[freeSlot]; }
                if(fading) { endPoolVoice(*fading, true); fadeOut(*victim); return *fading; }
                endPoolVoice(*victim, true);
                return *victim;
            }
        }
        if(freeSlot != slots) return m_pool[freeSlot];
        if(fading) { endPoolVoice(*fading, true); return *fading; }
        PoolVoice* victim = pick(false);
        if(!victim) victim = &m_pool[0];
        endPoolVoice(*victim, true);
        return *victim;
    }

    void Engine::startPoolVoice(const size_t track, const float velocity, const int16_t note, const float semitones, const int polyIndex, const TrackParameters* const layerRecord, const uint8_t layer)
    {
        auto& carrier = m_voices[track];
        const bool fresh = poolVoiceCount(track) == 0;
        const auto& runtime = m_runtimeTracks[track];
        const auto& voiceRecord = layerRecord ? *layerRecord : runtime;   // a Layers track's layer 2..4 plays its own record; everything else the track's
        if(fresh)
        {
            // The same track-level work as a monophonic trigger, so one note at a time is the mono render.
            m_smoothedTracks[track] = runtime;
            m_transitionTargets[track] = runtime;
            m_trackTransitionRemaining[track] = 0;
            updateMdTrack(track, true);
            // Velocity belongs to the voice on a polyphonic track; the recovered mixer stays neutral.
            carrier.velocity = 1.0f;
            updateMdMixer(track, true);
        }
        GndNsRawSourceCandidate::State seed{};
        if(voiceRecord.machine == MachineType::MdGndNsCandidate)
        {
            if(!carrier.mdNs.prepared()) carrier.mdNs.prepare(m_sampleRate);
            if(carrier.gndKind != uint8_t(MachineType::MdGndNsCandidate))
            {
                carrier.mdNs.initSeeds();
                carrier.gndKind = uint8_t(MachineType::MdGndNsCandidate);
            }
            carrier.mdNs.setControls(voiceRecord.mdGndFamily.ns);
            seed = carrier.mdNs.state();
            carrier.mdNs.processBlock(carrier.mdRawBlock);   // the next note starts one block further on
        }
        if(polyIndex >= 0)
        {
            // The firmware's voice is still sounding (in its release): it is retriggered in place and glides from where its pitch is.
            for(auto& voice : m_pool)
            {
                if(!voice.source.active || voice.track != track || voice.polyIndex != polyIndex || !isMmMachine(voice.parameters.machine)) continue;
                const auto o = std::isfinite(semitones) ? std::clamp(semitones, -96.0f, 96.0f) : 0.0f;
                voice.source.noteRatio = o == 0.0f ? 1.0 : std::exp2(double(o) / 12.0);
                voice.source.pitchRatio = m_bendRatio[track] == 1.0 ? voice.source.noteRatio : voice.source.noteRatio * m_bendRatio[track];
                voice.note = note;
                voice.parameters = runtime;
                voice.serial = ++m_poolSerial;
                if(!voice.source.holdsMm()) continue;
                voice.source.mdMm().setControls(voice.parameters.mdGndFamily.mm, voice.source.pitchRatio);
                voice.source.mdMm().trigger(int(std::lround(std::clamp(velocity, 0.0f, 1.0f) * 127.0f)), true, m_mmTrigMask, m_patternWindow);
                if(m_ampAny) ampStartVoice(voice, track, voice.layer, velocity);   // 11c: retriggered in place from its present level
                voice.releasing = false;
                carrier.active = true;
                return;
            }
        }
        const auto mode = m_poolMode[track];
        const auto offset = std::isfinite(semitones) ? std::clamp(semitones, -96.0f, 96.0f) : 0.0f;
        const auto ratio = offset == 0.0f ? 1.0 : std::exp2(double(offset) / 12.0);
        if(mode == PoolMode::Para || mode == PoolMode::Poly)
        {
            // The track chain (the carrier's cell; docs/POLYPHONY-AUDIT-2026-10-31.md section 8): its page follows the track, its key tracking the newest note.
            // Poly triggers it with every note (its SRR / delay LFOs restart as a Monomachine track's would); Para follows the mono rules: a fresh note
            // always, an overlapping note only in Retrig (Legato keeps the one envelope and filter running).
            if(auto* chain = ownChain(track))
            {
                chain->setControls(runtime.mdGndFamily.mm, m_bendRatio[track] == 1.0 ? ratio : ratio * m_bendRatio[track]);
                chain->setTempo(double(m_liveTempoScalar) / 24.0);
                if(mode == PoolMode::Poly || fresh || runtime.mono.mode == MonoParameters::Retrig)
                    chain->trigger(int(std::lround(std::clamp(velocity, 0.0f, 1.0f) * 127.0f)), m_mmLegatoHint, m_mmTrigMask);
            }
        }
        auto& slot = allocatePoolVoice(track);
        reinit(slot);
        slot.polyIndex = int16_t(polyIndex);
        slot.serial = ++m_poolSerial;
        slot.note = note;
        slot.track = uint8_t(track);
        slot.layer = layer;
        m_poolTrackMask[track] |= uint64_t(1) << size_t(&slot - m_pool.data());   // the track's slots, scanned by renderPolyTrack
        slot.parameters = voiceRecord;
        slot.source.pooled = true;   // velocity scales the voice, not the track mixer
        slot.source.poolStage = mode == PoolMode::Para ? 1 : mode == PoolMode::Poly ? 2 : 0;
        initSourceVoice(slot.source, slot.parameters, track, velocity, ratio,
                        voiceRecord.machine == MachineType::MdGndNsCandidate ? &seed : nullptr);
        if(usesPiDelay(voiceRecord.machine))
        {
            // The voice's own delay lines: a region of the pool's, cleared at the note start (FNA choice: no smearing between notes).
            // initSourceVoice has just run the machine init for the fresh voice (it points the lines at the track's addresses).
            const size_t index = size_t(&slot - m_pool.data());
            slot.source.piDelay = m_poolDelay.data() + index * pim::delayRegionWords;
            std::fill(slot.source.piDelay, slot.source.piDelay + pim::delayRegionWords, 0);
            slot.source.piY20 = 0;
        }
        if(isMmMachine(voiceRecord.machine))   // a fresh pool voice starts with empty delay lines (its region is borrowed from the pool's before every block)
        {
            const size_t index = size_t(&slot - m_pool.data());
            std::fill_n(m_mmDelayPool.begin() + std::ptrdiff_t(index * MmMachineCandidate::delayRamWords), MmMachineCandidate::delayRamWords, 0);
        }
        if(m_ampAny) ampStartVoice(slot, track, layer, velocity);   // 11c: the voice's own Amp envelope
        slot.source.active = true;
        carrier.active = true;
    }

    // The track chain of an own poly machine in Para / Poly: the carrier voice's cell (the same object the monophonic render plays), built and prepared
    // without a note. A machine change restarts it cold (as initSourceVoice does for the mono voice); nothing is allocated (the cell is in-place storage).
    MmMachineCandidate* Engine::ownChain(const size_t track)
    {
        auto& carrier = m_voices[track];
        const auto machine = m_runtimeTracks[track].machine;
        const auto& hooks = machineHooks(machine);
        if(!hooks.ownChain) return nullptr;
        ensureCell(carrier, hooks);
        auto* chain = hooks.ownChain(carrier, m_sampleRate, m_mmTables);
        if(!chain) return nullptr;
        if(carrier.gndKind != uint8_t(machine)) { chain->init(MmMachineCandidate::Kind::GndGnd); carrier.gndKind = uint8_t(machine); }
        chain->setDelayMemory(mmDelayMemory(carrier, track));
        return chain;
    }

    namespace
    {
        // Para: the summed sources of a block as the track chain's external source, one 16-frame half per call (MiMmVoice::feed's word law).
        struct ParaFeed { const double* in; size_t half; };
        void paraFeed(void* context, int32_t* words)
        {
            auto& f = *static_cast<ParaFeed*>(context);
            const double* block = f.in + f.half * 16;
            for(size_t i = 0; i < 16; ++i)
            {
                const float v = std::clamp(float(block[i]) * MiMmVoice<MiVaCandidate>::wordsPerUnit, -8388607.0f, 8388607.0f);
                const int32_t w = int32_t(v);
                words[2 * i] = w; words[2 * i + 1] = w;
            }
            ++f.half;
        }
        int32_t word24(const double x) { return int32_t(std::clamp(std::lround(x), -8388607L, 8388607L)); }
    }

    // After the 32 frames of a block (docs/POLYPHONY-AUDIT-2026-10-31.md section 8): every Para / Poly track whose carrier was active runs its one track chain
    // over the frame sums its voices left (Para: the source floats through the whole chain; Poly: the gained words through the sample-rate reduction and the
    // delay) and writes the 32 output frames where the per-frame path wrote the voice sum (the chain input of the block route). A chain that still rings
    // after the last voice (amplifier release, delay repeats) keeps the carrier active, as the monophonic voice does.
    void Engine::renderPolyChains()
    {
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            if(!m_polyChainDue[track]) continue;
            m_polyChainDue[track] = 0;
            auto& carrier = m_voices[track];
            auto& in = m_polyIn[track];
            auto* chain = ownChain(track);
            const bool voices = poolVoiceCount(track) != 0 || m_polyTailFrames[track] != 0;
            MmMachineCandidate::Block out{};
            bool ok = false;
            if(chain)
            {
                if(m_poolMode[track] == PoolMode::Para)
                {
                    ParaFeed feed{in[0].data(), 0};
                    const MmMachineCandidate::ExternalSource external{&paraFeed, &feed};
                    ok = chain->processBlock(m_mmTables, out, &external);
                }
                else
                {
                    MmMachineCandidate::VoiceWords words;
                    for(size_t half = 0; half < 2; ++half)
                    {
                        words.left[half][0] = m_polyLast[track][0];
                        words.right[half][0] = m_polyLast[track][1];
                        for(size_t k = 0; k < 16; ++k)
                        {
                            words.left[half][k + 1] = word24(in[0][half * 16 + k]);
                            words.right[half][k + 1] = word24(in[1][half * 16 + k]);
                        }
                        m_polyLast[track][0] = words.left[half][16];
                        m_polyLast[track][1] = words.right[half][16];
                    }
                    ok = chain->processTrackBlock(m_mmTables, words, out, voices);
                }
            }
            if(!ok) out.fill(0.0f);
            for(size_t f = 0; f < liveBlock; ++f) { m_liveIn[track][0][f] = out[f]; m_liveIn[track][1][f] = out[f]; }
            in[0].fill(0.0); in[1].fill(0.0);
            carrier.active = voices || (chain && chain->sounding());
        }
    }

    void Engine::renderPolyTrack(const size_t track)
    {
        auto& carrier = m_voices[track];
        advanceTrackTransition(track);
        if(!carrier.active)
        {
            captureTrackFrame(track, {});
            return;
        }
        const auto mode = m_poolMode[track];
        if(mode == PoolMode::Para || mode == PoolMode::Poly)
        {
            // Per voice: one block of the source (Para) or of the source and the per-voice chain stages (Poly) at the voice's own block phase (a note starts on
            // its frame), one frame of it per call into the track's frame sum; the chain of the track runs once per block (renderPolyChains).
            auto& in = m_polyIn[track];
            const size_t f = m_liveFrame;
            const bool poly = mode == PoolMode::Poly;
            for(uint64_t bits = poolSlotsOf(track); bits; bits &= bits - 1)
            {
                auto& voice = m_pool[size_t(fna::lowestBit64(bits))];
                if(!voice.source.active || voice.track != track) { m_poolTrackMask[track] &= ~(bits & -bits); continue; }
                auto& s = voice.source;
                if(s.mdRawCursor == s.mdRawBlock.size())
                {
                    s.poolStage = poly ? 2 : 1;
                    const auto& hooks = machineHooks(voice.parameters.machine);
                    if(!hooks.render || !s.holds(voice.parameters.machine) || !(this->*hooks.render)(s, voice.parameters, track)) { s.active = false; continue; }
                    s.mdRawCursor = 0;
                }
                const size_t cursor = s.mdRawCursor++;
                float gain = sourceVelocity(s, voice.parameters);
                if(voice.ampOn) gain *= ampVoiceGain(voice, track);   // 11c: the voice's own Amp envelope
                if(voice.releasing)
                {
                    gain *= voice.releaseGain;
                    voice.releaseGain -= voice.releaseStep;
                    if(voice.releaseGain <= 0.0f) s.active = false;
                }
                float left, right;
                if(poly) { left = s.mdStereoBlock[0][cursor] * gain; right = s.mdStereoBlock[1][cursor] * gain; }
                else { left = right = s.mdRawBlock[cursor] * gain; }
                in[0][f] += left;
                in[1][f] += right;
                const float peak = std::max(std::fabs(left), std::fabs(right));
                if(!poly)
                {
                    // a source that has been silent for 8192 frames gives its slot back (the Poly voice ends with its chain, through the render hook)
                    if(peak < silenceThreshold) { if(++voice.silentFrames >= silenceFrames) s.active = false; }
                    else voice.silentFrames = 0;
                }
                voice.lastLeft = left;
                voice.lastRight = right;
                voice.level = std::max(peak * (poly ? 1.0f / 8388608.0f : 1.0f), voice.level * 0.9995f);
            }
            if(m_polyTailFrames[track])
            {
                const auto ramp = float(m_polyTailFrames[track]) / float(declickFrames);
                in[0][f] += m_polyTailLeft[track] * ramp;
                in[1][f] += m_polyTailRight[track] * ramp;
                if(--m_polyTailFrames[track] == 0) { m_polyTailLeft[track] = m_polyTailRight[track] = 0; }
            }
            m_polyChainDue[track] = 1;
            captureTrackFrame(track, {});   // the chain's 32 frames replace this at the end of the block
            return;
        }
        StereoFrame sum{};
        bool any = false;
        const bool layered = m_tracks[track].layers.layered();   // Layers track: each layer sums into its own bus first
        std::array<StereoFrame, maxLayers> bus{};
        uint8_t voiced = 0;
        const auto* const rawOverride = m_liveRawValid[track] ? &m_liveRaw[track] : nullptr;
        for(uint64_t bits = poolSlotsOf(track); bits; bits &= bits - 1)
        {
            auto& voice = m_pool[size_t(fna::lowestBit64(bits))];
            if(!voice.source.active || voice.track != track) { m_poolTrackMask[track] &= ~(bits & -bits); continue; }
            auto frame = renderSourceFrame(voice.source, voice.parameters, track, rawOverride);
            if(voice.ampOn) { const float g = ampVoiceGain(voice, track); frame.left *= g; frame.right *= g; }   // 11c: the voice's own Amp envelope
            if(voice.releasing)
            {
                frame.left *= voice.releaseGain;
                frame.right *= voice.releaseGain;
                voice.releaseGain -= voice.releaseStep;
                if(voice.releaseGain <= 0.0f) voice.source.active = false;
            }
            // The GND family sources never end by themselves (the monophonic voice just idles at zero). A pool
            // voice that has been inaudible for 8192 frames gives its slot back.
            if(isGndFamilyMachine(voice.parameters.machine) && !isMmMachine(voice.parameters.machine))   // a Monomachine voice ends itself (it waits for its delay's repeats)
            {
                if(std::max(std::fabs(frame.left), std::fabs(frame.right)) < silenceThreshold) { if(++voice.silentFrames >= silenceFrames) voice.source.active = false; }
                else voice.silentFrames = 0;
            }
            voice.lastLeft = frame.left;
            voice.lastRight = frame.right;
            voice.level = std::max(std::max(std::fabs(frame.left), std::fabs(frame.right)), voice.level * 0.9995f);
            if(layered)
            {
                auto& b = bus[std::min<size_t>(voice.layer, maxLayers - 1)];
                b.left += frame.left;
                b.right += frame.right;
                if(voice.source.active) voiced = uint8_t(voiced | (1u << std::min<size_t>(voice.layer, maxLayers - 1)));
            }
            else
            {
                sum.left += frame.left;
                sum.right += frame.right;
            }
            any = any || voice.source.active;
        }
        if(layered) mixLayers(track, bus, voiced, sum);
        if(m_polyTailFrames[track])
        {
            const auto ramp = float(m_polyTailFrames[track]) / float(declickFrames);
            sum.left += m_polyTailLeft[track] * ramp;
            sum.right += m_polyTailRight[track] * ramp;
            if(--m_polyTailFrames[track] == 0) { m_polyTailLeft[track] = m_polyTailRight[track] = 0; }
        }
        carrier.active = any || m_polyTailFrames[track] != 0;
        captureTrackFrame(track, sum);
    }


    // ---- Layers track (docs/MULTI.md) -------------------------------------------------------------------------------------------------------------
    // A Layers track plays up to four layers on one trig or note. Layer 1 is the track's own record, layers 2..4 are records held here; a trig starts one
    // pool voice (Whole mode) per selected layer, each voice carrying its layer's record and the layer's transpose. The voices of a layer sum into the layer's
    // bus (renderPolyTrack), the bus gets the layer's level, pan, mute / solo and Morph weight, and the layer buses meet in the one track sum, which goes through
    // the track's chain, strip and sends as before. Everything here is control-side or fixed loops: no allocation, no lock, no JSON, no std random.

    bool Engine::setLayerParameters(const size_t track, const size_t layer, const TrackParameters& parameters)
    {
        if(track >= m_trackCount || layer < 1 || layer >= maxLayers || !validTrackParameters(parameters)) return false;
        auto& record = m_layerParams[track][layer - 1];
        const uint8_t bit = uint8_t(1u << (layer - 1));
        const auto layout = ChainLayout::of(parameters);
        const bool waiting = (m_layerLayoutPending[track] & bit) != 0;
        // 11b: the layer's own chain layout of a playing track waits for the bottom of the track's 10 ms dip; the rest of the record lands at once
        if(m_liveMode && m_liveBlockTrack[track] && (waiting || (m_trackPlayed.test(track) && layout != ChainLayout::of(record))))
        {
            const auto kept = ChainLayout::of(record);
            record = parameters;
            kept.to(record);
            m_layerLayout[track][layer - 1] = layout;
            if(!waiting) { m_layerLayoutPending[track] = uint8_t(m_layerLayoutPending[track] | bit); startChainDip(track); }
            return true;
        }
        record = parameters;
        for(size_t k = 1; k < 4; ++k) record.nodesBefore[k] = std::max(record.nodesBefore[k], record.nodesBefore[k - 1]);
        return true;
    }

    // A parameter lock of layer 2..4 (layer 1..3): kept for the trig being played (its ResetTrackParameters clears them) and applied to the record of the layer's note
    // (startLayerNotes). Only the locks that act on a machine or chain record count; the track-wide ones (MIDI, control words, note, crossfader) belong to layer 1.
    void Engine::setLayerLock(const size_t track, const size_t layer, const LockParameter parameter, const float value)
    {
        if(track >= m_trackCount || layer < 1 || layer >= maxLayers || !isLockParameter(parameter) || !std::isfinite(value) || isMidiLockParameter(parameter) || isMmNoteLockParameter(parameter) ||
           isMdControlLockParameter(parameter) || parameter == LockParameter::PerfCrossfader) return;
        if(isNodeLockParameter(parameter)) { laneNodeLock(track, layer, nodeLockWord(parameter), value); return; }   // 11d: a knob of the layer's own effect node
        auto& st = m_layerState[track];
        auto& list = st.locks[layer - 1];
        auto& count = st.lockCount[layer - 1];
        for(size_t i = 0; i < count; ++i) if(list[i].parameter == parameter) { list[i].value = value; return; }
        if(count < LayerState::maxLayerLocks) list[count++] = {parameter, value};
    }

    size_t Engine::layerVoices(const size_t track, const size_t layer) const
    {
        size_t count = 0;
        for(const auto& voice : m_pool) count += voice.source.active && !voice.stolen && voice.track == track && voice.layer == layer;
        return count;
    }

    void Engine::resetLayerState(const size_t track)
    {
        auto& st = m_layerState[track];
        st = LayerState{};
        st.rng = 0x9e3779b9u ^ (uint32_t(track + 1) * 0x85ebca6bu);
        if(st.rng == 0) st.rng = 1;
        st.rest = uint8_t((1u << maxLayers) - 1);   // no voice yet: every layer bus rests
        mod::chaos::reset(st.chaos);
        st.levelMod.fill(-1.0f); st.panMod.fill(-1.0f);
        for(auto& lane : m_layerLanes[track]) reinit(lane);   // in place, no allocation: the lanes start dormant
        refreshLayerTargets(track, true);
    }

    // The gain of each layer per channel from its fields: level (100 = unity), pan as a balance (unity at the centre), 0 for a muted layer or one outside a
    // solo, and in Morph the equal-power weight of its place on the position (the layers sit evenly from 0 to 127). snap: the gains jump (a first setting).
    void Engine::refreshLayerTargets(const size_t track, const bool snap)
    {
        auto& st = m_layerState[track];
        const auto& layers = m_tracks[track].layers;
        bool anySolo = false;
        for(size_t l = 0; l < layers.count; ++l) anySolo = anySolo || layers.fields[l].solo;
        const float position = layers.count > 1 ? float(layers.morph) / 127.0f * float(layers.count - 1) : 0.0f;
        for(size_t l = 0; l < maxLayers; ++l)
        {
            const auto& f = layers.fields[l];
            float gain = 0.0f;
            if(l < layers.count && !f.mute && (!anySolo || f.solo))
            {
                gain = (st.levelMod[l] >= 0.0f ? st.levelMod[l] : float(f.level)) / 100.0f;
                if(layers.mode == LayerMode::Morph) gain *= std::sqrt(std::max(0.0f, 1.0f - std::fabs(position - float(l))));
            }
            if(l < layers.count && layers.mode == LayerMode::Chaos && layers.count > 1)   // y blends the levels: the layers near its position in full, the far ones down to a fifth (equal-power law between neighbours)
            {
                const float chaosPosition = (std::clamp(st.chaosY, -1.0f, 1.0f) + 1.0f) * 0.5f * float(layers.count - 1);
                gain *= 0.2f + 0.8f * std::sqrt(std::max(0.0f, 1.0f - std::fabs(chaosPosition - float(l))));
            }
            const float balance = std::clamp(((st.panMod[l] >= 0.0f ? st.panMod[l] : float(f.pan)) - 64.0f) / 63.0f, -1.0f, 1.0f);
            st.targetL[l] = gain * (balance > 0.0f ? 1.0f - balance : 1.0f);
            st.targetR[l] = gain * (balance < 0.0f ? 1.0f + balance : 1.0f);
            if(snap) { st.gainL[l] = st.targetL[l]; st.gainR[l] = st.targetR[l]; }
        }
    }

    // One trig or note of a Layers track: the layers the mode selects each start a pool voice with their record, level-free (the bus applies the level) and
    // transposed. Layer / Morph / Chaos (reserved): every sounding layer; Split: key zones; Velocity: velocity zones; Round robin: the next sounding layer;
    // Random: one by the track's own xorshift. Muted layers, and all but the soloed ones, never start. A Mono track (voice mode Mono) lets the previous
    // note's voices go first (one voice per layer).
    void Engine::startLayerNotes(const size_t track, const float velocity, const int16_t note, const float semitones)
    {
        const auto& layers = m_tracks[track].layers;
        auto& st = m_layerState[track];
        const size_t count = std::min<size_t>(layers.count, maxLayers);
        bool anySolo = false;
        for(size_t l = 0; l < count; ++l) anySolo = anySolo || layers.fields[l].solo;
        const auto sounding = [&](const size_t l) { return !layers.fields[l].mute && (!anySolo || layers.fields[l].solo); };
        const int key = note >= 0 ? int(note) : std::clamp(60 + int(std::lround(std::isfinite(semitones) ? semitones : 0.0f)), 0, 127);
        const int vel = std::clamp(int(std::lround(std::clamp(velocity, 0.0f, 1.0f) * 127.0f)), 1, 127);
        uint8_t chosen = 0;
        switch(layers.mode)
        {
        case LayerMode::Split:
            for(size_t l = 0; l < count; ++l) if(sounding(l) && key >= layers.fields[l].keyLo && key <= layers.fields[l].keyHi) chosen = uint8_t(chosen | (1u << l));
            break;
        case LayerMode::Velocity:
            for(size_t l = 0; l < count; ++l) if(sounding(l) && vel >= layers.fields[l].velLo && vel <= layers.fields[l].velHi) chosen = uint8_t(chosen | (1u << l));
            break;
        case LayerMode::RoundRobin:
            for(size_t k = 0; k < count; ++k)
            {
                const size_t l = (st.rr + k) % count;
                if(sounding(l)) { chosen = uint8_t(1u << l); st.rr = uint32_t(l + 1); break; }
            }
            break;
        case LayerMode::Random:
        {
            size_t n = 0;
            for(size_t l = 0; l < count; ++l) n += sounding(l);
            if(n != 0)
            {
                uint32_t x = st.rng;
                x ^= x << 13; x ^= x >> 17; x ^= x << 5;
                st.rng = x;
                size_t pick = x % n;
                for(size_t l = 0; l < count; ++l)
                    if(sounding(l)) { if(pick == 0) { chosen = uint8_t(1u << l); break; } --pick; }
            }
            break;
        }
        case LayerMode::Chaos:
        {   // the attractor's x picks the layer of this note (count equal bins across -1..1); a muted or unsoloed pick goes on to the next sounding layer
            const int bins = int(count);
            const int pick = std::clamp(int(std::floor((std::clamp(st.chaosX, -1.0f, 1.0f) + 1.0f) * 0.5f * float(bins))), 0, bins - 1);
            for(int k = 0; k < bins; ++k)
            {
                const size_t l = size_t((pick + k) % bins);
                if(sounding(l)) { chosen = uint8_t(1u << l); break; }
            }
            break;
        }
        case LayerMode::Layer: case LayerMode::Morph: default:
            for(size_t l = 0; l < count; ++l) if(sounding(l)) chosen = uint8_t(chosen | (1u << l));
            break;
        }
        if(chosen == 0) return;
        if(m_tracks[track].polyphony.mode == VoiceMode::Mono) endTrackVoices(track, true);
        for(size_t l = 0; l < count; ++l)
        {
            if(!(chosen >> l & 1u)) continue;
            st.rest = uint8_t(st.rest & ~(1u << l));
            st.quiet[l] = 0;
            const TrackParameters* record = l == 0 ? nullptr : &m_layerParams[track][l - 1];
            if(l != 0 && (m_layerLanes[track][l - 1].machineMask || st.lockCount[l - 1]))   // a mod moves machine words of this layer, or the trig locks it: the note starts with them (as a mod or a lock on a normal track's words)
            {
                const auto& lane = m_layerLanes[track][l - 1];
                m_layerScratch = *record;
                for(size_t i = 0; i < 8; ++i) if((lane.machineMask >> i) & 1u) applyMachineWord(m_layerScratch, i, lane.machineWord[i]);
                for(size_t i = 0; i < st.lockCount[l - 1]; ++i) applyParameterLockTo(m_layerScratch, st.locks[l - 1][i].parameter, st.locks[l - 1][i].value);
                record = &m_layerScratch;
            }
            startPoolVoice(track, velocity, note, semitones + float(layers.fields[l].transpose), -1, record, uint8_t(l));
        }
    }

    // One frame of the Layers track: the layer buses of this frame (level-free sums) go to their own chains (layer 1 the track's, layers 2..4 their lanes), the
    // smoothed gains are recorded for the end of the block, where renderLayerLanes sums the chains' outputs through them; at the end of every
    // block each bus is judged: its peak under restFloor for restHoldFrames ends its voices (rest below hearing, per layer bus; a held sustained voice or an
    // always-awake machine keeps it awake), and a bus without a voice rests. A new note on the layer wakes it (startLayerNotes).
    void Engine::mixLayers(const size_t track, const std::array<StereoFrame, maxLayers>& bus, const uint8_t voiced, StereoFrame& sum)
    {
        auto& st = m_layerState[track];
        const size_t count = std::min<size_t>(m_tracks[track].layers.count, maxLayers);
        const float coef = 1.0f / std::max(1.0f, 0.005f * float(m_sampleRate));   // 5 ms
        for(size_t l = 0; l < count; ++l)
        {
            st.gainL[l] += (st.targetL[l] - st.gainL[l]) * coef;
            st.gainR[l] += (st.targetR[l] - st.gainR[l]) * coef;
            // The level-free bus goes to the layer's own chain (layer 1: the track's chain input, layers 2..4: their lane); the smoothed gain of this frame is kept
            // and applied after the chain (renderLayerLanes).
            st.frameGain[l][0][m_liveFrame] = st.gainL[l];
            st.frameGain[l][1][m_liveFrame] = st.gainR[l];
            if(l == 0) { sum.left += bus[0].left; sum.right += bus[0].right; }
            else { auto& lane = m_layerLanes[track][l - 1]; lane.in[0][m_liveFrame] = bus[l].left; lane.in[1][m_liveFrame] = bus[l].right; }
            st.peak[l] = std::max(st.peak[l], std::max(std::fabs(bus[l].left), std::fabs(bus[l].right)));
        }
        if(m_liveFrame != liveBlock - 1) return;
        for(size_t l = 0; l < count; ++l)
        {
            const auto bit = uint8_t(1u << l);
            const float peak = st.peak[l];
            st.peak[l] = 0.0f;
            if(!(voiced & bit)) { st.rest = uint8_t(st.rest | bit); st.quiet[l] = 0; continue; }
            st.rest = uint8_t(st.rest & ~bit);
            if(!(peak < restFloor)) { st.quiet[l] = 0; continue; }   // a non-finite block keeps the bus awake
            if(st.quiet[l] < UINT32_MAX - liveBlock) st.quiet[l] += liveBlock;
            if(m_restHoldFrames == 0 || st.quiet[l] < m_restHoldFrames) continue;
            bool keep = false;
            for(const auto& voice : m_pool)
                if(voice.source.active && voice.track == track && voice.layer == l &&
                   (restOf(voice.parameters.machine) == Rest::Never || (!voice.releasing && poolVoiceSustains(voice.parameters.machine)))) { keep = true; break; }
            if(keep) continue;
            for(auto& voice : m_pool) if(voice.source.active && voice.track == track && voice.layer == l) endPoolVoice(voice, false);
            st.rest = uint8_t(st.rest | bit);
            st.quiet[l] = 0;
        }
    }

    // ---- Mono note stack (docs/SEQUENCER.md (Mono note stack)) -----------------------------------------------------------------------------------------
    // Played notes of a monophonic track: press A, press B -> B sounds (Last priority), release B while A is held -> back to A (never silence, never a new note from zero);
    // release the last held note -> the voice releases. Legato moves the pitch of the sounding voice without a new trig (on a Monomachine track through the pitch stage,
    // so PORT / PORTAMENTO glide), Retrig starts every new pitch as a new note. Fixed arrays, no allocation.
    bool Engine::monoNote(const Event& event)
    {
        const size_t track = event.track;
        auto& stack = m_monoStack[track];
        const auto& mono = m_runtimeTracks[track].mono;
        // Drop the note if it is already held (a repeated note-on), then push it as the newest.
        auto remove = [&](const int16_t note)
        {
            size_t out = 0;
            for(size_t i = 0; i < stack.count; ++i) if(stack.held[i].note != note) stack.held[out++] = stack.held[i];
            const bool had = out != stack.count;
            stack.count = uint8_t(out);
            return had;
        };
        auto choose = [&]() -> const MonoEntry&
        {
            size_t best = stack.count - 1;
            if(mono.priority != MonoParameters::Last)
                for(size_t i = stack.count; i-- > 0;)
                    if(mono.priority == MonoParameters::Low ? stack.held[i].note < stack.held[best].note : stack.held[i].note > stack.held[best].note) best = i;
            return stack.held[best];
        };
        if(event.type == Event::Type::Trigger)
        {
            const bool overlap = stack.count != 0;
            remove(event.note);
            if(stack.count == monoStackDepth) { for(size_t i = 1; i < stack.count; ++i) stack.held[i - 1] = stack.held[i]; --stack.count; }
            stack.held[stack.count++] = {event.note, event.semitones, event.velocity};
            const auto& pick = choose();
            if(pick.note == stack.sounding && overlap) return true;   // the priority keeps the sounding note
            const MonoEntry chosen = pick;
            stack.sounding = chosen.note;
            if(overlap && mono.mode == MonoParameters::Legato && m_voices[track].active) { ++stack.moves; monoMove(track, chosen); return true; }
            ++stack.fresh;
            m_mmTrigMask = 7;
            trigger(track, chosen.velocity, chosen.note, chosen.semitones, 0, 0);
            return true;
        }
        // NoteOff
        if(!remove(event.note)) return stack.count != 0;   // not a held note: nothing changes while others are held; with nothing held the plain release path runs
        if(stack.count == 0) { stack.sounding = -1; return false; }   // the last key went up: the voice releases
        const MonoEntry chosen = choose();
        if(chosen.note == stack.sounding) return true;
        stack.sounding = chosen.note;
        if(mono.mode == MonoParameters::Legato && m_voices[track].active) { ++stack.moves; monoMove(track, chosen); return true; }
        ++stack.fresh;
        m_mmTrigMask = 7;
        trigger(track, chosen.velocity, chosen.note, chosen.semitones, 0, 0);
        return true;
    }


    // ---- Amp envelopes (docs/MODULAR-CHAIN.md 11c) ------------------------------------------------------------------------------------------------
    // Block start (control rate): each owner's Amp envelope node (the track's list and, on a Layers track, the lanes'), whether its owner is pooled (then
    // every voice runs its own envelope and the node passes the sound), the MSEG its MSEG shape plays (the slot named by Mod, from the owner's own record),
    // and the plan of the block. An owner list with no effect node costs one flag test.
    void Engine::ampBeginBlock()
    {
        bool any = false;
        for(size_t track = 0; track < m_trackCount; ++track)
        {
            auto& nodes = m_ampNode[track];
            const bool layered = m_tracks[track].layers.layered();
            const bool pooled = layered || m_polyVoices[track] > 1;
            for(size_t layer = 0; layer < maxLayers; ++layer)
            {
                auto* a = (layer == 0 || layered) ? m_mixGraph.ampEnvAt(m_mixGraph.laneIndex(track, layer)) : nullptr;
                nodes[layer] = a;
                if(!a) continue;
                any = true;
                a->setPooled(pooled);
                const auto& record = layer == 0 ? m_runtimeTracks[track] : m_layerParams[track][layer - 1];
                const uint8_t mod = a->modSlot();
                if(mod >= 1 && mod <= record.mdExtraLfo.size()) a->setMseg(&record.mdExtraLfo[mod - 1].mseg, record.mdExtraLfo[mod - 1].sync != 0);
                else a->setMseg(nullptr, false);
                a->setTempo(double(m_liveTempoScalar) / 24.0);
                if(pooled) a->refresh();
            }
        }
        m_ampAny = any;
    }

    // A pool voice starts: when its owner (the track, or the voice's layer) has an Amp envelope node, the voice's own envelope starts on this frame.
    void Engine::ampStartVoice(PoolVoice& voice, const size_t track, const uint8_t layer, const float velocity)
    {
        auto* a = m_ampAny ? m_ampNode[track][std::min<size_t>(layer, maxLayers - 1)] : nullptr;
        voice.ampOn = a != nullptr;
        if(!a) return;
        ampenv::trigger(voice.amp, a->planned(), velocity, m_ampNoted[track] != 0);
    }

    // One frame of a voice's Amp envelope: the gain of its Gain target. A fully gated voice whose envelope has ended gives its pool slot back. A voice whose
    // node went away (removed, switched off) plays on ungated.
    float Engine::ampVoiceGain(PoolVoice& voice, const size_t track)
    {
        const auto* a = m_ampNode[track][std::min<size_t>(voice.layer, maxLayers - 1)];
        if(!a) { voice.ampOn = false; return 1.0f; }
        const float depth = a->fields().depth;
        const float g = ampenv::gainOf(ampenv::step(voice.amp, a->planned()), depth);
        if(voice.amp.idle() && depth >= 1.0f) voice.source.active = false;
        return g;
    }

    bool Engine::ampNoteOff(PoolVoice& voice)
    {
        if(!voice.ampOn) return false;
        ampenv::noteOff(voice.amp);
        const auto* a = m_ampNode[voice.track][std::min<size_t>(voice.layer, maxLayers - 1)];
        return a && a->fields().depth >= 1.0f;
    }
}
