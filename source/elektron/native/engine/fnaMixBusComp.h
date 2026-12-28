#pragma once
// Master slot 6, Comp (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 4, M10), model `bus`: an own SSL-style feed-forward bus compressor. Written fresh from the
// textbook (Giannoulis, Massberg, Reiss, "Digital Dynamic Range Compressor Design", JAES 2012): a stereo-linked peak detector in the log domain
// (link = max of L and R), a 2nd-order detector high-pass, a 6 dB soft knee, branching attack/release smoothing of the reduction in dB, and a
// two-stage auto release (short bursts release fast, long holds slowly). Up to 16 frames of look-ahead (the audio path is delayed, the detector is not). Gain staging (2026-10-25): the thresholds are
// calibrated to the MD/MM internal level (a rolled groove peaks near -14 dBFS at the master input), not to 0 dBFS; the master instance runs behind the Dynamix
// stage with 0 look-ahead, so the master chain keeps the Dynamix's 16 frames as its one latency.
// Normal levels (2026-11-01): the threshold is a MIX-LEVEL number (what the track and Main-input meters show, mixLiftDb above the word scale): the defaults and the
// Characters moved up by mixLiftDb (-22 -> -9.96; -32 / -26 / -22 / -18 -> -19.96 / -13.96 / -9.96 / -5.96), the range -48..0 -> -36..+12. The comp itself still runs
// inside the master's word-scale wrap on the word-scale signal and takes threshold - mixLiftDb, so the sound is the one it had (the null, docs/MIXER.md section 17).
// Variance: the left and right detectors differ by a fixed +/-2 % in threshold and in attack/release time (left +, right -), with link on (one
// shared level, two slightly different gain computers) or off (dual mono). No libm per sample: a polynomial log and exp2.
#include "fnaMixProcessor.h"

#include <algorithm>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindComp = 11;
        enum CompParam : uint16_t { compChar = 0, compHpf = 1, compLink = 2, compVariance = 3, compThresh = 4, compRatio = 5, compAttack = 6, compRelease = 7, compMakeup = 8 };
        inline constexpr std::array<ParamSpec, 9> compParams{{
            {compChar, "character", 1, 4, 3, 0.0f, ParamSpec::Step},
            {compHpf, "detector high-pass", 0, 3, 1, 0.0f, ParamSpec::Step},   // off / 60 / 90 / 120 Hz
            {compLink, "link", 0, 1, 1, 0.0f, ParamSpec::Step},
            {compVariance, "variance", 0, 1, 0, 0.0f, ParamSpec::Step},
            {compThresh, "threshold", -48 + mixLiftDb, mixLiftDb, -22 + mixLiftDb, 0.0f, ParamSpec::Db},   // mix level (normal levels, 2026-11-01)
            {compRatio, "ratio", 2, 10, 2, 0.0f, ParamSpec::Step},               // 2 / 4 / 10
            {compAttack, "attack", 0.1f, 30, 10, 0.0f, ParamSpec::Log},          // ms
            {compRelease, "release", 0, 5, 4, 0.0f, ParamSpec::Step},            // 0.1 / 0.3 / 0.6 / 1.2 s, auto, fast (12 ms)
            {compMakeup, "make-up", 0, 12, 0, 5.0f, ParamSpec::Db},
        }};
        // Characters 1 hot .. 4 light: threshold dB, ratio, attack ms.
        struct CompCharacter { float thresh, ratio, attack; };
        inline constexpr std::array<CompCharacter, 4> compCharacters{{{-32.0f + mixLiftDb, 4.0f, 1.0f}, {-26.0f + mixLiftDb, 4.0f, 3.0f}, {-22.0f + mixLiftDb, 2.0f, 10.0f}, {-18.0f + mixLiftDb, 2.0f, 30.0f}}};   // thresholds at the mix level

        inline constexpr uint32_t compValueCount = 12;
        // The engine defaults of the comp ids, in id order from masterCmpOn: on, Dynamix off (the own comp alone; the Dynamix is its own master option), character 3, Mix 90 %,
        // link on, variance off, then the character 3 values, auto release, make-up 0 dB (gain staging: no hidden gain, the DA stage makes up the level), high-pass 60 Hz.
        inline constexpr std::array<float, compValueCount> compDefaults{1.0f, 0.0f, 3.0f, 90.0f, 1.0f, 0.0f, -22.0f + mixLiftDb, 2.0f, 10.0f, 4.0f, 0.0f, 1.0f};

        // Natural log of a positive normal float: exponent split + a 4th-order polynomial on the mantissa in [1, 2) (error < 1e-4).
        inline float fastLn(const float x)
        {
            uint32_t b;
            std::memcpy(&b, &x, 4);
            const float e = float(int32_t((b >> 23) & 255u) - 127);
            b = (b & 0x007fffffu) | 0x3f800000u;
            float m;
            std::memcpy(&m, &b, 4);
            return e * 0.69314718f + (-1.7417939f + (2.8212026f + (-1.4699568f + (0.44717955f - 0.056570851f * m) * m) * m) * m);
        }
        // 2^x for x in about -120..120 (round to the nearest integer power, a 5th-order polynomial on the rest; error < 1e-6 relative).
        inline float fastExp2(const float x)
        {
            const float xc = x < -120.0f ? -120.0f : (x > 120.0f ? 120.0f : x);
            const float ri = std::floor(xc + 0.5f), f = xc - ri;
            const float p = 1.0f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f + f * (0.00961813f + f * 0.00133336f))));
            const uint32_t b = uint32_t(int32_t(ri) + 127) << 23;
            float s;
            std::memcpy(&s, &b, 4);
            return p * s;
        }

        class BusCompProcessor final : public MixProcessor
        {
        public:
            static constexpr uint32_t lookahead = 16;   // the default look-ahead; the master instance after a Dynamix (LiveMaster) runs with 0 (the Dynamix holds the 16 frames)
            void setLookahead(const uint32_t frames) { m_lookahead = std::min<uint32_t>(frames, lookahead); }
            bool prepare(const double rate, uint32_t) override
            {
                m_rate = rate;
                m_makeupCur = m_makeupTarget;
                design();
                reset();
                return true;
            }
            void reset() override
            {
                for(auto& c : m_ch) { c = Channel{}; }
                m_grDb = 0.0f;
                m_minGain = 1.0f;
                m_makeupCur = m_makeupTarget;
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                switch(id)
                {
                case compChar:
                {
                    const auto c = compCharacters[size_t(std::clamp(std::lround(value), 1l, 4l) - 1)];
                    m_thresh = c.thresh; m_ratio = c.ratio; m_attack = c.attack;
                    break;
                }
                case compHpf: m_hpf = std::clamp(int(std::lround(value)), 0, 3); break;
                case compLink: m_link = value != 0.0f; break;
                case compVariance: m_variance = value != 0.0f; break;
                case compThresh: m_thresh = std::clamp(value, -48.0f + mixLiftDb, mixLiftDb); break;   // mix level
                case compRatio: m_ratio = value >= 7.0f ? 10.0f : (value >= 3.0f ? 4.0f : 2.0f); break;
                case compAttack: m_attack = std::clamp(value, 0.1f, 30.0f); break;
                case compRelease: m_release = std::clamp(int(std::lround(value)), 0, 5); break;
                case compMakeup: m_makeupTarget = std::clamp(double(value), 0.0, 12.0); return;
                default: return;
                }
                design();
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(m_makeupCur != m_makeupTarget)   // 5 ms one-pole per block
                {
                    m_makeupCur += (m_makeupTarget - m_makeupCur) * (1.0 - std::exp(-double(n) / (0.005 * m_rate)));
                    if(std::fabs(m_makeupTarget - m_makeupCur) < 1e-4) m_makeupCur = m_makeupTarget;
                }
                const float mk = float(m_makeupCur) * (1.0f / 6.0205999f);
                const bool linked = m_link;
                const int chans = (linked && !m_variance) ? 1 : 2;
                float* io[2] = {l, r};
                float maxGr = 0.0f;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const float in[2] = {l[i], r[i]};
                    float det[2] = {in[0], in[1]};
                    if(m_hpf) for(int c = 0; c < 2; ++c) det[c] = float(highPass(m_ch[c], double(in[c])));
                    const float shared = std::max(std::fabs(det[0]), std::fabs(det[1]));
                    for(int c = 0; c < 2; ++c) { m_ch[c].ring[m_pos & 31u] = in[c]; }
                    float g[2];
                    for(int c = 0; c < chans; ++c)
                    {
                        const float level = linked ? shared : std::fabs(det[c]);
                        const float gr = reduction(m_ch[c], m_p[c], 8.6858897f * fastLn(level + 1e-9f));
                        if(gr > maxGr) maxGr = gr;
                        g[c] = fastExp2(mk - gr * (1.0f / 6.0205999f));
                    }
                    if(chans == 1) g[1] = g[0];
                    for(int c = 0; c < 2; ++c) io[c][i] = m_ch[c].ring[(m_pos - m_lookahead) & 31u] * g[c];
                    ++m_pos;
                }
                if(!std::isfinite(m_ch[0].sf + m_ch[0].ss + m_ch[1].sf + m_ch[1].ss + float(m_ch[0].z1 + m_ch[0].z2 + m_ch[1].z1 + m_ch[1].z2)))
                { reset(); std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); ++m_faults; maxGr = 0.0f; }
                for(auto& c : m_ch)
                {   // flush the denormal tails once per block
                    if(c.sf < 1e-20f) c.sf = 0.0f;
                    if(c.ss < 1e-20f) c.ss = 0.0f;
                    if(std::fabs(c.z1) < 1e-30) c.z1 = 0.0;
                    if(std::fabs(c.z2) < 1e-30) c.z2 = 0.0;
                }
                m_grDb = maxGr;
                m_minGain = fastExp2(-maxGr * (1.0f / 6.0205999f));
            }
            [[nodiscard]] uint32_t latency() const override { return m_lookahead; }
            [[nodiscard]] bool tailActive() const override { return true; }
            [[nodiscard]] float gainReduction() const override { return m_minGain; }
            // The deepest reduction of the last block, dB (>= 0), for the meter.
            [[nodiscard]] float grDb() const { return m_grDb; }
            uint32_t takeFaults() { const auto c = m_faults; m_faults = 0; return c; }

        private:
            struct Channel
            {
                double z1 = 0, z2 = 0;
                float sf = 0, ss = 0;
                std::array<float, 32> ring{};
            };
            struct Params { float thresh, slope, aA, aAs, aRf, aRs; };

            // One sample of the 2nd-order Butterworth detector high-pass (transposed direct form II, shared coefficients).
            double highPass(Channel& c, const double x) const
            {
                const double y = m_b0 * x + c.z1;
                c.z1 = m_b1 * x - m_a1 * y + c.z2;
                c.z2 = m_b2 * x - m_a2 * y;
                return y;
            }
            // Soft-knee static curve in dB, then the branching smoother. Two stages: the fast one attacks at the set time and releases fast, the slow one builds up over
            // ~300 ms and releases slowly; the applied reduction is the larger of the two, so a short burst lets go quickly and a long hold lets go slowly (auto release).
            static float reduction(Channel& c, const Params& p, const float xdb)
            {
                const float over = xdb - p.thresh;
                float r = 0.0f;
                if(over > 3.0f) r = over * p.slope;
                else if(over > -3.0f) { const float t = over + 3.0f; r = p.slope * t * t * (1.0f / 12.0f); }   // knee width 6: (over + W/2)^2 / (2 W)
                c.sf = r > c.sf ? p.aA * c.sf + (1.0f - p.aA) * r : p.aRf * c.sf + (1.0f - p.aRf) * r;
                c.ss = r > c.ss ? p.aAs * c.ss + (1.0f - p.aAs) * r : p.aRs * c.ss + (1.0f - p.aRs) * r;
                return c.sf > c.ss ? c.sf : c.ss;
            }
            static float coefficient(const double rate, const double ms) { return float(std::exp(-1.0 / (std::max(ms, 0.01) * 0.001 * rate))); }
            void design()
            {
                static constexpr double releaseMs[4] = {100.0, 300.0, 600.0, 1200.0};
                if(m_hpf)
                {
                    const double fc = m_hpf == 1 ? 60.0 : (m_hpf == 2 ? 90.0 : 120.0), w = 2.0 * 3.14159265358979323846 * fc / m_rate;
                    const double cs = std::cos(w), alpha = std::sin(w) / std::sqrt(2.0), a0 = 1.0 + alpha;   // RBJ, Q = 1/sqrt(2)
                    m_b0 = (1.0 + cs) * 0.5 / a0; m_b1 = -(1.0 + cs) / a0; m_b2 = m_b0; m_a1 = -2.0 * cs / a0; m_a2 = (1.0 - alpha) / a0;
                }
                const float slope = 1.0f - 1.0f / m_ratio;
                for(int c = 0; c < 2; ++c)
                {
                    const double tol = m_variance ? (c == 0 ? 1.02 : 0.98) : 1.0;   // left slower and higher, right faster and lower
                    auto& p = m_p[c];
                    // the detector reads the word scale (the master wrap): the mix-level threshold goes down mixLiftDb before the Variance spread, as before the move
                    p.thresh = float((m_thresh - mixLiftDb) * (m_variance ? (c == 0 ? 1.02 : 0.98) : 1.0));
                    p.slope = slope;
                    p.aA = coefficient(m_rate, m_attack * tol);
                    p.aAs = coefficient(m_rate, 300.0 * tol);
                    if(m_release <= 3) p.aRf = p.aRs = coefficient(m_rate, releaseMs[m_release] * tol);
                    else if(m_release == 4) { p.aRf = coefficient(m_rate, 60.0 * tol); p.aRs = coefficient(m_rate, 900.0 * tol); }
                    else p.aRf = p.aRs = coefficient(m_rate, 12.0 * tol);
                }
            }

            double m_rate = 44100.0, m_b0 = 1, m_b1 = 0, m_b2 = 0, m_a1 = 0, m_a2 = 0;
            uint32_t m_lookahead = lookahead;
            float m_thresh = -22.0f + mixLiftDb, m_ratio = 2.0f, m_attack = 10.0f, m_grDb = 0.0f, m_minGain = 1.0f;
            int m_hpf = 1, m_release = 4;
            bool m_link = true, m_variance = false;
            double m_makeupCur = 0.0, m_makeupTarget = 0.0;
            std::array<Channel, 2> m_ch{};
            std::array<Params, 2> m_p{};
            uint32_t m_pos = 0, m_faults = 0;
        };
    }
}
