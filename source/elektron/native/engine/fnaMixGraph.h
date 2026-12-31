#pragma once
// Float mix graph core (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) sections 1, 2 and 8, milestone M1): track nodes summed into the six float outputs
// (main L/R, reverb send L/R, delay send L/R, the order of MixerCandidate::Bus) with no clip and no per-group saturation.
// The recovered gain law stays (MixerCandidate::gainWords); only the summing is new. Block based and track-major: a track whose
// block is silent is asleep (no summing, its ramp still advances). Allocation-free, lock-free, no libm per sample.
// M2 adds stereo buses: a track or a bus has one `out` (Main, a bus, or a host output pair); the buses render after the tracks in
// a topological order, a cycle is refused, mute/solo are node gains that ramp, and a route change fades the node out, switches, and
// fades it in. All storage is sized by prepare() (capacity is a parameter, docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) P5).
// M3 adds sends 0..15 (slot s feeds return s, pre or post fader) and return nodes: a return is a bus node that owns a processor
// (fnaMixRegistry.h) run in place on its summed input before the fader. Slots 0 and 1 of a track keep the recovered gain words (delay and
// reverb send, the same law); slots 2..15 are post (or pre) fader panned gains times a send factor. Buses and returns send with their own
// post-fader (or pre-fader panned) signal; the Delay -> Reverb feed of the original is such a return send. The render order is a Kahn
// order over routes and sends, and a route or send that would close a loop is refused.
// M5 adds analog summing (fnaMixSumming.h, the Console7 pair): when on, every `out` edge into Main or a bus is encoded and every bus with two
// or more live sources, and Main, decodes its sum. A destination with fewer than two live sources skips both ends (sin then asin is the identity
// by construction), so a bus used as a single-track insert chain costs nothing extra. Sends and returns' inputs stay linear. Off by default.
#include "fnaMixRegistry.h"
#include "fnaMixReturnLowCut.h"
#include "fnaProfile.h"
#include "fnaCost.h"
#include "fnaMixSumming.h"
#include "fnaMixerCandidate.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace fna
{
    // M47: processors built off the audio thread and handed over without a lock. The control thread stages a prepared insert slot or return
    // processor; the audio thread takes the one of the kind it needs (no allocation) and puts the object it displaces back, to be freed by the
    // control thread (collectRetired). An entry is claimed by compare-and-swap, so neither side ever waits. A kind that was not staged is built
    // inline by the caller (tests, replay); a full stash frees the displaced object where it is.
    class MixStash
    {
    public:
        static constexpr size_t capacity = 64;   // G3c: a project load can stage a full desktop chain (32 slots) at once
        bool stageInsert(const uint16_t kind, std::shared_ptr<ProcessorSlot> slot) { return put(kind, std::move(slot), nullptr); }
        bool stageReturn(const uint16_t kind, std::shared_ptr<MixProcessor> proc) { return put(kind, nullptr, std::move(proc)); }
        std::shared_ptr<ProcessorSlot> takeInsert(const uint16_t kind)
        {
            for(auto& e : m_e)
                if(e.state.load(std::memory_order_acquire) == staged && e.kind == kind && e.insert && claim(e, staged))
                {
                    auto out = std::move(e.insert);
                    e.insert = nullptr; e.proc = nullptr;
                    e.state.store(empty, std::memory_order_release);
                    return out;
                }
            return nullptr;
        }
        std::shared_ptr<MixProcessor> takeReturn(const uint16_t kind)
        {
            for(auto& e : m_e)
                if(e.state.load(std::memory_order_acquire) == staged && e.kind == kind && e.proc && claim(e, staged))
                {
                    auto out = std::move(e.proc);
                    e.insert = nullptr; e.proc = nullptr;
                    e.state.store(empty, std::memory_order_release);
                    return out;
                }
            return nullptr;
        }
        // The audio side: hand a displaced object back. False = no free entry (the caller's pointer is left alone and frees itself).
        bool retire(std::shared_ptr<ProcessorSlot>& slot) { return slot ? putRetired(&slot, nullptr) : true; }
        bool retire(std::shared_ptr<MixProcessor>& proc) { return proc ? putRetired(nullptr, &proc) : true; }
        // The control side: free what the audio thread gave back.
        void collectRetired()
        {
            for(auto& e : m_e)
                if(e.state.load(std::memory_order_acquire) == retired && claim(e, retired))
                {
                    e.insert = nullptr; e.proc = nullptr;
                    e.state.store(empty, std::memory_order_release);
                }
        }
        // The control side: drop staged objects nobody took.
        void discardStaged()
        {
            for(auto& e : m_e)
                if(e.state.load(std::memory_order_acquire) == staged && claim(e, staged))
                {
                    e.insert = nullptr; e.proc = nullptr;
                    e.state.store(empty, std::memory_order_release);
                }
        }
        [[nodiscard]] size_t stagedCount() const
        {
            size_t n = 0;
            for(const auto& e : m_e) n += e.state.load(std::memory_order_acquire) == staged ? 1 : 0;
            return n;
        }
        [[nodiscard]] size_t retiredCount() const
        {
            size_t n = 0;
            for(const auto& e : m_e) n += e.state.load(std::memory_order_acquire) == retired ? 1 : 0;
            return n;
        }
    private:
        static constexpr uint8_t empty = 0, staged = 1, retired = 2, busy = 4;
        struct Entry
        {
            std::atomic<uint8_t> state{empty};
            uint16_t kind = 0;
            std::shared_ptr<ProcessorSlot> insert;
            std::shared_ptr<MixProcessor> proc;
        };
        static bool claim(Entry& e, uint8_t from) { return e.state.compare_exchange_strong(from, busy, std::memory_order_acq_rel); }
        bool put(const uint16_t kind, std::shared_ptr<ProcessorSlot> slot, std::shared_ptr<MixProcessor> proc)
        {
            for(auto& e : m_e)
                if(claim(e, empty))
                {
                    e.kind = kind; e.insert = std::move(slot); e.proc = std::move(proc);
                    e.state.store(staged, std::memory_order_release);
                    return true;
                }
            return false;
        }
        bool putRetired(std::shared_ptr<ProcessorSlot>* slot, std::shared_ptr<MixProcessor>* proc)
        {
            for(auto& e : m_e)
                if(claim(e, empty))
                {
                    if(slot) e.insert = std::move(*slot);
                    if(proc) e.proc = std::move(*proc);
                    e.state.store(retired, std::memory_order_release);
                    return true;
                }
            return false;
        }
        std::array<Entry, capacity> m_e;
    };

    class MixGraph
    {
    public:
        static constexpr size_t defaultTracks = maxTrackCount;
        static constexpr size_t blockFrames = 32;   // the internal block; a segment [begin, end) lies inside it
        static constexpr int32_t toMain = -1;       // a destination: Main, a bus (>= 0) or an output pair (pairDest(p))
        static constexpr int32_t pairDest(const size_t pair) { return -2 - int32_t(pair); }
        static constexpr size_t busCount = MixerCandidate::BusCount;
        static constexpr size_t maxSends = 16;                 // send slots per source; slot s feeds return s
        static constexpr size_t maxReturns = maxSends;
        static constexpr size_t postPair = 6 + 2 + (maxSends - 2);        // the post-fader pan pair the sends of slots 2..15 take (it ignores the dry-path mute)
        static constexpr size_t trackGains = postPair + 2;   // words, pre-fader pan pair, send factors of slots 2..15, post-fader send pair
        static constexpr size_t busGains = 4 + maxSends;       // post pair, pre-fader pan pair, send factors
        using Words = std::array<uint32_t, busCount>;
        using Outputs = std::array<float*, busCount>;

        // Optional per-track side outputs of one segment. `remove` takes the track out of the sum (a tapped track).
        struct Side
        {
            float* tapLeft = nullptr;        // the track after its main gains, per frame (host taps)
            float* tapRight = nullptr;
            bool remove = false;
            float* auxLeft = nullptr;        // += signal * auxAmount * main gain (the AUX bus send)
            float* auxRight = nullptr;
            const float* auxAmount = nullptr;
        };
        // Post-fader level of one segment: peak and sum of squares of the track after its louder main gain.
        struct Level { float peak = 0.0f, sumSquares = 0.0f; };

        MixGraph() { prepare(defaultTracks, 0); }

        // Capacity (allocates; never call from the audio callback). A second call resizes and resets. Nodes are the user buses
        // [0, buses) followed by the return slots [buses, buses + returns); return r is node returnNode(r).
        void prepare(const size_t tracks, const size_t buses, const size_t returns = maxReturns)
        {
            m_userBuses = buses;
            const size_t nodes = buses + returns;
            m_nodes.assign(tracks, Node{});
            m_buses.assign(nodes, Bus{});
            m_procs.assign(nodes, nullptr);
            m_procKind.assign(nodes, 0);
            m_inserts.clear();
            m_inserts.resize(nodes);
            m_trackInserts.clear();
            m_trackInserts.resize(tracks * laneLists);   // the tracks' lists, then the layer lanes' (laneIndex): one kind of list, one set of setters
            m_laneTracks = tracks;
            m_keyTrack.assign(tracks * blockFrames, 0.0f);   // CAP5: the audio keys of the Duck inserts
            m_keyBus.assign(buses * blockFrames, 0.0f);
            m_feed.keyTrack = m_keyTrack.data(); m_feed.keyBus = m_keyBus.data(); m_keyMain.fill(0.0f); m_feed.keyMain = m_keyMain.data();
            m_feed.keyTracks = tracks; m_feed.keyBuses = buses; m_feed.keyFrames = blockFrames;
            m_trackInsertLive.assign(tracks * laneLists, 0);
            m_trackInsertQuiet.assign(tracks * laneLists, 0);
            m_trackInsertUsed.assign(tracks * laneLists, 0);
            m_busInsertUsed.assign(nodes, 0);
            m_in.assign(nodes * 2 * blockFrames, 0.0f);
            m_inPlain.assign(nodes * 2 * blockFrames, 0.0f);   // M45 Summing Delta: only used while it is on
            m_inDelta.assign(nodes * 2 * blockFrames, 0.0f);
            m_mainPlain.fill(0.0f); m_mainDelta.fill(0.0f); m_sumDelta = false;
            m_pair.assign(buses * 2 * blockFrames, 0.0f);
            m_audible.assign(tracks + nodes, 1);
            m_indegree.assign(nodes, 0);
            m_mark.assign(nodes, 0);
            m_stack.assign(nodes + 1, 0);
            m_peak.assign(nodes, 0.0f);
            m_squares.assign(nodes, 0.0f);
            m_pairUsed.assign(buses, 0);
            m_routeIn.assign(nodes, 0);
            m_sendIn.assign(nodes, 0);
            m_mainIn = 0;
            m_activeTracks = tracks;
            m_countDirty = true;
            m_c7.set(m_rate);
            m_mainDec[0].reset(); m_mainDec[1].reset();
            m_order.clear();
            m_order.reserve(nodes);
            m_soloAny = m_busSolo = m_retSolo = false;
        }
        [[nodiscard]] size_t trackCapacity() const { return m_nodes.size(); }
        [[nodiscard]] size_t busCapacity() const { return m_userBuses; }
        [[nodiscard]] size_t returnCapacity() const { return m_buses.size() - m_userBuses; }
        [[nodiscard]] size_t returnNode(const size_t r) const { return m_userBuses + r; }
        // The rate the return processors are prepared at (internal grid).
        void setRate(const double rate) { m_rate = rate; m_c7.set(rate); }

        // ---- analog summing (M5) -----------------------------------------------------------------------------------------
        // Control rate. Drive -12..+6 dB goes into every encode and is undone after every decode; it moves in a 8-block ramp. Off = the linear
        // float sum of M1..M4, bit for bit.
        void setSumming(const bool on, const float driveDb)
        {
            const float db = std::isfinite(driveDb) ? std::clamp(driveDb, -12.0f, 6.0f) : 0.0f;
            const bool first = !m_sumOn && on;
            m_sumOn = on;
            m_driveTarget = db;
            if(first || !on) { m_driveCur = db; m_driveRamp = 0; }
            else if(db != m_driveCur) m_driveRamp = driveRampBlocks;
            setBlockGains(m_driveCur, m_driveCur);
            m_countDirty = true;
            if(on) recount(); else clearSummingState();
        }
        [[nodiscard]] bool summing() const { return m_sumOn; }
        [[nodiscard]] float summingDrive() const { return m_driveTarget; }
        // Tracks that count as sources of their destination (the engine's runtime track count); the rest of the capacity is idle.
        void setActiveTracks(const size_t tracks) { m_activeTracks = std::min(tracks, m_nodes.size()); m_countDirty = true; }
        // Blocks in which an encoder / a decoder ran, and decode inputs that were clamped at +/-1 or non-finite (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)), health).
        [[nodiscard]] uint64_t encodeBlocks() const { return m_encodeBlocks; }
        [[nodiscard]] uint64_t decodeBlocks() const { return m_decodeBlocks; }
        [[nodiscard]] uint32_t summingClips() const { return m_clips; }
        // Live sources of Main (dest = toMain) or of bus `dest`, as the last block counted them (valid after beginBlock()).
        [[nodiscard]] size_t liveSources(const int32_t dest) const
        {
            if(dest == toMain) return m_mainIn;
            return dest >= 0 && size_t(dest) < m_routeIn.size() ? m_routeIn[size_t(dest)] : 0;
        }
        // A track whose encoder still rings after its input went silent, or whose inserts are still sounding: the engine keeps mixing it until the tail has
        // gone, then the inserts are cleared (sleepTrackInserts). "Rest below hearing" (CLAUDE.md) for the insert chain (RC 2026-11-02, insert-tails): awake while
        // the chain's output was above mix::restFloorMix within the last rest hold (setInsertRestHold: a Tape Stop's lagging head, a Pitch window, a Vinyl's noise
        // floor and crackle, a Gate's release), or while a slot holds stored sound that can still come out (MixProcessor::pending: a Repeat or Tape Stop ring, a
        // long echo). An insert whose output stays under the floor for the hold with nothing pending (a Repeat that is On over silence) lets the track rest.
        [[nodiscard]] bool trackTail(const size_t track) const
        {
            if(m_sumOn && track < m_nodes.size() && m_nodes[track].enc.active()) return true;
            if(track >= m_trackInserts.size() || !m_trackInsertLive[track]) return false;
            if(m_trackInsertQuiet[track] < m_insertRestHold) return true;
            for(const auto& ins : m_trackInserts[track]) if(ins.slot && ins.slot->pending()) return true;
            return false;
        }
        // The rest hold of the track insert chains, in frames (Engine::setRestHoldFrames; 0 there = the product default, one second at the internal rate).
        void setInsertRestHold(const uint32_t frames) { m_insertRestHold = frames; }
        [[nodiscard]] uint32_t insertRestHold() const { return m_insertRestHold; }

        // Back to the default graph: no buses, every track on Main, all gains neutral; pinned returns come back as they were added.
        // Control side (a pinned return's processor is reset). No allocation.
        void reset()
        {
            for(auto& n : m_nodes) n = Node{};
            for(size_t i = 0; i < m_buses.size(); ++i)
            {
                const auto pinned = m_buses[i].pinned;
                const auto feeds = m_buses[i].sendFactor;   // a pinned return keeps its own sends (the Delay -> Reverb feed)
                const auto feedPre = m_buses[i].sendPre;
                m_buses[i] = Bus{};
                if(pinned && m_procs[i])
                {
                    m_buses[i].active = true; m_buses[i].kind = pinned; m_buses[i].pinned = pinned;
                    m_buses[i].sendFactor = feeds; m_buses[i].sendPre = feedPre;
                    retargetBus(m_buses[i], 0);
                    m_procs[i]->reset();
                }
            }
            // A project reset runs on the render thread (a host resync): the slots go back through the stash, freed by collectRetired (review #1).
            for(auto& list : m_inserts) for(auto& ins : list) { m_stash->retire(ins.slot); ins = InsertSlot{}; }
            for(auto& list : m_trackInserts) for(auto& ins : list) { m_stash->retire(ins.slot); ins = InsertSlot{}; }
            std::fill(m_trackInsertLive.begin(), m_trackInsertLive.end(), uint8_t(0));
            std::fill(m_trackInsertUsed.begin(), m_trackInsertUsed.end(), uint8_t(0));
            std::fill(m_busInsertUsed.begin(), m_busInsertUsed.end(), uint8_t(0));
            std::fill(m_in.begin(), m_in.end(), 0.0f);
            std::fill(m_pair.begin(), m_pair.end(), 0.0f);
            std::fill(m_pairUsed.begin(), m_pairUsed.end(), uint8_t(0));
            std::fill(m_audible.begin(), m_audible.end(), uint8_t(1));
            for(auto& c : m_retCut) c = mix::ReturnLowCut{};   // a project reset: every return input low cut goes back to off
            m_mainDec[0].reset(); m_mainDec[1].reset();
            m_countDirty = true;
            m_order.clear();
            m_soloAny = m_busSolo = m_retSolo = false;
            refreshOrder();
        }

        // An export's defined state (Session::beginExport, RC 2026-11-02 export-graph): the graph as it is configured stays (user buses, returns, routes, sends,
        // levels, mutes, solos, bus and track inserts with their settings); every tail and ramp goes to rest: a route in flight is taken, a removed bus or
        // return goes, every gain stands at its target, the return processors, the insert slots and the summing encoders and decoders are cleared.
        // Control side, between blocks. No allocation.
        void clearTails()
        {
            for(auto& n : m_nodes) { if(n.pending != noPending) { n.dest = n.pending; n.pending = noPending; } n.enc.reset(); n.encR.reset(); n.stereo = false; }
            for(auto& b : m_buses) if(b.active && b.pending != noPending) { b.dest = b.pending; b.pending = noPending; }
            for(size_t i = 0; i < m_buses.size(); ++i)
            {
                auto& b = m_buses[i];
                if(b.active && b.removing && !referenced(i)) { b = Bus{}; for(auto& ins : m_inserts[i]) { m_stash->retire(ins.slot); ins = InsertSlot{}; } }
                b.encL.reset(); b.encR.reset(); b.decL.reset(); b.decR.reset();
                if(b.active && b.kind && i < m_procs.size() && m_procs[i]) m_procs[i]->reset();
            }
            for(auto& c : m_retCut) c.clear();
            for(auto& list : m_inserts) for(auto& ins : list) if(ins.slot) ins.slot->clearTails();
            for(auto& list : m_trackInserts) for(auto& ins : list) if(ins.slot) ins.slot->clearTails();
            std::fill(m_trackInsertLive.begin(), m_trackInsertLive.end(), uint8_t(0));
            refreshOrder();
            refreshAudible(0);
            for(auto& n : m_nodes) { retarget(n, 0); n.step = {}; }
            for(auto& b : m_buses) if(b.active) { retargetBus(b, 0); b.step = {}; }
            for(auto* v : {&m_in, &m_inPlain, &m_inDelta, &m_pair, &m_keyTrack, &m_keyBus}) std::fill(v->begin(), v->end(), 0.0f);
            m_keyMain.fill(0.0f); m_mainPlain.fill(0.0f); m_mainDelta.fill(0.0f);
            m_mainDec[0].reset(); m_mainDec[1].reset();
            m_driveCur = m_driveTarget; m_driveRamp = 0; setBlockGains(m_driveCur, m_driveCur);
            m_countDirty = true;
        }

        // Control rate. Words are the integer gains of MixerCandidate::gainWords; `pre` the same law with the fader at unity (the
        // pre-fader panned gains of a pre send), the post words when null. A repeated target keeps a ramp in flight; `transition`
        // frames of linear ramp, 0 = step.
        void configureTrack(const size_t track, const Words& words, const uint32_t transition, const Words* pre = nullptr)
        {
            if(track >= m_nodes.size()) return;
            auto& n = m_nodes[track];
            const Words& preWords = pre ? *pre : words;
            if(words == n.words && preWords == n.preWords && transition != 0) return;
            n.words = words;
            n.preWords = preWords;
            m_countDirty = true;
            retarget(n, transition);
        }

        // Spatial depth (docs/MIXER.md "Spatial depth", 2026-11-07): the distance part that lives on the track's edges. `gain` scales the dry pair only (the
        // inverse-distance level drop); `reverbSend` adds to the reverb send (slot 1) the track's own panned gain times this factor, so the send is tapped before the
        // distance gain and the direct / reverb ratio falls with distance. Neutral (1, 0) leaves every target bit-identical. Control rate, `transition` frames of ramp.
        void setTrackSpace(const size_t track, const float gain, const float reverbSend, const uint32_t transition)
        {
            if(track >= m_nodes.size() || !std::isfinite(gain) || !std::isfinite(reverbSend)) return;
            auto& n = m_nodes[track];
            const float g = std::clamp(gain, 0.0f, 1.0f), r = std::clamp(reverbSend, 0.0f, 1.0f);
            if(g == n.spaceGain && r == n.spaceSend) return;
            n.spaceGain = g; n.spaceSend = r;
            m_countDirty = true;
            retarget(n, transition);
        }
        [[nodiscard]] float trackSpaceGain(const size_t track) const { return track < m_nodes.size() ? m_nodes[track].spaceGain : 1.0f; }
        [[nodiscard]] float trackSpaceSend(const size_t track) const { return track < m_nodes.size() ? m_nodes[track].spaceSend : 0.0f; }

        // The gain a track applies right now to one output, as a factor on its signal.
        [[nodiscard]] float gain(const size_t track, const size_t bus) const
        { return track < m_nodes.size() && bus < busCount ? m_nodes[track].current[bus] : 0.0f; }
        [[nodiscard]] float mainGain(const size_t track) const
        { return track < m_nodes.size() ? std::max(m_nodes[track].current[0], m_nodes[track].current[1]) : 0.0f; }
        // The gain a track applies right now to send slot `slot` on one channel (0 left, 1 right), pre or post as set.
        [[nodiscard]] float sendGain(const size_t track, const size_t slot, const size_t channel) const
        {
            if(track >= m_nodes.size() || slot >= maxSends || channel > 1) return 0.0f;
            const auto& n = m_nodes[track];
            if(slot == 0) return n.current[4 + channel];
            if(slot == 1) return n.current[2 + channel];
            return (((n.sendPre >> slot) & 1u) ? n.current[6 + channel] : n.current[postPair + channel]) * n.current[8 + slot - 2];
        }

        // A silent segment: no summing, the ramp still moves.
        void skip(const size_t track, const size_t frames)
        {
            auto& n = m_nodes[track];
            if(!n.remaining) return;
            const auto steps = uint32_t(std::min<size_t>(frames, n.remaining));
            const size_t gains = n.rampCount();
            for(uint32_t i = 0; i < steps; ++i)   // the same additions as mix(), so a sleeping and a sounding track ramp identically
            {
                if(n.remaining - i == 1) n.current = n.target;
                else for(size_t g = 0; g < gains; ++g) n.current[g] += n.step[g];
            }
            finishRamp(n, steps);
        }

        // Sums x[begin, end) into the outputs with the track's gains (ramped while a transition is in flight) and into the
        // return (or bus) inputs of its sends.
        // A stereo track (xr given: a stereo insert chain, trackInsertsStereo) sums x with the left gains and xr with the right ones (the pan law as a
        // balance; x == xr reads exactly as the mono path), each channel through its own summing encode.
        Level mix(const size_t track, const float* x, size_t begin, const size_t end, const Outputs& out, const Side& side, const float* xr = nullptr)
        {
            if(xr) return mixPair<true>(track, x, xr, begin, end, out, side);
            return mixPair<false>(track, x, x, begin, end, out, side);
        }
        template<bool Stereo> Level mixPair(const size_t track, const float* x, const float* xr, size_t begin, const size_t end, const Outputs& out, const Side& side)
        {
            Level level;
            auto& n = m_nodes[track];
            SendRoute routes[maxSends];
            const size_t routeCount = side.remove || !n.sendBits ? 0 : trackRoutes(n, routes);
            const bool encode = m_sumOn && !side.remove && encodesInto(n.dest);
            if(Stereo && !n.stereo) n.encR = n.enc;   // a track that turns stereo: the right encode goes on from the one encode it had
            n.stereo = Stereo;
            if(encode) ++m_encodeBlocks; else { n.enc.reset(); n.encR.reset(); }
            if(encode && m_sumDelta) { m_shL = shadowOf(m_inPlain, m_mainPlain, out[0], 0); m_shR = shadowOf(m_inPlain, m_mainPlain, out[1], 1); }
            else m_shL = m_shR = nullptr;
            while(begin < end)
            {
                if(n.remaining)
                {
                    const auto steps = size_t(std::min<size_t>(end - begin, n.remaining));
                    const size_t gains = n.rampCount();
                    for(size_t f = begin; f < begin + steps; ++f)
                    {
                        if(n.remaining - (f - begin) == 1) n.current = n.target;   // the last frame of the ramp is the target exactly
                        else for(size_t g = 0; g < gains; ++g) n.current[g] += n.step[g];
                        frame<Stereo>(n, f, x[f], xr[f], out, side, level, routes, routeCount, encode);
                    }
                    finishRamp(n, uint32_t(steps));
                    begin += steps;
                    continue;
                }
                constant<Stereo>(n, x, xr, begin, end, out, side, level, routes, routeCount, encode);
                begin = end;
            }
            if(encode) { n.enc.flush(); if(Stereo) n.encR.flush(); }
            return level;
        }

        // ---- sends (M3) -------------------------------------------------------------------------------------------------
        // Send slot s of a track, bus or return feeds return s. level 0..127 on the recovered knob law (the delay / reverb send law),
        // `pre` = post-strip, pre-fader, panned. 1 = accepted, 0 = refused, -1 = it would close a loop. Slots 0 and 1 of a track take
        // their level from the track's mixer words (setTrackMixer); here only their pre flag changes (level < 0 keeps the level).
        int setSend(const bool isBus, const size_t source, const size_t slot, const float level, const bool pre, const uint32_t ramp)
        {
            if(level > 127.0f || slot >= maxSends) return 0;
            return setSendFactor(isBus, source, slot, level < 0.0f ? -1.0f : sendFactorOfKnob(level), pre, ramp);
        }
        // The same with the factor itself (the Delay -> Reverb feed is echoFeed / 2^23); factor < 0 keeps the level.
        int setSendFactor(const bool isBus, const size_t source, const size_t slot, const float factor, const bool pre, const uint32_t ramp)
        {
            if(slot >= maxSends || factor > 1.0f) return 0;
            if(isBus ? !busActive(source) : source >= m_nodes.size()) return 0;
            if(isBus && factor > 0.0f && (source == returnNode(slot) || wouldCycle(source, returnNode(slot)))) return -1;
            m_countDirty = true;
            if(isBus)
            {
                auto& b = m_buses[source];
                if(factor >= 0.0f) b.sendFactor[slot] = factor;
                b.sendPre = uint16_t(pre ? (b.sendPre | (1u << slot)) : (b.sendPre & ~(1u << slot)));
                retargetBus(b, ramp);
                refreshOrder();
            }
            else
            {
                auto& n = m_nodes[source];
                if(slot >= 2 && factor >= 0.0f) n.sendFactor[slot] = factor;
                n.sendPre = uint16_t(pre ? (n.sendPre | (1u << slot)) : (n.sendPre & ~(1u << slot)));
                retarget(n, ramp);
            }
            return 1;
        }
        [[nodiscard]] static float sendFactorOfKnob(const float knob)
        {
            const double word = std::floor(double(uint64_t(knob) * 128) * double(uint64_t(knob) * 128) / 32.0);
            return float(word / 8388608.0);
        }
        [[nodiscard]] bool sendPre(const bool isBus, const size_t source, const size_t slot) const
        {
            if(slot >= maxSends) return false;
            if(isBus) return source < m_buses.size() && ((m_buses[source].sendPre >> slot) & 1u);
            return source < m_nodes.size() && ((m_nodes[source].sendPre >> slot) & 1u);
        }

        // ---- returns (M3) ----------------------------------------------------------------------------------------------
        // Control rate. Creates (or reuses) the processor of a Return kind and activates return r on Main at unity. `pinned` returns
        // survive reset(). The processor is prepared here; it is never freed on the audio path (a removed return keeps it).
        bool addReturn(const size_t r, const uint16_t kind, const bool pinned = false)
        {
            if(r >= returnCapacity()) return false;
            const size_t node = returnNode(r);
            if(m_buses[node].active) return false;
            for(auto& ins : m_inserts[node]) { m_stash->retire(ins.slot); ins = InsertSlot{}; }   // a return added again starts with an empty insert chain
            if(r < maxReturns) { m_retShadow[r] = ParamShadow{}; m_retCut[r] = mix::ReturnLowCut{}; }   // a return added again starts with its input low cut off
            if(!m_procs[node] || m_procKind[node] != kind)
            {
                std::shared_ptr<MixProcessor> p = m_stash->takeReturn(kind);   // staged off the audio thread when the host could
                if(!p) p = buildReturn(kind);
                if(!p) return false;
                m_stash->retire(m_procs[node]);
                m_procs[node] = std::move(p);
                m_procKind[node] = kind;
            }
            else m_procs[node]->reset();
            m_procs[node]->setTempo(m_tempo);
            m_buses[node] = Bus{};
            m_buses[node].active = true;
            m_buses[node].kind = kind;
            m_buses[node].pinned = pinned ? kind : uint16_t(0);
            retargetBus(m_buses[node], 0);
            refreshOrder();
            refreshAudible(0);
            return true;
        }
        // M47: build a return processor or an insert slot on the control thread so that the audio thread only takes it (see MixStash).
        [[nodiscard]] std::shared_ptr<MixProcessor> buildReturn(const uint16_t kind) const
        {
            std::shared_ptr<MixProcessor> p = mix::makeReturn(kind);
            return p && p->prepare(m_rate, blockFrames) ? p : nullptr;
        }
        [[nodiscard]] std::shared_ptr<ProcessorSlot> buildInsert(const uint16_t kind) const
        {
            auto proc = mix::makeInsert(kind);
            const auto* row = mix::findKind(kind);
            if(!proc || !row) return nullptr;
            auto wrapped = std::make_shared<ProcessorSlot>();
            if(!wrapped->prepare(m_rate, blockFrames, row->maxLatencyFrames) || wrapped->addModel(std::move(proc)) == ProcessorSlot::npos) return nullptr;
            for(uint8_t i = 0; i < row->paramCount; ++i) wrapped->model(0)->setParam(row->params[i].id, row->params[i].def);
            if(kind == mix::kindInsertDuck) static_cast<mix::InsertDuck*>(wrapped->model(0))->setFeed(&m_feed);   // G7: the block's triggers
            if(kind == mix::kindInsertLowDuck) static_cast<mix::LowDuck*>(wrapped->model(0))->setFeed(&m_feed);   // Low Duck: the same feed
            if(kind == mix::kindInsertAmpEnv) static_cast<mix::AmpEnvInsert*>(wrapped->model(0))->setFeed(&m_feed, 0);   // 11c: its owner track is set when it is placed (setKind)
            return wrapped;
        }
        bool stageInsert(const uint16_t kind) { auto p = buildInsert(kind); return p && m_stash->stageInsert(kind, std::move(p)); }
        bool stageReturn(const uint16_t kind) { auto p = buildReturn(kind); return p && m_stash->stageReturn(kind, std::move(p)); }
        void collectRetired() { m_stash->collectRetired(); }
        void discardStaged() { m_stash->discardStaged(); }
        [[nodiscard]] const MixStash& stash() const { return *m_stash; }
        // The session tempo (BPM) for the kinds that sync to it (M28 Tape Echo). Control rate; every processor hears it, and a return added later gets the last one.
        void setTempo(const double bpm)
        {
            if(!std::isfinite(bpm) || bpm <= 0) return;
            m_tempo = bpm;
            for(auto& p : m_procs) if(p) p->setTempo(bpm);
        }
        // The song position in beats at the first frame of the next block (control rate, once per block, before the tracks render): every insert slot, bus and track, hears it with
        // the tempo (Repeat lands its repeats on the grid with it; the other kinds ignore both).
        void setBeat(const double beats)
        {
            if(!std::isfinite(beats)) return;
            for(size_t b = 0; b < m_inserts.size(); ++b)   // only the buses that ever got an insert (every node's 32 slots were a strided scan per block, 2026-11-01)
                if(m_busInsertUsed[b]) for(auto& ins : m_inserts[b]) if(ins.slot) ins.slot->setClock(m_tempo, beats);
            for(size_t t = 0; t < m_trackInserts.size(); ++t)   // only the tracks that ever got an insert (128 tracks of 6 empty slots were a scan per block)
                if(m_trackInsertUsed[t]) for(auto& ins : m_trackInserts[t]) if(ins.slot) ins.slot->setClock(m_tempo, beats);
        }
        // The return fades out and goes away at the end of that fade.
        bool removeReturn(const size_t r, const uint32_t ramp)
        {
            if(r >= returnCapacity()) return false;
            auto& b = m_buses[returnNode(r)];
            if(!b.active || b.removing || b.pinned) return false;   // the session's own returns (Delay, Reverb) stay
            b.removing = true;
            b.solo = false;
            refreshAudible(ramp);
            settleRoutes(ramp);
            return true;
        }
        [[nodiscard]] bool returnActive(const size_t r) const { return r < returnCapacity() && busActive(returnNode(r)); }
        // The processor of a node (null for a bus or an unused return). Typed access is the caller's, by kind.
        [[nodiscard]] MixProcessor* processor(const size_t node) const { return node < m_procs.size() ? m_procs[node].get() : nullptr; }
        [[nodiscard]] uint16_t kindOf(const size_t node) const { return node < m_buses.size() ? m_buses[node].kind : uint16_t(0); }


        // ---- buses (M2) -------------------------------------------------------------------------------------------------
        // Control rate, between blocks. `ramp` is the fade length in frames (0 = at once).
        bool addBus(const size_t bus)
        {
            if(bus >= m_userBuses || m_buses[bus].active) return false;
            for(auto& ins : m_inserts[bus]) { m_stash->retire(ins.slot); ins = InsertSlot{}; }
            m_buses[bus] = Bus{};
            m_buses[bus].active = true;
            retargetBus(m_buses[bus], 0);
            refreshOrder();
            refreshAudible(0);
            return true;
        }

        // The sources of the bus fade out to Main first; the bus goes away when none points at it any more.
        bool removeBus(const size_t bus, const uint32_t ramp)
        {
            if(bus >= m_userBuses || !m_buses[bus].active || m_buses[bus].removing) return false;
            m_buses[bus].removing = true;
            m_buses[bus].solo = false;
            for(size_t t = 0; t < m_nodes.size(); ++t)
                if(finalDest(m_nodes[t]) == int32_t(bus)) requestRoute(false, t, toMain, ramp);
            for(size_t b = 0; b < m_buses.size(); ++b)
                if(m_buses[b].active && finalDest(m_buses[b]) == int32_t(bus)) requestRoute(true, b, toMain, ramp);
            refreshAudible(ramp);
            settleRoutes(ramp);
            return true;
        }

        [[nodiscard]] bool busActive(const size_t bus) const { return bus < m_buses.size() && m_buses[bus].active && !m_buses[bus].removing; }

        // ---- bus inserts (M16) ------------------------------------------------------------------------------------------
        // Up to mix::maxBusInserts slots per user bus, run in order on the bus sum after the decode (and before the fader). Control rate; a kind
        // change builds and prepares the new processor here (it allocates, never call it from the audio callback) and starts it with its registry
        // defaults, on, Mix 100 %. Kind 0 empties the slot.
        bool setInsertKind(const size_t bus, const size_t slot, const uint16_t kind) { return setKind(false, bus, slot, kind); }
        bool setInsertOn(const size_t bus, const size_t slot, const bool on) { return setOn(false, bus, slot, on); }
        // Parallel Mix, 0..100 %.
        bool setInsertMix(const size_t bus, const size_t slot, const float percent) { return setMixOf(false, bus, slot, percent); }
        bool setInsertParam(const size_t bus, const size_t slot, const uint16_t id, const float value) { return setParamOf(false, bus, slot, id, value); }
        // ---- track inserts (M22) ----------------------------------------------------------------------------------------
        // Up to mix::maxTrackInserts slots per track, run in order on the track signal after its channel strip (before the fader and pan). Same kinds, same
        // wrapper (bypass, Mix, latency) and same control-rate rules as the bus slots; an empty slot costs nothing.
        bool setTrackInsertKind(const size_t track, const size_t slot, const uint16_t kind) { return track < m_laneTracks && setKind(true, track, slot, kind); }
        bool setTrackInsertOn(const size_t track, const size_t slot, const bool on) { return track < m_laneTracks && setOn(true, track, slot, on); }
        bool setTrackInsertMix(const size_t track, const size_t slot, const float percent) { return track < m_laneTracks && setMixOf(true, track, slot, percent); }
        bool setTrackInsertParam(const size_t track, const size_t slot, const uint16_t id, const float value) { return track < m_laneTracks && setParamOf(true, track, slot, id, value); }
        // 11b: the same for the effect nodes of layer 2..4 (`layer` 1..3) of a track: the lane's own list (laneIndex)
        bool setLaneInsertKind(const size_t track, const size_t layer, const size_t slot, const uint16_t kind) { return laneOk(track, layer) && setKind(true, laneIndex(track, layer), slot, kind); }
        bool setLaneInsertOn(const size_t track, const size_t layer, const size_t slot, const bool on) { return laneOk(track, layer) && setOn(true, laneIndex(track, layer), slot, on); }
        bool setLaneInsertMix(const size_t track, const size_t layer, const size_t slot, const float percent) { return laneOk(track, layer) && setMixOf(true, laneIndex(track, layer), slot, percent); }
        bool setLaneInsertParam(const size_t track, const size_t layer, const size_t slot, const uint16_t id, const float value) { return laneOk(track, layer) && setParamOf(true, laneIndex(track, layer), slot, id, value); }
        [[nodiscard]] bool laneOk(const size_t track, const size_t layer) const { return track < m_laneTracks && layer >= 1 && layer < laneLists; }
        // ---- Delta listen (M45) ----------------------------------------------------------------------------------------------
        // The session owns one tap; the graph points one slot at it. kind 1 = a bus insert (index bus, slot 0..2), 2 = a track insert (index track, slot 0..1),
        // 3 = a return (index return), anything else = none. Control rate; a slot that is emptied or replaced is re-pointed by setKind.
        void setDeltaTap(mix::DeltaTap* tap) { m_deltaTap = tap; applyDelta(); }
        // Delta of the analog summing (M45 follow-up): while on (and summing is on) every encode site also adds its plain linear value to a shadow of its
        // destination, a bus input compares its decode with that plain sum, and the difference travels down the routes through the faders to Main, where
        // (Main decode minus the plain sum of Main) plus the delta that arrived from the buses is written to the tap: the Console7 sum minus the
        // plain linear sum of the same signals, sample aligned (the encode and decode have no latency). Bus processors and inserts are not repeated for the
        // plain path (they are stateful); a delta that passes through one goes through its fader only. Off, none of it runs.
        void setSummingDelta(const bool on)
        {
            m_sumDelta = on;
            std::fill(m_inPlain.begin(), m_inPlain.end(), 0.0f); std::fill(m_inDelta.begin(), m_inDelta.end(), 0.0f);
            m_mainPlain.fill(0.0f); m_mainDelta.fill(0.0f);
        }
        // Print to slot: after reset(), the processors of the nodes that are no longer active go (to the stash, freed off the audio thread), so a return added
        // again is built and prepared fresh: a processor's reset() does not promise the state of a fresh prepare (parameter glides), and a print must not
        // depend on what played before. Control side, never in the audio callback (the next addReturn allocates).
        void dropIdleProcessors()
        {
            for(size_t i = 0; i < m_buses.size() && i < m_procs.size(); ++i)
                if(!m_buses[i].active && m_procs[i]) { m_stash->retire(m_procs[i]); m_procs[i] = nullptr; m_procKind[i] = 0; }
        }
        // ---- Print to slot (docs/ENGINE.md "Reverse and print"): one node (a user bus or a return) whose output after its processor, inserts and fader
        // (what it adds to its destination) is copied into printBlock() every block, zeros while it is silent. -1 = off. Control rate; offline use only.
        void setPrintNode(const int node) { m_printNode = node >= 0 && size_t(node) < m_buses.size() ? node : -1; m_printBlock.fill(0.0f); }
        [[nodiscard]] int printNode() const { return m_printNode; }
        [[nodiscard]] const float* printBlock() const { return m_printBlock.data(); }   // left [0, blockFrames), right [blockFrames, 2 * blockFrames)
        void setDeltaTarget(const uint32_t kind, const size_t index, const size_t slot)
        {
            m_deltaKind = kind >= 1 && kind <= 3 ? kind : 0; m_deltaIndex = index; m_deltaSlot = slot;
            applyDelta();
        }
        // ---- G4 insert probes: up to probeCount slots the page looks at; each gets the peak at its input and output and its gain reduction (dB), as
        // running maxima the session takes once per block into the meter bank. kind 1 = a bus insert, 2 = a track insert, 0 = off. Control rate.
        // G7: the engine's triggers of the current block (Duck inserts read them); set by the engine before every block, no allocation.
        void setCost(cost::Meter* meter) { m_cost = meter; }   // what takes the load: the bus pass charges the buses and each return kind (null in a bare graph)
        void setTrigFeed(const TrackMask* bits, const float* vel, const size_t stride, const TrackMask* offBits = nullptr, const uint8_t* noted = nullptr)
        { m_feed.bits = bits; m_feed.vel = vel; m_feed.stride = stride; m_feed.begin = 0; m_feed.offBits = offBits; m_feed.noted = noted; }
        // CAP5: the audio key of a track for the Duck inserts: the rectified segment [begin, begin + frames) of its signal after the channel strip, before its inserts
        // (clearTrackKey: silence for the same frames). No allocation.
        void setTrackKey(const size_t track, const float* signal, const size_t frames, const size_t begin)
        {
            if(track >= m_feed.keyTracks || begin + frames > blockFrames) return;
            float* key = &m_keyTrack[track * blockFrames + begin];
            for(size_t f = 0; f < frames; ++f) key[f] = std::fabs(signal[f]) * mix::mixToWord;   // the Duck's Threshold law reads on the word scale (normal levels, 2026-11-01; the page shows it at the mix level)
        }
        void clearTrackKey(const size_t track, const size_t frames, const size_t begin)
        {
            if(track >= m_feed.keyTracks || begin + frames > blockFrames) return;
            std::fill_n(&m_keyTrack[track * blockFrames + begin], frames, 0.0f);
        }
        static constexpr size_t probeCount = 4;
        struct Probe { uint32_t kind = 0; size_t index = 0, slot = 0; float in = 0.0f, out = 0.0f, gr = 0.0f; };
        bool setProbe(const size_t k, const uint32_t kind, const size_t index, const size_t slot)
        {
            if(k >= probeCount || kind > 2) return false;
            m_probes[k] = Probe{kind, index, slot};
            return true;
        }
        // The probe values since the last take, then zeroed.
        Probe takeProbe(const size_t k) { if(k >= probeCount) return {}; const Probe p = m_probes[k]; m_probes[k].in = m_probes[k].out = m_probes[k].gr = 0.0f; return p; }
        // Runs a track's inserts over one segment of its signal. Mono (right null): a stereo pair with a copy, the left result is the track. Stereo (right
        // given, the caller filled it with a copy of the left; trackInsertsStereo): the pair runs through the chain and both channels are the track's.
        // No-op for a track with no slot.
        // first / last (every stage swappable, docs/MODULAR-CHAIN.md 11b): only the slots [first, last) run; the nodes before `first` ran among the chain's stages
        // (runChainNodes). The rest hold counts only on the call that reaches the end of the list.
        void processTrackInserts(const size_t track, float* signal, const size_t frames, const size_t begin = 0, float* right = nullptr, const size_t first = 0, const size_t last = SIZE_MAX)
        {
            if(track >= m_trackInserts.size()) return;
            if(m_deltaTap && m_deltaKind == 2 && m_deltaIndex == track) m_deltaTap->seek(uint32_t(begin));
            auto& list = m_trackInserts[track];
            float copy[blockFrames];
            bool ran = false;
            for(size_t j = first; j < list.size() && j < last; ++j)
            {
                auto& ins = list[j];
                if(!ins.slot) continue;
                float* r = right ? right : copy;
                if(!ran) { if(!right) std::copy(signal, signal + frames, copy); ran = true; }
                Probe* pr = probeFor(2, track, j);
                if(pr) pr->in = std::max(pr->in, peakOf(signal, r, frames));
                m_feed.begin = uint32_t(begin);
                ins.slot->process(signal, r, uint32_t(frames));
                if(pr) probeOut(*pr, ins, signal, r, frames);
                if(!right) std::copy(signal, signal + frames, copy);
            }
            if(!ran || last < list.size()) return;
            // the rest hold of the chain: frames since its output was last above the floor (a chain that wakes starts its count afresh)
            if(!m_trackInsertLive[track]) m_trackInsertQuiet[track] = 0;
            m_trackInsertLive[track] = 1;
            const float out = right ? peakOf(signal, right, frames) : peakOf(signal, signal, frames);
            uint32_t& quiet = m_trackInsertQuiet[track];
            if(!(out < mix::restFloorMix)) quiet = 0;   // a non-finite block keeps it awake
            else quiet = uint32_t(std::min<uint64_t>(uint64_t(quiet) + frames, 0xffffffffu));
        }
        // A track whose insert chain holds a stereo kind (MixProcessor::stereo: Wide Highs, Texture, Vinyl): its chain, strip and pan run on a pair
        // (RC 2026-11-02, stereo track inserts). A chain of mono kinds stays mono at its old cost, to the bit.
        [[nodiscard]] bool trackInsertsStereo(const size_t track) const
        {
            if(track >= m_trackInserts.size()) return false;
            for(const auto& ins : m_trackInserts[track]) if(ins.slot && ins.slot->model(0) && ins.slot->model(0)->stereo()) return true;
            return false;
        }
        // A track went to sleep (silent input, no tail): its insert memory is cleared once, so the next note starts from rest.
        void sleepTrackInserts(const size_t track)
        {
            if(track >= m_trackInserts.size() || !m_trackInsertLive[track]) return;
            m_trackInsertLive[track] = 0;
            for(auto& ins : m_trackInserts[track]) if(ins.slot) ins.slot->model(0)->reset();
        }
        // A track whose inserts ran since they were last cleared (sleepTrackInserts); a test reads it.
        [[nodiscard]] bool trackInsertsLive(const size_t track) const { return track < m_trackInsertLive.size() && m_trackInsertLive[track] != 0; }
        // The insert list of layer 2..4 (layer 1..3) of a Layers track (docs/MULTI.md, 11b): the lane's own effect nodes, run among its chain's stages by the engine.
        static constexpr size_t laneLists = 4;   // the track's list and three lanes (fna::maxLayers)
        [[nodiscard]] size_t laneIndex(const size_t track, const size_t layer) const { return layer == 0 ? track : m_laneTracks + track * (laneLists - 1) + (layer - 1); }
        // The track a track-side list belongs to (the inverse of laneIndex).
        [[nodiscard]] size_t ownerTrack(const size_t list) const { return list < m_laneTracks ? list : (list - m_laneTracks) / (laneLists - 1); }
        // Amp envelopes (11c): the first Amp envelope node of a list that is switched on, or null. Control rate (a scan of the list's slots).
        [[nodiscard]] mix::AmpEnvInsert* ampEnvAt(const size_t list) const
        {
            if(list >= m_trackInserts.size() || !m_trackInsertUsed[list]) return nullptr;
            for(const auto& ins : m_trackInserts[list])
                if(ins.slot && ins.kind == mix::kindInsertAmpEnv && !ins.slot->bypassed()) return static_cast<mix::AmpEnvInsert*>(ins.slot->model(0));
            return nullptr;
        }
        [[nodiscard]] bool hasTrackInserts(const size_t track) const
        {
            if(track >= m_trackInserts.size()) return false;
            for(const auto& ins : m_trackInserts[track]) if(ins.slot) return true;
            return false;
        }
        // The largest latency, in graph frames, of an insert on the dry path (a track or a user bus; 0 with none): added to the reported plug-in latency.
        // Nodes are not delayed against each other: a kind may report latency on a track or a user bus only if it is tiny (the Clipper's 1 frame); a
        // kind with a long delay (Pitch, up to half a 100 ms grain: 2,205 frames at 44.1 kHz, 4,800 at 96 kHz) sits only on an FX return (the kind
        // table's places, enforced in setKind), a wet-only parallel path whose delay reads as pre-delay and is not the output's latency. A parallel
        // Mix aligns its own dry path inside the slot.
        [[nodiscard]] uint32_t insertLatencyFrames() const
        {
            uint32_t most = 0;
            for(size_t bus = 0; bus < m_userBuses && bus < m_inserts.size(); ++bus)   // the user buses; a return's delay is wet only
                if(m_buses[bus].active && m_busInsertUsed[bus]) for(const auto& ins : m_inserts[bus]) if(ins.slot) most = std::max(most, ins.slot->latency());
            for(const auto& list : m_trackInserts) for(const auto& ins : list) if(ins.slot) most = std::max(most, ins.slot->latency());
            return most;
        }
        [[nodiscard]] uint16_t insertKind(const size_t bus, const size_t slot) const
        { return bus < m_inserts.size() && slot < mix::maxBusInserts ? m_inserts[bus][slot].kind : uint16_t(0); }
        // Performance FX: parameter `index` (of the kind's registry row) of a bus insert slot as the performer last set it, or the row default; false for an empty slot
        // or an index the kind does not have. The same for a send-FX return (noteReturnParam is the engine's record of a write).
        [[nodiscard]] bool insertParamValue(const size_t bus, const size_t slot, const size_t index, float& out) const
        {
            if(bus >= m_inserts.size() || slot >= mix::maxBusInserts || !m_inserts[bus][slot].slot) return false;
            const auto& ins = m_inserts[bus][slot];
            const auto* row = mix::findKind(ins.kind);
            if(!row || index >= row->paramCount) return false;
            out = index < 8 && (ins.shadow.known >> index & 1u) ? ins.shadow.value[index] : row->params[index].def;
            return true;
        }
        [[nodiscard]] bool returnParamValue(const size_t r, const size_t index, float& out) const
        {
            if(r >= maxReturns || !returnActive(r)) return false;
            const auto* row = mix::findKind(kindOf(returnNode(r)));
            if(!row || index >= row->paramCount) return false;
            out = index < 8 && (m_retShadow[r].known >> index & 1u) ? m_retShadow[r].value[index] : row->params[index].def;
            return true;
        }
        // The input low cut of return r (P8): a high-pass in front of the return's own effect, `hz` Hz (0 = off, the default, an exact bypass; the cut never goes below
        // mix::returnLowCutMinHz). Control rate. False for an unused return or a non-finite value.
        bool setReturnLowCut(const size_t r, const float hz)
        {
            if(r >= maxReturns || !returnActive(r) || !std::isfinite(hz)) return false;
            m_retCut[r].set(std::clamp(hz, 0.0f, mix::returnLowCutMaxHz), m_rate);
            return true;
        }
        [[nodiscard]] float returnLowCut(const size_t r) const { return r < maxReturns ? m_retCut[r].hz() : 0.0f; }
        void noteReturnParam(const size_t r, const size_t index, const float value)
        { if(r < maxReturns && index < 8) { m_retShadow[r].value[index] = value; m_retShadow[r].known = uint8_t(m_retShadow[r].known | (1u << index)); } }
        [[nodiscard]] MixProcessor* insertProcessor(const size_t bus, const size_t slot) const
        { return bus < m_inserts.size() && slot < mix::maxBusInserts && m_inserts[bus][slot].slot ? m_inserts[bus][slot].slot->model(0) : nullptr; }
        [[nodiscard]] uint16_t trackInsertKind(const size_t track, const size_t slot) const
        { return track < m_trackInserts.size() && slot < mix::maxTrackInserts ? m_trackInserts[track][slot].kind : uint16_t(0); }
        [[nodiscard]] MixProcessor* trackInsertProcessor(const size_t track, const size_t slot) const
        { return track < m_trackInserts.size() && slot < mix::maxTrackInserts && m_trackInserts[track][slot].slot ? m_trackInserts[track][slot].slot->model(0) : nullptr; }
        // The slot wrapper of a track insert (null without one); a test reads its stats or adds a model to it (off the audio path).
        [[nodiscard]] ProcessorSlot* trackInsertSlot(const size_t track, const size_t slot) const
        { return track < m_trackInserts.size() && slot < mix::maxTrackInserts ? m_trackInserts[track][slot].slot.get() : nullptr; }
        // Every insert block whose output was not finite (inserts on buses, on returns and on tracks; ProcessorSlot::nonFiniteCount). Control rate.
        [[nodiscard]] uint32_t insertNonFiniteCount() const
        {
            uint32_t n = 0;
            for(const auto& list : m_inserts) for(const auto& ins : list) if(ins.slot) n += ins.slot->nonFiniteCount();
            for(const auto& list : m_trackInserts) for(const auto& ins : list) if(ins.slot) n += ins.slot->nonFiniteCount();
            return n;
        }
        // Every block of a return's own processor (Space, Plate, Tape Echo, Grain, ...) whose output was not finite: silenced, the processor reset. Control rate.
        [[nodiscard]] uint32_t returnNonFiniteCount() const { return m_returnNonFinite; }
        // The slot wrapper of a bus or return insert (null without one); a test reads its stats or adds a model to it (off the audio path).
        [[nodiscard]] ProcessorSlot* busInsertSlot(const size_t node, const size_t slot) const
        { return node < m_inserts.size() && slot < mix::maxBusInserts ? m_inserts[node][slot].slot.get() : nullptr; }
        // Tests only, control side (never while rendering): put another processor in place of return r's own (prepared by the caller). False without an active return.
        bool replaceReturnProcessor(const size_t r, std::shared_ptr<MixProcessor> p)
        {
            if(!p || !returnActive(r)) return false;
            m_stash->retire(m_procs[returnNode(r)]);
            m_procs[returnNode(r)] = std::move(p);
            return true;
        }

        // The out of a track (source = false) or a bus (true). 1 = accepted (the change fades), 0 = refused, -1 = it would close a loop.
        int requestRoute(const bool isBus, const size_t source, const int32_t dest, const uint32_t ramp)
        {
            if(isBus ? !busActive(source) : source >= m_nodes.size()) return 0;
            if(dest >= 0 ? (size_t(dest) >= m_userBuses || !busActive(size_t(dest))) : (dest != toMain && size_t(-2 - dest) >= m_userBuses)) return 0;
            if(isBus && dest >= 0 && (size_t(dest) == source || wouldCycle(source, size_t(dest)))) return -1;
            if(isBus) setRoute(m_buses[source], dest, ramp); else setRoute(m_nodes[source], dest, ramp);
            refreshAudible(ramp);
            settleRoutes(ramp);
            return 1;
        }

        [[nodiscard]] int32_t destOf(const bool isBus, const size_t source) const
        {
            if(isBus) return source < m_buses.size() ? m_buses[source].dest : toMain;
            return source < m_nodes.size() ? m_nodes[source].dest : toMain;
        }

        // level 0..127 (100 = unity, quadratic taper), pan 0..127 (64 = centre, a balance: the far side falls away).
        bool setBusMixer(const size_t bus, const float level, const float pan, const uint32_t ramp)
        {
            if(!busActive(bus)) return false;
            auto& b = m_buses[bus];
            b.level = level; b.pan = pan;
            retargetBus(b, ramp);
            return true;
        }
        // One value of a bus: 0 level, 1 pan (0..127), 2 mute, 3 solo, 4 polarity invert (0/1). The other values are kept.
        bool setBusParam(const size_t bus, const uint32_t param, const float value, const uint32_t ramp)
        {
            if(!busActive(bus) || param > 4) return false;
            auto& b = m_buses[bus];
            if(param == 0) b.level = value; else if(param == 1) b.pan = value; else if(param == 2) b.muted = value != 0.0f; else if(param == 3) b.solo = value != 0.0f; else b.invert = value != 0.0f;
            if(param < 2 || param == 4) retargetBus(b, ramp); else refreshAudible(ramp);
            return true;
        }
        // The level (param 0) or pan (param 1) last set on a bus, its default when the bus is not active.
        [[nodiscard]] float busParam(const size_t bus, const uint32_t param) const
        { return busActive(bus) ? (param == 0 ? m_buses[bus].level : m_buses[bus].pan) : (param == 0 ? 100.0f : 64.0f); }
        // A track's solo flag (the engine's gates silence tracks among themselves; the graph needs it for the audible set of the buses).
        void setTrackSolo(const size_t track, const bool solo, const uint32_t ramp)
        {
            if(track >= m_nodes.size() || m_nodes[track].solo == solo) return;
            m_nodes[track].solo = solo;
            refreshAudible(ramp);
        }

        // ---- per block ----
        void beginBlock()
        {
            if(m_sumOn)
            {
                if(m_countDirty) recount();
                advanceDrive();
            }
            for(size_t p = 0; p < m_pairUsed.size(); ++p)
                if(m_pairUsed[p]) { std::fill_n(&m_pair[p * 2 * blockFrames], 2 * blockFrames, 0.0f); m_pairUsed[p] = 0; }
        }

        // The outputs a track sums into: its main pair is the bus (or output pair) it routes to. The delay and reverb send pairs
        // (slots 0 and 1) go into the delay and reverb returns when those exist, else they stay where they are.
        [[nodiscard]] Outputs routed(const size_t track, const Outputs& main)
        {
            Outputs o = main;
            if(track < m_nodes.size()) redirect(o, m_nodes[track].dest);
            if(m_userBuses + 1 < m_buses.size())
            {
                if(sendOpen(1)) { float* in = inputOf(returnNode(1)); o[MixerCandidate::ReverbLeft] = in; o[MixerCandidate::ReverbRight] = in + blockFrames; m_buses[returnNode(1)].dirty = true; }
                if(sendOpen(0)) { float* in = inputOf(returnNode(0)); o[MixerCandidate::DelayLeft] = in; o[MixerCandidate::DelayRight] = in + blockFrames; m_buses[returnNode(0)].dirty = true; }
            }
            return o;
        }

        // Renders the buses and returns in topological order into their destinations (Main = main[0], main[1]). A return runs its
        // processor in place on its summed input first, while it has input or a tail.
        void renderBuses(const Outputs& main)
        {
            if(m_printNode >= 0) m_printBlock.fill(0.0f);
            FNA_LAP_BEGIN(lap);
            cost::Lap spent(m_cost);   // what takes the load: a return that ran is charged to its kind, the rest of a live node and Main's decode to the buses
            for(const auto index : m_order)
            {
                FNA_LAP_SKIP(lap);
                auto& n = m_buses[index];
                float peak = 0.0f, squares = 0.0f;
                float* inL = &m_in[(index * 2) * blockFrames];
                float* inR = inL + blockFrames;
                MixProcessor* proc = n.kind ? m_procs[index].get() : nullptr;
                // Summing decode of the bus input (a return's input is a plain float sum): before the kind and the fader.
                const bool decode = m_sumOn && !n.kind && m_routeIn[index] >= 2;
                const bool tracking = m_sumDelta && m_sumOn;
                bool decoded = false;
                if(decode && (n.dirty || n.decL.active() || n.decR.active()))
                {
                    decoded = true;
                    ++m_decodeBlocks;
                    for(size_t f = 0; f < blockFrames; ++f)
                    {
                        const float go = m_decG0 + m_decDg * float(f);
                        inL[f] = n.decL.tick(m_c7, inL[f], 1.0f, go, m_clips);
                        inR[f] = n.decR.tick(m_c7, inR[f], 1.0f, go, m_clips);
                    }
                    n.decL.flush(); n.decR.flush();
                    n.dirty = true;
                }
                FNA_LAP(lap, evBusDecode);
                if(tracking)
                {   // M45 Summing Delta: what this bus's decode made of its input, against the plain sum of the same sources
                    float* pl = &m_inPlain[index * 2 * blockFrames];
                    float* dl = &m_inDelta[index * 2 * blockFrames];
                    for(size_t f = 0; f < blockFrames; ++f)
                    {
                        if(decoded) { dl[f] += inL[f] - pl[f]; dl[blockFrames + f] += inR[f] - pl[blockFrames + f]; }
                        pl[f] = pl[blockFrames + f] = 0.0f;
                    }
                }
                bool ran = false;
                if(proc && (n.dirty || proc->tailActive()))
                {
                    ran = true;
                    if(index >= m_userBuses && index - m_userBuses < maxReturns && m_retCut[index - m_userBuses].on()) m_retCut[index - m_userBuses].process(inL, inR, blockFrames);   // P8: the low end stays out of the effect
                    const bool tapped = m_deltaTap && m_deltaKind == 3 && index == returnNode(m_deltaIndex);
                    if(tapped) { std::copy(inL, inL + blockFrames, m_deltaDry[0].begin()); std::copy(inR, inR + blockFrames, m_deltaDry[1].begin()); }
                    proc->process(inL, inR, blockFrames);
                    if(containNonFinite(*proc, inL, inR, blockFrames)) ++m_returnNonFinite;   // a return's own NaN / Inf stays in the return (RC nan-denormal)
                    if(tapped) m_deltaTap->capture(m_deltaDry[0].data(), m_deltaDry[1].data(), inL, inR, blockFrames, proc->latency());
                    n.dirty = true;
                }
                else if(proc && index >= m_userBuses && index - m_userBuses < maxReturns) m_retCut[index - m_userBuses].clear();   // a return at rest: the low cut starts from silence
#if defined(FNA_PROFILE) && FNA_PROFILE
                if(proc) { const auto t = ::fna::prof::now(); ::fna::prof::returnNs[std::min<size_t>(n.kind, 63)] += t - lap.t; }
#endif
                FNA_LAP(lap, evReturns);
                if(ran) spent.toReturn(n.kind, cost::returnTicks(n.kind));
                if(m_busInsertUsed[index]) for(size_t j = 0; j < m_inserts[index].size(); ++j)   // an empty chain costs nothing: a node that never got an insert skips the scan
                {
                    auto& ins = m_inserts[index][j];
                    if(!(ins.slot && (n.dirty || ins.slot->tailActive()))) continue;
                    Probe* pr = probeFor(1, index, j);
                    if(pr) pr->in = std::max(pr->in, peakOf(inL, inR, blockFrames));
                    m_feed.begin = 0;
                    ins.slot->process(inL, inR, blockFrames); n.dirty = true;
                    if(pr) probeOut(*pr, ins, inL, inR, blockFrames);
                }
                if(index < m_userBuses)
                {   // CAP5: the bus after its inserts, before its fader, is the audio key of a Duck that names it (the louder side of the pair)
                    float* key = &m_keyBus[index * blockFrames];
                    if(n.dirty) for(size_t f = 0; f < blockFrames; ++f) key[f] = std::max(std::fabs(inL[f]), std::fabs(inR[f])) * mix::mixToWord;
                    else std::fill_n(key, blockFrames, 0.0f);
                }
                FNA_LAP(lap, evInserts);
                const bool encode = m_sumOn && encodesInto(n.dest);
                if(!n.dirty && !(m_sumOn && n.sumTail()))
                {
                    advance(n, blockFrames);
                    m_peak[index] = m_squares[index] = 0.0f;
                    continue;
                }
                Outputs o = main;
                redirect(o, n.dest);
                float* oL = o[0];
                float* oR = o[1];
                float *shL = nullptr, *shR = nullptr, *dstL = nullptr, *dstR = nullptr;   // M45 Summing Delta: the plain shadow and the delta of the destination
                float* srcDelta = tracking ? &m_inDelta[index * 2 * blockFrames] : nullptr;
                if(tracking)
                {
                    if(encode) { shL = shadowOf(m_inPlain, m_mainPlain, oL, 0); shR = shadowOf(m_inPlain, m_mainPlain, oR, 1); }
                    if(oL == main[0] || (oL >= m_in.data() && oL < m_in.data() + m_in.size())) { dstL = shadowOf(m_inDelta, m_mainDelta, oL, 0); dstR = shadowOf(m_inDelta, m_mainDelta, oR, 1); }
                }
                SendRoute routes[maxSends];
                const size_t routeCount = busRoutes(index, n, routes);
                const size_t gains = n.rampCount();
                const bool printing = m_printNode == int(index);
                if(encode) ++m_encodeBlocks; else { n.encL.reset(); n.encR.reset(); }
                size_t f = 0;
                while(f < blockFrames)
                {
                    const size_t steps = n.remaining ? std::min<size_t>(blockFrames - f, n.remaining) : blockFrames - f;
                    for(size_t k = 0; k < steps; ++k, ++f)
                    {
                        if(n.remaining)
                        {
                            if(n.remaining - k == 1) n.current = n.target;
                            else for(size_t g = 0; g < gains; ++g) n.current[g] += n.step[g];
                        }
                        const float l = inL[f] * n.current[0], r = inR[f] * n.current[1];
                        if(encode)
                        {
                            const float gi = m_encG0 + m_encDg * float(f);
                            oL[f] += n.encL.tick(m_c7, l, gi, 1.0f); oR[f] += n.encR.tick(m_c7, r, gi, 1.0f);
                            if(shL) { shL[f] += l; shR[f] += r; }
                        }
                        else { oL[f] += l; oR[f] += r; }
                        if(printing) { m_printBlock[f] = l; m_printBlock[blockFrames + f] = r; }
                        if(srcDelta)
                        {
                            if(dstL) { dstL[f] += srcDelta[f] * n.current[0]; dstR[f] += srcDelta[blockFrames + f] * n.current[1]; }
                            srcDelta[f] = srcDelta[blockFrames + f] = 0.0f;
                        }
                        for(size_t e = 0; e < routeCount; ++e)
                        {
                            const auto& route = routes[e];
                            const float a = n.current[4 + route.slot];
                            route.left[f] += (route.pre ? inL[f] * n.current[2] : l) * a;
                            route.right[f] += (route.pre ? inR[f] * n.current[3] : r) * a;
                        }
                        peak = std::max(peak, std::max(std::fabs(l), std::fabs(r)));
                        squares += 0.5f * (l * l + r * r);
                        inL[f] = inR[f] = 0.0f;
                    }
                    if(n.remaining) { n.remaining -= uint32_t(steps); if(!n.remaining) { n.current = n.target; refreshSendBits(n); } }
                }
                if(encode) { n.encL.flush(); n.encR.flush(); }
                n.dirty = false;
                m_peak[index] = peak;
                m_squares[index] = squares;
                FNA_LAP(lap, evBusRoute);
                spent.to(cost::buses);
            }
            // Main: the decode of everything routed to it, in front of beat repeat and the master chain.
            FNA_LAP_SKIP(lap);
            if(m_sumOn && m_mainIn >= 2) decodeMain(main[0], main[1]);
            FNA_LAP(lap, evBusDecode);
            spent.to(cost::buses);
            if(m_sumDelta && m_sumOn && m_deltaTap)
            {   // M45 Summing Delta: Main as decoded, minus the plain sum of what was encoded into it, plus the deltas that came down from the buses
                std::array<float, blockFrames> dl, dr;
                for(size_t f = 0; f < blockFrames; ++f)
                {
                    dl[f] = m_mainDelta[f] + (m_mainIn >= 2 ? main[0][f] - m_mainPlain[f] : 0.0f);
                    dr[f] = m_mainDelta[blockFrames + f] + (m_mainIn >= 2 ? main[1][f] - m_mainPlain[blockFrames + f] : 0.0f);
                }
                m_deltaTap->setBlock(dl.data(), dr.data(), blockFrames);
            }
            if(m_sumDelta) { m_mainPlain.fill(0.0f); m_mainDelta.fill(0.0f); }
            // song form v2: Main (everything summed, before the master chain) is the audio key of a Duck on source duckMainSource; a track reads it one block later
            for(size_t f = 0; f < blockFrames; ++f) m_keyMain[f] = std::max(std::fabs(main[0][f]), std::fabs(main[1][f])) * mix::mixToWord;
        }

        // Block end: nodes that have faded out take their new route (never into a loop of the routes in force), a removed bus
        // with no source left (a removed return once faded) goes away, and the render order follows.
        void settleRoutes(const uint32_t ramp)
        {
            bool any = false, changed = true;
            for(size_t pass = 0; changed && pass <= m_nodes.size() + m_buses.size(); ++pass)
            {
                changed = false;
                for(auto& n : m_nodes)
                    if(n.pending != noPending && faded(n)) { switchRoute(n, ramp); changed = true; }
                for(size_t b = 0; b < m_buses.size(); ++b)
                {
                    auto& n = m_buses[b];
                    if(!n.active || n.pending == noPending || !faded(n) || n.pending == int32_t(b) || reaches(size_t(std::max<int32_t>(n.pending, 0)), b, n.pending >= 0)) continue;
                    switchRoute(n, ramp);
                    changed = true;
                }
                any = any || changed;
            }
            for(size_t b = 0; b < m_buses.size(); ++b)
            {
                auto& n = m_buses[b];
                if(!n.active || !n.removing || referenced(b) || (n.kind && !faded(n))) continue;
                n = Bus{};
                any = true;
            }
            if(any) { refreshOrder(); refreshAudible(ramp); }
        }

        // The post-fader level of the bus in the last rendered block (peak, sum of squares of the louder-channel mean).
        [[nodiscard]] float busPeak(const size_t bus) const { return bus < m_peak.size() ? m_peak[bus] : 0.0f; }
        [[nodiscard]] float busSumSquares(const size_t bus) const { return bus < m_squares.size() ? m_squares[bus] : 0.0f; }
        // An output pair of the last block (valid until the next beginBlock), null when the pair does not exist.
        [[nodiscard]] const float* pairChannel(const size_t pair, const size_t channel) const
        { return pair < m_pairUsed.size() && channel < 2 ? &m_pair[(pair * 2 + channel) * blockFrames] : nullptr; }
        [[nodiscard]] bool pairActive(const size_t pair) const { return pair < m_pairUsed.size() && m_pairUsed[pair] != 0; }
        // The render order (node indices), for tests and the capability report.
        [[nodiscard]] const std::vector<uint16_t>& order() const { return m_order; }

    private:
        cost::Meter* m_cost = nullptr;   // what takes the load (fnaCost.h), not owned; null in a bare graph
        static constexpr int32_t noPending = INT32_MIN;
        struct Node
        {
            Words words{}, preWords{};
            std::array<float, trackGains> current{}, target{}, step{};
            std::array<float, maxSends> sendFactor{};   // slots 2..15
            uint32_t remaining = 0;
            float edge = 1.0f;          // the audibility / route factor folded into target (mute, solo, route fade)
            float sendEdge = 1.0f;      // the same for the sends: a soloed return keeps feeding from tracks whose dry path is muted
            float spaceGain = 1.0f;     // spatial depth: the distance level drop on the dry pair (1 = neutral)
            float spaceSend = 0.0f;     // spatial depth: the extra reverb send (slot 1) as a factor of the panned gain (0 = neutral)
            int32_t dest = toMain, pending = noPending;
            uint16_t sendPre = 0, sendBits = 0;   // sendBits: slots 2..15 with a factor or a gain still fading
            bool solo = false;
            mix::EncodeChannel enc;     // the summing encode of this track's out edge (M5); of its left channel while the track is stereo
            mix::EncodeChannel encR;    // the right channel's encode while the track is stereo (a stereo insert chain)
            bool stereo = false;        // the last mix() was a stereo pair
            [[nodiscard]] size_t rampCount() const { return sendBits ? trackGains : 8; }
        };
        mix::DeltaTap* m_deltaTap = nullptr;   // M45
        int m_printNode = -1;                  // print to slot: the node copied into m_printBlock (-1 off)
        std::array<float, 2 * blockFrames> m_printBlock{};
        bool m_sumDelta = false;
        std::vector<float> m_inPlain, m_inDelta;   // per node, same layout as m_in
        std::array<float, 2 * blockFrames> m_mainPlain{}, m_mainDelta{};
        float* m_shL = nullptr; float* m_shR = nullptr;   // the plain shadow of the destination the current track mix encodes into (null = not tracked)
        uint32_t m_deltaKind = 0;
        size_t m_deltaIndex = 0, m_deltaSlot = 0;
        std::array<std::array<float, blockFrames>, 2> m_deltaDry{};
        // The last value written to each of the first eight parameters of a processor (by index in its registry row), for the performance FX (fnaPerf.h domains 3, 4):
        // the performer's value a macro restores. Control rate only.
        struct ParamShadow { std::array<float, 8> value{}; uint8_t known = 0; };
        struct InsertSlot
        {
            std::shared_ptr<ProcessorSlot> slot;   // shared so an Engine copy stays copyable (as m_procs); a copy is made before any insert exists
            uint16_t kind = 0;
            ParamShadow shadow;   // the last values written (performance FX read them back)
        };
        std::array<Probe, probeCount> m_probes{};
        mix::TrigFeed m_feed{};
        std::vector<float> m_keyTrack, m_keyBus;   // CAP5: blockFrames rectified frames per track and per user bus
        std::array<float, blockFrames> m_keyMain{};   // song form v2: the rectified Main of the last block (Duck source duckMainSource)
        Probe* probeFor(const uint32_t kind, const size_t index, const size_t slot)
        {
            for(auto& p : m_probes) if(p.kind == kind && p.index == index && p.slot == slot) return &p;
            return nullptr;
        }
        static float peakOf(const float* l, const float* r, const size_t n)
        { float p = 0.0f; for(size_t i = 0; i < n; ++i) { const float a = std::fabs(l[i]), b = std::fabs(r[i]); if(a > p) p = a; if(b > p) p = b; } return std::isfinite(p) ? p : 0.0f; }
        static void probeOut(Probe& p, const InsertSlot& ins, const float* l, const float* r, const size_t n)
        {
            p.out = std::max(p.out, peakOf(l, r, n));
            const float g = ins.slot->model(0) ? ins.slot->model(0)->gainReduction() : 1.0f;
            if(g > 0.0f && g < 1.0f) p.gr = std::max(p.gr, -20.0f * std::log10(g));
        }
        // The slot list of a node (track = false: an active user bus or return, mix::maxBusInserts slots) or of a track (mix::maxTrackInserts), or null.
        std::array<InsertSlot, mix::maxBusInserts>* listOf(const bool track, const size_t index, const size_t slot)
        {
            if(track) return index < m_trackInserts.size() && slot < mix::maxTrackInserts ? &m_trackInserts[index] : nullptr;
            return index < m_inserts.size() && slot < mix::maxBusInserts && m_buses[index].active ? &m_inserts[index] : nullptr;   // index is a node: a user bus or a return (userBuses + r)
        }
        InsertSlot* insertAt(const bool track, const size_t index, const size_t slot)
        {
            auto* list = listOf(track, index, slot);
            return list && (*list)[slot].slot ? &(*list)[slot] : nullptr;
        }
        // A kind change builds and prepares the new processor here (it allocates, never call it from the audio callback) and starts it with its registry
        // defaults, on, Mix 100 %. Kind 0 empties the slot.
        bool setKind(const bool track, const size_t index, const size_t slot, const uint16_t kind)
        {
            auto* list = listOf(track, index, slot);
            if(!list) return false;
            auto& ins = (*list)[slot];
            if(kind == 0) { m_stash->retire(ins.slot); ins = InsertSlot{}; applyDelta(); return true; }
            // the kind table's places (RC pitch-latency): no node is delayed against another, so Pitch sits only on an FX return
            const auto place = track ? mix::kinds::Place::Track : index < m_userBuses ? mix::kinds::Place::Bus : mix::kinds::Place::Return;
            if(!mix::kinds::insertOn(kind, place)) return false;
            if(ins.slot && ins.kind == kind) return true;
            auto wrapped = m_stash->takeInsert(kind);   // staged off the audio thread when the host could
            if(!wrapped) wrapped = buildInsert(kind);
            if(!wrapped) return false;
            m_stash->retire(ins.slot);
            ins.slot = std::move(wrapped);
            if(track && kind == mix::kindInsertAmpEnv) static_cast<mix::AmpEnvInsert*>(ins.slot->model(0))->setFeed(&m_feed, uint16_t(ownerTrack(index)));   // 11c: the trigs of the list's track
            if(track && kind == mix::kindInsertWorn) static_cast<mix::Worn*>(ins.slot->model(0))->setFeed(&m_feed, uint16_t(ownerTrack(index)));   // Worn: each note of the track starts differently
            if(track) m_trackInsertUsed[index] = 1; else m_busInsertUsed[index] = 1;
            ins.kind = kind;
            ins.shadow = ParamShadow{};
            applyDelta();
            return true;
        }
        // Points the tap at the chosen insert slot and unplugs every other one.
        void applyDelta()
        {
            for(auto& list : m_inserts) for(auto& ins : list) if(ins.slot) ins.slot->setDeltaTap(nullptr);
            for(auto& list : m_trackInserts) for(auto& ins : list) if(ins.slot) ins.slot->setDeltaTap(nullptr);
            if(!m_deltaTap || (m_deltaKind != 1 && m_deltaKind != 2)) return;
            if(auto* ins = insertAt(m_deltaKind == 2, m_deltaIndex, m_deltaSlot)) ins->slot->setDeltaTap(m_deltaTap);
        }
        bool setOn(const bool track, const size_t index, const size_t slot, const bool on)
        {
            auto* ins = insertAt(track, index, slot);
            if(!ins) return false;
            ins->slot->setBypass(!on);
            return true;
        }
        bool setMixOf(const bool track, const size_t index, const size_t slot, const float percent)
        {
            auto* ins = insertAt(track, index, slot);
            if(!ins || !std::isfinite(percent)) return false;
            ins->slot->setMix(percent * 0.01f);
            return true;
        }
        bool setParamOf(const bool track, const size_t index, const size_t slot, const uint16_t id, const float value)
        {
            auto* ins = insertAt(track, index, slot);
            if(!ins || !std::isfinite(value)) return false;
            const auto* row = mix::findKind(ins->kind);
            bool known = false;
            for(uint8_t i = 0; row && i < row->paramCount; ++i)
                if(row->params[i].id == id)
                {
                    known = true;
                    if(i < 8) { ins->shadow.value[i] = std::clamp(value, row->params[i].min, row->params[i].max); ins->shadow.known = uint8_t(ins->shadow.known | (1u << i)); }
                }
            if(!known) return false;
            ins->slot->model(0)->setParam(id, value);
            return true;
        }
        struct Bus
        {
            bool active = false, removing = false, muted = false, solo = false, invert = false;   // invert (P12): polarity of the bus, a sign on every gain out of it
            float level = 100.0f, pan = 64.0f;
            float edge = 1.0f;
            std::array<float, busGains> current{}, target{}, step{};
            std::array<float, maxSends> sendFactor{};
            uint32_t remaining = 0;
            bool dirty = false;
            int32_t dest = toMain, pending = noPending;
            uint16_t kind = 0, pinned = 0;       // kind: 0 = a plain bus, else the return kind running on this node
            uint16_t sendPre = 0, sendBits = 0;
            mix::EncodeChannel encL, encR;   // the encode of this node's out edge
            mix::DecodeChannel decL, decR;   // the decode of its summed input (plain buses with two or more live sources)
            [[nodiscard]] size_t rampCount() const { return sendBits ? busGains : 4; }
            [[nodiscard]] bool sumTail() const { return encL.active() || encR.active() || decL.active() || decR.active(); }
        };
        // One live send of a segment: the destination input pair and whether it is taken before the fader.
        struct SendRoute { float* left; float* right; size_t slot; bool pre; };

        template<typename T> static int32_t finalDest(const T& n) { return n.pending != noPending ? n.pending : n.dest; }

        template<typename T> void setRoute(T& n, const int32_t dest, const uint32_t ramp)
        {
            if(finalDest(n) == dest) return;
            if(dest == n.dest) { n.pending = noPending; return; }   // back to the route in force: the audible pass lifts the fade
            n.pending = dest;
        }

        // Output gains only: a send factor does not keep a node "unfaded".
        static bool faded(const Node& n)
        {
            if(n.remaining || n.edge != 0.0f) return false;
            for(size_t g = 0; g < 8; ++g) if(n.current[g] != 0.0f) return false;
            return true;
        }
        static bool faded(const Bus& n)
        {
            if(n.remaining || n.edge != 0.0f) return false;
            for(size_t g = 0; g < 4; ++g) if(n.current[g] != 0.0f) return false;
            return true;
        }

        template<typename T> void switchRoute(T& n, const uint32_t ramp)
        {
            n.dest = n.pending;
            n.pending = noPending;
            applyEdge(n, wantedEdge(n), ramp);
            syncSendEdge(n, ramp);
        }
        void syncSendEdge(Node& n, const uint32_t ramp)
        {
            const float se = wantedSendEdgeTrack(size_t(&n - m_nodes.data()));
            if(se == n.sendEdge) return;
            n.sendEdge = se;
            retarget(n, ramp);
        }
        static void syncSendEdge(Bus&, uint32_t) {}

        // Is `target` reachable from node `from` over the routes in force (and the live sends)? `valid` = from is a node.
        [[nodiscard]] bool reaches(const size_t from, const size_t target, const bool valid) const
        {
            if(!valid) return false;
            return search(from, target, false);
        }

        // Would a new edge source -> target close a loop (target already reaches source over the final routes and live sends)?
        [[nodiscard]] bool wouldCycle(const size_t source, const size_t target) const { return source == target || search(target, source, true); }

        // Depth-first over dest (final or in force) and live sends; no allocation (m_mark / m_stack are sized by prepare()).
        [[nodiscard]] bool search(const size_t from, const size_t target, const bool final) const
        {
            if(from >= m_buses.size()) return false;
            std::fill(m_mark.begin(), m_mark.end(), uint8_t(0));
            size_t top = 0;
            m_stack[top++] = uint16_t(from);
            m_mark[from] = 1;
            while(top)
            {
                const size_t at = m_stack[--top];
                if(at == target) return true;
                const auto& n = m_buses[at];
                const auto visit = [&](const size_t next)
                {
                    if(next < m_buses.size() && m_buses[next].active && !m_mark[next]) { m_mark[next] = 1; m_stack[top++] = uint16_t(next); }
                };
                const int32_t d = final ? finalDest(n) : n.dest;
                if(d >= 0) visit(size_t(d));
                for(size_t s = 0; s < maxSends; ++s)
                    if(n.sendFactor[s] > 0.0f || ((n.sendBits >> s) & 1u)) visit(returnNode(s));
            }
            return false;
        }

        [[nodiscard]] bool referenced(const size_t bus) const
        {
            for(const auto& n : m_nodes) if(n.dest == int32_t(bus) || n.pending == int32_t(bus)) return true;
            for(const auto& b : m_buses) if(b.active && (b.dest == int32_t(bus) || b.pending == int32_t(bus))) return true;
            return false;
        }

        // ---- analog summing helpers (M5) ----------------------------------------------------------------------------------
        static constexpr uint32_t driveRampBlocks = 8;

        // Does an out edge into `dest` run the encode? Main and plain buses with two or more live sources do; a host output pair never.
        [[nodiscard]] bool encodesInto(const int32_t dest) const
        {
            if(dest == toMain) return m_mainIn >= 2;
            return dest >= 0 && size_t(dest) < m_routeIn.size() && m_routeIn[size_t(dest)] >= 2;
        }

        void setBlockGains(const float fromDb, const float toDb)
        {
            const float e0 = mix::summingEncodeGain(fromDb), e1 = mix::summingEncodeGain(toDb);
            m_encG0 = e0; m_encDg = (e1 - e0) / float(blockFrames);
            const float d0 = 1.0f / e0, d1 = 1.0f / e1;
            m_decG0 = d0; m_decDg = (d1 - d0) / float(blockFrames);
        }

        // One block of the Drive ramp: linear in dB over driveRampBlocks, the gains interpolated per frame inside the block.
        void advanceDrive()
        {
            if(m_driveRamp == 0 && m_driveCur == m_driveTarget) { setBlockGains(m_driveCur, m_driveCur); return; }
            const float next = m_driveRamp > 1 ? m_driveCur + (m_driveTarget - m_driveCur) / float(m_driveRamp) : m_driveTarget;
            setBlockGains(m_driveCur, next);
            m_driveCur = next;
            if(m_driveRamp) --m_driveRamp;
        }

        // Live sources per destination, from the routes in force: a track counts while it is among the active tracks, a bus or return while
        // something live feeds it (a track's send counts for the return it feeds). Topological, not per-block: a source that is silent right now
        // still counts, so the encode and its decode never part company within a block. No allocation.
        void recount()
        {
            m_countDirty = false;
            std::fill(m_routeIn.begin(), m_routeIn.end(), uint8_t(0));
            std::fill(m_sendIn.begin(), m_sendIn.end(), uint8_t(0));
            m_mainIn = 0;
            const auto addRoute = [&](const int32_t dest)
            {
                if(dest == toMain) m_mainIn = uint8_t(std::min<int>(m_mainIn + 1, 255));
                else if(dest >= 0 && size_t(dest) < m_routeIn.size() && m_buses[size_t(dest)].active) m_routeIn[size_t(dest)] = uint8_t(std::min<int>(m_routeIn[size_t(dest)] + 1, 255));
            };
            const auto addSend = [&](const size_t slot)
            { if(sendOpen(slot)) { auto& c = m_sendIn[returnNode(slot)]; c = uint8_t(std::min<int>(c + 1, 255)); } };
            for(size_t t = 0; t < m_activeTracks && t < m_nodes.size(); ++t)
            {
                const auto& n = m_nodes[t];
                addRoute(n.dest);
                if(n.words[4] || n.words[5]) addSend(0);
                if(n.words[2] || n.words[3]) addSend(1);
                for(size_t s = 2; s < maxSends; ++s) if(n.sendFactor[s] > 0.0f) addSend(s);
            }
            for(const auto index : m_order)
            {
                const auto& b = m_buses[index];
                if(m_routeIn[index] + m_sendIn[index] == 0) continue;
                addRoute(b.dest);
                for(size_t s = 0; s < maxSends; ++s) if(b.sendFactor[s] > 0.0f && returnNode(s) != index) addSend(s);
            }
        }

        void clearSummingState()
        {
            for(auto& n : m_nodes) n.enc.reset();
            for(auto& b : m_buses) { b.encL.reset(); b.encR.reset(); b.decL.reset(); b.decR.reset(); }
            m_mainDec[0].reset(); m_mainDec[1].reset();
        }

        // The Main decode in place on the summed pair, skipped while the sum and the decoder are both silent.
        void decodeMain(float* l, float* r)
        {
            bool silent = !(m_mainDec[0].active() || m_mainDec[1].active());
            for(size_t f = 0; silent && f < blockFrames; ++f) silent = l[f] == 0.0f && r[f] == 0.0f;
            if(silent) return;
            ++m_decodeBlocks;
            for(size_t f = 0; f < blockFrames; ++f)
            {
                const float go = m_decG0 + m_decDg * float(f);
                l[f] = m_mainDec[0].tick(m_c7, l[f], 1.0f, go, m_clips);
                r[f] = m_mainDec[1].tick(m_c7, r[f], 1.0f, go, m_clips);
            }
            m_mainDec[0].flush(); m_mainDec[1].flush();
        }

        float* inputOf(const size_t node) { return &m_in[node * 2 * blockFrames]; }
        // The shadow / delta buffer that goes with an output channel: a bus input maps to the same offset in `table`, anything else is Main (own pair).
        float* shadowOf(std::vector<float>& table, std::array<float, 2 * blockFrames>& mainTable, const float* p, const size_t channel)
        {
            if(!m_in.empty() && p >= m_in.data() && p < m_in.data() + m_in.size()) return table.data() + (p - m_in.data());
            return mainTable.data() + channel * blockFrames;
        }
        [[nodiscard]] bool sendOpen(const size_t slot) const
        {
            const size_t node = returnNode(slot);
            return node < m_buses.size() && m_buses[node].active && !m_buses[node].removing;
        }

        void redirect(Outputs& o, const int32_t dest)
        {
            if(dest >= 0 && size_t(dest) < m_buses.size() && m_buses[size_t(dest)].active)
            {
                float* in = &m_in[size_t(dest) * 2 * blockFrames];
                o[0] = in; o[1] = in + blockFrames;
                m_buses[size_t(dest)].dirty = true;
            }
            else if(dest <= -2 && size_t(-2 - dest) < m_pairUsed.size())
            {
                const auto pair = size_t(-2 - dest);
                o[0] = &m_pair[pair * 2 * blockFrames]; o[1] = o[0] + blockFrames;
                m_pairUsed[pair] = 1;
            }
        }

        // The live sends of a track (slots 2..15; 0 and 1 travel with the output pairs in routed()) and of a bus or return.
        size_t trackRoutes(const Node& n, SendRoute* routes)
        {
            size_t count = 0;
            for(size_t s = 2; s < maxSends; ++s)
            {
                if(!((n.sendBits >> s) & 1u) || !sendOpen(s)) continue;
                float* in = inputOf(returnNode(s));
                routes[count++] = {in, in + blockFrames, s, bool((n.sendPre >> s) & 1u)};
                m_buses[returnNode(s)].dirty = true;
            }
            return count;
        }
        size_t busRoutes(const size_t self, const Bus& n, SendRoute* routes)
        {
            size_t count = 0;
            for(size_t s = 0; s < maxSends; ++s)
            {
                if(!((n.sendBits >> s) & 1u) || !sendOpen(s) || returnNode(s) == self) continue;
                float* in = inputOf(returnNode(s));
                routes[count++] = {in, in + blockFrames, s, bool((n.sendPre >> s) & 1u)};
                m_buses[returnNode(s)].dirty = true;
            }
            return count;
        }

        // Kahn order of the active nodes over the routes in force and the live sends: a node renders after everything that feeds it.
        // Ties keep the lowest index first. No allocation.
        void refreshOrder()
        {
            const size_t nodes = m_buses.size();
            std::fill(m_indegree.begin(), m_indegree.end(), 0);
            const auto edges = [&](const size_t from, auto&& fn)
            {
                const auto& n = m_buses[from];
                if(n.dest >= 0 && size_t(n.dest) < nodes && m_buses[size_t(n.dest)].active) fn(size_t(n.dest));
                for(size_t s = 0; s < maxSends; ++s)
                    if(((n.sendBits >> s) & 1u) && returnNode(s) < nodes && m_buses[returnNode(s)].active && returnNode(s) != from) fn(returnNode(s));
            };
            for(size_t b = 0; b < nodes; ++b) if(m_buses[b].active) edges(b, [&](const size_t to) { ++m_indegree[to]; });
            m_order.clear();
            std::fill(m_mark.begin(), m_mark.end(), uint8_t(0));
            for(size_t emitted = 0;; ++emitted)
            {
                size_t pick = nodes;
                for(size_t b = 0; b < nodes; ++b)
                    if(m_buses[b].active && !m_mark[b] && m_indegree[b] == 0) { pick = b; break; }
                if(pick == nodes) break;
                m_mark[pick] = 1;
                m_order.push_back(uint16_t(pick));
                edges(pick, [&](const size_t to) { --m_indegree[to]; });
            }
            m_countDirty = true;
        }

        // The audible set (solo in place): soloed nodes, everything downstream of them, everything upstream of a soloed bus. Returns
        // are solo-safe: they stay audible, so the sends of a soloed source are heard. A track's solo among tracks is the engine
        // gates' job; the graph silences tracks only when a bus is soloed.
        void refreshAudible(const uint32_t ramp)
        {
            const size_t tracks = m_nodes.size();
            m_busSolo = m_retSolo = false;
            bool soloAny = false;
            for(const auto& n : m_nodes) soloAny = soloAny || n.solo;
            for(size_t b = 0; b < m_buses.size(); ++b)
                if(m_buses[b].active && !m_buses[b].removing && m_buses[b].solo)
                { soloAny = true; (b < m_userBuses ? m_busSolo : m_retSolo) = true; }
            m_soloAny = soloAny;
            std::fill(m_audible.begin(), m_audible.end(), uint8_t(soloAny ? 0 : 1));
            if(soloAny)
            {
                for(size_t i = 0; i < tracks + m_buses.size(); ++i)
                {
                    const bool isBus = i >= tracks;
                    if(isBus && !m_buses[i - tracks].active) continue;
                    const bool soloed = isBus ? m_buses[i - tracks].solo : m_nodes[i].solo;
                    int32_t d = isBus ? finalDest(m_buses[i - tracks]) : finalDest(m_nodes[i]);
                    if(soloed) m_audible[i] = 1;
                    // downstream of a soloed node / upstream of a soloed bus: walk this node's chain
                    for(size_t guard = 0; d >= 0 && guard <= m_buses.size(); ++guard, d = finalDest(m_buses[size_t(d)]))
                    {
                        if(soloed) m_audible[tracks + size_t(d)] = 1;
                        if(m_buses[size_t(d)].solo) m_audible[i] = 1;
                    }
                }
                // A soloed return silences the other returns; with only tracks or buses soloed every return stays audible (solo-safe).
                if(!m_retSolo) for(size_t r = m_userBuses; r < m_buses.size(); ++r) m_audible[tracks + r] = 1;
            }
            for(size_t t = 0; t < tracks; ++t) { auto& n = m_nodes[t]; const float se = wantedSendEdgeTrack(t), e = wantedEdgeTrack(t); if(se != n.sendEdge) { n.sendEdge = se; n.edge = e; retarget(n, ramp); } else applyEdge(n, e, ramp); }
            for(size_t b = 0; b < m_buses.size(); ++b) if(m_buses[b].active) applyEdge(m_buses[b], wantedEdgeBus(b), ramp);
        }

        [[nodiscard]] float wantedEdgeTrack(const size_t t) const
        {
            if(m_nodes[t].pending != noPending) return 0.0f;
            if(!m_busSolo && !m_retSolo) return 1.0f;
            if(m_audible[t]) return 1.0f;
            // a soloed return mutes only the dry path to Main: a track routed into a bus keeps feeding it (the bus's own edge and sends decide)
            return !m_busSolo && m_nodes[t].dest >= 0 ? 1.0f : 0.0f;
        }
        [[nodiscard]] float wantedSendEdgeTrack(const size_t t) const
        {
            if(m_nodes[t].pending != noPending) return 0.0f;
            return m_busSolo && !m_retSolo && !m_audible[t] ? 0.0f : 1.0f;
        }
        [[nodiscard]] float wantedEdgeBus(const size_t b) const
        {
            const auto& n = m_buses[b];
            if(n.pending != noPending || n.muted || (n.removing && n.kind)) return 0.0f;
            return !m_soloAny || m_audible[m_nodes.size() + b] ? 1.0f : 0.0f;
        }
        [[nodiscard]] float wantedEdge(const Node& n) const { return wantedEdgeTrack(size_t(&n - m_nodes.data())); }
        [[nodiscard]] float wantedEdge(const Bus& n) const { return wantedEdgeBus(size_t(&n - m_buses.data())); }

        void applyEdge(Node& n, const float wanted, const uint32_t ramp) { if(wanted != n.edge) { n.edge = wanted; retarget(n, ramp); } }
        void applyEdge(Bus& n, const float wanted, const uint32_t ramp) { if(wanted != n.edge) { n.edge = wanted; retargetBus(n, ramp); } }

        // Slots 2..15 (tracks) / 0..15 (buses) whose factor is set or whose gain is still fading out.
        static void refreshSendBits(Node& n)
        {
            n.sendBits = 0;
            for(size_t s = 2; s < maxSends; ++s)
                if(n.sendFactor[s] > 0.0f || n.current[8 + s - 2] != 0.0f) n.sendBits = uint16_t(n.sendBits | (1u << s));
        }
        static void refreshSendBits(Bus& n)
        {
            n.sendBits = 0;
            for(size_t s = 0; s < maxSends; ++s)
                if(n.sendFactor[s] > 0.0f || n.current[4 + s] != 0.0f) n.sendBits = uint16_t(n.sendBits | (1u << s));
        }

        static void retarget(Node& n, const uint32_t transition)
        {
            // slots 0 (delay: words 4, 5) and 1 (reverb: words 2, 3) take the pre-fader pair when their pre flag is set
            for(size_t g = 0; g < busCount; ++g)
            {
                const bool pre = g >= 4 ? (n.sendPre & 1u) : g >= 2 ? (n.sendPre & 2u) : false;
                n.target[g] = factor(pre ? n.preWords[g] : n.words[g]) * (g < 2 ? n.edge : n.sendEdge);
            }
            if(n.spaceGain != 1.0f) { n.target[0] *= n.spaceGain; n.target[1] *= n.spaceGain; }   // spatial depth: the dry pair only
            if(n.spaceSend > 0.0f)   // spatial depth: more reverb with distance, tapped before the distance gain (pre or post fader as slot 1 is)
                for(size_t c = 0; c < 2; ++c) n.target[2 + c] += factor((n.sendPre & 2u) ? n.preWords[c] : n.words[c]) * n.spaceSend * n.sendEdge;
            n.target[6] = factor(n.preWords[0]) * n.sendEdge;
            n.target[7] = factor(n.preWords[1]) * n.sendEdge;
            for(size_t s = 2; s < maxSends; ++s) n.target[8 + s - 2] = n.sendFactor[s];
            n.target[postPair] = factor(n.words[0]) * n.sendEdge;
            n.target[postPair + 1] = factor(n.words[1]) * n.sendEdge;
            refreshSendBits(n);
            n.remaining = transition;
            const size_t gains = n.rampCount();
            if(transition)
                for(size_t g = 0; g < gains; ++g) n.step[g] = (n.target[g] - n.current[g]) / float(transition);
            else
                n.current = n.target;
        }

        static void retargetBus(Bus& n, const uint32_t transition)
        {
            const float sgn = n.invert ? -1.0f : 1.0f, level = n.level / 100.0f, g = level * level * n.edge * sgn;
            const float panL = n.pan <= 64.0f ? 1.0f : (127.0f - n.pan) / 63.0f, panR = n.pan >= 64.0f ? 1.0f : n.pan / 64.0f;
            n.target[0] = g * panL;
            n.target[1] = g * panR;
            n.target[2] = n.edge * sgn * panL;   // pre-fader, panned
            n.target[3] = n.edge * sgn * panR;
            for(size_t s = 0; s < maxSends; ++s) n.target[4 + s] = n.sendFactor[s] * sgn;
            refreshSendBits(n);
            n.remaining = transition;
            const size_t gains = n.rampCount();
            if(transition)
                for(size_t c = 0; c < gains; ++c) n.step[c] = (n.target[c] - n.current[c]) / float(transition);
            else
                n.current = n.target;
        }

        // A bus with nothing routed in: only its ramp moves.
        static void advance(Bus& n, const size_t frames)
        {
            if(!n.remaining) return;
            const auto steps = uint32_t(std::min<size_t>(frames, n.remaining));
            const size_t gains = n.rampCount();
            for(uint32_t i = 0; i < steps; ++i)
            {
                if(n.remaining - i == 1) n.current = n.target;
                else for(size_t g = 0; g < gains; ++g) n.current[g] += n.step[g];
            }
            n.remaining -= steps;
            if(!n.remaining) { n.current = n.target; refreshSendBits(n); }
        }

        // Integer gain word to the factor on a normalised signal (the mixer's 8 / scale included).
        static float factor(const uint32_t word) { return float(double(word) * 8.0 / MixerCandidate::scale); }

        static void finishRamp(Node& n, const uint32_t steps)
        {
            n.remaining -= steps;
            if(!n.remaining) { n.current = n.target; refreshSendBits(n); }   // land exactly on the target
        }

        // One frame of a track. Mono: s == sr and the arithmetic is the old mono path's, to the bit. Stereo: the left gains take s, the right ones sr.
        template<bool Stereo> void frame(Node& n, const size_t f, const float s, const float sr, const Outputs& out, const Side& side, Level& level,
                   const SendRoute* routes, const size_t routeCount, const bool encode)
        {
            if(!side.remove)
            {
                if(encode)
                {
                    // fader level in front of the encode, pan after it: the saturation follows the louder side
                    const float l = n.current[0], r = n.current[1], g = std::max(l, r);
                    const float e = n.enc.tick(m_c7, s * g, m_encG0 + m_encDg * float(f), 1.0f);
                    const float inv = g > 0.0f ? 1.0f / g : 0.0f;
                    if(Stereo)
                    {
                        const float er = n.encR.tick(m_c7, sr * g, m_encG0 + m_encDg * float(f), 1.0f);
                        out[0][f] += e * (l * inv); out[1][f] += er * (r * inv);
                    }
                    else { out[0][f] += e * (l * inv); out[1][f] += e * (r * inv); }
                    if(m_shL) { m_shL[f] += n.current[0] * s; m_shR[f] += n.current[1] * sr; }
                }
                if(Stereo) for(size_t bus = encode ? 2 : 0; bus < busCount; ++bus) out[bus][f] += n.current[bus] * ((bus & 1u) ? sr : s);
                else for(size_t bus = encode ? 2 : 0; bus < busCount; ++bus) out[bus][f] += n.current[bus] * s;
            }
            for(size_t e = 0; e < routeCount; ++e)
            {
                const auto& r = routes[e];
                const float a = n.current[8 + r.slot - 2];
                r.left[f] += (r.pre ? n.current[6] : n.current[postPair]) * a * s;
                r.right[f] += (r.pre ? n.current[7] : n.current[postPair + 1]) * a * sr;
            }
            if(side.tapLeft) { side.tapLeft[f] = s * n.current[0]; side.tapRight[f] = sr * n.current[1]; }
            if(side.auxLeft && !side.remove)
            {
                const float amount = s * side.auxAmount[f], amountR = Stereo ? sr * side.auxAmount[f] : amount;
                side.auxLeft[f] += amount * n.current[0];
                side.auxRight[f] += amountR * n.current[1];
            }
            if(Stereo)
            {
                const float g = std::max(n.current[0], n.current[1]);
                level.peak = std::max(level.peak, std::max(std::fabs(s), std::fabs(sr)) * g);
                level.sumSquares += 0.5f * (s * s + sr * sr) * g * g;
            }
            else
            {
                const float v = s * std::max(n.current[0], n.current[1]);
                level.peak = std::max(level.peak, std::fabs(v));
                level.sumSquares += v * v;
            }
        }

        template<bool Stereo> void constant(Node& n, const float* x, const float* xr, const size_t begin, const size_t end, const Outputs& out,
                      const Side& side, Level& level, const SendRoute* routes, const size_t routeCount, const bool encode)
        {
            if(!side.remove && encode)
            {
                const float l = n.current[0], r = n.current[1], g = std::max(l, r);
                const float inv = g > 0.0f ? 1.0f / g : 0.0f, pl = l * inv, pr = r * inv;
                for(size_t f = begin; f < end; ++f)
                {
                    const float e = n.enc.tick(m_c7, x[f] * g, m_encG0 + m_encDg * float(f), 1.0f);
                    if(Stereo)
                    {
                        const float er = n.encR.tick(m_c7, xr[f] * g, m_encG0 + m_encDg * float(f), 1.0f);
                        out[0][f] += e * pl; out[1][f] += er * pr;
                    }
                    else { out[0][f] += e * pl; out[1][f] += e * pr; }
                }
                if(m_shL)
                    for(size_t f = begin; f < end; ++f) { m_shL[f] += n.current[0] * x[f]; m_shR[f] += n.current[1] * xr[f]; }
            }
            if(!side.remove)
                for(size_t bus = encode ? 2 : 0; bus < busCount; ++bus)
                {
                    const float g = n.current[bus];
                    float* o = out[bus];
                    const float* in = Stereo && (bus & 1u) ? xr : x;
                    for(size_t f = begin; f < end; ++f) o[f] += g * in[f];
                }
            for(size_t e = 0; e < routeCount; ++e)
            {
                const auto& r = routes[e];
                const float a = n.current[8 + r.slot - 2];
                const float gl = (r.pre ? n.current[6] : n.current[postPair]) * a, gr = (r.pre ? n.current[7] : n.current[postPair + 1]) * a;
                for(size_t f = begin; f < end; ++f) { r.left[f] += gl * x[f]; r.right[f] += gr * xr[f]; }
            }
            if(side.tapLeft)
                for(size_t f = begin; f < end; ++f) { side.tapLeft[f] = x[f] * n.current[0]; side.tapRight[f] = xr[f] * n.current[1]; }
            if(side.auxLeft && !side.remove)
                for(size_t f = begin; f < end; ++f)
                {
                    const float amount = x[f] * side.auxAmount[f], amountR = Stereo ? xr[f] * side.auxAmount[f] : amount;
                    side.auxLeft[f] += amount * n.current[0];
                    side.auxRight[f] += amountR * n.current[1];
                }
            float peak = 0.0f, squares = 0.0f;
            if(Stereo) for(size_t f = begin; f < end; ++f) { peak = std::max(peak, std::max(std::fabs(x[f]), std::fabs(xr[f]))); squares += 0.5f * (x[f] * x[f] + xr[f] * xr[f]); }
            else for(size_t f = begin; f < end; ++f) { peak = std::max(peak, std::fabs(x[f])); squares += x[f] * x[f]; }
            const float g = std::max(n.current[0], n.current[1]);
            level.peak = std::max(level.peak, peak * g);
            level.sumSquares += squares * g * g;
        }

        std::vector<Node> m_nodes;
        std::vector<Bus> m_buses;
        uint32_t m_returnNonFinite = 0;   // blocks of a return's own processor that were not finite (returnNonFiniteCount)
        std::vector<std::shared_ptr<MixProcessor>> m_procs;   // shared so an Engine copy stays copyable; prepare() gives each engine its own
        std::vector<uint16_t> m_procKind;
        std::vector<float> m_in, m_pair, m_peak, m_squares;
        std::vector<uint8_t> m_pairUsed;
        std::array<ParamShadow, maxReturns> m_retShadow{};
        std::array<mix::ReturnLowCut, maxReturns> m_retCut{};   // P8: per return, before its effect
        std::vector<std::array<InsertSlot, mix::maxBusInserts>> m_inserts;   // per node; only user buses use them (M16)
        std::vector<std::array<InsertSlot, mix::maxBusInserts>> m_trackInserts;   // per track; slots below mix::maxTrackInserts (M22)
        std::vector<uint8_t> m_busInsertUsed;     // the same for the bus insert lists (a superset of the buses with one)
        size_t m_laneTracks = 0;   // the track count the lists were prepared for (laneIndex)
        std::vector<uint8_t> m_trackInsertUsed;   // a track whose insert list got a processor since the graph was last emptied (a superset of the tracks with one)
        std::vector<uint8_t> m_trackInsertLive;   // a track whose inserts ran since they were last reset (sleepTrackInserts)
        std::vector<uint32_t> m_trackInsertQuiet; // frames since a live track insert chain's output was last above mix::restFloorMix (trackTail)
        uint32_t m_insertRestHold = 44100;        // the rest hold of a track insert chain (Session::restHoldFramesDefault, one second at the internal rate)
        std::vector<uint16_t> m_order;
        std::vector<int> m_indegree;
        mutable std::vector<uint8_t> m_mark;
        mutable std::vector<uint16_t> m_stack;
        std::vector<uint8_t> m_audible;
        size_t m_userBuses = 0;
        std::shared_ptr<MixStash> m_stash = std::make_shared<MixStash>();   // M47
        double m_rate = 44100.0;
        double m_tempo = 120.0;
        // analog summing (M5)
        mix::Console7Coeffs m_c7;
        mix::DecodeChannel m_mainDec[2];
        std::vector<uint8_t> m_routeIn, m_sendIn;   // live route sources / live send sources per node (recount())
        uint8_t m_mainIn = 0;
        size_t m_activeTracks = 0;
        bool m_sumOn = false, m_countDirty = true;
        float m_driveCur = 0.0f, m_driveTarget = 0.0f;
        uint32_t m_driveRamp = 0;
        float m_encG0 = mix::summingEncodeGain(0.0f), m_encDg = 0.0f, m_decG0 = 1.0f / mix::summingEncodeGain(0.0f), m_decDg = 0.0f;
        uint64_t m_encodeBlocks = 0, m_decodeBlocks = 0;
        uint32_t m_clips = 0;
        bool m_soloAny = false, m_busSolo = false, m_retSolo = false;   // m_busSolo: a user bus is soloed; m_retSolo: a send-FX return is soloed
    };
}
