#pragma once

// FNA extension effects (docs/MIXER.md (Extra effects for 1.0)). Original FNA designs: none of this is recovered Machinedrum
// behaviour and none of it may be described as such. Everything here is plain by intent (linear interpolation,
// no oversampling, one-pole smoothing), allocation-free after construction, and a bit-exact bypass when off.
//
// Position in the signal flow (live recovered mode):
//   track chain -> [Punch] -> [Duck] -> mixer -> (+ AUX tap) ... returns/master -> [Stereo slot, fnaMixStereo.h] -> host resampler -> [Limiter]
// Per-track Punch and Duck, the AUX modulation bus and the Stereo slot run at the internal 44,100 Hz grid; the Limiter runs at
// the host rate.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace fna::fx
{
    // ---- Feature mask (edition gating) ---------------------------------------------------------------------
    enum Feature : uint32_t
    {
        FeatureLimiter = 1u << 0,
        FeatureWidth = 1u << 1,
        FeaturePunch = 1u << 2,
        FeatureDuck = 1u << 3,   // retired 2026-10-24 with the per-track Duck (the Duck insert, fnaMixDuck.h, replaces it); the bit stays so the mask keeps its meaning
        FeatureAux = 1u << 4,
        FeatureAll = 0x1fu,
        FeatureWeb = FeatureLimiter | FeatureWidth   // the 8-track browser edition: safety and output only
    };

    constexpr float knob(float value) { return std::isfinite(value) ? std::round(std::clamp(value, 0.0f, 127.0f)) : 0.0f; }

    // ---- Per-track parameters --------------------------------------------------------------------------------
    // Knobs are integers 0..127 like every other track parameter. (The per-track Duck is gone: ducking is the Duck insert, fnaMixDuck.h.)
    struct TrackFx
    {
        static constexpr size_t insertKnobs = 8;      // Punch uses 5 (ATK SUS SPD CLIP MIX); three are spare for later insert types
        uint8_t insertType = 0;                       // 0 = off, 1 = Punch
        std::array<float, insertKnobs> insert{64, 64, 64, 0, 127, 0, 0, 0};
        float auxSend = 0;
        bool operator==(const TrackFx& o) const { return insertType == o.insertType && insert == o.insert && auxSend == o.auxSend; }
        bool operator!=(const TrackFx& o) const { return !(*this == o); }
        bool punchOn() const { return insertType == 1; }
        bool auxOn() const { return auxSend > 0; }
        bool anyOn() const { return punchOn() || auxOn(); }
    };
    constexpr size_t punchKnobCount = 5;

    // The features a track's parameters may use under a mask (the rest read as off). Exact when the mask is full.
    inline TrackFx gated(TrackFx fx, uint32_t mask)
    {
        if(!(mask & FeaturePunch)) fx.insertType = 0;
        if(!(mask & FeatureAux)) fx.auxSend = 0;
        return fx;
    }

    // A state value after a block: false when it is not finite (the node must be reset), otherwise a tiny value is flushed to zero.
    // WebAssembly has no flush-to-zero mode, so a decaying tail would otherwise run in subnormals (review M7).
    inline bool settleState(float& value)
    {
        if(!std::isfinite(value)) return false;
        if(std::fabs(value) < 1e-30f) value = 0;
        return true;
    }

    // ---- Punch: transient shaper insert ------------------------------------------------------------------------
    // Differential envelope: a fast and a slow rectified one-pole follower; r = (fast - slow) / (fast + slow) is level
    // independent, positive on the way up (attack) and negative on the way down (sustain). Mono, no look-ahead.
    struct PunchPlan
    {
        float attackGain = 0, sustainGain = 0;   // gain per unit of r (linear, +3 / -0.9 at the ends of the knob)
        float fastCoef = 0, slowCoef = 0, gainCoef = 0;
        float ceiling = 0, knee = 0;             // soft ceiling (0 = none)
        float mix = 1;
        static float bipolar(float knobValue) { return std::clamp((knobValue - 64.0f) / 63.0f, -1.0f, 1.0f); }
        static PunchPlan from(const TrackFx& fx, double rate)
        {
            PunchPlan p;
            const float atk = bipolar(fx.insert[0]), sus = bipolar(fx.insert[1]);
            p.attackGain = atk >= 0 ? 3.0f * atk : 0.9f * atk;
            p.sustainGain = sus >= 0 ? 3.0f * sus : 0.9f * sus;
            // SPD 0..127: fast follower 4 ms .. 0.25 ms (a higher knob reads faster); the slow one is 12x slower.
            const double fastSeconds = 0.004 * std::pow(0.0625, double(fx.insert[2]) / 127.0);
            p.fastCoef = float(std::exp(-1.0 / (fastSeconds * rate)));
            p.slowCoef = float(std::exp(-1.0 / (fastSeconds * 12.0 * rate)));
            p.gainCoef = p.fastCoef;
            const float clip = fx.insert[3] / 127.0f;
            if(clip > 0) { p.ceiling = 1.0f - 0.75f * clip; p.knee = 0.6f * p.ceiling; }
            p.mix = fx.insert[4] / 127.0f;
            return p;
        }
    };

    struct PunchState
    {
        float fast = 0, slow = 0, gain = 1;
        void reset() { *this = PunchState{}; }
        // Per block: false when a state is not finite (the caller resets the node); flushes subnormals.
        bool settle() { return settleState(fast) && settleState(slow) && settleState(gain); }
        // At rest: with a silent input block the node may sleep (reset) and output exactly zero.
        bool resting() const { return fast < 1e-12f && slow < 1e-12f; }
        // Gain for this sample's detector level; also advances the followers. The 1e-18 bias keeps every state normal.
        float follow(const PunchPlan& p, float level)
        {
            const float a = level + 1e-18f;
            fast = p.fastCoef * fast + (1.0f - p.fastCoef) * a;
            slow = p.slowCoef * slow + (1.0f - p.slowCoef) * a;
            const float r = (fast - slow) / (fast + slow + 1e-4f);
            const float target = 1.0f + (r >= 0 ? p.attackGain * r : -p.sustainGain * r);
            gain = target + p.gainCoef * (gain - target);
            return gain;
        }
        static float soft(const PunchPlan& p, float y)
        {
            if(p.ceiling <= 0) return y;
            const float a = std::fabs(y);
            if(a <= p.knee) return y;
            const float range = p.ceiling - p.knee;
            const float t = (a - p.knee) / range;
            const float c = p.knee + range * (t / (1.0f + t));
            return y < 0 ? -c : c;
        }
        float process(const PunchPlan& p, float x)
        {
            const float y = soft(p, x * follow(p, std::fabs(x)));
            return x + p.mix * (y - x);
        }
        // Stereo: one detector (the louder channel) so the image does not move.
        void process(const PunchPlan& p, float& l, float& r)
        {
            const float g = follow(p, std::max(std::fabs(l), std::fabs(r)));
            l += p.mix * (soft(p, l * g) - l);
            r += p.mix * (soft(p, r * g) - r);
        }
    };

    // ---- Duck: trigger-keyed sidechain (the Duck insert's envelope, fnaMixDuck.h) ----------------------------------------
    struct DuckPlan
    {
        float depth = 0;       // 0..1
        float releaseCoef = 0; // per sample, envelope decay
        static constexpr float attackCoef = 0.015f;   // about 1.5 ms: the gain falls this fast after a trigger
        // depth and release are knobs 0..127; release 0..127 is 20 ms .. 1 s, exponential.
        static DuckPlan from(const float depth, const float release, const double rate)
        {
            DuckPlan p;
            p.depth = depth / 127.0f;
            const double seconds = 0.02 * std::pow(50.0, double(release) / 127.0);
            p.releaseCoef = float(std::exp(-1.0 / (seconds * rate)));
            return p;
        }
    };

    struct DuckState
    {
        float env = 0, gain = 1;
        void reset() { *this = DuckState{}; }
        bool settle() { return settleState(env) && settleState(gain); }
        // Idle: without a trigger step() returns exactly 1 and changes nothing, so it can be skipped.
        bool idle() const { return env == 0 && gain == 1; }
        float step(const DuckPlan& p, bool trigger, float velocity)
        {
            if(trigger) env = std::clamp(velocity, 0.0f, 1.0f);
            const float target = 1.0f - p.depth * env;
            gain = target < gain ? gain + DuckPlan::attackCoef * (target - gain) : target;
            env *= p.releaseCoef;
            if(env < 1e-6f) env = 0;
            return gain;
        }
    };

    // ---- AUX modulation bus: chorus / flanger / phaser ---------------------------------------------------------
    // One shared stereo bus (a send beside DEL and REV). Engines are independent preallocated states; a change of engine
    // crossfades over 20 ms (equal power) and clears the old engine's state at the end of the fade.
    struct AuxParams
    {
        static constexpr size_t knobs = 8;
        uint8_t engine = 0;   // 0 chorus, 1 flanger, 2 phaser
        // RATE DEPTH FDBK FREQ TONE WIDTH RET (+ one spare)
        std::array<float, knobs> p{40, 64, 40, 64, 100, 100, 100, 0};
        bool operator==(const AuxParams& o) const { return engine == o.engine && p == o.p; }
        bool operator!=(const AuxParams& o) const { return !(*this == o); }
    };
    constexpr size_t auxEngineCount = 3;

    class AuxBus
    {
    public:
        static constexpr size_t block = 32;
        static constexpr size_t lineSize = 2048;       // 46 ms at 44.1 kHz; a power of two
        static constexpr size_t fadeBlocks = 28;       // 28 x 32 = 896 frames = 20.3 ms
        static constexpr size_t tailBlocks = 4096;     // the bus keeps running for about 3 s after the last input
        static constexpr size_t quietBlocks = 64;      // silent returns for this many blocks put the bus to sleep early
        static constexpr size_t flushSlice = 64;       // delay-line samples checked for subnormals per block

        void reset() { *this = AuxBus{}; }
        // Non-finite outputs or states since the last call (the bus was cleared each time); the engine adds them to its counter.
        uint32_t takeFaults() { const auto n = m_faults; m_faults = 0; return n; }
        void setParams(const AuxParams& params) { m_target = params; }
        // Fixes the engine without the 20 ms crossfade (a return kind runs one engine for its whole life). Call before the first block.
        void select(const uint8_t engine) { m_target.engine = m_engine = m_from = std::min<uint8_t>(engine, uint8_t(auxEngineCount - 1)); m_fading = false; }
        const AuxParams& params() const { return m_target; }
        bool active() const { return m_idle < tailBlocks; }

        // One block. inL/inR are the sends of this block; outL/outR receive the wet return (overwritten, finite).
        // Returns false (outputs zero, no state change) while the bus is idle.
        bool process(const float* inL, const float* inR, float* outL, float* outR, bool anyInput, double rate)
        {
            if(anyInput) m_idle = 0;
            else if(m_idle < tailBlocks) ++m_idle;
            if(m_idle >= tailBlocks)
            {
                if(m_dirty) { clearStates(); m_dirty = false; }
                std::fill(outL, outL + block, 0.0f);
                std::fill(outR, outR + block, 0.0f);
                return false;
            }
            m_dirty = true;
            m_rate = rate;
            // A non-finite send would sit in the delay lines and the feedback until it came out: drop it at the door.
            for(size_t i = 0; i < block; ++i)
                if(!std::isfinite(inL[i]) || !std::isfinite(inR[i]))
                {
                    clearStates();
                    std::fill(outL, outL + block, 0.0f);
                    std::fill(outR, outR + block, 0.0f);
                    ++m_faults;
                    m_quiet = 0;
                    return true;
                }
            const Plan plan = makePlan(m_target, rate);
            if(m_target.engine != m_engine && !m_fading)
            {
                // The outgoing engine keeps the settings it was running with; the incoming one starts at its own.
                m_from = m_engine; m_engine = m_target.engine; m_fading = true; m_fade = 0;
                m_planFrom = m_plan; m_plan = m_prevPlan = plan;
            }
            // Block-rate smoothing of the plan toward the target (about 6 ms).
            smooth(plan);
            std::array<float, block> aL, aR, bL, bR;
            if(m_fading)
            {
                runEngine(m_from, inL, inR, aL.data(), aR.data(), m_planFrom, true);
                runEngine(m_engine, inL, inR, bL.data(), bR.data(), m_plan, false);
                const float t = float(m_fade + 1) / float(fadeBlocks);
                const float t0 = float(m_fade) / float(fadeBlocks);
                for(size_t i = 0; i < block; ++i)
                {
                    const float u = t0 + (t - t0) * float(i + 1) / float(block);
                    const float gOld = std::sqrt(1.0f - u), gNew = std::sqrt(u);
                    outL[i] = aL[i] * gOld + bL[i] * gNew;
                    outR[i] = aR[i] * gOld + bR[i] * gNew;
                }
                if(++m_fade >= fadeBlocks) { m_fading = false; clearEngine(m_from); }
            }
            else
            {
                runEngine(m_engine, inL, inR, outL, outR, m_plan, false);
            }
            // Return level.
            for(size_t i = 0; i < block; ++i) { outL[i] *= m_plan.ret; outR[i] *= m_plan.ret; }
            return finishBlock(outL, outR, anyInput);
        }

    private:
        struct Plan
        {
            float rateInc = 0;       // LFO phase increment per frame
            float base = 0;          // delay centre (frames)
            float depth = 0;         // delay swing (frames) / phaser: octaves
            float fb = 0;
            float tone = 0;          // one-pole low-pass coefficient (feedback of the pole)
            float width = 1;
            float ret = 1;
            float phaserCentre = 0;  // Hz
        };
        static constexpr double twoPi = 6.283185307179586476925286766559;

        static Plan makePlan(const AuxParams& a, double rate)
        {
            Plan p;
            const double rateKnob = a.p[0] / 127.0, depthKnob = a.p[1] / 127.0, fbKnob = a.p[2] / 127.0,
                         freqKnob = a.p[3] / 127.0, toneKnob = a.p[4] / 127.0;
            const double hz = 0.05 * std::pow(160.0, rateKnob);        // 0.05 .. 8 Hz
            p.rateInc = float(hz / rate);
            const double ms = rate / 1000.0;
            switch(a.engine)
            {
            case 0:   // chorus: 8 .. 28 ms centre, up to +-6 ms swing, no feedback
                p.base = float((8.0 + 20.0 * freqKnob) * ms);
                p.depth = float(6.0 * depthKnob * ms);
                p.fb = 0;
                break;
            case 1:   // flanger: 0.5 .. 8 ms centre, up to +-3 ms swing, feedback up to 0.85
                p.base = float((0.5 + 7.5 * freqKnob) * ms);
                p.depth = float(std::min(3.0 * depthKnob, 0.9 * (0.5 + 7.5 * freqKnob)) * ms);
                p.fb = float(0.85 * fbKnob);
                break;
            default:  // phaser: 200 Hz .. 3 kHz centre, sweep up to +-2.5 octaves, feedback up to 0.85
                p.phaserCentre = float(200.0 * std::pow(15.0, freqKnob));
                p.depth = float(2.5 * depthKnob);
                p.fb = float(0.85 * fbKnob);
                break;
            }
            const double cutoff = 1200.0 * std::pow(15.0, toneKnob);   // 1.2 kHz .. 18 kHz
            p.tone = float(std::exp(-twoPi * std::min(cutoff, 0.45 * rate) / rate));
            p.width = float(a.p[5] / 100.0);
            p.ret = float(a.p[6] / 100.0);
            return p;
        }

        void smooth(const Plan& target)
        {
            if(!m_primed) { m_plan = target; m_planFrom = target; m_prevPlan = target; m_primed = true; return; }
            m_prevPlan = m_plan;
            const auto toward = [](float& cur, float tgt) { cur += (tgt - cur) * 0.25f; };
            toward(m_plan.rateInc, target.rateInc);
            toward(m_plan.base, target.base);
            toward(m_plan.depth, target.depth);
            toward(m_plan.fb, target.fb);
            toward(m_plan.tone, target.tone);
            toward(m_plan.width, target.width);
            toward(m_plan.ret, target.ret);
            toward(m_plan.phaserCentre, target.phaserCentre);
        }

        static float cubicSine(float phase)
        {
            const float tri = 4.0f * std::fabs(phase - 0.5f) - 1.0f;   // -1 .. 1, a triangle
            return tri * (1.5f - 0.5f * tri * tri);
        }

        struct Line
        {
            std::array<float, lineSize> buf{};
            size_t pos = 0;
            float lp = 0;       // tone state of the wet
            float fbState = 0;  // filtered feedback sample
        };
        struct Phaser
        {
            static constexpr size_t stages = 6;
            std::array<float, stages> z{};
            float fbState = 0, lp = 0;
        };
        struct EngineState
        {
            Line line[2];
            Phaser phaser[2];
            float phase = 0;
        };

        void clearStates()
        {
            for(auto& e : m_state) e = EngineState{};
            m_fading = false;
        }
        void clearEngine(uint8_t engine) { m_state[engine] = EngineState{}; }

        // Per block, after the engines ran (review M2, M7): a non-finite output or state clears the whole bus (a NaN in a feedback loop
        // never leaves by itself), subnormal states are flushed (a slice of the delay lines each block), and a bus that has returned
        // only silence for 64 blocks goes to sleep early instead of running its 3 s tail.
        bool finishBlock(float* outL, float* outR, bool anyInput)
        {
            bool ok = true;
            float peak = 0;
            for(size_t i = 0; i < block; ++i)
            {
                ok = ok && std::isfinite(outL[i]) && std::isfinite(outR[i]);
                peak = std::max(peak, std::max(std::fabs(outL[i]), std::fabs(outR[i])));
            }
            for(uint8_t e = 0; e < auxEngineCount && ok; ++e)
            {
                if(e != m_engine && !(m_fading && e == m_from)) continue;
                auto& st = m_state[e];
                for(int c = 0; c < 2 && ok; ++c)
                {
                    ok = settleState(st.line[c].lp) && settleState(st.line[c].fbState) && settleState(st.phaser[c].fbState) && settleState(st.phaser[c].lp);
                    for(auto& z : st.phaser[c].z) ok = ok && settleState(z);
                    if(e < 2) for(size_t n = 0; n < flushSlice; ++n) { auto& v = st.line[c].buf[(m_flushPos + n) & (lineSize - 1)]; if(std::fabs(v) < 1e-30f) v = 0; }
                }
            }
            m_flushPos = (m_flushPos + flushSlice) & (lineSize - 1);
            if(!ok)
            {
                clearStates();
                std::fill(outL, outL + block, 0.0f);
                std::fill(outR, outR + block, 0.0f);
                ++m_faults;
                m_quiet = 0;
                return true;
            }
            if(!anyInput && peak < 1e-9f) { if(++m_quiet >= quietBlocks) { m_idle = tailBlocks; m_quiet = 0; } }
            else m_quiet = 0;
            return true;
        }

        static float readLine(const Line& l, float delayFrames)
        {
            const float d = std::clamp(delayFrames, 1.0f, float(lineSize - 2));
            const float readPos = float(l.pos) - d;
            const float fl = std::floor(readPos);
            const float frac = readPos - fl;
            const auto i0 = size_t(int(fl) & int(lineSize - 1));
            const auto i1 = (i0 + 1) & (lineSize - 1);
            return l.buf[i0] + frac * (l.buf[i1] - l.buf[i0]);
        }

        void runEngine(uint8_t engine, const float* inL, const float* inR, float* outL, float* outR, const Plan& plan, bool fadingOut)
        {
            auto& st = m_state[engine];
            const float width = plan.width;
            if(engine < 2) // chorus / flanger
            {
                const float base0 = m_prevPlan.base, depth0 = m_prevPlan.depth;
                const float fb = engine == 1 ? plan.fb : 0.0f;
                for(size_t i = 0; i < block; ++i)
                {
                    const float u = float(i + 1) / float(block);
                    const float base = fadingOut ? plan.base : base0 + (plan.base - base0) * u;
                    const float depth = fadingOut ? plan.depth : depth0 + (plan.depth - depth0) * u;
                    st.phase += plan.rateInc;
                    st.phase -= std::floor(st.phase);
                    float pR = st.phase + 0.25f; pR -= std::floor(pR);
                    const float lfo[2] = {cubicSine(st.phase), cubicSine(pR)};
                    const float in[2] = {inL[i], inR[i]};
                    float wet[2];
                    for(int c = 0; c < 2; ++c)
                    {
                        auto& l = st.line[c];
                        const float d = readLine(l, base + depth * lfo[c]);
                        l.lp = d + plan.tone * (l.lp - d);   // tone: one-pole low-pass of the wet
                        l.fbState = l.lp;
                        l.buf[l.pos] = in[c] + fb * l.fbState + 1e-18f;
                        l.pos = (l.pos + 1) & (lineSize - 1);
                        wet[c] = l.lp;
                    }
                    const float mid = 0.5f * (wet[0] + wet[1]), side = 0.5f * (wet[0] - wet[1]) * width;
                    outL[i] = mid + side;
                    outR[i] = mid - side;
                }
            }
            else   // phaser
            {
                // Allpass coefficient from the swept centre at the block edges, interpolated across the block.
                const auto coefficient = [&](float phase, float centreHz, float octaves)
                {
                    const double fc = std::clamp(double(centreHz) * std::exp2(double(octaves) * double(cubicSine(phase))), 20.0, 0.45 * m_rate);
                    const double t = std::tan(3.14159265358979323846 * fc / m_rate);
                    return float((t - 1.0) / (t + 1.0));
                };
                float endPhase = st.phase + plan.rateInc * float(block);
                endPhase -= std::floor(endPhase);
                float endPhaseR = endPhase + 0.25f; endPhaseR -= std::floor(endPhaseR);
                float startPhaseR = st.phase + 0.25f; startPhaseR -= std::floor(startPhaseR);
                const float a0[2] = {coefficient(st.phase, plan.phaserCentre, plan.depth), coefficient(startPhaseR, plan.phaserCentre, plan.depth)};
                const float a1[2] = {coefficient(endPhase, plan.phaserCentre, plan.depth), coefficient(endPhaseR, plan.phaserCentre, plan.depth)};
                for(size_t i = 0; i < block; ++i)
                {
                    const float u = float(i + 1) / float(block);
                    const float in[2] = {inL[i], inR[i]};
                    float wet[2];
                    for(int c = 0; c < 2; ++c)
                    {
                        auto& ph = st.phaser[c];
                        const float a = a0[c] + (a1[c] - a0[c]) * u;
                        float x = in[c] + plan.fb * ph.fbState + 1e-18f;
                        for(size_t s = 0; s < Phaser::stages; ++s)
                        {
                            const float y = a * x + ph.z[s];
                            ph.z[s] = x - a * y;
                            x = y;
                        }
                        ph.fbState = x;
                        const float mixed = 0.5f * (in[c] + x);
                        ph.lp = mixed + plan.tone * (ph.lp - mixed);
                        wet[c] = ph.lp;
                    }
                    const float mid = 0.5f * (wet[0] + wet[1]), side = 0.5f * (wet[0] - wet[1]) * width;
                    outL[i] = mid + side;
                    outR[i] = mid - side;
                }
                st.phase = endPhase;
            }
        }

        AuxParams m_target{};
        Plan m_plan{}, m_planFrom{}, m_prevPlan{};
        bool m_primed = false;
        std::array<EngineState, auxEngineCount> m_state{};
        uint8_t m_engine = 0, m_from = 0;
        bool m_fading = false, m_dirty = false;
        size_t m_fade = 0;
        size_t m_idle = tailBlocks;
        size_t m_quiet = 0, m_flushPos = 0;
        uint32_t m_faults = 0;
        double m_rate = 44100.0;
    };

    // ---- Finish params: the limiter, and the former Width settings (now inputs of the Stereo slot, fnaMixStereo.h) ------------------
    struct FinishParams
    {
        // Limiter (host rate)
        bool limiterOn = false;
        float limiterCeil = 125, limiterRel = 40;     // CEIL 0..127 = -12 .. 0 dBFS, REL 0..127 = 20 .. 400 ms
        // Width (internal rate)
        float width = 100;                            // percent 0..200
        uint8_t bassMono = 0;                         // 0 off, 1 80 Hz, 2 120 Hz, 3 200 Hz
        bool operator==(const FinishParams& o) const
        {
            return limiterOn == o.limiterOn && limiterCeil == o.limiterCeil && limiterRel == o.limiterRel &&
                   width == o.width && bassMono == o.bassMono;
        }
        bool operator!=(const FinishParams& o) const { return !(*this == o); }
        bool widthActive() const { return width != 100.0f || bassMono != 0; }
    };

    // ---- Limiter: look-ahead true-peak limiter at the host rate (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 4 slot 9, M13) ----------------------
    // The look-ahead is a time, `lookAheadSeconds` (64 frames at 44.1 kHz = 1.451 ms), so it is the same in ms at every host rate:
    // configure(rate) sets `latencyFrames()` = round(64 * rate / 44100) (exactly 64 at 44.1 kHz, 70 at 48 kHz, 139 at 96 kHz), clamped
    // to `maxLatencyFrames` (the 384 kHz figure); the buffers are preallocated for that maximum, so nothing allocates. The detector is a 4x true-peak detector (a 12-tap windowed-sinc interpolator
    // per phase, the BS.1770 Annex 2 idea; it only measures, the gain is applied at the host rate), which sees a sample `tpDelay` frames
    // late, so the window of the sliding minimum and the boxcar after it are `window` = latencyFrames() + 1 - tpDelay long and the audio
    // delay stays at `latencyFrames()`: the gain at the delayed sample never exceeds what its inter-sample peak needs. Release is two-stage
    // and automatic: 30 ms for a short reduction, sliding to the REL-set slow time (about 300 ms at the default) while the reduction
    // lasts. Turbo drives the input by +2 dB; the ceiling is fixed at -1 dBTP whatever the knob, the Master ceiling or Turbo say (Radek,
    // 2026-10-28: no Loud / Turbo exception). A hard clamp at the ceiling is the last resort and every sample
    // it touches is counted. Bit-exact pass-through, no delay, while off.
    class Limiter
    {
    public:
        static constexpr size_t latencyFrames44 = 64;                              // the look-ahead at 44.1 kHz, frames
        static constexpr double lookAheadSeconds = double(latencyFrames44) / 44100.0;
        static constexpr size_t tpTaps = 12, tpDelay = 6;
        static constexpr size_t maxLatencyFrames = 557;                           // round(64 * 384000 / 44100): the buffers hold this
        static constexpr size_t maxRing = maxLatencyFrames + 1, maxWindow = maxRing - tpDelay;
        // The look-ahead in host frames at `rate` (exactly latencyFrames44 at 44.1 kHz).
        static size_t latencyFramesAt(double rate)
        {
            const double f = std::isfinite(rate) && rate > 0 ? std::round(lookAheadSeconds * rate) : double(latencyFrames44);
            return size_t(std::clamp(f, double(tpDelay + 1), double(maxLatencyFrames)));
        }
        // The look-ahead (= the latency while on) at the configured rate, host frames.
        size_t latencyFrames() const { return m_lat; }
        static constexpr double turboDriveDb = 2.0;
        // The output ceiling, dBTP: the DA + ANALOG make-up (+20 dB) sits in front of this limiter, so nothing may raise it (CLAUDE.md "Gain staging").
        static constexpr double ceilingDb = -1.0;

        Limiter() { clearState(); designTruePeak(); }
        // ceilDb: NaN takes the CEIL knob (-12 .. 0 dBFS); a number is the ceiling in dBTP. Either is clamped to ceilingDb (-1 dBTP); Turbo adds drive only.
        void configure(const FinishParams& p, double rate, double ceilDb = std::numeric_limits<double>::quiet_NaN(), bool turbo = false)
        {
            const size_t lat = latencyFramesAt(rate);
            if(lat != m_lat) { m_lat = lat; m_ring = lat + 1; m_window = m_ring - tpDelay; clearState(); }
            const double db = std::min(ceilingDb, std::isfinite(ceilDb) ? std::clamp(ceilDb, -12.0, 0.0) : -12.0 + 12.0 * double(p.limiterCeil) / 127.0);
            m_ceil = float(std::pow(10.0, db / 20.0));
            m_drive = turbo ? float(std::pow(10.0, turboDriveDb / 20.0)) : 1.0f;
            const double ms = 20.0 * std::pow(20.0, double(p.limiterRel) / 127.0);   // 20 .. 400 ms
            m_relFast = float(std::exp(-1.0 / (0.030 * rate)));
            m_relSlow = float(std::exp(-1.0 / (std::max(0.030, ms * 5.84 * 0.001) * rate)));
            m_overUp = float(1.0 - std::exp(-1.0 / (0.100 * rate)));
            m_overDown = float(1.0 - std::exp(-1.0 / (0.300 * rate)));
            if(p.limiterOn != m_on) { m_on = p.limiterOn; clearState(); }
        }
        bool on() const { return m_on; }
        // Forget the window and the delay line (an extra output pair's limiter starts clean when the pair comes back into use).
        void reset() { clearState(); }
        // Lowest gain applied in the last call (1 = no reduction), for a meter.
        float lastMinGain() const { return m_minGain; }
        // Samples the last-resort clamp had to touch since the object was made (the one counted clip point).
        uint32_t clips() const { return m_clips; }

        // In place. Switching on restarts the window (the first `latencyFrames()` output frames are silent).
        void process(float* l, float* r, size_t n)
        {
            if(!m_on) { m_minGain = 1; return; }
            float minGain = 1;
            for(size_t i = 0; i < n; ++i)
            {
                const float inL = l[i] * m_drive, inR = r[i] * m_drive;
                const size_t ring = m_ring, window = m_window;
                const size_t w = m_pos, next = (w + 1) % ring;
                const float outL = m_dl[next], outR = m_dr[next];   // written latencyFrames() ago
                m_dl[w] = inL; m_dr[w] = inR;
                // True peak of the sample tpDelay frames ago and the three points after it (4x).
                m_hl[m_hp] = m_hl[m_hp + tpTaps] = inL; m_hr[m_hp] = m_hr[m_hp + tpTaps] = inR;
                const float* hl = &m_hl[m_hp + 1];
                const float* hr = &m_hr[m_hp + 1];
                m_hp = (m_hp + 1) % tpTaps;
                float peak = std::max(std::fabs(hl[tpDelay - 1]), std::fabs(hr[tpDelay - 1]));
                for(size_t k = 0; k < 3; ++k)
                {
                    float yl = 0, yr = 0;
                    for(size_t j = 0; j < tpTaps; ++j) { yl += m_tp[k][j] * hl[j]; yr += m_tp[k][j] * hr[j]; }
                    peak = std::max(peak, std::max(std::fabs(yl), std::fabs(yr)));
                }
                const float req = peak > m_ceil ? m_ceil / peak : 1.0f;
                // sliding minimum of req over the last `window` values (monotonic deque in a ring)
                const size_t t = m_count++;
                while(m_qSize > 0 && m_qVal[(m_qHead + m_qSize - 1) % window] >= req) --m_qSize;
                m_qVal[(m_qHead + m_qSize) % window] = req;
                m_qIdx[(m_qHead + m_qSize) % window] = t;
                ++m_qSize;
                if(m_qIdx[m_qHead] + window <= t) { m_qHead = (m_qHead + 1) % window; --m_qSize; }
                const float windowMin = m_qVal[m_qHead];
                // boxcar of the minimum over the same length
                const size_t bw = m_bpos;
                m_sum += double(windowMin) - double(m_box[bw]);
                m_box[bw] = windowMin;
                m_bpos = (bw + 1) % window;
                if(m_bpos == 0) { double s = 0; for(size_t k = 0; k < window; ++k) s += m_box[k]; m_sum = s; }   // exact again once per window
                const float smoothed = float(m_sum / double(window));
                // two-stage release: the longer the reduction lasts, the slower the gain comes back
                const bool reducing = m_gain < 0.999f;
                m_over += ((reducing ? 1.0f : 0.0f) - m_over) * (reducing ? m_overUp : m_overDown);
                const float rel = m_relFast + m_over * (m_relSlow - m_relFast);
                m_gain = smoothed < m_gain ? smoothed : smoothed + rel * (m_gain - smoothed);
                minGain = std::min(minGain, m_gain);
                const float gl = outL * m_gain, gr = outR * m_gain;
                if(std::fabs(gl) > m_ceil * 1.0000001f || std::fabs(gr) > m_ceil * 1.0000001f) ++m_clips;
                l[i] = std::clamp(gl, -m_ceil, m_ceil);
                r[i] = std::clamp(gr, -m_ceil, m_ceil);
                m_pos = next;
            }
            m_minGain = minGain;
        }

    private:
        // Phase k+1 of 4: the value a quarter step (k+1)/4 after the sample at index tpDelay-1 of a 12-sample window (Kaiser, beta 6).
        void designTruePeak()
        {
            auto bessel0 = [](double x) { double s = 1, term = 1; for(int k = 1; k < 30; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); s += term; } return s; };
            const double pi = 3.14159265358979323846, beta = 6.0, norm = bessel0(beta);
            for(size_t k = 0; k < 3; ++k)
            {
                const double frac = double(k + 1) / 4.0;
                double sum = 0;
                std::array<double, tpTaps> c{};
                for(size_t j = 0; j < tpTaps; ++j)
                {
                    const double x = double(j) - double(tpDelay - 1) - frac;   // distance of tap j from the interpolation point
                    const double sinc = std::fabs(x) < 1e-12 ? 1.0 : std::sin(pi * x) / (pi * x);
                    const double u = x / 6.0;
                    c[j] = sinc * (std::fabs(u) < 1.0 ? bessel0(beta * std::sqrt(1.0 - u * u)) / norm : 0.0);
                    sum += c[j];
                }
                for(size_t j = 0; j < tpTaps; ++j) m_tp[k][j] = float(c[j] / sum);
            }
        }
        void clearState()
        {
            m_dl.fill(0); m_dr.fill(0); m_hl.fill(0); m_hr.fill(0); m_box.fill(1.0f); m_qVal.fill(1.0f); m_qIdx.fill(0);
            m_pos = m_hp = m_qHead = m_qSize = m_count = m_bpos = 0;
            m_sum = double(m_window); m_gain = 1; m_minGain = 1; m_over = 0;
        }
        bool m_on = false;
        float m_ceil = 1, m_drive = 1, m_relFast = 0, m_relSlow = 0, m_overUp = 0, m_overDown = 0, m_over = 0, m_gain = 1, m_minGain = 1;
        size_t m_lat = latencyFrames44, m_ring = latencyFrames44 + 1, m_window = latencyFrames44 + 1 - tpDelay;
        std::array<float, maxRing> m_dl{}, m_dr{};
        std::array<float, 2 * tpTaps> m_hl{}, m_hr{};
        std::array<std::array<float, tpTaps>, 3> m_tp{};
        std::array<float, maxWindow> m_box{}, m_qVal{};
        std::array<size_t, maxWindow> m_qIdx{};
        size_t m_pos = 0, m_hp = 0, m_qHead = 0, m_qSize = 0, m_count = 0, m_bpos = 0;
        uint32_t m_clips = 0;
        double m_sum = 0;
    };

    // ---- Output Trim: attenuation only, after the limiter (M13) ---------------------------------------------------------------
    // -12 .. 0 dB. 0 dB is an exact bypass (no multiply). The gain glides (10 ms), so moving it makes no zipper noise.
    class OutputTrim
    {
    public:
        void setDb(double db, double rate)
        {
            const double d = std::isfinite(db) ? std::clamp(db, -12.0, 0.0) : 0.0;
            m_target = d == 0.0 ? 1.0 : std::pow(10.0, d / 20.0);
            m_coef = 1.0 - std::exp(-1.0 / (0.010 * rate));
        }
        void snap() { m_gain = m_target; }
        bool active() const { return m_target != 1.0 || m_gain != 1.0; }
        float gain() const { return float(m_gain); }
        void process(float* l, float* r, size_t n)
        {
            if(!active()) return;
            for(size_t i = 0; i < n; ++i)
            {
                m_gain += (m_target - m_gain) * m_coef;
                if(m_target == 0.0 ? m_gain < 1e-7 : std::fabs(m_gain - m_target) < 1e-7 * m_target) m_gain = m_target;   // silence snaps to exactly 0 (no denormals)
                const float g = float(m_gain);
                l[i] *= g; r[i] *= g;
            }
        }
    private:
        double m_target = 1.0, m_gain = 1.0, m_coef = 0.0021;
    };

    // ---- Output gain: the product's last gain stage (docs/MIXER.md (OUTPUT and ANALOG)) -------------------------------------------------
    // After the recovered returns and master (the Dynamix words, converted to float), before the host resampler. A step is half a
    // dB: step 0 = -12 dB, step 24 = 0 dB (exact bypass: no multiply, no limiter, no delay), step 72 = +24 dB. While the gain is
    // Order of the output stage: OUTPUT gain -> [analog output model slot] -> safety limiter. The slot is marked in
    // Session::pushLiveOutput; with the model off it must be an exact wire so 0 dB stays bit-exact. Above 0 dB the Session turns its host-rate Limiter on at a -1 dBFS ceiling. The gain is smoothed (20 ms time constant), so
    // moving the knob makes no zipper noise, and it is a plain float multiply: no allocation, no lock.
    constexpr int outputGainSteps = 72;   // the top of the half-dB range: +24 dB
    constexpr int outputGainUnityStep = 24;
    // P7: below the half-dB range, APPENDED so no saved value changes: steps 73..120 are -13 .. -60 dB in 1 dB steps, 121 is silence (the master fader's bottom).
    constexpr int outputGainBelowSteps = 48;
    constexpr int outputGainMuteStep = outputGainSteps + outputGainBelowSteps + 1;
    constexpr int outputGainMaxStep = outputGainMuteStep;   // the largest step value a host or a project may carry
    // THE default of the product: 0 dB (gain staging, 2026-10-25). The mix runs at the MD/MM internal level and the level goes up in ONE place, the DA + ANALOG
    // stage (AnalogOut::daMakeupDb); OUTPUT is the user's fader after the mix and starts at unity. It was -6 dB (ANALOG's +5.8 dB then gave the firmware level) with a
    // +8 dB Master Volume on top. Change it here; the web and plug-in defaults repeat the number (web/fna-project-migrations.mjs fxDefaults, contract capability
    // fx-output-gain, engine/core/fnaHostCommand.cpp) and a test compares them.
    constexpr int outputGainDefaultStep = 24;
    constexpr double outputLimiterCeilDb = Limiter::ceilingDb;   // -1 dBTP, fixed: no Master ceiling option and no Turbo raises it (Radek, 2026-10-28)
    // Silence reads -1000 dB.
    constexpr double outputGainDb(int step)
    { return step <= outputGainSteps ? (double(step) - double(outputGainUnityStep)) * 0.5 : step < outputGainMuteStep ? -12.0 - double(step - outputGainSteps) : -1000.0; }
    inline int clampOutputGainStep(double step)
    { return std::isfinite(step) ? int(std::lround(std::clamp(step, 0.0, double(outputGainMaxStep)))) : outputGainUnityStep; }
    // Finish-limiter CEIL knob (0..127 = -12 .. 0 dBFS) that gives the output ceiling.
    inline float outputLimiterCeilKnob() { return float((outputLimiterCeilDb + 12.0) / 12.0 * 127.0); }

    class OutputGain
    {
    public:
        // The step takes effect with a smooth glide (`snap` takes it at once).
        void setStep(int step)
        {
            m_step = std::clamp(step, 0, outputGainMaxStep);
            m_target = m_step == outputGainUnityStep ? 1.0 : m_step == outputGainMuteStep ? 0.0 : double(float(std::pow(10.0, outputGainDb(m_step) / 20.0)));
        }
        void snap() { m_gain = m_target; }
        int step() const { return m_step; }
        void setRate(double rate) { m_coef = 1.0 - std::exp(-1.0 / (0.020 * rate)); }
        // True while the gain is, or is gliding from, anything but unity.
        bool active() const { return m_target != 1.0 || m_gain != 1.0; }
        // True while the gain is, or is gliding from, above unity: the safety limiter must be on.
        bool needsLimiter() const { return m_target > 1.0 || m_gain > 1.0; }
        // Target above 0 dB (the figure the latency is reported for).
        bool boosting() const { return m_step > outputGainUnityStep && m_step <= outputGainSteps; }
        float gain() const { return float(m_gain); }

        // In place on `n` frames at the grid rate. Exactly nothing at unity.
        void process(float* l, float* r, size_t n)
        {
            if(!active()) return;
            for(size_t i = 0; i < n; ++i)
            {
                m_gain += (m_target - m_gain) * m_coef;   // double: a float state would stall short of the target
                if(std::fabs(m_gain - m_target) < 1e-7 * m_target) m_gain = m_target;
                const float g = float(m_gain);
                l[i] *= g; r[i] *= g;
            }
        }

    private:
        int m_step = outputGainUnityStep;
        double m_target = 1.0, m_gain = 1.0, m_coef = 0.0011;
    };
}
