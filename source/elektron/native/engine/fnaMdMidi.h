#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // One MIDI channel message with the internal frame (44,100 Hz) it is sent at. Two or three bytes; a program change and a channel
    // pressure have two. Used by the Machinedrum MID machines (docs/DSP-MD.md (MID and CTR machines (review record))).
    struct MidiMessage
    {
        uint64_t frame = 0;
        uint8_t status = 0, data1 = 0, data2 = 0, size = 3;
        // The track whose pattern or keys made the note (per-track MIDI out, docs/TASKS.md); 255 = a MID machine's message (the host's own output).
        uint8_t track = 255;
        bool operator==(const MidiMessage& o) const
        { return frame == o.frame && status == o.status && data1 == o.data1 && data2 == o.data2 && size == o.size && track == o.track; }
    };

    // A fixed, frame-sorted queue of outgoing MIDI messages. Messages of equal frame keep their insertion order. No allocation, no locks:
    // the producer (the engine's event handling) and the consumer (the host's audio callback) are the same thread.
    class MidiOutQueue
    {
    public:
        static constexpr size_t capacity = 2048;
        void clear() { m_count = 0; m_dropped = 0; }
        [[nodiscard]] size_t size() const { return m_count; }
        [[nodiscard]] uint32_t dropped() const { return m_dropped; }
        [[nodiscard]] const MidiMessage& at(const size_t i) const { return m_messages[i]; }
        bool push(const MidiMessage& m)
        {
            if(m_count == capacity) { ++m_dropped; return false; }
            size_t i = m_count++;
            while(i > 0 && m_messages[i - 1].frame > m.frame) { m_messages[i] = m_messages[i - 1]; --i; }
            m_messages[i] = m;
            return true;
        }
        // Removes the first `n` messages (the ones the host has taken).
        void consume(const size_t n)
        {
            const size_t k = std::min(n, m_count);
            for(size_t i = k; i < m_count; ++i) m_messages[i - k] = m_messages[i];
            m_count -= k;
        }
        // Number of queued messages with frame < _end (they come first).
        [[nodiscard]] size_t countBefore(const uint64_t _end) const
        {
            size_t n = 0;
            while(n < m_count && m_messages[n].frame < _end) ++n;
            return n;
        }

    private:
        std::array<MidiMessage, capacity> m_messages{};
        size_t m_count = 0;
        uint32_t m_dropped = 0;
    };

    // The Machinedrum OS 1.63 MID-01..MID-16 machines: a track that sends MIDI to its channel instead of making a sound. Independent
    // implementation of the behaviour recovered from the firmware on the emulated CPU (docs/DSP-MD.md (MID and CTR machines (review record)), private evidence
    // temp/md-ctr-gate). The 24 kit parameters of the track:
    //   0 NOTE 1 N2 2 N3 3 LEN 4 VEL 5 PB 6 MW 7 AT | 8 CC1D 9 CC1V 10 CC2D 11 CC2V 12 CC3D 13 CC3V 14 CC4D 15 CC4V |
    //   16 CC5D 17 CC5V 18 CC6D 19 CC6V 20 PCHG 21 LFOS 22 LFOD 23 LFOM
    // The model is driven by the sequencer clock: tick() once per sequencer tick (24 per quarter note), trigger() at a step's trig
    // (the sequencer's own frame plus latency), start() at a transport start, edit() for a live knob. Everything is a function of the
    // inputs; no hidden time.
    class MdMidiTrack
    {
    public:
        enum Param : unsigned { Note, N2, N3, Len, Vel, Pb, Mw, At, Cc1d, Cc1v, Cc2d, Cc2v, Cc3d, Cc3v, Cc4d, Cc4v, Cc5d, Cc5v, Cc6d, Cc6v, Pchg, Lfos, Lfod, Lfom,
                                paramCount };
        // Frames from a sequencer tick to the first byte of the trig's note on (measured 5), a note off after its tick (1), and the delay of
        // a note off whose length ended in the very tick of its trig (3 after the note on).
        static constexpr uint64_t trigLatency = 5, offAfterTick = 1, sameTickOff = 4, editLatency = 3, startNotesOff = 3, startInitialSend = 74;
        // A tick that starts a step does the step's own work first: a note off due in it goes out this much later (measured 9 frames in all, one track).
        static constexpr uint64_t stepStartDelay = 8;

        MdMidiTrack() { reset(); }
        void reset()
        {
            m_param = defaults();
            m_lock = {};
            m_locked = m_lastLocked = 0;
            m_initialPb = false;
            m_lastPc = m_lastPb = m_lastMw = m_lastAt = -1;
            m_lastCc.fill(-1);
            m_sounding = false;
            m_lastTickSkipped = false;
        }
        void setChannel(const unsigned c) { m_channel = uint8_t(c & 15u); }
        [[nodiscard]] unsigned channel() const { return m_channel; }

        // The kit value of a parameter (a knob at rest; nothing is sent).
        void setParam(const unsigned p, const unsigned v) { if(p < paramCount) m_param[p] = uint8_t(std::min(v, 127u)); }
        [[nodiscard]] unsigned param(const unsigned p) const { return p < paramCount ? m_param[p] : 0; }
        // The value a parameter has for the next trig: its lock, else its modulated value, else the kit value.
        [[nodiscard]] unsigned effective(const unsigned p) const
        {
            if(p >= paramCount) return 0;
            if(m_locked >> p & 1u) return m_lock[p];
            if(m_modulated >> p & 1u) return m_mod[p];
            return m_param[p];
        }
        // A parameter lock for the next trig (cleared by clearLocks, which the sequencer sends before the locks of every trig).
        void lock(const unsigned p, const unsigned v)
        { if(p < paramCount) { m_lock[p] = uint8_t(std::min(v, 127u)); m_locked |= 1u << p; } }
        void clearLocks() { m_locked = 0; }
        [[nodiscard]] uint32_t lockedMask() const { return m_locked; }
        // The LFO's modulated value of a parameter (0..127), or none (kit value).
        void setModulated(const unsigned p, const int v)
        {
            if(p >= paramCount) return;
            if(v < 0) { m_modulated &= ~(1u << p); return; }
            m_mod[p] = uint8_t(std::min(v, 127)); m_modulated |= 1u << p;
        }

        // The sequencer started: a sounding note is switched off; the first start of a fresh state sends PB, MW and AT.
        // `firstStart` is the engine's own first start since it was prepared (the firmware also sends all-notes-off on the 16 channels then).
        template<class Sink> void start(const uint64_t frame, Sink& sink)
        {
            if(m_sounding) noteOffs(frame + startNotesOff, sink);
            m_skipTick = true;
            if(!m_initialPb)
            {
                m_initialPb = true;
                uint64_t at = frame + startInitialSend;
                sendPb(at, effective(Pb), sink);
                sendMw(at, effective(Mw), sink);
                sendAt(at, effective(At), sink);
            }
        }

        // One sequencer tick at `tickFrame`. The first tick after a start does not count down a running note.
        // Several tracks whose notes end in one tick share a cursor: the firmware switches them off one after the other, a frame per message
        // (`offCursor`: the first frame still free; the track's offs start there when it is later than the tick's own frame).
        template<class Sink> void tick(const uint64_t tickFrame, const bool stepStart, Sink& sink, uint64_t* const offCursor = nullptr)
        {
            if(m_skipTick) { m_skipTick = false; m_lastTickSkipped = true; return; }
            m_lastTickSkipped = false;
            if(m_sounding && --m_counter <= 0)
            {
                uint64_t at = tickFrame + offAfterTick + (stepStart ? stepStartDelay : 0);
                if(offCursor) at = std::max(at, *offCursor);
                const uint64_t after = noteOffs(at, sink);
                if(offCursor) *offCursor = after;
            }
        }

        // A trig: `tickFrame` is the sequencer tick of the step (a swung step: its own frame). The messages go out at tickFrame + latency.
        // One track on its own: the three passes of the firmware (program change, controllers, notes) run back to back, one message per frame.
        template<class Sink> void trigger(const uint64_t tickFrame, Sink& sink)
        {
            uint64_t at = tickFrame + trigLatency;
            triggerProgram(at, sink);
            triggerControllers(at, sink);
            triggerNotes(at, sink);
        }

        // The three passes of a trig, so that several tracks trigging in one tick can be interleaved the way the firmware does (all program
        // changes, then every track's PB, MW, AT and CC items, then every track's notes: docs/DSP-MD.md (Several tracks at once on the MD control path (review record))). `at` is the frame of
        // the next message and advances one frame per message.
        template<class Sink> void triggerProgram(uint64_t& at, Sink& sink)
        {
            m_dirty = m_locked | m_lastLocked;
            // an item is looked at on its first trig and whenever a lock touched it or released it; it is sent when it differs from what went out last
            if(const unsigned pc = effective(Pchg); pc != 0 && (m_lastPc < 0 || looked(Pchg)) && int(pc) != m_lastPc) sendPc(at, pc, sink);
        }
        template<class Sink> void triggerControllers(uint64_t& at, Sink& sink)
        {
            if(const int v = int(effective(Pb)); (m_lastPb < 0 || looked(Pb)) && v != m_lastPb) sendPb(at, unsigned(v), sink);
            if(const int v = int(effective(Mw)); (m_lastMw < 0 || looked(Mw)) && v != m_lastMw) sendMw(at, unsigned(v), sink);
            if(const int v = int(effective(At)); (m_lastAt < 0 || looked(At)) && v != m_lastAt) sendAt(at, unsigned(v), sink);
            for(unsigned s = 0; s < 6; ++s)
            {
                const unsigned d = Cc1d + 2 * s, v = d + 1;
                const unsigned dest = effective(d);
                const int pair = int(dest << 7 | effective(v));
                // a changed destination is sent when a lock set or released it; a value that merely follows a lock's release is sent when it differs
                if(dest != 0 && pair != m_lastCc[s] && (m_lastCc[s] < 0 || looked(d) || (looked(v) && int(effective(v)) != (m_lastCc[s] & 127)))) sendCc(at, dest, effective(v), s, sink);
            }
            m_lastLocked = m_locked;
        }
        template<class Sink> void triggerNotes(uint64_t& at, Sink& sink)
        {
            // notes: a note still sounding is switched off first (NOTE, N2, N3), then N3, N2, NOTE go on
            if(m_sounding) at = noteOffs(at, sink);
            const int note = int(effective(Note));
            m_notes[0] = uint8_t(note);
            m_noteCount = 1;
            for(unsigned i = 0; i < 2; ++i)
            {
                const int n = int(effective(N2 + i));
                if(n != 64) m_notes[m_noteCount++] = uint8_t(std::clamp(note + n - 64, 0, 127));
            }
            for(size_t i = m_noteCount; i-- > 0;) sendNote(at, m_notes[i], effective(Vel), sink);
            m_sounding = true;
            const unsigned len = effective(Len);
            m_counter = int(3u * len);
            if(!m_lastTickSkipped) --m_counter;
            if(m_counter <= 0 && !m_lastTickSkipped) noteOffs(at - 1 + sameTickOff, sink);
        }

        // Switches a sounding note off at `frame` (the track stops being a MID machine).
        template<class Sink> void silence(const uint64_t frame, Sink& sink) { if(m_sounding) noteOffs(frame, sink); }

        // The LFO's value (0..127) of a parameter this tick, or -1 when no LFO targets it any more. PB, MW, AT, PCHG and the CC values are sent at `frame`
        // when the value differs from the last one sent (the firmware samples the LFO once per sequencer tick); the other words only change what the next trig uses.
        [[nodiscard]] bool modulated(const unsigned p) const { return p < paramCount && (m_modulated >> p & 1u) != 0; }
        template<class Sink> void modulate(uint64_t frame, const unsigned p, const int v, Sink& sink)
        {
            if(p >= paramCount) return;
            setModulated(p, v);
            if(v < 0) return;
            const unsigned value = unsigned(v);
            switch(p)
            {
            case Pb: if(int(value) != m_lastPb) sendPb(frame, value, sink); break;
            case Mw: if(int(value) != m_lastMw) sendMw(frame, value, sink); break;
            case At: if(int(value) != m_lastAt) sendAt(frame, value, sink); break;
            case Pchg: if(value != 0 && int(value) != m_lastPc) sendPc(frame, value, sink); break;
            case Cc1v: case Cc2v: case Cc3v: case Cc4v: case Cc5v: case Cc6v:
            {
                const unsigned dest = effective(p - 1), slot = (p - Cc1v) / 2;
                if(dest != 0 && int(dest << 7 | value) != m_lastCc[slot]) sendCc(frame, dest, value, slot, sink);
                break;
            }
            default: break;
            }
        }

        // A live knob turn: PB, MW, AT, PCHG and the six CC values are sent at once; every other parameter changes quietly.
        template<class Sink> void edit(const uint64_t frame, const unsigned p, const unsigned v, Sink& sink)
        {
            if(p >= paramCount) return;
            setParam(p, v);
            uint64_t at = frame + editLatency;
            const unsigned value = std::min(v, 127u);
            switch(p)
            {
            case Pb: sendPb(at, value, sink); break;
            case Mw: sendMw(at, value, sink); break;
            case At: sendAt(at, value, sink); break;
            case Pchg: if(value) sendPc(at, value, sink); break;
            case Cc1v: case Cc2v: case Cc3v: case Cc4v: case Cc5v: case Cc6v:
                if(const unsigned dest = effective(p - 1)) sendCc(at, dest, value, (p - Cc1v) / 2, sink);
                break;
            default: break;
            }
        }

        // The controller number a destination value selects: 0 = none, 1 = CC 0, otherwise the value itself.
        [[nodiscard]] static constexpr int controllerOf(const unsigned dest) { return dest == 0 ? -1 : dest == 1 ? 0 : int(dest); }
        [[nodiscard]] bool sounding() const { return m_sounding; }

        static std::array<uint8_t, paramCount> defaults()
        {
            std::array<uint8_t, paramCount> d{};
            d[Note] = 60; d[N2] = 64; d[N3] = 64; d[Len] = 10; d[Vel] = 100; d[Pb] = 64;
            return d;
        }

    private:
        [[nodiscard]] bool looked(const unsigned p) const { return (m_dirty >> p & 1u) != 0; }
        template<class Sink> void put(Sink& sink, const uint64_t frame, const uint8_t status, const unsigned d1, const unsigned d2, const uint8_t size)
        {
            MidiMessage m;
            m.frame = frame; m.status = uint8_t(status | m_channel); m.data1 = uint8_t(d1 & 127u); m.data2 = uint8_t(d2 & 127u); m.size = size;
            sink.push(m);
        }
        template<class Sink> void sendPb(uint64_t& f, const unsigned v, Sink& s) { m_lastPb = int(v); put(s, f++, 0xe0, 0, v, 3); }
        template<class Sink> void sendMw(uint64_t& f, const unsigned v, Sink& s) { m_lastMw = int(v); put(s, f++, 0xb0, 1, v, 3); }
        template<class Sink> void sendAt(uint64_t& f, const unsigned v, Sink& s) { m_lastAt = int(v); put(s, f++, 0xd0, v, 0, 2); }
        template<class Sink> void sendPc(uint64_t& f, const unsigned v, Sink& s) { m_lastPc = int(v); put(s, f++, 0xc0, v - 1, 0, 2); }
        // slot: 0..5; `dest` is the CC1D..CC6D value (1 sends controller 0)
        template<class Sink> void sendCc(uint64_t& f, const unsigned dest, const unsigned v, const unsigned slot, Sink& s)
        {
            m_lastCc[slot] = int(dest << 7 | std::min(v, 127u));
            put(s, f++, 0xb0, controllerOf(dest) < 0 ? 0u : unsigned(controllerOf(dest)), v, 3);
        }
        template<class Sink> void sendNote(uint64_t& f, const unsigned n, const unsigned v, Sink& s) { put(s, f++, 0x90, n, v, 3); }
        // the note offs, one message per frame from `frame` on; returns the frame after the last
        template<class Sink> uint64_t noteOffs(uint64_t frame, Sink& sink)
        {
            for(size_t i = 0; i < m_noteCount; ++i) sendNote(frame, m_notes[i], 0, sink);
            m_sounding = false;
            return frame;
        }

        std::array<uint8_t, paramCount> m_param = defaults();
        std::array<uint8_t, paramCount> m_lock{}, m_mod{};
        uint32_t m_locked = 0, m_lastLocked = 0, m_modulated = 0, m_dirty = 0;
        uint8_t m_channel = 0;
        int m_lastPc = -1, m_lastPb = -1, m_lastMw = -1, m_lastAt = -1;
        std::array<int, 6> m_lastCc{};
        bool m_initialPb = false, m_sounding = false, m_skipTick = false, m_lastTickSkipped = false;
        std::array<uint8_t, 3> m_notes{};
        size_t m_noteCount = 0;
        int m_counter = 0;
    };

    // Several MID tracks that trig in one sequencer tick. The firmware does not send a track's burst in one place: it works in passes over the
    // tracks that trig, in track order, one message per frame: first every track's program change, then every track's PB, MW, AT and CC items
    // (track after track), then every track's notes (a still sounding note off first). The pass starts later the more tracks trig (about 1.4
    // frames per track) and a short gap separates the passes (docs/DSP-MD.md (Several tracks at once on the MD control path (review record)), temp/md-multitrack-gate: 1..16 MID tracks together).
    // One track keeps the single-track timing exactly: first message at the tick + 5, no gap.
    struct MdMidiGroup
    {
        static constexpr uint64_t gapAfterProgram = 1;   // extra frames before the controller pass when program changes went out
        template<class Tracks, class Sink> static void trigger(Tracks& tracks, const uint64_t mask, const uint64_t tickFrame, Sink& sink)
        {
            unsigned n = 0;
            for(unsigned t = 0; t < 64; ++t) n += unsigned((mask >> t) & 1u);
            if(n == 0) return;
            uint64_t at = tickFrame + MdMidiTrack::trigLatency + (7u * (n - 1) + 2u) / 5u;
            const uint64_t first = at;
            for(unsigned t = 0; t < 64; ++t) if(mask >> t & 1u) tracks[t].triggerProgram(at, sink);
            if(n > 1 && at != first) at += gapAfterProgram;
            for(unsigned t = 0; t < 64; ++t) if(mask >> t & 1u) tracks[t].triggerControllers(at, sink);
            for(unsigned t = 0; t < 64; ++t) if(mask >> t & 1u) tracks[t].triggerNotes(at, sink);
        }
    };
}
