#pragma once
// Our port of the Airwindows Baxandall2 shelving pair (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md "Airwindows code
// (MIT)"). The upstream *Proc.cpp is vendored for the port test only (engine/third_party/airwindows/); this file is written for the engine.
// Same maths as upstream's double path: a treble high-pass (biquad low-pass subtracted from the input, Q 0.4, corner 4410 Hz * gain at the
// 44.1 kHz grid) and a bass low-pass (Q 0.2, corner 8820 Hz / gain), both scaled by their gain and summed, with the "flip" that gives each
// of two coefficient-identical biquad sets every second sample (the character of the original, kept).
// Port changes (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 6): the coefficients are computed when a gain changes, not per call; no dither and no noise
// injection for denormals (the caller flushes state per block); the sample rate is the grid rate given to prepare(); state is double.
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        class Baxandall2Core
        {
        public:
            void prepare(const double rate)
            {
                m_rate = rate > 0 ? rate : 44100.0;
                reset();
                m_trebleDb = m_bassDb = 1e9;   // force the first setGains to compute
                setGains(0.0, 0.0);
            }
            void reset()
            {
                for(auto& set : m_state) for(auto& ch : set) for(auto& filter : ch) filter[0] = filter[1] = 0.0;
                m_flip = true;
            }
            // Treble and bass gain in dB (upstream: A * 48 - 24 and B * 48 - 24, so -24..+24).
            void setGains(const double trebleDb, const double bassDb)
            {
                if(trebleDb == m_trebleDb && bassDb == m_bassDb) return;
                m_trebleDb = trebleDb; m_bassDb = bassDb;
                m_trebleGain = std::pow(10.0, trebleDb / 20.0);
                double trebleFreq = (4410.0 * m_trebleGain) / m_rate;
                if(trebleFreq > 0.45) trebleFreq = 0.45;
                m_bassGain = std::pow(10.0, bassDb / 20.0);
                double bassFreq = std::pow(10.0, -bassDb / 20.0);
                bassFreq = (8820.0 * bassFreq) / m_rate;
                if(bassFreq > 0.45) bassFreq = 0.45;
                designLowPass(trebleFreq, 0.4, m_treble);
                designLowPass(bassFreq, 0.2, m_bass);
            }
            // In place. The flip runs on through blocks.
            void process(float* l, float* r, const uint32_t n)
            {
                for(uint32_t i = 0; i < n; ++i)
                {
                    const int set = m_flip ? 0 : 1;
                    l[i] = float(one(set, 0, double(l[i])));
                    r[i] = float(one(set, 1, double(r[i])));
                    m_flip = !m_flip;
                }
            }
            // Small states decay toward zero but never reach denormals: called per block.
            void flush()
            {
                for(auto& set : m_state) for(auto& ch : set) for(auto& filter : ch)
                    for(auto& v : filter) if(std::fabs(v) < 1e-30) v = 0.0;
            }
            [[nodiscard]] bool finite() const
            {
                for(const auto& set : m_state) for(const auto& ch : set) for(const auto& filter : ch)
                    if(!std::isfinite(filter[0]) || !std::isfinite(filter[1])) return false;
                return true;
            }

        private:
            struct Coeffs { double c2, c3, c4, c5, c6; };
            static void designLowPass(const double freq, const double q, Coeffs& out)
            {
                const double K = std::tan(3.14159265358979323846 * freq);
                const double norm = 1.0 / (1.0 + K / q + K * K);
                out.c2 = K * K * norm;
                out.c3 = 2.0 * out.c2;
                out.c4 = out.c2;
                out.c5 = 2.0 * (K * K - 1.0) * norm;
                out.c6 = (1.0 - K / q + K * K) * norm;
            }
            double one(const int set, const int ch, const double x)
            {
                auto& t = m_state[set][ch][0];
                auto& b = m_state[set][ch][1];
                double y = x * m_treble.c2 + t[0];
                t[0] = x * m_treble.c3 - y * m_treble.c5 + t[1];
                t[1] = x * m_treble.c4 - y * m_treble.c6;
                const double trebleSample = (x - y) * m_trebleGain;
                y = x * m_bass.c2 + b[0];
                b[0] = x * m_bass.c3 - y * m_bass.c5 + b[1];
                b[1] = x * m_bass.c4 - y * m_bass.c6;
                return y * m_bassGain + trebleSample;
            }

            double m_rate = 44100.0, m_trebleDb = 0.0, m_bassDb = 0.0, m_trebleGain = 1.0, m_bassGain = 1.0;
            Coeffs m_treble{}, m_bass{};
            double m_state[2][2][2][2]{};   // [flip set][channel][treble, bass][two delay values]
            bool m_flip = true;
        };
    }
}
