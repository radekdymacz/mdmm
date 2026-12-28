#pragma once

#include <cstddef>
#include <cstdint>

namespace fna::mod
{
    // XY Animator (docs/MIXER.md (Modulators (spec, 2026-10-29)) section 4.5, milestone M2): a closed parametric shape traced by one phase; the
    // dot's X and Y are the slot's two outputs (signed Q14, +-16384). FNA design, not an MD/MM model. Deterministic
    // by construction: the phase is an unsigned Q32 integer, the tempo lock carries an integer remainder (the extra
    // LFO's method), and every curve is evaluated with IEEE adds and multiplies only (a polynomial sine on the folded
    // quarter wave; no std:: transcendental), so Linux, macOS and WASM render the same words. No allocation, no
    // locks, no I/O; the output is clamped to the unit square before it is quantised.
    //
    // Params in Slot::p: p[speedWord] is the effective speed word the owner read (0..16383, 14-bit, lockable: the
    // slot's own LFOS word), p[shape] the shape index, p[size] 0..127, p[rotation] 0..359 degrees. Slot::sync is the
    // extra LFO's division (0 = free: the speed word maps 0.02..20 Hz, 1..13 = divisions). Slot::retrig is the play
    // mode: 0 Follow (the phase runs through trigs), 1 Retrigger (phase 0 at the track's trig), 2 Freeze (the dot
    // stops where it is; a trig does not move it).
    namespace animator
    {
        constexpr size_t speedWord = 0;   // the same index as lfo::speedWord: the owner fills it per tick
        constexpr size_t shape = 1, size = 2, rotation = 3;
        enum Shape : uint8_t
        {
            Line, Square, Triangle, Circle, Sine, Lissajous12, Lissajous23, Lissajous34,
            Rose2, Rose3, Rose4, Rose5, Rose6, Rose7, Star5, Star6, Star8, Spiral, shapeCount
        };
        enum Play : uint8_t { Follow, Retrigger, Freeze };
        constexpr unsigned sizeMax = 127, rotationMax = 359;
        constexpr uint32_t internalRate = 44100;   // the control lattice runs at the engine's internal clock
        constexpr uint32_t framesPerBeatNumerator = 63504000;   // frames per quarter note = 63504000 / T (T = BPM * 24)

        // Free speed law: knob 0..127 (the speed word >> 7) maps to 0.02..20 Hz, exponential; the low seven bits of the
        // word interpolate between neighbouring entries so a smoothed word moves the rate without steps. Millihertz.
        inline uint32_t milliHertz(const uint32_t speedWord)
        {
            static constexpr uint16_t table[128] = {
                20, 21, 22, 24, 25, 26, 28, 29, 31, 33, 34, 36, 38, 41, 43, 45,
                48, 50, 53, 56, 59, 63, 66, 70, 74, 78, 82, 87, 92, 97, 102, 108,
                114, 120, 127, 134, 142, 150, 158, 167, 176, 186, 196, 207, 219, 231, 244, 258,
                272, 287, 303, 320, 338, 357, 377, 398, 421, 444, 469, 495, 523, 552, 583, 615,
                650, 686, 725, 765, 808, 853, 901, 951, 1004, 1060, 1120, 1182, 1248, 1318, 1392, 1470,
                1552, 1638, 1730, 1827, 1929, 2037, 2150, 2271, 2398, 2532, 2673, 2823, 2980, 3147, 3323, 3509,
                3705, 3912, 4130, 4361, 4605, 4862, 5134, 5421, 5724, 6044, 6382, 6739, 7116, 7513, 7933, 8377,
                8845, 9339, 9862, 10413, 10995, 11609, 12258, 12944, 13667, 14431, 15238, 16089, 16989, 17938, 18941, 20000};
            const uint32_t word = speedWord > 16383u ? 16383u : speedWord;
            const uint32_t k = word >> 7, frac = word & 127u;
            if(k >= 127) return table[127];
            return table[k] + (((uint32_t(table[k + 1]) - table[k]) * frac) >> 7);
        }

        // sin(2 pi u) for u in [0, 1) as a Q32 phase: fold to the first quarter, odd polynomial of sin(pi x / 2) on
        // x in [0, 1] (Taylor to x^9, error under 1e-6). Adds and multiplies only.
        inline double sinPhase(const uint32_t phase)
        {
            const uint32_t quadrant = phase >> 30;
            const uint32_t q = phase & 0x3fffffffu;   // 30-bit position within the quadrant
            double x = double(q) * (1.0 / 1073741824.0);
            if(quadrant & 1u) x = 1.0 - x;
            const double x2 = x * x;
            const double s = x * (1.5707963267948966 + x2 * (-0.6459640975062462 + x2 * (0.07969262624616704 +
                                  x2 * (-0.004681754135318688 + x2 * 0.00016044118478735982))));
            return quadrant & 2u ? -s : s;
        }
        inline double cosPhase(const uint32_t phase) { return sinPhase(phase + 0x40000000u); }

        // Triangle -1..1 over one cycle, starting at -1; the unipolar one starts and ends at 0.
        inline double tri(const double u) { return u < 0.5 ? -1.0 + 4.0 * u : 3.0 - 4.0 * u; }
        inline double hump(const double u) { return u < 0.5 ? 2.0 * u : 2.0 - 2.0 * u; }

        // Walks a closed polygon of `count` vertices (vertex j at radius r[j & 1] and angle 90 deg + j * 360 / count).
        inline void polygon(const double u, const unsigned count, const double outer, const double inner, double& x, double& y)
        {
            const double t = u * double(count);
            unsigned j = unsigned(t);
            if(j >= count) j = count - 1;
            const double f = t - double(j);
            const auto vertex = [&](const unsigned k, double& vx, double& vy)
            {
                const unsigned i = k % count;
                const double r = (i & 1u) ? inner : outer;
                const uint32_t angle = 0x40000000u + uint32_t((uint64_t(i) << 32) / count);
                vx = r * cosPhase(angle); vy = r * sinPhase(angle);
            };
            double ax, ay, bx, by;
            vertex(j, ax, ay); vertex(j + 1, bx, by);
            x = ax + (bx - ax) * f; y = ay + (by - ay) * f;
        }

        // The unit shape at phase: x, y in [-1, 1] (clamped after rotation by the caller).
        inline void shapeAt(const unsigned which, const uint32_t phase, double& x, double& y)
        {
            const double u = double(phase) * (1.0 / 4294967296.0);
            switch(which)
            {
            case Line: x = tri(u); y = 0.0; break;
            case Square:
            {
                // Four sides from (1, -1) counter-clockwise, a quarter cycle each.
                const double t = u * 4.0;
                const unsigned side = t >= 4.0 ? 3u : unsigned(t);
                const double f = t - double(side), g = -1.0 + 2.0 * f;
                switch(side) { case 0: x = 1.0; y = g; break; case 1: x = -g; y = 1.0; break; case 2: x = -1.0; y = -g; break; default: x = g; y = -1.0; break; }
                break;
            }
            case Triangle: polygon(u, 3, 1.0, 1.0, x, y); break;
            case Circle: x = cosPhase(phase); y = sinPhase(phase); break;
            case Sine: x = -1.0 + 2.0 * u; y = sinPhase(phase); break;
            case Lissajous12: x = cosPhase(phase); y = sinPhase(phase * 2u); break;
            case Lissajous23: x = cosPhase(phase * 2u); y = sinPhase(phase * 3u); break;
            case Lissajous34: x = cosPhase(phase * 3u); y = sinPhase(phase * 4u); break;
            case Rose2: case Rose3: case Rose4: case Rose5: case Rose6: case Rose7:
            {
                const uint32_t k = 2u + (which - Rose2);
                const double r = cosPhase(phase * k);
                x = r * cosPhase(phase); y = r * sinPhase(phase);
                break;
            }
            case Star5: polygon(u, 10, 1.0, 0.381966, x, y); break;    // the regular pentagram's inner radius
            case Star6: polygon(u, 12, 1.0, 0.577350, x, y); break;    // hexagram
            case Star8: polygon(u, 16, 1.0, 0.414214, x, y); break;    // octagram {8/3}
            case Spiral:
            {
                // Out and back over three turns: r grows to 1 over the first half and shrinks over the second.
                const double r = hump(u);
                x = r * cosPhase(phase * 3u); y = r * sinPhase(phase * 3u);
                break;
            }
            default: x = y = 0.0; break;
            }
        }

        struct State
        {
            uint32_t phase = 0;
            uint64_t acc = 0;         // tempo lock remainder (frames * T * num, modulo the division's denominator)
            int32_t out[2] = {0, 0};
            bool pending = false;
            uint32_t guardResets = 0; // debug counter: NaN guard fired (never audible)
        };

        inline int32_t quantise(double v)
        {
            if(v > 1.0) v = 1.0;
            if(v < -1.0) v = -1.0;
            const double q = v * 16384.0;
            return int32_t(q >= 0.0 ? q + 0.5 : q - 0.5);
        }

        // Evaluate the outputs at the current phase: shape, size, rotation, clamp to the unit square, Q14.
        inline void evaluate(State& st, const int32_t* p)
        {
            const unsigned which = p[shape] < 0 || p[shape] >= int32_t(shapeCount) ? unsigned(Circle) : unsigned(p[shape]);
            const int32_t sz = p[size] < 0 ? 0 : p[size] > int32_t(sizeMax) ? int32_t(sizeMax) : p[size];
            const int32_t rot = p[rotation] < 0 ? 0 : p[rotation] > int32_t(rotationMax) ? int32_t(rotationMax) : p[rotation];
            double x, y;
            shapeAt(which, st.phase, x, y);
            const double scale = double(sz) * (1.0 / 127.0);
            x *= scale; y *= scale;
            if(rot != 0)
            {
                const uint32_t angle = uint32_t((uint64_t(rot) << 32) / 360u);
                const double c = cosPhase(angle), s = sinPhase(angle);
                const double rx = x * c - y * s, ry = x * s + y * c;
                x = rx; y = ry;
            }
            if(!(x == x) || !(y == y)) { st = State{}; ++st.guardResets; x = y = 0.0; }   // NaN guard: boot state, counted
            st.out[0] = quantise(x);
            st.out[1] = quantise(y);
        }

        inline void reset(State& st) { st = State{}; }

        // Trigger service (no time passes): Retrigger restarts the phase; Follow and Freeze keep it.
        inline void service(State& st, const uint8_t play, const int32_t* p)
        {
            if(st.pending && play == Retrigger) { st.phase = 0; st.acc = 0; }
            st.pending = false;
            evaluate(st, p);
        }

        // The time part of a tick: advance the phase by tickFrames internal frames (free from the speed word, or
        // tempo-locked with an exact integer remainder) unless frozen. Integer only, cheap: a slot at depth 0 runs just
        // this, so its phase is the phase of a slot that ran all along.
        inline void advance(State& st, const uint8_t play, const uint8_t sync, const int32_t* p, const uint32_t tempoScalar, const uint32_t tickFrames,
                            const uint32_t divisionNumerator, const uint32_t divisionDenominator)
        {
            if(play == Freeze) return;
            if(sync == 0 || divisionNumerator == 0)
            {
                const uint64_t inc = (uint64_t(milliHertz(uint32_t(p[speedWord] < 0 ? 0 : p[speedWord]))) * tickFrames << 32) / (uint64_t(internalRate) * 1000u);
                st.phase += uint32_t(inc);
            }
            else
            {
                const uint64_t denominator = uint64_t(framesPerBeatNumerator) * divisionDenominator;
                st.acc += (uint64_t(tickFrames) * tempoScalar * divisionNumerator) << 32;
                const uint64_t d = st.acc / denominator;
                st.acc -= d * denominator;
                st.phase += uint32_t(d);
            }
        }

        // One tick: advance, then evaluate the shape at the new phase.
        inline void tick(State& st, const uint8_t play, const uint8_t sync, const int32_t* p, const uint32_t tempoScalar, const uint32_t tickFrames,
                         const uint32_t divisionNumerator, const uint32_t divisionDenominator)
        {
            advance(st, play, sync, p, tempoScalar, tickFrames, divisionNumerator, divisionDenominator);
            evaluate(st, p);
        }
    }
}
