#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

#include "fnaAttractor.h"

namespace fna::mod
{
    // Chaos (docs/MODULAR-CHAIN.md section 10): a strange attractor as a modulation source. FNA design, own code. A slot integrates one of ten
    // systems (the attractor core, fnaAttractor.h: Lorenz 1963, Chen, Rossler, Lu, Chua, Sprott, Rikitake, Hindmarsh-Rose, Rabinovich-Fabrikant, Lorenz-84) with a fixed-step RK4 and publishes one coordinate (x, y, z, or the difference of two nearby copies A - B), normalised to
    // -1..1 by the system's fixed extent (data, `Spec`), as the slot's signed Q14 output.
    //
    // Time: the control lattice ticks every `tickFrames` internal frames (44.1 kHz, the engine's own clock, so the host rate never enters). A tick adds
    // rate x tickFrames / 44100 model time units to an accumulator; whole steps of the system's fixed `h` are taken from it (at most maxSteps per tick, so a tick is
    // bounded) and the output interpolates linearly between the last two states. The trajectory therefore depends on the elapsed time only, never on how the ticks
    // split it. Everything is double maths on the control lattice: no audio-rate work, no allocation, no lock, no virtual call; the per-system code is a template
    // chosen once per tick.
    //
    // Guard: after the steps, a non-finite coordinate or one further than 4 x the system's extent from its centre restarts the slot at the start point.
    // Params in Slot::p (owner-filled; index 0 belongs to the Lfo type's speed word): system 0..9, speed 0..127 (exponential, 0.05 .. 20 loops per second),
    // constant 0..127 (the system's tuned constant, 64 = the classic value), source 0..3 (x, y, z, A - B), gap 0..127 (0 = one point; else B starts at A
    // offset by 1e-4 .. 0.1 in x and the two diverge). Slot::retrig: Free (never restarts), Trig (restarts at the start point on each trig), Hold (stands still at
    // the start point until the first trig, then runs; later trigs restart).
    namespace chaos
    {
        constexpr size_t system = 1, speed = 2, constant = 3, source = 4, gap = 5;
        enum Retrig : uint8_t { Free, Trig, Hold, retrigCount };
        constexpr int systemCount = attractor::systemCount, sourceCount = 4;
        constexpr int32_t unit = 16384;
        constexpr double internalRate = 44100.0;
        constexpr int maxSteps = 128;          // per control tick (the slowest-stepping of the ten systems at the top speed needs about 117: Hindmarsh-Rose)
        constexpr double blowUp = 4.0;         // x the extent

        // The settings of the type as the owners store them.
        struct Fields
        {
            uint8_t system = 0, speed = 64, constant = 64, source = 0, gap = 0;
            bool operator==(const Fields& o) const { return system == o.system && speed == o.speed && constant == o.constant && source == o.source && gap == o.gap; }
            bool operator!=(const Fields& o) const { return !(*this == o); }
        };
        inline void apply(int32_t* p, const Fields& f)
        {
            p[chaos::system] = f.system; p[chaos::speed] = f.speed; p[chaos::constant] = f.constant; p[chaos::source] = f.source; p[chaos::gap] = f.gap;
        }
        // The packed word of the project (27 bits): system 4, speed 7, constant 7, source 2, gap 7.
        inline int32_t pack(const Fields& f) { return int32_t(f.system | (f.speed << 4) | (f.constant << 11) | (f.source << 18) | (f.gap << 20)); }
        inline Fields sanitised(Fields f)
        {
            if(f.system >= systemCount) f.system = 0;
            if(f.speed > 127) f.speed = 127;
            if(f.constant > 127) f.constant = 127;
            if(f.source >= sourceCount) f.source = 0;
            if(f.gap > 127) f.gap = 127;
            return f;
        }
        inline Fields unpack(const int32_t w)
        {
            Fields f;
            f.system = uint8_t(w & 15); f.speed = uint8_t((w >> 4) & 127); f.constant = uint8_t((w >> 11) & 127); f.source = uint8_t((w >> 18) & 3); f.gap = uint8_t((w >> 20) & 127);
            return sanitised(f);
        }
        constexpr int32_t defaultPacked = 64 << 4 | 64 << 11;

        // One system as data (the attractor core's table, contract/schema/attractors.json): the classic constants a, b, c; the index of the one the constant knob tunes and its
        // range (knob 0 .. 64 .. 127 = lo .. classic .. hi); the RK4 step h and the model time of one loop around a lobe (the mean time between maxima of z); the start point
        // (on the attractor); the centre and half-extent that map each coordinate to -1..1.
        using Spec = attractor::Spec;
        inline const Spec& spec(const int s) { return attractor::spec(s); }
        // The tuned constant of a knob.
        inline double constantOf(const Spec& sp, const int knob)
        {
            const int k = knob < 0 ? 0 : knob > 127 ? 127 : knob;
            const double classic = sp.base[sp.tuned];
            return k <= 64 ? sp.lo + (classic - sp.lo) * k / 64.0 : classic + (sp.hi - classic) * (k - 64) / 63.0;
        }
        // Loops per second of a speed knob: 0.05 x 400^(k / 127) (1 at 64).
        inline double loopsPerSecond(const int knob) { return 0.05 * std::pow(400.0, (knob < 0 ? 0 : knob > 127 ? 127 : knob) / 127.0); }
        // B's offset in x of a gap knob (1 .. 127): 1e-4 .. 0.1.
        inline double gapOffset(const int knob) { return knob <= 0 ? 0.0 : 1e-4 * std::pow(1000.0, (knob > 127 ? 126 : knob - 1) / 126.0); }

        struct State
        {
            bool pending = false, started = false;
            int8_t sys = -1;                          // the system the state runs; -1 = not yet placed
            int16_t rateKnob = -1, constKnob = -1, gapKnob = -1;
            double acc = 0.0;                         // model time since the last whole step
            double rate = 1.0;                        // model time units per second
            double eps = 0.0;                         // B's start offset; 0 = no second point
            double c[3] = {10.0, 28.0, 8.0 / 3.0};    // the system's constants as tuned
            double a[3] = {}, pa[3] = {}, b[3] = {}, pb[3] = {};   // A and B now and one step back
            int32_t out[2] = {0, 0};
        };

        inline void seedB(State& st)
        {
            for(int i = 0; i < 3; ++i) st.b[i] = st.pb[i] = st.a[i];
            st.b[0] += st.eps; st.pb[0] += st.eps;
        }
        // Back to the start point of the present system; the constants stay as tuned.
        inline void restart(State& st)
        {
            const Spec& sp = spec(st.sys < 0 ? 0 : st.sys);
            for(int i = 0; i < 3; ++i) st.a[i] = st.pa[i] = sp.start[i];
            seedB(st);
            st.acc = 0.0;
        }
        inline void reset(State& st) { st = State{}; }

        // Takes the settings in (system, caches); a changed system restarts, a changed gap re-seeds B from A.
        inline void configure(State& st, const int32_t* p)
        {
            const int s = p[system] < 0 ? 0 : p[system] >= systemCount ? systemCount - 1 : int(p[system]);
            const Spec& sp = spec(s);
            const int rk = int(p[speed] < 0 ? 0 : p[speed] > 127 ? 127 : p[speed]);
            const int ck = int(p[constant] < 0 ? 0 : p[constant] > 127 ? 127 : p[constant]);
            const int gk = int(p[gap] < 0 ? 0 : p[gap] > 127 ? 127 : p[gap]);
            const bool changedSystem = st.sys != s;
            st.sys = int8_t(s);
            if(changedSystem || ck != st.constKnob)
            {
                for(int i = 0; i < 3; ++i) st.c[i] = sp.base[i];
                st.c[sp.tuned] = constantOf(sp, ck);
                st.constKnob = int16_t(ck);
            }
            if(changedSystem || rk != st.rateKnob) { st.rate = loopsPerSecond(rk) * sp.loop; st.rateKnob = int16_t(rk); }
            if(changedSystem) { st.eps = gapOffset(gk); st.gapKnob = int16_t(gk); restart(st); }
            else if(gk != st.gapKnob) { st.eps = gapOffset(gk); st.gapKnob = int16_t(gk); seedB(st); }
        }

        inline double clampUnit(const double v) { return v < -1.0 ? -1.0 : v > 1.0 ? 1.0 : v; }
        // A's raw coordinates now (between the last two steps).
        inline void position(const State& st, double* out)
        {
            const double h = spec(st.sys < 0 ? 0 : st.sys).h, f = st.acc <= 0.0 ? 0.0 : st.acc >= h ? 1.0 : st.acc / h;
            for(int i = 0; i < 3; ++i) out[i] = st.pa[i] + (st.a[i] - st.pa[i]) * f;
        }
        inline void publish(State& st, const int32_t* p)
        {
            if(st.sys < 0) { st.out[0] = st.out[1] = 0; return; }
            const Spec& sp = spec(st.sys);
            const double h = sp.h, f = st.acc <= 0.0 ? 0.0 : st.acc >= h ? 1.0 : st.acc / h;
            const int src = p[source] < 0 ? 0 : p[source] >= sourceCount ? 0 : int(p[source]);
            double v;
            if(src == 3) v = ((st.pa[0] + (st.a[0] - st.pa[0]) * f) - (st.pb[0] + (st.b[0] - st.pb[0]) * f)) / (2.0 * sp.scale[0]);
            else v = ((st.pa[src] + (st.a[src] - st.pa[src]) * f) - sp.centre[src]) / sp.scale[src];
            st.out[0] = st.out[1] = int32_t(std::lround(clampUnit(v) * unit));
        }
        inline bool sane(const State& st)
        {
            const Spec& sp = spec(st.sys);
            for(int i = 0; i < 3; ++i)
            {
                if(!std::isfinite(st.a[i]) || !std::isfinite(st.b[i])) return false;
                if(std::fabs(st.a[i] - sp.centre[i]) > blowUp * sp.scale[i] || std::fabs(st.b[i] - sp.centre[i]) > blowUp * sp.scale[i]) return false;
            }
            return true;
        }

        // Trigger service (no time passes): a pending trig acts by the restart mode; the output is published.
        inline void service(State& st, const uint8_t retrig, const int32_t* p)
        {
            configure(st, p);
            if(st.pending)
            {
                st.pending = false;
                if(retrig == Trig || retrig == Hold) { restart(st); st.started = true; }
            }
            publish(st, p);
        }

        template <int S> inline void steps(State& st, const double h)
        {
            int n = 0;
            const bool two = st.eps > 0.0;
            while(st.acc >= h && n < maxSteps)
            {
                for(int i = 0; i < 3; ++i) st.pa[i] = st.a[i];
                attractor::rk4<S>(st.a, st.c, h);
                if(two) { for(int i = 0; i < 3; ++i) st.pb[i] = st.b[i]; attractor::rk4<S>(st.b, st.c, h); }
                st.acc -= h; ++n;
            }
            if(st.acc >= h) st.acc = 0.0;   // more than a tick's worth of steps was due: the surplus is dropped (never reached at the speeds of the knob)
            if(!two) { for(int i = 0; i < 3; ++i) { st.b[i] = st.a[i]; st.pb[i] = st.pa[i]; } }
        }

        // Moves along the trajectory by one control tick.
        inline void advance(State& st, const uint8_t retrig, const int32_t* p, const uint32_t tickFrames)
        {
            configure(st, p);
            if(retrig == Hold && !st.started) return;
            st.acc += st.rate * double(tickFrames) / internalRate;
            const double h = spec(st.sys).h;
            attractor::dispatch(st.sys, [&](auto sys) { steps<decltype(sys)::value>(st, h); return 0; });
            if(!sane(st)) { restart(st); }
        }
        // One tick: advance, then publish.
        inline void tick(State& st, const uint8_t retrig, const int32_t* p, const uint32_t tickFrames)
        {
            advance(st, retrig, p, tickFrames);
            publish(st, p);
        }
    }
}
