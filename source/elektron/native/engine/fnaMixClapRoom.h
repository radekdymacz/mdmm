#pragma once
// Clap Room: an early-reflection and gated room, a return kind (id 57, key "claproom"). Our own code (docs/genres/11-techno-sound-design-gaps.md row 28): a reverb that does
// not blur the groove. The send is summed to mono, delayed by Pre-delay, and goes through
//   * the early reflections: 12 taps per side (the left and right sets are different, 7 .. 108 ms at Size 50 %), each quieter than the last (x 0.88) with fixed alternating
//     signs, scaled in time by Size (x 0.5 .. 1.5), then two Schroeder all-passes per side (5.1 and 7.7 ms, gain 0.6) that smear each tap into a short burst;
//   * Mode Gated only: four damped comb filters per side (29.7 .. 43.7 ms, feedback 0.78, a one-pole low pass in the loop) that make the dense body of the room;
//   * the gate (Gated only): it opens when the level of the send rises through Sens (1 ms), holds for Hold from the last time it was above, then closes over Release. The
//     close is what makes a gated clap: the room is cut, not faded. Early keeps the gate open: the room is only the early reflections and is over in about 110 ms;
//   * Tone, two one-pole low passes, then Level.
// Linear (no saturation): Sens is a plain dB threshold on the level that arrives, like the Gate and Duck, so the kind is not wrapped in LevelAligned. Everything is per
// sample, so the block split changes nothing. Buffers are allocated in prepare(); process() has no libm and allocates nothing.
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindClapRoom = 57;

        // Return parameter ids are one shared name table: predelay 2, tone 4 and level 13 as in the other returns.
        enum ClapRoomParam : uint16_t { roomPredelay = 2, roomTone = 4, roomLevel = 13, roomMode = 30, roomSize = 31, roomHold = 32, roomRelease = 33, roomSens = 34 };

        inline constexpr std::array<ParamSpec, 8> clapRoomParams{{
            {roomMode,     "roommode", 0,    1,     1,       0.0f, ParamSpec::Step},
            {roomSize,     "roomsize", 0,    100,   50.0f,   0.0f, ParamSpec::Lin},
            {roomPredelay, "predelay", 0,    80,    0,       0.0f, ParamSpec::Lin},
            {roomHold,     "roomhold", 20,   400,   120.0f,  0.0f, ParamSpec::Log},
            {roomRelease,  "roomrel",  5,    300,   39.0f,   0.0f, ParamSpec::Log},
            {roomSens,     "roomsens", -60,  -6,    -36.0f,  0.0f, ParamSpec::Lin},
            {roomTone,     "tone",     1500, 16000, 8028.0f, 0.0f, ParamSpec::Log},
            {roomLevel,    "level",    0,    100,   100.0f,  0.0f, ParamSpec::Lin},
        }};

        class ClapRoomReturn final : public MixProcessor
        {
        public:
            static constexpr int taps = 12, combs = 4;
            static constexpr float roomMakeup = 1.66f;
            static constexpr std::array<double, taps> tapMsL{7.3, 12.1, 17.9, 23.3, 31.7, 38.9, 47.9, 56.3, 67.1, 78.7, 89.3, 101.9};
            static constexpr std::array<double, taps> tapMsR{9.7, 14.9, 21.1, 27.7, 34.9, 43.1, 52.3, 61.9, 72.9, 83.3, 94.7, 108.1};
            static constexpr std::array<float, taps> tapSign{1, -1, 1, 1, -1, 1, -1, -1, 1, -1, 1, -1};
            static constexpr std::array<double, combs> combMsL{29.7, 37.1, 41.1, 43.7}, combMsR{30.2, 37.6, 41.6, 44.2};

            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                m_pd.assign(size_t(std::ceil(0.085 * rate)) + 4, 0.0f);
                m_er.assign(size_t(std::ceil(0.17 * rate)) + 4, 0.0f);
                for(int c = 0; c < 2; ++c)
                {
                    for(int k = 0; k < combs; ++k) m_comb[size_t(c)][size_t(k)].buf.assign(size_t(std::ceil(0.062 * rate)) + 4, 0.0f);
                    m_ap[size_t(c)][0].buf.assign(size_t(std::ceil(0.0065 * rate)) + 4, 0.0f);
                    m_ap[size_t(c)][1].buf.assign(size_t(std::ceil(0.0095 * rate)) + 4, 0.0f);
                }
                m_apLen[0] = size_t(std::lround(0.0051 * rate)); m_apLen[1] = size_t(std::lround(0.0077 * rate));
                m_followRel = float(std::exp(-1.0 / (0.005 * rate)));
                m_attackCoef = float(1.0 - std::exp(-1.0 / (0.001 * rate)));
                m_idleLimit = size_t(0.35 * rate) + 8;
                double sum = 0.0; for(int k = 0; k < taps; ++k) sum += std::pow(0.88, 2.0 * k);
                m_erNorm = float(1.0 / std::sqrt(sum));
                for(const auto& s : clapRoomParams) m_p[slotOf(s.id)] = s.def;
                design();
                reset();
                return true;
            }
            void reset() override
            {
                std::fill(m_pd.begin(), m_pd.end(), 0.0f); std::fill(m_er.begin(), m_er.end(), 0.0f);
                for(auto& side : m_comb) for(auto& c : side) { std::fill(c.buf.begin(), c.buf.end(), 0.0f); c.lp = 0.0f; }
                for(auto& side : m_ap) for(auto& a : side) std::fill(a.buf.begin(), a.buf.end(), 0.0f);
                m_wPd = m_wEr = 0; for(auto& side : m_comb) for(auto& c : side) c.w = 0; for(auto& side : m_ap) for(auto& a : side) a.w = 0;
                m_follow = 0.0f; m_gate = 0.0f; m_holdLeft = 0; m_idle = m_idleLimit + 1;
                for(auto& t : m_tone) t = {0.0f, 0.0f};
            }
            void setParam(const uint16_t id, const float value) override
            {
                const int s = slotOf(id);
                if(s < 0 || !std::isfinite(value) || m_pd.empty()) return;   // before prepare() there is nothing to size
                m_p[size_t(s)] = std::clamp(value, clapRoomParams[size_t(s)].min, clapRoomParams[size_t(s)].max);
                design();
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                const size_t pdLen = m_pd.size(), erLen = m_er.size();
                for(uint32_t i = 0; i < n; ++i)
                {
                    const float in = 0.5f * (std::isfinite(l[i]) ? l[i] : 0.0f) + 0.5f * (std::isfinite(r[i]) ? r[i] : 0.0f);
                    // the gate's key: the level of the send
                    const float a = std::fabs(in);
                    m_follow = a > m_follow ? a : a + (m_follow - a) * m_followRel;
                    if(m_follow > m_threshold) m_holdLeft = m_holdSamples;
                    const bool open = m_gated ? m_holdLeft > 0 : true;
                    if(m_holdLeft > 0) --m_holdLeft;
                    m_gate += ((open ? 1.0f : 0.0f) - m_gate) * (open ? m_attackCoef : m_releaseCoef);
                    if(m_gate < 1e-6f) m_gate = 0.0f;
                    // pre-delay, then the early reflections from a ring of the delayed send
                    m_pd[m_wPd] = in;
                    const float x = m_pd[(m_wPd + pdLen - m_predelay) % pdLen];
                    if(++m_wPd >= pdLen) m_wPd = 0;
                    m_er[m_wEr] = x;
                    float erOut[2] = {0.0f, 0.0f};
                    for(int k = 0; k < taps; ++k)
                    {
                        const float g = m_tapGain[size_t(k)];
                        erOut[0] += g * m_er[(m_wEr + erLen - m_tapL[size_t(k)]) % erLen];
                        erOut[1] += g * m_er[(m_wEr + erLen - m_tapR[size_t(k)]) % erLen];
                    }
                    if(++m_wEr >= erLen) m_wEr = 0;
                    float peakWritten = std::fabs(x);
                    float* io[2] = {l, r};
                    for(int c = 0; c < 2; ++c)
                    {
                        float y = erOut[c] * m_erNorm * (m_gated ? 0.55f : 0.9f);
                        if(m_gated)
                        {
                            float body = 0.0f;
                            for(int k = 0; k < combs; ++k)
                            {
                                auto& cb = m_comb[size_t(c)][size_t(k)];
                                const size_t len = m_combLen[size_t(c)][size_t(k)], blen = cb.buf.size();
                                const float out = cb.buf[(cb.w + blen - len) % blen];
                                cb.lp += 0.65f * (out - cb.lp);   // damping in the loop
                                float wv = x * 0.25f + cb.lp * 0.78f;
                                if(std::fabs(wv) < 1e-20f) wv = 0.0f;
                                cb.buf[cb.w] = wv;
                                if(++cb.w >= blen) cb.w = 0;
                                body += out;
                                peakWritten = std::max(peakWritten, std::fabs(wv));
                            }
                            y += body * 0.5f;
                        }
                        // two Schroeder all-passes
                        for(int k = 0; k < 2; ++k)
                        {
                            auto& ap = m_ap[size_t(c)][size_t(k)];
                            const size_t blen = ap.buf.size();
                            const float delayed = ap.buf[(ap.w + blen - m_apLen[size_t(k)]) % blen];
                            const float wv = y + 0.6f * delayed;
                            ap.buf[ap.w] = wv;
                            if(++ap.w >= blen) ap.w = 0;
                            y = delayed - 0.6f * wv;
                        }
                        m_tone[size_t(c)].a += m_toneCoef * (y - m_tone[size_t(c)].a);
                        m_tone[size_t(c)].b += m_toneCoef * (m_tone[size_t(c)].a - m_tone[size_t(c)].b);
                        io[c][i] = m_tone[size_t(c)].b * m_gate * m_level;
                    }
                    if(peakWritten > 1e-7f) m_idle = 0; else if(m_idle <= m_idleLimit) ++m_idle;
                }
            }
            [[nodiscard]] bool tailActive() const override { return m_idle <= m_idleLimit; }
            [[nodiscard]] bool neutral() const override { return false; }

        private:
            struct Buf { std::vector<float> buf; size_t w = 0; float lp = 0.0f; };
            struct Tone { float a = 0.0f, b = 0.0f; };
            static int slotOf(const uint16_t id)
            {
                for(size_t i = 0; i < clapRoomParams.size(); ++i) if(clapRoomParams[i].id == id) return int(i);
                return -1;
            }
            void design()
            {
                // p: 0 mode, 1 size, 2 predelay, 3 hold, 4 release, 5 sens, 6 tone, 7 level
                m_gated = m_p[0] >= 0.5f;
                const double scale = 0.5 + double(m_p[1]) * 0.01;
                for(int k = 0; k < taps; ++k)
                {
                    m_tapL[size_t(k)] = std::min(m_er.size() - 2, size_t(std::lround(tapMsL[size_t(k)] * scale * 0.001 * m_rate)));
                    m_tapR[size_t(k)] = std::min(m_er.size() - 2, size_t(std::lround(tapMsR[size_t(k)] * scale * 0.001 * m_rate)));
                    m_tapGain[size_t(k)] = float(std::pow(0.88, double(k))) * tapSign[size_t(k)];
                }
                const double combScale = 0.6 + 0.8 * double(m_p[1]) * 0.01;
                for(int k = 0; k < combs; ++k)
                {
                    m_combLen[0][size_t(k)] = std::min(m_comb[0][size_t(k)].buf.size() - 2, size_t(std::lround(combMsL[size_t(k)] * combScale * 0.001 * m_rate)));
                    m_combLen[1][size_t(k)] = std::min(m_comb[1][size_t(k)].buf.size() - 2, size_t(std::lround(combMsR[size_t(k)] * combScale * 0.001 * m_rate)));
                }
                m_predelay = std::min(m_pd.size() - 2, size_t(std::lround(double(m_p[2]) * 0.001 * m_rate)));
                m_holdSamples = int(double(m_p[3]) * 0.001 * m_rate);
                m_releaseCoef = float(1.0 - std::exp(-1.0 / (double(m_p[4]) * 0.001 * m_rate)));
                m_threshold = float(std::pow(10.0, double(m_p[5]) / 20.0));
                m_toneCoef = float(1.0 - std::exp(-2.0 * 3.14159265358979323846 * double(m_p[6]) / m_rate));
                m_level = m_p[7] * 0.01f * roomMakeup;   // Level 100 % sits within 3 dB of the other returns' wet level (fnaMixGainTest)
            }
            double m_rate = 44100.0;
            std::array<float, 8> m_p{};
            std::vector<float> m_pd, m_er;
            std::array<std::array<Buf, combs>, 2> m_comb{};
            std::array<std::array<Buf, 2>, 2> m_ap{};
            std::array<Tone, 2> m_tone{};
            std::array<size_t, taps> m_tapL{}, m_tapR{};
            std::array<float, taps> m_tapGain{};
            std::array<std::array<size_t, combs>, 2> m_combLen{};
            std::array<size_t, 2> m_apLen{};
            size_t m_wPd = 0, m_wEr = 0, m_predelay = 0, m_idle = 0, m_idleLimit = 0;
            int m_holdSamples = 0, m_holdLeft = 0;
            bool m_gated = true;
            float m_follow = 0, m_gate = 0, m_followRel = 0.99f, m_attackCoef = 0.02f, m_releaseCoef = 0.001f, m_threshold = 0.01f, m_toneCoef = 0.5f, m_level = 1.0f, m_erNorm = 0.5f;
        };
    }
}
