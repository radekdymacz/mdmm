#pragma once

#include "fnaModEnvelope.h"

#include <cstddef>
#include <cstdint>

namespace fna::mod
{
    // MSEG, the multi-segment envelope (docs/MODULAR-CHAIN.md section 9, milestone E2). FNA design, not an MD/MM model. 2..16 breakpoints {time, level, curve}, advanced on the
    // control lattice (every 384 internal frames) like the Envelope. One small integer state: the position on the timeline in frames, the gate clock, a direction. No allocation,
    // no locks, no I/O: the points live packed in Slot::p (one int32 each), written outside the audio thread.
    //
    // Points. Point i has an absolute time (milliseconds 0..8000, or with Slot::sync != 0 beat ticks, 48 per quarter note, 0..8191), a level -127..127 (output = level / 127, signed Q14)
    // and a curve -64..63 that shapes the segment that ENDS at the point (bend(t) = t + c x t x (1 - t) with c = curve / 64, the Envelope's closed quadratic). Point 0 is the start: its
    // time is 0. Times never decrease (a later point at an equal time is a jump; a zero-length segment is skipped). A timeline is capped at 60 s per point.
    //
    // Modes. OneShot: plays point 0 to the last point and holds the last level; a sustain point, when set, holds there until the gate ends. Loop: after the loop end it returns to the
    // loop start for ever (loop start / end are point indices; an end that is not after the start loops the whole envelope). LoopSustain: loops while the gate is held, then plays on past the
    // loop end through the remaining points once. PingPong: bounces between loop start and loop end for ever. The gate is an MD trig's step: max(one 16th at the tempo, the time of the
    // sustain point, or for loop + sustain the loop end plus one more pass of the loop). Gate: an MD trig has no note off and the sequencer has no step length lane, so the gate is computed as above. An MM track has a note off: its owner
    // sets State::noteGated and calls release() at the note off, and the gate then lasts from the trig to that call (a trig never released holds its sustain point).
    // Retrig: Trig restarts at point 0 (the level jumps to point 0); Pattern restarts at point 0 when the sequencer's pattern starts (transport start and every pass:
    // mod::Trig::PatternStart, taken on the next control tick; note trigs are ignored and before the first pattern start the envelope is silent); Hold ignores a trig while the envelope runs (a finished one-shot starts again).
    //
    // Slot::p layout: p[0] is the owner's LFO speed word (not used here); p[count] .. p[sustain] the header; p[pointBase + i] the packed points.
    namespace mseg
    {
        constexpr size_t maxPoints = 16, count = 1, mode = 2, loopStart = 3, loopEnd = 4, sustain = 5, pointBase = 8;   // sustain: 0 none, else point index + 1
        enum Mode : uint8_t { OneShot, Loop, LoopSustain, PingPong, modeCount };
        enum Retrig : uint8_t { RestartTrig, RestartPattern, RestartHold, retrigCount };
        constexpr int32_t timeMax = 8191, msMax = 8000, levelMax = 127, curveMin = -64, curveMax = 63;
        constexpr uint32_t internalRate = 44100, capFrames = 60u * internalRate;
        constexpr uint32_t ticksPerBeat = 48;

        struct Point
        {
            uint16_t time = 0;
            int8_t level = 0, curve = 0;
            bool operator==(const Point& o) const { return time == o.time && level == o.level && curve == o.curve; }
        };
        // The settings of the type as the owners store them. `sustain` 0 = none, else point index + 1. The sync flag is the slot's own (Slot::sync, any non-zero value = beat time).
        struct Fields
        {
            uint8_t count = 4, mode = 0, loopStart = 1, loopEnd = 2, sustain = 0;
            Point points[maxPoints] = { {0, 0, 0}, {20, 127, 0}, {250, 40, -20}, {800, 0, -20} };
            bool operator==(const Fields& o) const
            {
                if(count != o.count || mode != o.mode || loopStart != o.loopStart || loopEnd != o.loopEnd || sustain != o.sustain) return false;
                for(size_t i = 0; i < maxPoints; ++i) if(!(points[i] == o.points[i])) return false;
                return true;
            }
            bool operator!=(const Fields& o) const { return !(*this == o); }
        };
        // Brings every field into range and the times into order (point 0 at time 0). Returns the sanitised copy.
        inline Fields sanitised(Fields f)
        {
            f.count = f.count < 2 ? uint8_t(2) : f.count > maxPoints ? uint8_t(maxPoints) : f.count;
            f.mode = f.mode >= modeCount ? uint8_t(modeCount - 1) : f.mode;
            const uint8_t last = uint8_t(f.count - 1);
            f.loopStart = f.loopStart > last ? last : f.loopStart;
            f.loopEnd = f.loopEnd > last ? last : f.loopEnd;
            f.sustain = f.sustain > f.count ? f.count : f.sustain;
            f.points[0].time = 0;
            for(size_t i = 0; i < maxPoints; ++i)
            {
                Point& p = f.points[i];
                if(p.time > timeMax) p.time = uint16_t(timeMax);
                if(p.level < -levelMax) p.level = int8_t(-levelMax);
                if(p.level > levelMax) p.level = int8_t(levelMax);
                if(p.curve < curveMin) p.curve = int8_t(curveMin);
                if(p.curve > curveMax) p.curve = int8_t(curveMax);
                if(i > 0 && p.time < f.points[i - 1].time) p.time = f.points[i - 1].time;
            }
            return f;
        }
        // time 13 bits | level + 127 (8 bits) | curve + 64 (7 bits).
        inline int32_t pack(const Point& p) { return int32_t(p.time) | (int32_t(p.level + 127) << 13) | (int32_t(p.curve + 64) << 21); }
        inline Point unpack(const int32_t v)
        {
            Point p;
            p.time = uint16_t(v & 0x1fff); p.level = int8_t(((v >> 13) & 0xff) - 127); p.curve = int8_t(((v >> 21) & 0x7f) - 64);
            return p;
        }
        // Writes the fields into a slot's params (the sync flag and the retrig mode are Slot::sync / Slot::retrig, the owner sets them).
        inline void apply(int32_t* p, const Fields& raw)
        {
            const Fields f = sanitised(raw);
            p[count] = f.count; p[mode] = f.mode; p[loopStart] = f.loopStart; p[loopEnd] = f.loopEnd; p[sustain] = f.sustain;
            for(size_t i = 0; i < maxPoints; ++i) p[pointBase + i] = pack(f.points[i]);
        }
        // The three header words packed into one number (the parameter the core projects: count 5 bits, mode 2, loop start 5, loop end 5, sustain 5) and back.
        inline int32_t packHeader(const Fields& f)
        {
            return int32_t(f.count) | (int32_t(f.mode) << 5) | (int32_t(f.loopStart) << 7) | (int32_t(f.loopEnd) << 12) | (int32_t(f.sustain) << 17);
        }
        inline void unpackHeader(const int32_t v, Fields& f)
        {
            f.count = uint8_t(v & 31); f.mode = uint8_t((v >> 5) & 3); f.loopStart = uint8_t((v >> 7) & 31); f.loopEnd = uint8_t((v >> 12) & 31); f.sustain = uint8_t((v >> 17) & 31);
        }

        enum Stage : uint8_t { Idle, Running };
        constexpr uint32_t gateOpen = 0xffffffffu;
        struct State
        {
            uint8_t stage = Idle;
            bool pending = false;
            bool released = false;    // LoopSustain: the gate ended, the loop no longer wraps
            int8_t dir = 1;           // PingPong: +1 forward, -1 backward
            bool patternPending = false;   // Pattern: the sequencer's pattern started, the next control tick restarts
            bool noteGated = false;   // the owner has a note off (an MM track): the gate lasts until release()
            bool relPending = false;  // a note off arrived before the trig was serviced
            uint32_t pos = 0;         // frames on the timeline
            uint32_t elapsed = 0;     // frames since the trig (the gate clock)
            uint32_t gateEnd = 0xffffffffu;   // noteGated: frames since the trig at which the note ended (gateOpen while held)
            int32_t level = 0;        // Q14, signed
            uint32_t tempo = 120u * 24u;
            uint32_t end = 0;         // frames at the last point of the timeline, as of the last build (the snapshot's phase word divides by it: K8)
            int32_t out[2] = {0, 0};
        };

        struct Timeline
        {
            uint32_t t[maxPoints]{};   // frames of each point
            int32_t l[maxPoints]{};    // Q14 level
            int32_t c[maxPoints]{};    // curve of the segment ending at the point
            int n = 2;
        };
        inline uint32_t pointFrames(const int32_t time, const bool synced, const uint32_t tempo)
        {
            uint64_t f;
            if(synced) f = (uint64_t(time) * envelope::framesPerBeatNumerator) / (uint64_t(tempo ? tempo : 1) * ticksPerBeat);
            else f = (uint64_t(time) * internalRate) / 1000u;
            return f > capFrames ? capFrames : uint32_t(f);
        }
        inline int32_t levelQ14(const int32_t level) { return (level * envelope::unit) / 127; }
        inline void build(Timeline& tl, const int32_t* p, const bool synced, const uint32_t tempo)
        {
            int n = int(p[count]);
            n = n < 2 ? 2 : n > int(maxPoints) ? int(maxPoints) : n;
            tl.n = n;
            for(int i = 0; i < n; ++i)
            {
                const Point pt = unpack(p[pointBase + size_t(i)]);
                uint32_t f = i == 0 ? 0u : pointFrames(pt.time, synced, tempo);
                if(i > 0 && f < tl.t[i - 1]) f = tl.t[i - 1];
                tl.t[i] = f; tl.l[i] = levelQ14(pt.level); tl.c[i] = pt.curve;
            }
        }
        // The level at a position on the timeline.
        inline int32_t levelAt(const Timeline& tl, const uint32_t pos)
        {
            if(pos >= tl.t[tl.n - 1]) return tl.l[tl.n - 1];
            for(int i = 1; i < tl.n; ++i)
                if(pos < tl.t[i])
                {
                    const uint32_t a = tl.t[i - 1], len = tl.t[i] - a;
                    const int32_t t = int32_t((uint64_t(pos - a) * envelope::unit) / len);
                    return tl.l[i - 1] + int32_t((int64_t(tl.l[i] - tl.l[i - 1]) * envelope::bend(t, tl.c[i])) >> 14);
                }
            return tl.l[tl.n - 1];
        }

        inline int32_t clampIdx(const int32_t v, const int n) { return v < 0 ? 0 : v >= n ? n - 1 : v; }
        // The loop region in frames; length 0 when it is empty.
        inline void loopRegion(const Timeline& tl, const int32_t* p, uint32_t& ls, uint32_t& le)
        {
            int a = clampIdx(p[loopStart], tl.n), b = clampIdx(p[loopEnd], tl.n);
            if(b <= a) { a = 0; b = tl.n - 1; }
            ls = tl.t[a]; le = tl.t[b];
        }
        inline uint32_t gateFrames(const State& st, const Timeline& tl, const int32_t* p, const uint32_t tempo)
        {
            if(st.noteGated) return st.gateEnd;
            const uint64_t step = envelope::framesPerBeatNumerator / (uint64_t(tempo ? tempo : 1) * 4u);   // one 16th
            uint32_t at = 0;
            const uint8_t m = uint8_t(p[mode]);
            if(m == OneShot && p[sustain] > 0) at = tl.t[clampIdx(p[sustain] - 1, tl.n)];
            else if(m == LoopSustain) { uint32_t ls, le; loopRegion(tl, p, ls, le); at = le + (le - ls); }   // the loop plays at least once more after its first pass
            return uint32_t(step > at ? step : at);
        }

        inline void reset(State& st) { st = State{}; }
        // The note off of a note-gated MSEG (an MM track). Ignored without note gating.
        inline void noteOff(State& st)
        {
            if(!st.noteGated) return;
            if(st.pending) st.relPending = true;
            else if(st.stage == Running && st.gateEnd == gateOpen) st.gateEnd = st.elapsed;
        }
        inline void publish(State& st)
        {
            const int32_t v = st.level < -envelope::unit ? -envelope::unit : st.level > envelope::unit ? envelope::unit : st.level;
            st.out[0] = st.out[1] = v;
        }
        inline void begin(State& st, const int32_t* p, const bool synced)
        {
            Timeline tl; build(tl, p, synced, st.tempo);
            st.end = tl.t[tl.n - 1];
            st.pos = 0; st.elapsed = 0; st.dir = 1; st.released = false; st.stage = Running;
            st.gateEnd = st.noteGated && !st.relPending ? gateOpen : 0u; st.relPending = false;
            st.level = levelAt(tl, 0);
        }
        inline void service(State& st, const uint8_t retrig, const bool synced, const int32_t* p)
        {
            if(st.pending)
            {
                st.pending = false;
                const bool running = st.stage == Running;
                if(retrig == RestartPattern) {}   // follows the pattern start, not the notes
                else if(retrig == RestartHold) { if(!running) begin(st, p, synced); }
                else begin(st, p, synced);
            }
            publish(st);
        }

        // Moves the position along the timeline by `tickFrames`: folds it into the loop (Loop, LoopSustain before the release), bounces it (PingPong), holds a sustain point.
        inline void advance(State& st, const uint8_t retrig, const bool synced, const int32_t* p, const uint32_t tempoScalar, const uint32_t tickFrames)
        {
            st.tempo = tempoScalar;
            if(st.patternPending)
            {
                st.patternPending = false;
                if(retrig == RestartPattern) begin(st, p, synced);
            }
            if(st.stage != Running) return;
            Timeline tl; build(tl, p, synced, tempoScalar);
            const uint32_t end = tl.t[tl.n - 1];
            st.end = end;
            st.elapsed += tickFrames;
            const uint8_t m = uint8_t(p[mode]);
            uint32_t ls = 0, le = 0;
            if(m != OneShot) loopRegion(tl, p, ls, le);
            const uint32_t len = le - ls;
            if(m == LoopSustain && !st.released && st.elapsed >= gateFrames(st, tl, p, tempoScalar)) st.released = true;
            if(m == PingPong && len > 0)
            {
                // Before the loop a plain forward run; once in it the position is a phase u on the 2 len cycle (0 .. len forward, len .. 2 len back).
                uint64_t u;
                bool inLoop = true;
                if(st.pos < ls) { st.pos += tickFrames; inLoop = st.pos >= ls; u = inLoop ? uint64_t(st.pos - ls) : 0u; }
                else u = (st.dir > 0 ? uint64_t(st.pos - ls) : 2ull * len - uint64_t(st.pos - ls)) + tickFrames;
                if(inLoop)
                {
                    u %= 2ull * len;
                    st.pos = ls + uint32_t(u < len ? u : 2ull * len - u);
                    st.dir = u < len ? int8_t(1) : int8_t(-1);
                }
            }
            else
            {
                st.pos += tickFrames;
                if((m == Loop || m == PingPong || (m == LoopSustain && !st.released)) && st.pos >= le)
                {
                    if(len > 0) st.pos = ls + (st.pos - ls) % len;
                    else st.pos = le;
                }
                else if(m == OneShot && p[sustain] > 0)
                {
                    const uint32_t at = tl.t[clampIdx(p[sustain] - 1, tl.n)];
                    if(st.pos > at && st.elapsed < gateFrames(st, tl, p, tempoScalar)) st.pos = at;
                }
            }
            if(m == OneShot || m == LoopSustain)
                if(st.pos >= end && !(m == LoopSustain && !st.released)) { st.pos = end; st.stage = Idle; }
            st.level = levelAt(tl, st.pos);
        }

        inline void tick(State& st, const uint8_t retrig, const bool synced, const int32_t* p, const uint32_t tempoScalar, const uint32_t tickFrames)
        {
            advance(st, retrig, synced, p, tempoScalar, tickFrames);
            publish(st);
        }
    }
}
