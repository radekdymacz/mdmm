#pragma once

// Granular machines GR-SMP (id 160) and GR-WAVE (id 161): a deterministic grain cloud over the track's instrument plan (docs/MACHINES.md (Mutable Instruments machines, granular, effects and MIDI
// generators) section 3, the own-granulator branch of 3.1). Independently written FNA code: no vendored code, no MD/MM DSP, no compatibility claim.
//
//   GR-SMP   grains from the first zone of the track's MULTI plan (a sample of the pool, prepared on the message thread; the voice only reads it).
//   GR-WAVE  grains from the track's wavetable plan: every grain plays one band-limited cycle of the frame the grain's start picked, at the grain's pitch, under the grain window.
//
// A note starts a grain train (the key moves the pitch; key 60 plays the source at its own speed / 261.63 Hz). Up to maxGrains grains run at once; scheduling uses an own xorshift
// generator with a fixed seed that every note restarts, so the same notes render the same samples. No allocation, lock, file or JSON in the callback.
//
// Knobs (0..127, 14-bit words like every machine here): POSN read position (a sample: along the zone, a wave: the frame), SIZE grain length (5 ms to 1 s, exponential), DENS grains per
// second (0 = silent, 2 to 120 per second exponential), PTCH grain pitch (64 centre, one semitone a step), SPRD scatter of position, pitch and timing, TEXT window (Hann at 0, narrowing
// towards a pulse), DEC length of the note's grain train (127 holds, as MULTI and WAVE: ends after 8 s), LVL level. No feedback.

#include "fnaMulti.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    class GranularCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t parameterCount = 8;   // POSN SIZE DENS PTCH SPRD TEXT DEC LVL
        static constexpr size_t maxWord = 16383;
        static constexpr size_t maxGrains = 32;
        static constexpr uint32_t seed = 0x2545f491u;
        using Block = std::array<float, blockLength>;

        struct Raw
        {
            std::array<uint16_t, parameterCount> words{};
            bool operator==(const Raw& o) const { return words == o.words; }
        };
        static bool validControls(const Raw& raw) { for(const auto w : raw.words) if(w > maxWord) return false; return true; }
        static bool setWord(Raw& raw, const size_t index, const uint32_t word)
        {
            if(index >= parameterCount || word > maxWord) return false;
            raw.words[index] = uint16_t(word); return true;
        }
        static bool validKnob(const double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out)
        {
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i) { if(!validKnob(knobs[i])) return false; next.words[i] = uint16_t(uint32_t(knobs[i]) * 128); }
            out = next; return true;
        }
        // POSN a third in, SIZE about 60 ms, DENS about 25 grains a second, PTCH centre, a little scatter, a soft window, DEC about 1 s, level full.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {32, 70, 80, 64, 24, 24, 96, 127}; }
        static Raw defaultControls() { Raw r; fromKnobs(defaultKnobs(), r); return r; }

        bool prepare(const double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_prepared = true; init(); buildWindows(); return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        void init() { m_gate = false; m_plan = nullptr; m_zone = nullptr; m_table = nullptr; for(auto& g : m_grains) g.on = false; }
        bool setControls(const Raw& raw, const double pitchRatio = 1.0)
        {
            if(!m_prepared || !validControls(raw) || !(pitchRatio > 0.0) || !std::isfinite(pitchRatio)) return false;
            m_controls = raw; m_ratio = pitchRatio; return true;
        }

        // The source of the next note (MiMmSource: the engine arms the source, then the voice triggers it with the velocity alone). wave: true for GR-WAVE; `plan` may be null.
        void arm(MultiPlan* plan, const bool wave, const int key) { m_armedPlan = plan; m_armedWave = wave; m_armedKey = key; }
        void trigger(const float velocity) { trigger(m_armedPlan, velocity, m_armedWave, m_armedKey); }
        // wave: true for GR-WAVE. `plan` may be null or hold no source (the voice is silent).
        void trigger(MultiPlan* plan, const float velocity, const bool wave, const int key)
        {
            m_gate = false; m_plan = nullptr; m_zone = nullptr; m_table = nullptr;
            for(auto& g : m_grains) g.on = false;
            if(!m_prepared || !plan) return;
            if(wave) { if(!plan->wave || plan->wave->frames == 0) return; m_table = plan->wave.get(); }
            else
            {
                m_zone = plan->pick(key, std::clamp(int(velocity * 127.0f + 0.5f), 1, 127), 0);
                if(!m_zone || !m_zone->data || m_zone->frames < 16) { m_zone = nullptr; return; }
            }
            m_plan = plan; m_wave = wave;
            const double semis = m_ratio == 1.0 ? 0.0 : 12.0 * std::log2(m_ratio);
            m_noteSemis = semis;
            m_rng = seed; m_untilNext = 0.0; m_age = 0;
            const double amount = std::clamp(double(velocity), 0.0, 1.0);
            m_gain = float((0.5 + 0.5 * amount) * std::pow(10.0, double(plan->gainDb) / 20.0) * (knob(7) / 127.0) * calibration);
            const double dec = std::clamp(knob(6), 0.0, 127.0);
            m_trainFrames = dec >= 126.5 ? 8.0 * 44100.0 : 0.02 * 44100.0 * std::pow(300.0, dec / 126.0);   // 20 ms .. 6 s
            m_gate = true;
        }
        [[nodiscard]] bool sounding() const { return m_gate; }
        [[nodiscard]] bool reads(const MultiPlan* plan) const { return (m_gate || anyGrain()) && plan && m_plan == plan; }

        // MiMmSource interface (fnaMiMmVoice.h): 16 frames at the MD/MM internal level for the Monomachine track chain; silent when idle.
        static constexpr size_t chainFrames = 16;
        bool renderChainBlock(float* out16) { return render(out16, chainFrames); }
        bool processBlock(Block& out) { return render(out.data(), blockLength); }

    private:
        bool render(float* out, const size_t frames)
        {
            if(!m_prepared) return false;
            std::fill_n(out, frames, 0.0f);
            if(!m_plan) return true;
            const double sizeFrames = 220.5 * std::pow(200.0, knob(1) / 127.0);   // 5 ms .. 1 s
            const double dens = knob(2);
            const double rate = dens < 0.5 ? 0.0 : 2.0 * std::pow(60.0, dens / 127.0);   // grains per second
            const double interval = rate > 0.0 ? 44100.0 / rate : 0.0;
            const double sprd = knob(4) / 127.0;
            const double tex = knob(5) / 127.0;
            const double base = knob(0) / 127.0;
            // overlap compensation: the expected number of grains in flight, window area about 0.5 .. 0.2
            const double area = 0.5 - 0.3 * tex;
            const double overlap = std::max(1.0, rate * sizeFrames / 44100.0 * area);
            const float comp = float(1.0 / std::sqrt(overlap));
            for(size_t i = 0; i < frames; ++i)
            {
                if(m_gate)
                {
                    if(m_age >= m_trainFrames) m_gate = false;
                    else if(interval > 0.0)
                    {
                        m_untilNext -= 1.0;
                        if(m_untilNext <= 0.0)
                        {
                            spawn(sizeFrames, base, sprd, tex);
                            m_untilNext += interval * (1.0 + sprd * 0.8 * (random() - 0.5));
                        }
                    }
                    m_age += 1.0;
                }
                float acc = 0.0f;
                for(auto& g : m_grains) if(g.on) acc += renderGrain(g);
                // a short fade at the end of the train so the grains in flight end smoothly
                float fade = 1.0f;
                if(m_gate) { const double left = m_trainFrames - m_age; if(left < 441.0) fade = float(left / 441.0); }
                out[i] = acc * comp * m_gain * fade;
            }
            return true;
        }

        struct Grain
        {
            bool on = false;
            double pos = 0.0;      // sample: source frame; wave: phase 0..1
            double inc = 0.0;      // sample: source frames per frame; wave: phase per frame
            double wPos = 0.0, wInc = 0.0;   // window phase 0..1
            float amp = 1.0f, wMix = 0.0f;   // wMix: window table fraction; wave: frame crossfade
            uint8_t wTab = 0;
            size_t f0 = 0, f1 = 0, level = 0;
        };
        static constexpr size_t windowTables = 5, windowSize = 256;
        static constexpr double calibration = 0.578;   // the source level of a default hit: a 0.9-peak source peaks at 0.45 at the chain input, as MULTI and WAVE after ownEngineTrim

        [[nodiscard]] double knob(const size_t i) const { return double(m_controls.words[i]) * (1.0 / 128.0); }
        [[nodiscard]] bool anyGrain() const { for(const auto& g : m_grains) if(g.on) return true; return false; }
        double random()   // 0..1, deterministic
        {
            m_rng ^= m_rng << 13; m_rng ^= m_rng >> 17; m_rng ^= m_rng << 5;
            return double(m_rng >> 8) * (1.0 / 16777216.0);
        }
        void buildWindows()
        {
            static constexpr double powers[windowTables] = {1.0, 2.0, 3.5, 5.5, 8.0};
            for(size_t t = 0; t < windowTables; ++t)
                for(size_t k = 0; k <= windowSize; ++k)
                {
                    const double hann = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979323846 * double(k) / double(windowSize));
                    m_window[t][k] = float(std::pow(hann, powers[t]));
                }
        }
        void spawn(const double sizeFrames, const double base, const double sprd, const double tex)
        {
            Grain* slot = nullptr;
            for(auto& g : m_grains) if(!g.on) { slot = &g; break; }
            if(!slot) return;   // all grains busy: this one is dropped (bounded, deterministic)
            Grain& g = *slot;
            const double r1 = random(), r2 = random(), r3 = random();
            const double detune = (r2 - 0.5) * 2.0 * sprd * 2.0;   // up to +-2 semitones at full scatter
            const double semis = (knob(3) - 64.0) + m_noteSemis + detune;
            const double ratio = std::exp2(semis / 12.0);
            const double lenFrames = std::clamp(sizeFrames * (1.0 + (r3 - 0.5) * sprd * 0.6), 64.0, 44100.0);
            g.wPos = 0.0; g.wInc = 1.0 / lenFrames;
            const double ts = std::clamp(tex, 0.0, 1.0) * double(windowTables - 1);
            g.wTab = uint8_t(std::min<size_t>(size_t(ts), windowTables - 2)); g.wMix = float(ts - double(g.wTab));
            g.amp = 1.0f;
            const double jitter = (r1 - 0.5) * 2.0 * sprd * 0.25;
            const double at = std::clamp(base + jitter, 0.0, 1.0);
            if(!m_wave)
            {
                const double span = double(m_zone->frames - 1);
                g.pos = at * span;
                g.inc = m_zone->step * ratio;
            }
            else
            {
                const double hz = 261.6256 * ratio;
                g.inc = hz / 44100.0;
                g.level = WaveTable::levelFor(hz, 44100.0);
                const double position = at * double(m_table->frames - 1);
                g.f0 = size_t(position); g.f1 = std::min(g.f0 + 1, m_table->frames - 1);
                g.pos = random();
                g.amp = float(position - double(g.f0));   // frame crossfade
            }
            g.on = true;
        }
        float renderGrain(Grain& g)
        {
            const double u = g.wPos * double(windowSize);
            const size_t k = std::min(size_t(u), windowSize - 1);
            const float f = float(u - double(k));
            const float* w0 = m_window[g.wTab]; const float* w1 = m_window[g.wTab + 1];
            const float a = w0[k] + (w0[k + 1] - w0[k]) * f, b = w1[k] + (w1[k + 1] - w1[k]) * f;
            const float win = a + (b - a) * g.wMix;
            float s;
            if(!m_wave)
            {
                const double span = double(m_zone->frames);
                double p = g.pos; if(p >= span) p -= span * std::floor(p / span);
                const size_t i1 = size_t(p), i0 = i1 == 0 ? m_zone->frames - 1 : i1 - 1, i2 = (i1 + 1) % m_zone->frames, i3 = (i1 + 2) % m_zone->frames;
                const float t = float(p - double(i1));
                const float y0 = m_zone->data[i0] * (1.0f / 32768.0f), y1 = m_zone->data[i1] * (1.0f / 32768.0f), y2 = m_zone->data[i2] * (1.0f / 32768.0f), y3 = m_zone->data[i3] * (1.0f / 32768.0f);
                const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
                s = ((c3 * t + c2) * t + c1) * t + y1;
                g.pos += g.inc;
            }
            else
            {
                const size_t n = WaveTable::size(g.level), mask = n - 1;
                const double at = g.pos * double(n);
                const size_t i0 = size_t(at) & mask, i1 = (i0 + 1) & mask;
                const float fr = float(at - std::floor(at));
                const float* fa = m_table->frame(g.level, g.f0); const float* fb = m_table->frame(g.level, g.f1);
                const float ya = fa[i0] + (fa[i1] - fa[i0]) * fr, yb = fb[i0] + (fb[i1] - fb[i0]) * fr;
                s = ya + (yb - ya) * g.amp;
                g.pos += g.inc; if(g.pos >= 1.0) g.pos -= std::floor(g.pos);
            }
            g.wPos += g.wInc;
            if(g.wPos >= 1.0) g.on = false;
            return s * win;
        }

        Raw m_controls = defaultControls();
        MultiPlan* m_plan = nullptr;
        const MultiZone* m_zone = nullptr;
        const WaveTable* m_table = nullptr;
        std::array<Grain, maxGrains> m_grains{};
        float m_window[windowTables][windowSize + 1]{};
        double m_ratio = 1.0, m_noteSemis = 0.0, m_untilNext = 0.0, m_age = 0.0, m_trainFrames = 0.0;
        float m_gain = 1.0f;
        MultiPlan* m_armedPlan = nullptr; bool m_armedWave = false; int m_armedKey = 60;
        uint32_t m_rng = seed;
        bool m_gate = false, m_prepared = false, m_wave = false;
    };
}
