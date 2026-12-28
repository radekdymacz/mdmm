#pragma once

#include <cstddef>
#include <cstdint>

namespace fna::mod
{
    // Envelope (docs/MODULAR-CHAIN.md section 9, milestone E1): an AHDSR that a trig starts. FNA design, not an MD/MM model. One small integer state
    // advanced on the control lattice (every 384 internal frames); the level is Q14 (0..16384, the unipolar output of the slot, both outputs equal).
    // Deterministic by construction: segment lengths are whole frames (a 128-entry millisecond table, no std:: transcendental), the curve is a closed
    // quadratic in integer Q14, so Linux, macOS and WASM render the same words. No allocation, no locks, no I/O.
    //
    // Stages: Attack (start level -> peak), Hold (peak), Decay (peak -> sustain level), Sustain (held to the end of the gate), Release (level at the
    // gate's end -> 0). level = start + (end - start) x bend(t) for a moving segment, t = position / length; bend(t) = t + c x t x (1 - t) with
    // c = curve / 64 (-1 exp, 0 linear, +1 log). An MD trig has no note off, so the gate is the step: max(one 16th at the tempo, attack + hold + decay),
    // counted from the trig (the stages are always heard; a longer step sustains). A trig that arrives while the envelope sounds acts by `retrig`:
    // Trig (0) restarts the attack from the present level, Legato (1) keeps the level and the stage and renews the gate (a trig during release starts
    // an attack from the present level), Hold (2) is ignored while the envelope sounds. The peak is scaled by the trig velocity: peak = 1 - vel x
    // (1 - velocity / 127) / 127 (vel 0 = no scaling).
    //
    // Params in Slot::p (owner-filled): attack, hold, decay, sustain, release, vel are knobs 0..127; curve is -64..63; p[velocity] is the velocity of
    // the newest trig (0..127, 127 when the owner has none). Slot::retrig is the restart mode.
    namespace envelope
    {
        constexpr size_t attack = 1, hold = 2, decay = 3, sustain = 4, release = 5, curve = 6, velAmount = 7, velocity = 8;
        enum Retrig : uint8_t { RestartTrig, RestartLegato, RestartHold, retrigCount };
        constexpr int curveMin = -64, curveMax = 63;
        constexpr int32_t unit = 16384;
        constexpr uint32_t internalRate = 44100;                 // the control lattice runs at the engine's internal clock
        constexpr uint32_t framesPerBeatNumerator = 63504000;    // frames per quarter note = 63504000 / T (T = BPM * 24)
        // The settings of the type as the owners store them (knobs 0..127, curve -64..63).
        struct Fields
        {
            uint8_t attack = 0, hold = 0, decay = 50, sustain = 80, release = 60, vel = 0;
            int8_t curve = 0;
            bool operator==(const Fields& o) const { return attack == o.attack && hold == o.hold && decay == o.decay && sustain == o.sustain && release == o.release && vel == o.vel && curve == o.curve; }
            bool operator!=(const Fields& o) const { return !(*this == o); }
        };
        // Writes the fields into a slot's params (the restart mode is Slot::retrig, the owner sets it).
        inline void apply(int32_t* p, const Fields& f)
        {
            p[attack] = f.attack; p[hold] = f.hold; p[decay] = f.decay; p[sustain] = f.sustain; p[release] = f.release; p[curve] = f.curve; p[velAmount] = f.vel;
        }
        enum Stage : uint8_t { Idle, Attack, HoldStage, Decay, Sustain, Release };

        // Knob 0..127 -> milliseconds: 0 at 0, then 8000^((k - 1) / 126) rounded (1 ms .. 8 s, exponential).
        inline uint32_t milliseconds(const int32_t knob)
        {
            static constexpr uint16_t table[128] = {
                0, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 6, 6, 6, 7, 7, 8, 8,
                9, 10, 11, 11, 12, 13, 14, 15, 16, 17, 19, 20, 21, 23, 25, 27, 29, 31, 33, 35, 38, 41, 44, 47, 51, 54, 58, 63, 67, 72, 78, 83,
                89, 96, 103, 111, 119, 128, 137, 147, 158, 170, 183, 196, 211, 226, 243, 261, 280, 301, 323, 347, 372, 400, 430, 461, 495, 532, 571, 614, 659, 708, 760, 816,
                877, 941, 1011, 1086, 1166, 1252, 1345, 1444, 1551, 1666, 1789, 1921, 2063, 2216, 2379, 2555, 2744, 2947, 3165, 3399, 3650, 3920, 4210, 4521, 4856, 5215, 5600, 6014, 6459, 6936, 7449, 8000};
            return table[knob < 0 ? 0 : knob > 127 ? 127 : knob];
        }
        inline uint32_t framesOf(const int32_t knob) { return uint32_t((uint64_t(milliseconds(knob)) * internalRate) / 1000u); }

        // bend(t): t in 0..unit, c in -64..63; result 0..unit (monotone for |c| <= 64).
        inline int32_t bend(const int32_t t, const int32_t c)
        {
            const int32_t cc = c < curveMin ? curveMin : c > curveMax ? curveMax : c;
            const int32_t parabola = int32_t((int64_t(t) * (unit - t)) >> 14);   // t (1 - t), Q14
            return t + int32_t((int64_t(cc) * parabola) >> 6);
        }

        struct State
        {
            uint8_t stage = Idle;
            bool pending = false;
            uint32_t pos = 0;          // frames into the present stage
            uint32_t elapsed = 0;      // frames since the trig (the gate clock)
            uint32_t gate = 0;         // frames the gate lasts (gateOpen while a note holds it)
            bool noteGated = false;    // the owner has a note off (an MM track): the gate lasts until release(), not a computed length
            bool relPending = false;   // a note off arrived before the trig was serviced
            int32_t level = 0;         // Q14
            int32_t from = 0;          // level at the start of the present moving segment
            int32_t peak = unit;       // Q14, set at the trig from the velocity
            uint32_t tempo = 120u * 24u;
            int32_t out[2] = {0, 0};
        };

        inline int32_t clampKnob(const int32_t v) { return v < 0 ? 0 : v > 127 ? 127 : v; }
        inline int32_t sustainLevel(const State& st, const int32_t* p) { return int32_t((int64_t(st.peak) * clampKnob(p[sustain])) / 127); }

        constexpr uint32_t gateOpen = 0xffffffffu;   // a note-gated envelope's gate before its note off
        inline void reset(State& st) { st = State{}; }
        // The note off of a note-gated envelope (an MM track): the gate ends now, Sustain falls into Release (the A, H and D stages are always heard). Ignored without note gating.
        inline void noteOff(State& st)
        {
            if(!st.noteGated) return;
            if(st.pending) st.relPending = true;
            else if(st.stage != Idle && st.gate == gateOpen) st.gate = st.elapsed;
        }

        inline void publish(State& st)
        {
            const int32_t v = st.level < 0 ? 0 : st.level > unit ? unit : st.level;
            st.out[0] = st.out[1] = v;
        }

        inline void begin(State& st, const int32_t* p)
        {
            const int32_t v = clampKnob(p[velocity]), amount = clampKnob(p[velAmount]);
            st.peak = unit - int32_t((int64_t(amount) * (127 - v) * unit) / (127 * 127));
            st.from = st.level;
            st.pos = 0; st.elapsed = 0;
            const uint64_t step = framesPerBeatNumerator / (uint64_t(st.tempo ? st.tempo : 1) * 4u);   // one 16th
            const uint64_t adr = uint64_t(framesOf(p[attack])) + framesOf(p[hold]) + framesOf(p[decay]);
            if(st.noteGated) { st.gate = st.relPending ? 0u : gateOpen; st.relPending = false; }
            else st.gate = uint32_t(step > adr ? step : adr);
            st.stage = Attack;
        }

        // Trigger service (no time passes): a pending trig acts by the restart mode; the outputs are published.
        inline void service(State& st, const uint8_t retrig, const int32_t* p)
        {
            if(st.pending)
            {
                st.pending = false;
                const bool sounding = st.stage != Idle && st.stage != Release;
                if(!sounding) begin(st, p);
                else if(retrig == RestartTrig) begin(st, p);
                else if(retrig == RestartLegato) { st.elapsed = 0; if(st.noteGated) st.gate = gateOpen; }
                // Hold: ignored while sounding
            }
            publish(st);
        }

        // Moves along the stages by `frames` and sets the level; leftover frames carry into the next stage. A zero-length stage is skipped.
        inline void advance(State& st, const uint8_t /*retrig*/, const int32_t* p, const uint32_t tempoScalar, const uint32_t tickFrames)
        {
            st.tempo = tempoScalar;
            if(st.stage == Idle) return;
            uint32_t left = tickFrames;
            st.elapsed += tickFrames;
            const int32_t c = p[curve];
            for(int guard = 0; guard < 8 && left > 0; ++guard)
            {
                if(st.stage == Idle) break;
                if(st.stage == Attack || st.stage == Decay || st.stage == Release)
                {
                    const uint32_t length = framesOf(st.stage == Attack ? p[attack] : st.stage == Decay ? p[decay] : p[release]);
                    const int32_t to = st.stage == Attack ? st.peak : st.stage == Decay ? sustainLevel(st, p) : 0;
                    if(length == 0) { st.level = to; st.stage = st.stage == Attack ? uint8_t(HoldStage) : st.stage == Decay ? uint8_t(Sustain) : uint8_t(Idle); st.pos = 0; st.from = st.level; continue; }
                    const uint32_t room = length - st.pos;
                    if(left < room)
                    {
                        st.pos += left; left = 0;
                        const int32_t t = int32_t((uint64_t(st.pos) * unit) / length);
                        st.level = st.from + int32_t((int64_t(to - st.from) * bend(t, c)) >> 14);
                    }
                    else
                    {
                        left -= room; st.level = to; st.pos = 0; st.from = st.level;
                        st.stage = st.stage == Attack ? uint8_t(HoldStage) : st.stage == Decay ? uint8_t(Sustain) : uint8_t(Idle);
                    }
                }
                else if(st.stage == HoldStage)
                {
                    const uint32_t length = framesOf(p[hold]), room = length > st.pos ? length - st.pos : 0;
                    if(left < room) { st.pos += left; left = 0; }
                    else { left -= room; st.pos = 0; st.stage = Decay; st.from = st.level; }
                }
                else   // Sustain: held to the end of the gate
                {
                    st.level = sustainLevel(st, p);
                    if(st.elapsed >= st.gate) { st.stage = Release; st.pos = 0; st.from = st.level; }
                    else left = 0;
                }
            }
            // The gate ended during Attack / Hold / Decay of a short gate cannot happen (gate >= A + H + D); a Legato renewal pushes it out.
            if(st.stage == Idle) st.level = 0;
        }

        // One tick: advance, then publish.
        inline void tick(State& st, const uint8_t retrig, const int32_t* p, const uint32_t tempoScalar, const uint32_t tickFrames)
        {
            advance(st, retrig, p, tempoScalar, tickFrames);
            publish(st);
        }
    }
}
