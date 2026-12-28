#pragma once
// Dub Echo: a tape-style echo with a freeze and a dub macro, a return kind (id 56, key "dubecho"). Our own code (docs/genres/11-techno-sound-design-gaps.md rows 40, 41 and
// 48). Two delay lines (left and right) of up to 2 s, read with a linear interpolation:
//   write = input x In + (high pass (low pass (low pass (tap)))) x Loop gain;   output = tap x Level.
//   * Time is free (20 ms .. 1.5 s) or synced to the session tempo (1/16, 1/8, 1/8 dotted, 1/4, 1/4 dotted, 1/2; capped at 2 s). A change of time glides over about 60 ms,
//     which bends the pitch of the repeats like turning the delay-time knob of a tape echo. Spread shortens the right line by up to 25 % for a wide pattern.
//   * Feedback 0..100 % is the loop gain 0..0.97: the cap keeps every repeat quieter than the one before, so a tail always dies. Tone is a two-pole low pass and Low cut a
//     one-pole high pass inside the loop, so each repeat is darker and thinner than the last (Low cut 200 Hz is the dub-chord send filter of row 40).
//   * Wow: a slow parabolic wobble of the read position (about 0.6 and 0.77 Hz, up to 0.6 ms), the pitch drift of tape.
//   * Dub: one knob that rides the feedback up toward the cap while Tone drops by up to three quarters and a soft clipper (a cubic around the level of a voiced track)
//     warms what is written to the line, the input and the loop alike, like a hot tape head. It is the "raise the send feedback" move of a dub mix.
//   * Mode (milestone P9): Stereo (the default, as before: each side is its own echo) or Ping-pong: the stereo input is summed to mono and written to the left line only, and what
//     each tap feeds back goes to the other line, so the repeats alternate left, right, left ... every Time (Spread still shortens the right line). The loop passes through both
//     lines, so the cap on Feedback still makes every repeat quieter than the one before and the tail ends. Switching glides over about 10 ms. Stereo is bit-identical to the build
//     before the mode existed.
//   * Freeze: the input is shut (10 ms), the loop gain goes to exactly 1, and the loop's filters, clipper and wow are bypassed, with the delay time held on a whole number of
//     samples so the read needs no interpolation: the content then circles unchanged for as long as Freeze is on (with Dub above 0 the clipper still works on every pass, so
//     the hold slowly gets grittier and quieter). Letting go restores the Feedback cap and the tail ends.
// Gain staging: the clipper works on the level, so the kind sits in the LevelAligned pair. Everything is per sample (no block-rate smoothing), so the host's block split
// changes nothing. The delay lines are allocated in prepare(); process() has no libm and allocates nothing.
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
        inline constexpr uint16_t kindDubEcho = 56;

        // Return parameter ids are one shared name table (level is 13 as in the other returns).
        enum DubEchoParam : uint16_t { dubTime = 20, dubSync = 21, dubFeedback = 22, dubTone = 23, dubLowCut = 24, dubWow = 25, dubSpread = 26, dubFreeze = 27, dubDub = 28, dubMode = 29, dubLevel = 13 };

        inline constexpr std::array<ParamSpec, 11> dubEchoParams{{
            {dubTime,     "dubtime",   20,  1500,  372.0f,  0.0f, ParamSpec::Log},
            {dubSync,     "dubsync",   0,   6,     3,       0.0f, ParamSpec::Step},
            {dubFeedback, "dubfb",     0,   100,   55.0f,   0.0f, ParamSpec::Lin},
            {dubTone,     "dubtone",   500, 12000, 4522.0f, 0.0f, ParamSpec::Log},
            {dubLowCut,   "dublow",    40,  800,   199.0f,  0.0f, ParamSpec::Log},
            {dubWow,      "dubwow",    0,   100,   20.0f,   0.0f, ParamSpec::Lin},
            {dubSpread,   "dubspread", 0,   100,   0,       0.0f, ParamSpec::Lin},
            {dubFreeze,   "dubfreeze", 0,   1,     0,       0.0f, ParamSpec::Step},
            {dubDub,      "dubdub",    0,   100,   0,       0.0f, ParamSpec::Lin},
            {dubLevel,    "level",     0,   100,   100.0f,  0.0f, ParamSpec::Lin},
            {dubMode,     "dubmode",   0,   1,     0,       0.0f, ParamSpec::Step},
        }};

        class DubEchoReturn final : public MixProcessor
        {
        public:
            static constexpr double maxDelaySeconds = 2.0, feedbackCap = 0.97, satReference = 0.5;

            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                m_len = size_t(std::ceil((maxDelaySeconds + 0.05) * rate)) + 8;
                for(auto& r : m_line) r.assign(m_len, 0.0f);
                m_timeGlide = float(1.0 - std::exp(-1.0 / (0.060 * rate)));
                m_gainGlide = float(1.0 - std::exp(-1.0 / (0.010 * rate)));
                m_wowStep[0] = float(0.60 / rate); m_wowStep[1] = float(0.77 / rate);
                for(const auto& s : dubEchoParams) m_p[slotOf(s.id)] = s.def;
                design();
                snapGlides();
                reset();
                return true;
            }
            void reset() override
            {
                for(auto& r : m_line) std::fill(r.begin(), r.end(), 0.0f);
                m_w = 0; m_idle = m_len + 1;
                for(auto& c : m_ch) c = Channel{};
                m_phase[0] = 0.0f; m_phase[1] = 0.37f;
                snapGlides();
            }
            void setParam(const uint16_t id, const float value) override
            {
                const int s = slotOf(id);
                if(s < 0 || !std::isfinite(value)) return;
                m_p[size_t(s)] = std::clamp(value, dubEchoParams[size_t(s)].min, dubEchoParams[size_t(s)].max);
                design();
            }
            void setTempo(const double bpm) override { if(std::isfinite(bpm) && bpm > 1.0) { m_bpm = bpm; design(); } }
            void process(float* l, float* r, const uint32_t n) override
            {
                float* io[2] = {l, r};
                for(uint32_t i = 0; i < n; ++i)
                {
                    m_gain += (m_gainTarget - m_gain) * m_gainGlide;
                    m_in += (m_inTarget - m_in) * m_gainGlide;
                    m_level += (m_levelTarget - m_level) * m_gainGlide;
                    m_hold += (m_holdTarget - m_hold) * m_gainGlide;
                    if(std::fabs(m_holdTarget - m_hold) < 1e-4f) m_hold = m_holdTarget;   // float glides stall short of their target near 1: snap
                    if(std::fabs(m_gainTarget - m_gain) < 1e-4f) m_gain = m_gainTarget;
                    if(std::fabs(m_inTarget - m_in) < 1e-4f) m_in = m_inTarget;
                    m_pp += (m_ppTarget - m_pp) * m_gainGlide;
                    if(std::fabs(m_ppTarget - m_pp) < 1e-4f) m_pp = m_ppTarget;
                    const float in[2] = {l[i], r[i]};   // both inputs before either output is written (the ping-pong sums them)
                    float tapv[2], loopv[2];
                    for(int c = 0; c < 2; ++c)
                    {
                        auto& ch = m_ch[size_t(c)];
                        // the delay time glides to its target (a frozen loop holds a whole number of samples and does not wobble)
                        const double target = m_holdTarget > 0.5f ? std::floor(ch.frozenAt > 0.0 ? ch.frozenAt : double(m_delayTarget[size_t(c)]) + 0.5) : double(m_delayTarget[size_t(c)]);
                        if(m_holdTarget > 0.5f && ch.frozenAt <= 0.0) ch.frozenAt = target;
                        if(m_holdTarget <= 0.5f) ch.frozenAt = 0.0;
                        ch.delay += (target - ch.delay) * double(m_timeGlide);   // double: a float glide of a 9600-sample delay stalls more than a sample short
                        if(std::fabs(target - ch.delay) < 1e-3) ch.delay = target;
                        m_phase[c] += m_wowStep[c]; if(m_phase[c] >= 1.0f) m_phase[c] -= 1.0f;
                        const float x = 2.0f * m_phase[c] - 1.0f, wow = 4.0f * x * (1.0f - std::fabs(x)) * m_wowDepth * (1.0f - m_hold);
                        const float d = std::clamp(float(ch.delay) + wow, 1.0f, float(m_len) - 4.0f);
                        // the tap: d samples behind the write position
                        float rp = float(m_w) - d;
                        if(rp < 0.0f) rp += float(m_len);
                        const size_t i0 = size_t(rp) % m_len, i1 = (i0 + 1) % m_len;
                        const float frac = rp - std::floor(rp);
                        const auto& line = m_line[size_t(c)];
                        const float tap = line[i0] + (line[i1] - line[i0]) * frac;
                        // the loop: low pass x2, high pass, clipper, blended to the raw tap by Freeze
                        ch.lp1 += m_lpCoef * (tap - ch.lp1);
                        ch.lp2 += m_lpCoef * (ch.lp1 - ch.lp2);
                        ch.hp += m_hpCoef * (ch.lp2 - ch.hp);
                        const float f = ch.lp2 - ch.hp;
                        tapv[c] = tap;
                        loopv[c] = f + (tap - f) * m_hold;
                    }
                    for(int c = 0; c < 2; ++c)
                    {
                        // Stereo (m_pp 0): each side feeds back its own loop and takes its own input. Ping-pong (m_pp 1): the loop of the other side comes back in, and only the left line takes the (mono) input.
                        float src = loopv[c], inc = in[c];
                        if(m_pp > 0.0f)
                        {
                            src = loopv[c] + (loopv[1 - c] - loopv[c]) * m_pp;
                            inc = c == 0 ? in[0] + (0.5f * (in[0] + in[1]) - in[0]) * m_pp : in[1] * (1.0f - m_pp);
                        }
                        float fb = src * m_gain;
                        if(std::fabs(fb) < 1e-20f) fb = 0.0f;
                        float w = inc * m_in + fb;
                        if(!std::isfinite(w)) w = 0.0f;
                        if(m_satAmount > 0.0f) w = clip(w);   // the record head saturates what it writes: Dub above 0 warms the input and the loop alike (also when frozen)
                        m_line[size_t(c)][m_w] = w;
                        if(std::fabs(w) > 1e-7f) m_idle = 0;
                        io[c][i] = tapv[c] * m_level;
                    }
                    if(m_idle <= m_len) ++m_idle;
                    if(++m_w >= m_len) m_w = 0;
                }
            }
            [[nodiscard]] bool tailActive() const override { return m_idle <= m_len; }
            [[nodiscard]] bool pending() const override { return tailActive(); }   // echoes up to 2 s apart: the line holds sound until m_idle passes its length
            [[nodiscard]] bool neutral() const override { return false; }

        private:
            struct Channel { double delay = 0.0, frozenAt = 0.0; float lp1 = 0.0f, lp2 = 0.0f, hp = 0.0f; };
            static int slotOf(const uint16_t id)
            {
                for(size_t i = 0; i < dubEchoParams.size(); ++i) if(dubEchoParams[i].id == id) return int(i);
                return -1;
            }
            [[nodiscard]] float clip(const float x) const
            {
                const float u = x * m_satPre, a = std::fabs(u);
                const float g = a >= 1.0f ? 2.0f / 3.0f : a - a * a * a * (1.0f / 3.0f);
                return (u < 0.0f ? -g : g) * m_satPost;
            }
            void snapGlides()
            {
                m_gain = m_gainTarget; m_in = m_inTarget; m_level = m_levelTarget; m_hold = m_holdTarget; m_pp = m_ppTarget;
                for(int c = 0; c < 2; ++c) m_ch[size_t(c)].delay = m_delayTarget[size_t(c)];
            }
            void design()
            {
                const float time = m_p[0];
                const int sync = std::clamp(int(m_p[1] + 0.5f), 0, 6);
                static constexpr double beats[7] = {0.0, 0.25, 0.5, 0.75, 1.0, 1.5, 2.0};
                double ms = sync == 0 ? double(time) : beats[sync] * 60000.0 / m_bpm;
                ms = std::clamp(ms, 5.0, maxDelaySeconds * 1000.0);
                const double spread = double(m_p[6]) * 0.01 * 0.25;
                m_delayTarget[0] = float(ms * 0.001 * m_rate);
                m_delayTarget[1] = float(ms * (1.0 - spread) * 0.001 * m_rate);
                const double fb = double(m_p[2]) * 0.01 * feedbackCap, dub = double(m_p[8]) * 0.01;
                const bool freeze = m_p[7] >= 0.5f;
                m_holdTarget = freeze ? 1.0f : 0.0f;
                m_inTarget = freeze ? 0.0f : 1.0f;
                m_gainTarget = float(freeze ? 1.0 : std::min(feedbackCap, fb + dub * (feedbackCap - fb)));
                const double toneHz = double(m_p[3]) * (1.0 - 0.75 * dub);
                m_lpCoef = float(1.0 - std::exp(-2.0 * 3.14159265358979323846 * toneHz / m_rate));
                m_hpCoef = float(1.0 - std::exp(-2.0 * 3.14159265358979323846 * double(m_p[4]) / m_rate));   // the low pass whose complement is the high pass
                m_satAmount = float(dub);
                m_satPre = float((1.0 + 3.0 * dub) / satReference);
                m_satPost = float(satReference / (1.0 + 3.0 * dub));
                m_wowDepth = float(double(m_p[5]) * 0.01 * 0.0006 * m_rate);
                m_levelTarget = m_p[9] * 0.01f;
                m_ppTarget = m_p[10] >= 0.5f ? 1.0f : 0.0f;
            }
            double m_rate = 44100.0, m_bpm = 120.0;
            std::array<float, 11> m_p{};
            std::array<std::vector<float>, 2> m_line;
            size_t m_len = 0, m_w = 0, m_idle = 0;
            std::array<Channel, 2> m_ch{};
            float m_phase[2] = {0.0f, 0.37f}, m_wowStep[2] = {0.0f, 0.0f};
            float m_timeGlide = 0.001f, m_gainGlide = 0.002f;
            float m_delayTarget[2] = {1.0f, 1.0f};
            float m_gain = 0, m_gainTarget = 0, m_in = 1, m_inTarget = 1, m_level = 1, m_levelTarget = 1, m_hold = 0, m_holdTarget = 0, m_pp = 0, m_ppTarget = 0;
            float m_lpCoef = 0.5f, m_hpCoef = 0.01f, m_satAmount = 0, m_satPre = 2, m_satPost = 0.5f, m_wowDepth = 0;
        };
    }
}
