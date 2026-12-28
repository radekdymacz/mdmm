#pragma once
// Mixer processor interface, registry rows and the slot wrapper (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 3, milestone M3).
// A processor works in place on stereo float blocks on the engine's internal grid (44.1 kHz, 32 frames per graph block). The
// wrapper (ProcessorSlot) owns bypass, parallel Mix with the dry path delayed by latency(), and the model swap; a processor never
// does. Allocation happens in prepare()/addModel() only (off the audio path); process() takes no lock, allocates nothing, and uses
// no libm per sample.
#include "fnaInternalLevel.h"
#include "fnaMixDelta.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace fna
{
    struct ParamSpec
    {
        enum Taper : uint8_t { Lin, Log, Db, Step };
        uint16_t id;
        const char* name;
        float min, max, def;
        float smoothMs;
        Taper taper;
    };

    enum class KindRole : uint8_t { Return, Insert, Master };

    namespace mix
    {
        // The rest floor at the mix level (Engine::restFloor, -120 dBFS on the word scale, x wordToMix; fnaEngineRender.cpp asserts it): a track insert chain whose
        // output stays under it for the rest hold and that holds no pending sound lets its track rest (RC 2026-11-02, insert-tails; CLAUDE.md "Rest below hearing").
        inline constexpr float restFloorMix = 1.0e-6f * wordToMix;
    }

    class MixProcessor
    {
    public:
        virtual ~MixProcessor() = default;
        virtual bool prepare(double rate, uint32_t maxBlock) = 0;   // off the audio path: may allocate, sizes every buffer
        virtual void reset() = 0;                                    // RT-safe: clears state (NaN recovery, transport reset)
        virtual void setParam(uint16_t id, float value) = 0;         // RT-safe: sets a target; smoothing inside
        virtual void process(float* l, float* r, uint32_t n) = 0;    // RT: in place, no alloc / lock / libm per sample
        virtual void setTempo(double) {}                             // RT-safe control rate: the session tempo in BPM (only a tempo-synced kind uses it)
        virtual void setBeat(double) {}                              // RT-safe control rate: the song position in beats at the first frame of the next block (only a grid-synced kind, Repeat, uses it)
        virtual uint32_t latency() const { return 0; }
        virtual bool tailActive() const = 0;                         // false = may sleep when the input is silent
        // true = it holds stored sound (a ring, a delay line) that can still come out after its output has been under mix::restFloorMix for the rest hold: a
        // track with it stays awake. Bounded by the processor (it turns false once that memory holds only silence); a level tail does not count, the output
        // level check covers it (MixGraph::trackTail). Default false.
        virtual bool pending() const { return false; }
        virtual float gainReduction() const { return 1.0f; }         // dynamics kinds: min gain of the last block (meter)
        virtual bool neutral() const { return false; }               // true = the setting changes nothing; the wrapper skips it bit-exactly
        virtual bool stereo() const { return false; }                // true = its two channels differ for a mono input, or it works on the side: a track chain with one runs stereo (RC 2026-11-02)
    };

    struct KindSpec
    {
        uint16_t kind;
        const char* name;
        KindRole role;
        uint8_t slot;                  // Master only: which slot this model may fill
        const ParamSpec* params;
        uint8_t paramCount;
        uint32_t maxLatencyFrames;
        std::unique_ptr<MixProcessor> (*make)();   // registry row, called off the audio path only
    };

    namespace mix
    {
        // A value that glides to its target: one pole per call (a call is one graph block). Exact zero at rest.
        struct Glide
        {
            double cur = 0.0, target = 0.0;
            bool step(const double a)   // true while it moved
            {
                if(cur == target) return false;
                cur += (target - cur) * a;
                if(std::fabs(target - cur) < 1e-4) cur = target;
                return true;
            }
            [[nodiscard]] bool settledAtZero() const { return cur == 0.0 && target == 0.0; }
        };

        inline double glideCoefficient(const double rate, const uint32_t n, const double ms = 5.0)
        { return 1.0 - std::exp(-double(n) / (ms * 0.001 * rate)); }

        // The int24 adapter in front of the recovered models (section 3/4): identity up to 0.9, then a smooth knee to the int24 ceiling
        // (C1 continuous, no libm). A sample that enters the knee is counted by the caller. Unity gain: the design's -12/+12 dB trim moves the
        // level the recovered models see and waits for the master model slots.
        inline float int24SoftClip(const float value, uint32_t& counted)
        {
            constexpr float knee = 0.9f, room = 1.0f - knee, ceiling = float(8388607.0 / 8388608.0);
            const float magnitude = std::fabs(value);
            if(magnitude <= knee) return value;
            ++counted;
            const float over = (magnitude - knee) / room;
            const float shaped = std::min(knee + room * (over / (1.0f + over)), ceiling);
            return value < 0 ? -shaped : shaped;
        }
    }

    // A non-finite block stays where it was made (RC 2026-11-02, nan-denormal): one running sum of x * 0 per block (0 for every finite sample, NaN for
    // a NaN or an Inf). On a hit the block becomes silence and the processor is reset (its state may hold the NaN); true = it was hit. Finite audio is
    // not touched. Used by every ProcessorSlot (bus, return, track and master-front inserts) and by the graph for each return's own processor.
    inline bool containNonFinite(MixProcessor& p, float* l, float* r, const uint32_t n)
    {
        float acc = 0.0f;
        for(uint32_t f = 0; f < n; ++f) acc += l[f] * 0.0f + r[f] * 0.0f;
        if(acc == 0.0f) return false;
        std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f);
        p.reset();
        return true;
    }

    // Bypass, Mix and model swap around one or more processors of the same slot. All linear 5 ms ramps (or the given length).
    class ProcessorSlot
    {
    public:
        // Off the audio path. maxBlock bounds one process() call; maxLatency sizes the dry delay line (the largest latency() of any model).
        bool prepare(const double rate, const uint32_t maxBlock, const uint32_t maxLatency)
        {
            if(rate <= 0 || maxBlock == 0) return false;
            m_ramp = uint32_t(std::max(1.0, std::ceil(rate * 0.005)));
            m_maxBlock = maxBlock;
            m_delayLen = maxLatency + 1;
            for(auto& c : m_dry) c.assign(maxBlock, 0.0f);
            for(auto& c : m_alt) c.assign(maxBlock, 0.0f);
            for(auto& c : m_delay) c.assign(m_delayLen, 0.0f);
            m_delayPos = 0;
            m_rate = rate;
            for(auto& m : m_models) if(m && !m->prepare(rate, maxBlock)) return false;
            return true;
        }

        // Off the audio path. The model is prepared here; the first one added is active.
        size_t addModel(std::unique_ptr<MixProcessor> model)
        {
            if(m_rate > 0 && !model->prepare(m_rate, m_maxBlock)) return npos;
            m_models.push_back(std::move(model));
            return m_models.size() - 1;
        }
        static constexpr size_t npos = size_t(-1);
        [[nodiscard]] size_t modelCount() const { return m_models.size(); }
        [[nodiscard]] size_t activeModel() const { return m_active; }
        [[nodiscard]] MixProcessor* model(const size_t i) const { return i < m_models.size() ? m_models[i].get() : nullptr; }

        // Control rate (RT-safe): the session tempo and the song position in beats reach every model of the slot (Repeat; the others ignore them).
        void setClock(const double bpm, const double beats)
        {
            for(auto& m : m_models) if(m) { m->setTempo(bpm); m->setBeat(beats); }
        }

        // M45 Delta listen: while a tap is set, every chunk reports its output minus its latency-aligned input to it. Control rate (RT-safe).
        void setDeltaTap(mix::DeltaTap* tap) { m_tap = tap; }

        // Control rate (RT-safe).
        void setBypass(const bool bypass)
        {
            if(bypass == m_bypass) return;
            m_bypass = bypass;
            if(!bypass && m_models[m_active]) m_models[m_active]->reset();   // it slept: wake clean
            m_bypassTarget = bypass ? 0.0f : 1.0f;
        }
        void setMix(const float mix)
        {
            const float t = std::clamp(mix, 0.0f, 1.0f);
            if(m_sleepAtMixZero && t > 0.0f && m_mix == 0.0f && m_mixTarget == 0.0f && !m_models.empty() && m_models[m_active]) m_models[m_active]->reset();   // it slept: wake clean
            m_mixTarget = t;
        }
        // Opt in: at a settled Mix 0 the model is not run (only the delayed dry path), and it is reset when Mix leaves 0. The master Comp uses it for Off.
        void setSleepAtMixZero(const bool on) { m_sleepAtMixZero = on; }
        // Crossfade to another model: the new one is reset and fades in while the old one fades out.
        bool selectModel(const size_t index)
        {
            if(index >= m_models.size() || index == m_active || m_swapTo != npos) return index == m_active;
            m_models[index]->reset();
            m_swapTo = index;
            m_swapPos = 0;
            return true;
        }
        [[nodiscard]] bool swapping() const { return m_swapTo != npos; }
        // Blocks whose processor output was not finite (NaN / Inf): each one was replaced by silence and that processor reset (RC 2026-11-02, nan-denormal).
        [[nodiscard]] uint32_t nonFiniteCount() const { return m_nonFinite; }
        [[nodiscard]] bool bypassed() const { return m_bypass && m_bypassGain == 0.0f; }
        // A new project (review 2026-10-31, finding 16): the slot as a fresh one, not as the last project left it: switched on, Mix 1, no swap running, the dry delay and every model cleared.
        // RT-safe: no allocation (buffer sizes are unchanged). The chosen model and the settings are the caller's to put back.
        void resetToFresh()
        {
            m_bypass = false; m_bypassGain = m_bypassTarget = 1.0f; m_mix = m_mixTarget = 1.0f; m_swapTo = npos; m_swapPos = 0; m_delayPos = 0;
            for(auto& c : m_dry) std::fill(c.begin(), c.end(), 0.0f);
            for(auto& c : m_alt) std::fill(c.begin(), c.end(), 0.0f);
            for(auto& c : m_delay) std::fill(c.begin(), c.end(), 0.0f);
            for(auto& m : m_models) if(m) m->reset();
        }
        // An export's defined state (RC 2026-11-02, export-graph): the slot keeps its model and settings (on / off, Mix), every ramp is at its target, a swap
        // in flight has finished, the dry delay and every model are cleared. RT-safe: no allocation.
        void clearTails()
        {
            if(m_swapTo != npos) { m_active = m_swapTo; m_swapTo = npos; }
            m_swapPos = 0; m_delayPos = 0;
            m_bypassGain = m_bypassTarget; m_mix = m_mixTarget;
            for(auto& c : m_dry) std::fill(c.begin(), c.end(), 0.0f);
            for(auto& c : m_alt) std::fill(c.begin(), c.end(), 0.0f);
            for(auto& c : m_delay) std::fill(c.begin(), c.end(), 0.0f);
            for(auto& m : m_models) if(m) m->reset();
        }
        // Fully on, Mix 1, no swap running: the active model alone is the signal.
        [[nodiscard]] bool settled() const { return m_swapTo == npos && m_bypassGain == 1.0f && m_bypassTarget == 1.0f && m_mix == 1.0f && m_mixTarget == 1.0f; }

        [[nodiscard]] uint32_t latency() const
        {
            if(bypassed()) return 0;
            return m_models.empty() || !m_models[m_active] ? 0 : m_models[m_active]->latency();
        }
        [[nodiscard]] bool tailActive() const
        {
            if(m_models.empty()) return false;
            if(m_swapTo != npos || m_bypassGain != m_bypassTarget) return true;
            return !bypassed() && m_models[m_active]->tailActive();
        }
        // MixProcessor::pending of the active model (a swap or a bypass ramp is short and audible: the output level covers it).
        [[nodiscard]] bool pending() const
        {
            if(m_models.empty() || bypassed() || !m_models[m_active]) return false;
            return m_models[m_active]->pending();
        }

        // In place. n is split into maxBlock chunks.
        void process(float* l, float* r, uint32_t n)
        {
            while(n)
            {
                const uint32_t c = std::min(n, m_maxBlock);
                chunk(l, r, c);
                l += c; r += c; n -= c;
            }
        }

    private:
        void chunk(float* l, float* r, const uint32_t n)
        {
            if(m_models.empty()) return;
            const bool settledBypass = m_bypass && m_bypassGain == 0.0f && m_swapTo == npos;
            if(settledBypass) { m_delayPos = 0; if(m_tap) m_tap->passthrough(l, r, n); return; }   // the processor sleeps; the dry path is the signal
            auto& A = *m_models[m_active];
            const bool skipNeutral = A.neutral() && m_swapTo == npos && m_mix == 1.0f && m_mixTarget == 1.0f && m_bypassGain == 1.0f && m_bypassTarget == 1.0f;
            if(skipNeutral) { if(m_tap) m_tap->passthrough(l, r, n); return; }   // bit-exact: nothing touched
            const uint32_t lat = std::min(A.latency(), m_delayLen - 1);
            const bool needDry = m_bypassGain != 1.0f || m_bypassTarget != 1.0f || m_mix != 1.0f || m_mixTarget != 1.0f;
            // the dry copy (undelayed) feeds the bypass; the delayed one feeds the parallel Mix
            std::copy(l, l + n, m_dry[0].begin()); std::copy(r, r + n, m_dry[1].begin());
            if(m_swapTo != npos) { std::copy(l, l + n, m_alt[0].begin()); std::copy(r, r + n, m_alt[1].begin()); }
            const bool asleep = m_sleepAtMixZero && m_swapTo == npos && m_mix == 0.0f && m_mixTarget == 0.0f;
            if(!asleep) { A.process(l, r, n); contain(A, l, r, n); }
            const bool swapping = m_swapTo != npos;
            if(swapping) { auto& B = *m_models[m_swapTo]; B.process(m_alt[0].data(), m_alt[1].data(), n); contain(B, m_alt[0].data(), m_alt[1].data(), n); }
            // dry delayed by the active model's latency (only a Mix below 1 listens to it)
            const bool mixing = m_mix != 1.0f || m_mixTarget != 1.0f;
            bool swapped = false;   // the swap finished inside this chunk: the rest of it is the new model alone
            for(uint32_t f = 0; f < n; ++f)
            {
                if(swapping)
                {
                    const float t = swapped ? 1.0f : float(m_swapPos) / float(m_ramp);
                    l[f] += (m_alt[0][f] - l[f]) * t;
                    r[f] += (m_alt[1][f] - r[f]) * t;
                    if(!swapped && ++m_swapPos >= m_ramp) { m_active = m_swapTo; m_swapTo = npos; m_swapPos = 0; swapped = true; }
                }
                if(mixing || lat)
                {
                    const size_t w = m_delayPos, rd = (m_delayPos + m_delayLen - lat) % m_delayLen;
                    m_delay[0][w] = m_dry[0][f]; m_delay[1][w] = m_dry[1][f];
                    m_delayPos = (w + 1) % m_delayLen;
                    if(mixing)
                    {
                        step(m_mix, m_mixTarget);
                        l[f] = m_delay[0][rd] + (l[f] - m_delay[0][rd]) * m_mix;
                        r[f] = m_delay[1][rd] + (r[f] - m_delay[1][rd]) * m_mix;
                    }
                    else m_mix = m_mixTarget;
                }
                if(needDry && m_bypassGain != m_bypassTarget)
                {
                    step(m_bypassGain, m_bypassTarget);
                    l[f] = m_dry[0][f] + (l[f] - m_dry[0][f]) * m_bypassGain;
                    r[f] = m_dry[1][f] + (r[f] - m_dry[1][f]) * m_bypassGain;
                }
                else if(m_bypassGain == 0.0f) { l[f] = m_dry[0][f]; r[f] = m_dry[1][f]; }
            }
            if(m_tap) m_tap->capture(m_dry[0].data(), m_dry[1].data(), l, r, n, lat);
        }

        void contain(MixProcessor& p, float* l, float* r, const uint32_t n) { if(containNonFinite(p, l, r, n)) ++m_nonFinite; }

        // one frame of a linear ramp over m_ramp frames
        void step(float& value, const float target) const
        {
            if(value == target) return;
            const float d = 1.0f / float(m_ramp);
            value = value < target ? std::min(target, value + d) : std::max(target, value - d);
        }

        std::vector<std::unique_ptr<MixProcessor>> m_models;
        std::vector<float> m_dry[2], m_alt[2], m_delay[2];
        double m_rate = 0;
        uint32_t m_ramp = 221, m_maxBlock = 0, m_delayLen = 1;
        size_t m_delayPos = 0, m_active = 0, m_swapTo = npos;
        uint32_t m_swapPos = 0, m_nonFinite = 0;
        bool m_bypass = false, m_sleepAtMixZero = false;
        mix::DeltaTap* m_tap = nullptr;
        float m_bypassGain = 1.0f, m_bypassTarget = 1.0f, m_mix = 1.0f, m_mixTarget = 1.0f;
    };

    namespace mix
    {
        // A level-dependent kind at its voiced operating point: alignDb above the WORD scale (the kind's numbers were voiced there). The graph runs at the mix level
        // (wordToMix above the word scale), so the pair is x up * mixToWord in and x down * wordToMix out; both factors are powers of two, so the kind sees
        // exactly the samples it saw before the move to normal levels (2026-11-01) and hands back exactly wordToMix times its old output.
        class LevelAligned final : public MixProcessor
        {
        public:
            LevelAligned(std::unique_ptr<MixProcessor> inner, const float alignDb)
                : m_in(std::move(inner)), m_up(std::pow(10.0f, alignDb / 20.0f) * mixToWord), m_down(std::pow(10.0f, -alignDb / 20.0f) * wordToMix) {}
            bool prepare(const double rate, const uint32_t maxBlock) override { return m_in->prepare(rate, maxBlock); }
            void reset() override { m_in->reset(); }
            void setParam(const uint16_t id, const float value) override { m_in->setParam(id, value); }
            void setTempo(const double bpm) override { m_in->setTempo(bpm); }
            void setBeat(const double beats) override { m_in->setBeat(beats); }
            void process(float* l, float* r, const uint32_t n) override
            {
                for(uint32_t i = 0; i < n; ++i) { l[i] *= m_up; r[i] *= m_up; }
                m_in->process(l, r, n);
                for(uint32_t i = 0; i < n; ++i) { l[i] *= m_down; r[i] *= m_down; }
            }
            [[nodiscard]] uint32_t latency() const override { return m_in->latency(); }
            [[nodiscard]] bool tailActive() const override { return m_in->tailActive(); }
            [[nodiscard]] bool pending() const override { return m_in->pending(); }
            [[nodiscard]] float gainReduction() const override { return m_in->gainReduction(); }
            [[nodiscard]] bool neutral() const override { return m_in->neutral(); }
            [[nodiscard]] bool stereo() const override { return m_in->stereo(); }
            [[nodiscard]] MixProcessor* inner() const { return m_in.get(); }   // the wrapped kind (tests read its state)
        private:
            std::unique_ptr<MixProcessor> m_in;
            float m_up, m_down;
        };

        // A recovered word-domain block (the MD Delay and Reverb returns) at the mix level: x mixToWord in, x wordToMix out, so it works on the PCM24 words of
        // the hardware level exactly as before the move to normal levels (2026-11-01). Exact in float (powers of two).
        class WordScale final : public MixProcessor
        {
        public:
            explicit WordScale(std::unique_ptr<MixProcessor> inner) : m_in(std::move(inner)) {}
            bool prepare(const double rate, const uint32_t maxBlock) override { return m_in->prepare(rate, maxBlock); }
            void reset() override { m_in->reset(); }
            void setParam(const uint16_t id, const float value) override { m_in->setParam(id, value); }
            void setTempo(const double bpm) override { m_in->setTempo(bpm); }
            void setBeat(const double beats) override { m_in->setBeat(beats); }
            void process(float* l, float* r, const uint32_t n) override
            {
                for(uint32_t i = 0; i < n; ++i) { l[i] *= mixToWord; r[i] *= mixToWord; }
                m_in->process(l, r, n);
                for(uint32_t i = 0; i < n; ++i) { l[i] *= wordToMix; r[i] *= wordToMix; }
            }
            [[nodiscard]] uint32_t latency() const override { return m_in->latency(); }
            [[nodiscard]] bool tailActive() const override { return m_in->tailActive(); }
            [[nodiscard]] bool pending() const override { return m_in->pending(); }
            [[nodiscard]] float gainReduction() const override { return m_in->gainReduction(); }
            [[nodiscard]] bool neutral() const override { return m_in->neutral(); }
            [[nodiscard]] bool stereo() const override { return m_in->stereo(); }
            [[nodiscard]] MixProcessor* inner() const { return m_in.get(); }
        private:
            std::unique_ptr<MixProcessor> m_in;
        };
    }
}
