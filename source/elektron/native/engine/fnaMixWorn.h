#pragma once
// Worn: noise that plays along, breathing, uneven starts and tape wear in one insert (id 73, key "ins-worn"). Made for the Monomachine's sounds A and B in mdmm (doc/modern-ux/mm-data-contract.md,
// 4.7); our own code, first principles. In this order:
//   1 Vary      every note starts a little differently: it fades in over up to 0.6 s, up to 60 ms late, up to 5 dB softer, up to an octave and a half darker, and slides into its pitch from up
//               to 15 cents away. All drawn anew at each trig of the track the insert sits on. The higher the value, the more notes start late and soft; many still start straight away.
//   2 Breathe   the sound opens and closes by itself: a low pass (from open down to 260 Hz at 100 %) and 9 dB of level. One breath is a rise and a longer fall; its length (+-35 %) and its depth
//               are drawn anew each time. It runs on through notes and rests: a note begins wherever the breath is.
//   3 Noise     a bed that follows the sound: it comes up softly with the first notes, stays through short gaps and falls away 2.5 s behind the last, so it is part of the instrument and does
//               not pump with every note. High-passed (12 dB an octave from 320 to 700 Hz), so it leaves the low end to the instrument. Nothing in it comes round: how busy it is, its colour and
//               its swells wander by themselves, each over times drawn anew between 1.5 and 20 s. Kinds: 0 tape, 1 vinyl, 2 dust (an old disc), 3 rain, 4 shore, 5 air, 6 fire, 7 digital,
//               8 cassette, 9 room, 10 radio, 11 cloth, 12 leaves, 13 paper, 14 steam, 15 sparks, 16 mains hum. 17 to 127 are made, not chosen:
//               each number draws its own mix of crackle, hiss and hum (how much of each, how fine, how bright, 50 or 60 Hz and which of its harmonics, how gusty), always the same one. 100 % is about 12 dB under the sound, 50 % 33 dB under it; the two waters 4 dB lower.
//   4 Wear      tape: wow (up to 22 cents, its speed wanders), flutter (6 cents), saturation, loss of highs (18 kHz down to 4 kHz) and short dropouts.
// Every part is skipped exactly at 0; all at 0 is neutral. Works on a fixed grid of 16 frames, so the result does not depend on the host's blocks. Seeded generators: two runs are equal, and two
// inserts with different seeds differ. process() allocates nothing, takes no lock.
#include "fnaMixDuck.h"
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
        inline constexpr uint16_t kindInsertWorn = 73;
        enum WornParam : uint16_t { wnType, wnNoise, wnBreathe, wnRate, wnVary, wnWear, wnSeed, wnCount };
        inline constexpr std::array<ParamSpec, wnCount> wornParams{{
            {wnType,    "wntype",    0,    127,  0,     0.0f, ParamSpec::Step},
            {wnNoise,   "wnnoise",   0,    100, 0,     0.0f, ParamSpec::Lin},
            {wnBreathe, "wnbreathe", 0,    100, 0,     0.0f, ParamSpec::Lin},
            {wnRate,    "wnrate",    0.02f, 8,  0.15f, 0.0f, ParamSpec::Log},   // breaths a second
            {wnVary,    "wnvary",    0,    100, 0,     0.0f, ParamSpec::Lin},
            {wnWear,    "wnwear",    0,    100, 0,     0.0f, ParamSpec::Lin},
            {wnSeed,    "wnseed",    0,    127, 0,     0.0f, ParamSpec::Step},
        }};

        class Worn final : public MixProcessor
        {
        public:
            static constexpr uint32_t kChunk = 16;

            // The block's trigs (the graph's) and the track whose trigs start the notes.
            void setFeed(const TrigFeed* feed, const uint16_t track) { m_feed = feed; m_track = track; }

            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                m_tick = double(kChunk) / rate;
                size_t n = 1; while(n < size_t(0.030 * rate) + 16) n <<= 1;
                m_mask = n - 1;
                for(auto& c : m_ch) c.line.assign(n, 0.0f);
                for(size_t i = 0; i < wnCount; ++i) m_p[i] = wornParams[i].def;
                reset();
                return true;
            }
            void reset() override
            {
                for(auto& c : m_ch) { std::fill(c.line.begin(), c.line.end(), 0.0f); c.clear(); }
                seed();
                m_phase = 0; m_write = 0;
                m_env = 0.0f;
                m_note = Note{}; m_onset = 1.0f; m_bright = 1.0f;
                m_breath = Breath{}; m_breath.at = 0.3;   // not at a turning point
                m_open = m_breath.value();
                m_wowPhase = m_flutPhase = 1.5 * pi;   // the tape's shortest delay: in tune and hardly late
                m_wander = m_wanderTo = 0.0; m_wanderCount = 0;
                m_delay = m_delayStep = 0.0f; m_slide = 0.0; m_drop = 1.0f; m_dropLeft = m_dropLen = 0;
                m_humC = 1.0f; m_humS = 0.0f; m_since = 1 << 30;
                m_burst = 0.0f; m_busy = m_colour = m_gust = Walk{}; m_wave = Wave{}; m_whC = 1.0f; m_whS = 0.0f;
                for(int i = 0; i < 4; ++i) m_cur[i] = m_target[i];
            }
            void setParam(const uint16_t id, const float value) override
            {
                if(id >= wnCount || !std::isfinite(value)) return;
                const float v = std::clamp(value, wornParams[id].min, wornParams[id].max);
                if(m_p[id] == v) return;
                m_p[id] = v;
                if(id == wnSeed) seed();
                if(id == wnType) blend(int(v));
                m_target[0] = m_p[wnNoise] * 0.01f; m_target[1] = m_p[wnBreathe] * 0.01f; m_target[2] = m_p[wnVary] * 0.01f; m_target[3] = m_p[wnWear] * 0.01f;
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(neutral()) return;
                const TrigFeed* feed = m_feed;
                const bool fed = feed && feed->bits && m_target[2] > 0.0f;
                for(uint32_t done = 0; done < n;)
                {
                    const uint32_t m = std::min(n - done, kChunk - m_phase);
                    if(fed)
                        for(uint32_t i = 0; i < m; ++i)
                            if(const size_t f = size_t(feed->begin) + done + i; f < 32 && feed->bits[f].test(m_track)) note();
                    if(m_phase == 0) plan();
                    chunk(l + done, r + done, m);
                    m_phase = (m_phase + m) % kChunk;
                    done += m;
                }
            }
            bool tailActive() const override { return m_env > 1.0e-5f || m_since < int64_t(0.05 * m_rate); }
            bool pending() const override { return m_since < int64_t(0.05 * m_rate); }
            bool stereo() const override { return m_cur[0] > 0.0f; }
            bool neutral() const override { for(int i = 0; i < 4; ++i) if(m_target[i] > 0.0f || m_cur[i] > 0.0f) return false; return true; }
            // for the test: how open the breath is now (0..1), and the share of the newest note that has come in
            [[nodiscard]] float open() const { return float(m_open); }
            [[nodiscard]] float onset() const { return m_onset; }

        private:
            static constexpr double pi = 3.14159265358979323846;
            static uint32_t next(uint32_t& s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
            static float uni(uint32_t& s) { return float(int32_t(next(s))) * (1.0f / 2147483648.0f); }   // -1 .. 1
            static float u01(uint32_t& s) { return float(next(s) >> 8) * (1.0f / 16777216.0f); }          // 0 .. 1
            static float fastTanh(float x) { x = std::clamp(x, -3.0f, 3.0f); return x * (27.0f + x * x) / (27.0f + 9.0f * x * x); }

            static constexpr int kDrops = 8;
            struct Drops { float y1[kDrops]{}, y2[kDrops]{}, a1[kDrops]{}, a2[kDrops]{}; };   // ringing drops and ticks, side by side (vector code)
            struct Channel
            {
                uint32_t rng = 1;
                std::vector<float> line;
                Drops drops; uint8_t drop = 0;
                float pink[3]{}, n1 = 0, n2 = 0, n3 = 0, n4 = 0, held = 0, b1 = 0, b2 = 0, v1 = 0, tone = 0, h1 = 0, h2 = 0, b3 = 0, b4 = 0;
                void clear() { drops = Drops{}; for(auto& p : pink) p = 0; n1 = n2 = n3 = n4 = held = b1 = b2 = v1 = tone = h1 = h2 = b3 = b4 = 0; }
            };
            struct Note { float attack = 0, wait = 0, level = 1, dark = 0; };
            struct Breath
            {
                double at = 0, length = 1, depth = 1;   // of this breath: how far through it, its length against the set one, how far it opens
                [[nodiscard]] double value() const { const double x = at < 0.4 ? at / 0.4 : 1.0 - (at - 0.4) / 0.6; return depth * (0.5 - 0.5 * std::cos(pi * x)); }
            };

            // A value that wanders between 0 and 1: where to and for how long is drawn anew each time.
            struct Walk
            {
                float value = 0.5f, to = 0.5f; int left = 0; float k = 0.001f;
                void step(uint32_t& s, const double tick, const double shortest, const double longest)
                {
                    if(--left <= 0) { const double t = shortest * std::pow(longest / shortest, double(u01(s))); left = int(t / tick); to = u01(s); k = float(1.0 - std::exp(-tick / (0.4 * t))); }
                    value += (to - value) * k;
                }
            };
            // A wave on the shore: it rises, draws back slower, and the next one waits as long as it likes.
            struct Wave
            {
                double at = 0, rise = 2, fall = 4, rest = 1; float height = 0.7f;
                float step(uint32_t& s, const double tick)
                {
                    at += tick;
                    if(at > rise + fall + rest) { at = 0; rise = 0.8 + 4.5 * double(u01(s)); fall = 2.0 + 7.0 * double(u01(s)); rest = 5.0 * double(u01(s)) * double(u01(s)); height = 0.25f + 0.75f * u01(s); }
                    const double x = at < rise ? at / rise : std::max(0.0, 1.0 - (at - rise) / fall);
                    return height * float(x * x * (3.0 - 2.0 * x));
                }
            };

            // A made noise (kinds from 16 on): what it is mixed from. The parts' shares add up to 1 in power.
            struct Blend
            {
                float hiss = 0, tone = 0.4f, crackle = 0, hum = 0, gusty = 0, burst = 0;
                double fine = 0, pops = 0, low = 1000, high = 6000, ring = 0.8, base = 50;
                float h[9]{};   // of the hum's harmonics 2 to 10
                [[nodiscard]] float level() const { return 0.62f / std::sqrt(tone); }   // a darker hiss is as strong
            };
            void blend(const int type)
            {
                m_made = Blend{};
                if(type < 16) return;
                uint32_t s = uint32_t(type) * 0x9E3779B1u ^ 0x5bd1e995u;
                for(int i = 0; i < 8; ++i) next(s);
                auto& b = m_made;
                const float crackle = u01(s), hiss = u01(s), hum = u01(s);
                float power[3]{0.10f + crackle, 0.06f + hiss * hiss, hum > 0.35f ? 0.05f + 0.6f * hum * hum : 0.0f};
                if(type == 16) { power[0] = 0.02f; power[1] = 0.10f; power[2] = 1.0f; }
                const float sum = power[0] + power[1] + power[2];
                b.crackle = std::sqrt(power[0] / sum); b.hiss = std::sqrt(power[1] / sum); b.hum = std::sqrt(power[2] / sum);
                b.tone = 0.12f + 0.7f * u01(s) * u01(s);
                b.gusty = u01(s);
                b.burst = u01(s) > 0.6f ? 0.4f + 1.4f * u01(s) : 0.0f;
                b.fine = 12.0 * std::pow(30.0, double(u01(s)));
                b.pops = 0.4 * std::pow(20.0, double(u01(s)));
                b.low = 700.0 + 1600.0 * double(u01(s)); b.high = b.low * (1.8 + 2.4 * double(u01(s)));
                b.ring = 0.25 + 1.6 * double(u01(s)) * double(u01(s));
                b.base = (u01(s) > 0.7f ? 60.0 : 50.0) * (1.0 + 0.004 * double(uni(s)));
                float all = 0;
                for(int k = 0; k < 9; ++k) { b.h[k] = (k & 1 ? 1.0f : 0.55f) * (0.25f + 0.75f * u01(s)) / (1.0f + 0.35f * float(k)); all += 0.5f * b.h[k] * b.h[k]; }
                b.h[0] *= 0.5f;   // 100 Hz stays out of the bass's way
                for(auto& h : b.h) h *= 0.11f / std::sqrt(all);
                // fewer ticks: louder ones, up to a point
                b.crackle *= float(1.45 / std::pow(b.fine / 60.0 + b.pops / 4.0 + 0.25, 0.35));
            }

            void seed()
            {
                const uint32_t s = uint32_t(m_p[wnSeed]) * 0x9E3779B1u;
                m_rng = 0xA5A5F00Du ^ s;
                m_ch[0].rng = 0x1F123BB5u ^ (s * 3u + 1u); m_ch[1].rng = 0x6C8E9CF5u ^ (s * 5u + 7u);
                m_noiseRng = 0x3C6EF372u ^ (s * 7u + 3u);
                for(auto* p : {&m_rng, &m_noiseRng, &m_ch[0].rng, &m_ch[1].rng}) { if(!*p) *p = 1; for(int i = 0; i < 8; ++i) next(*p); }
            }

            // A note of the track: how it comes in.
            void note()
            {
                const float v = m_target[2];
                const float a = u01(m_rng), b = u01(m_rng), c = u01(m_rng), d = u01(m_rng), e = uni(m_rng);
                m_note.attack = 0.003f + v * 0.6f * a * a;
                m_note.wait = b > 0.5f ? v * 0.060f * (b - 0.5f) * 2.0f : 0.0f;
                m_note.level = std::pow(10.0f, -5.0f * v * c / 20.0f);
                m_note.dark = v * d;
                m_slide = double(v * e) * 0.0030;   // seconds of delay that go away: 15 cents at the start with the 0.35 s below
                m_onset *= 1.0f - std::min(1.0f, v * 1.5f);
            }

            void plan()
            {
                // before the first sound and after a silence longer than the line nothing is in it that could bend or click
                const bool still = m_since >= int64_t(0.05 * m_rate);
                // with no noise left either, what is set is there at once
                const float k = still && m_env <= 1.0e-5f ? 1.0f : float(1.0 - std::exp(-m_tick / 0.030));
                for(int i = 0; i < 4; ++i)
                {
                    m_cur[i] += (m_target[i] - m_cur[i]) * k;
                    if(std::fabs(m_target[i] - m_cur[i]) < 1.0e-4f) m_cur[i] = m_target[i];
                }
                const auto pole = [&](const double hz) { return float(1.0 - std::exp(-2.0 * pi * std::min(hz, 0.45 * m_rate) / m_rate)); };
                // 1 the note's start
                m_level0 = m_level;
                if(m_cur[2] > 0.0f)
                {
                    if(m_note.wait > 0.0f) m_note.wait -= float(m_tick);
                    else m_onset = std::min(1.0f, m_onset + float(m_tick) / std::max(0.003f, m_note.attack));
                    const float s = m_onset * m_onset * (3.0f - 2.0f * m_onset);
                    const float to = s * m_note.level;
                    m_level = to;
                    m_bright += (1.0f - m_note.dark * (1.0f - 0.55f * s) - m_bright) * float(1.0 - std::exp(-m_tick / 0.050));
                    m_slide *= std::exp(-m_tick / 0.35);
                    if(std::fabs(m_slide) < 1.0e-7) m_slide = 0.0;
                    m_darkK = pole(18000.0 * std::exp2(-3.2 * double(1.0f - m_bright)));
                }
                else { m_level = 1.0f; m_slide = 0.0; m_bright = 1.0f; }
                // 2 the breath
                m_breath.at += m_tick * double(m_p[wnRate]) / m_breath.length;
                if(m_breath.at >= 1.0)
                {
                    m_breath.at -= std::floor(m_breath.at);
                    m_breath.length = std::exp2(0.45 * double(uni(m_rng)));
                    m_breath.depth = 0.55 + 0.45 * double(u01(m_rng));
                }
                m_open = m_breath.value();
                m_gain0 = m_gain;
                if(m_cur[1] > 0.0f)
                {
                    const double shut = double(m_cur[1]) * (1.0 - m_open);
                    m_gain = float(std::pow(10.0, -9.0 * shut / 20.0));
                    m_breathK = pole(18000.0 * std::pow(260.0 / 18000.0, shut));
                }
                else m_gain = 1.0f;
                // 3 the noise
                if(m_cur[0] > 0.0f)
                {
                    // each kind's trim, so that they are about equally loud after the high pass; the two waters lie lower
                    static constexpr float trim[16]{0.610f, 0.507f, 0.347f, 0.309f, 0.389f, 0.251f, 0.452f, 0.292f, 0.335f, 0.537f, 0.407f, 0.422f, 0.596f, 0.716f, 0.944f, 0.733f};
                    m_bed = (m_p[wnType] > 15.0f ? 0.36f : trim[std::min(15, int(m_p[wnType]))]) * std::pow(10.0f, -42.0f * (1.0f - m_cur[0]) / 20.0f) * std::min(1.0f, m_cur[0] * 20.0f);
                    const float h = std::sqrt(m_humC * m_humC + m_humS * m_humS); m_humC /= h; m_humS /= h;
                    m_busy.step(m_noiseRng, m_tick, 1.5, 14.0); m_colour.step(m_noiseRng, m_tick, 2.0, 20.0); m_gust.step(m_noiseRng, m_tick, 0.3, 5.0);
                    m_wave0 = m_wave.step(m_noiseRng, m_tick);
                    m_dens = 0.12f + 2.0f * m_busy.value * m_busy.value;
                    m_swell = m_gust.value;
                    m_hp = pole(320.0 * std::exp2(1.13 * double(m_colour.value)));
                    if(int(m_p[wnType]) == 10) { m_whistleStep = float(2 * std::sin(pi * (900.0 + 1500.0 * double(m_colour.value) + 300.0 * double(m_gust.value)) / m_rate)); }
                }
                // 4 the tape's speed, with the slide into the note
                m_delay += m_delayStep * float(kChunk);
                double sec = 0.0;
                const double wear = double(m_cur[3]);
                if(wear > 0.0 || m_cur[2] > 0.0f)
                {
                    if(--m_wanderCount <= 0) { m_wanderTo = uni(m_rng); m_wanderCount = int(1.3 / m_tick); }
                    m_wander += (m_wanderTo - m_wander) * (1.0 - std::exp(-m_tick / 1.2));
                    const double wow = 0.55 * std::exp2(1.1 * m_wander), flut = 7.5 * std::exp2(0.35 * m_wander);
                    m_wowPhase += 2 * pi * wow * m_tick; if(m_wowPhase > 2 * pi) m_wowPhase -= 2 * pi;
                    m_flutPhase += 2 * pi * flut * m_tick; if(m_flutPhase > 2 * pi) m_flutPhase -= 2 * pi;
                    // no longer than what moves needs: every note comes this much later than the other tracks'
                    const double base = wear * 0.0076 + double(m_cur[2]) * 0.0030;
                    sec = base + wear * (std::min(0.0128 / (2 * pi * wow), 0.0075) * std::sin(m_wowPhase) + 0.0035 / (2 * pi * flut) * std::sin(m_flutPhase)) + m_slide;
                }
                // the base delay comes in slowly, so turning a knob is a small bend and no click; a note after a silence starts with
                // all of it, or it would be 35 cents flat until the delay has come in
                const float to = float(std::max(0.0, sec) * m_rate);
                m_delayStep = (to - m_delay) / float(kChunk);
                if(still && std::fabs(m_delayStep) > 0.02f) { m_delay = to; m_delayStep = 0.0f; }
                m_delayStep = std::clamp(m_delayStep, -0.02f, 0.02f);
                // the tape itself
                m_drop0 = m_drop;
                if(wear > 0.0)
                {
                    m_drive = 1.0f + 2.5f * float(wear); m_make = std::pow(m_drive, -0.75f);
                    m_wearK = pole(18000.0 * std::pow(4000.0 / 18000.0, wear));
                    if(m_dropLeft <= 0 && double(u01(m_rng)) < (0.05 + 1.2 * wear * wear) * m_tick)
                    { m_dropLen = m_dropLeft = int((0.04 + 0.14 * u01(m_rng)) / m_tick); m_dropDepth = float(0.1 + 0.55 * wear) * (0.4f + 0.6f * u01(m_rng)); }
                    if(m_dropLeft > 0) { --m_dropLeft; m_drop = 1.0f - m_dropDepth * 0.5f * (1.0f - std::cos(float(2 * pi) * float(m_dropLeft) / float(std::max(1, m_dropLen)))); }
                    else m_drop = 1.0f;
                }
                else { m_drop = 1.0f; m_dropLeft = 0; }
                // denormals
                const auto z = [](float& v) { if(std::fabs(v) < 1.0e-20f) v = 0.0f; };
                z(m_env);
                for(auto& c : m_ch) { for(auto& y : c.drops.y1) z(y); for(auto& y : c.drops.y2) z(y); for(auto& p : c.pink) z(p); z(c.n1); z(c.n2); z(c.n3); z(c.n4); z(c.b1); z(c.b2); z(c.v1); z(c.tone); z(c.h1); z(c.h2); z(c.b3); z(c.b4); }
            }

            // A tick, a drop, a pop: a short ring somewhere between left and right.
            void strike(const float amp, const double hz, const double ms, const float width)
            {
                const double q = std::exp(-1.0 / (ms * 0.001 * m_rate)), th = 2 * pi * std::min(hz, 0.45 * m_rate) / m_rate;
                const float pan = width * uni(m_noiseRng), sign = uni(m_noiseRng) > 0 ? 1.0f : -1.0f;
                for(int c = 0; c < 2; ++c)
                {
                    auto& h = m_ch[c]; auto& d = h.drops; const int i = h.drop++ % kDrops;
                    d.a1[i] = float(2 * q * std::cos(th)); d.a2[i] = float(-q * q);
                    d.y1[i] = d.y1[i] * 0.3f + sign * amp * std::sqrt(std::max(0.0f, 1.0f + (c ? pan : -pan))) * float(std::sin(th)) * 0.7f;
                }
            }
            // How strong a tick is: most are tiny, a few stand out (a record's own spread).
            float heavy(const float most) { const float u = std::max(0.02f, u01(m_noiseRng)); return std::min(most, 0.05f / u); }
            bool chance(const double perSecond) { return double(u01(m_noiseRng)) < perSecond / m_rate; }

            // Ticks in bursts: one starts `perSecond` times a second and dies away in `seconds`.
            void burst(const double seconds, const double perSecond)
            {
                if(m_burst > 0.02f) m_burst *= 1.0f - 1.0f / float(seconds * m_rate); else m_burst = 0.0f;
                if(perSecond > 0.0 && chance(perSecond)) m_burst = 0.3f + 0.7f * u01(m_noiseRng);
            }

            // What the bed's ticks do in this sample.
            void events(const int type)
            {
                const double dens = double(m_dens);
                const auto r = [&](const double lo, const double hi) { return lo + (hi - lo) * double(u01(m_noiseRng)); };
                switch(type)
                {
                    case 1:   // a played record: fine dust, ticks and now and then a pop. No scratch that comes round with the turn: the ear would count it
                        if(chance(48.0 * dens)) strike(heavy(0.5f), r(2500, 7000), r(0.15, 0.6), 0.6f);
                        if(chance(3.4 * dens)) strike(0.4f + heavy(2.0f), r(900, 3800), r(0.3, 1.6), 0.5f);
                        if(chance(0.22 * dens)) strike(1.5f, r(1100, 2600), r(0.5, 1.6), 0.3f);
                        break;
                    case 2:   // dust: an old, worn disc
                        if(chance(300.0 * dens)) strike(heavy(1.1f), r(1200, 6200), r(0.15, 0.9), 0.35f);
                        if(chance(14.0 * dens)) strike(0.5f + heavy(1.8f), r(700, 2600), r(0.4, 2.0), 0.3f);
                        break;
                    case 3:   // rain: many drops, each with its own pitch, some of them near; it comes and goes
                        if(chance(230.0 * dens)) strike(heavy(0.6f), r(1800, 8000), r(0.3, 1.5), 1.0f);
                        if(chance(4.0 * dens)) strike(0.2f + heavy(0.8f), r(700, 2600), r(1.0, 5.0), 0.9f);
                        break;
                    case 6:   // fire: crackles that come in bursts
                        burst(0.09, 1.7 * dens);
                        if(chance(4 + 380.0 * double(m_burst))) strike(0.12f + heavy(1.5f), r(900, 6200), r(0.2, 1.4), 0.8f);
                        break;
                    case 7:   // digital: torn edges
                        if(chance(6.0 * dens)) strike(1.2f, r(4000, 9000), 0.4, 0.9f);
                        break;
                    case 10:  // radio: atmospherics
                        burst(0.04, 1.1 * dens);
                        if(chance(2 + 260.0 * double(m_burst))) strike(0.1f + heavy(1.2f), r(800, 3000), r(0.3, 1.2), 0.2f);
                        break;
                    case 12:  // leaves: thousands of small ones, moved by gusts
                        if(chance(60 + 900.0 * double(m_swell * m_swell))) strike(heavy(0.45f), r(2600, 9000), r(0.2, 1.1), 1.0f);
                        break;
                    case 13:  // paper: crumpled now and then
                        burst(0.16, 0.75 * dens);
                        if(chance(1.5 + 520.0 * double(m_burst * m_burst))) strike(0.1f + heavy(1.4f), r(1500, 7500), r(0.12, 0.5), 0.6f);
                        break;
                    case 15:  // sparks: single ones, in no hurry
                        if(chance(5.0 * dens)) strike(0.3f + heavy(1.8f), r(2200, 9500), r(0.1, 0.35), 1.0f);
                        if(chance(0.5 * dens)) m_burst = 0.6f;
                        burst(0.03, 0.0);
                        if(m_burst > 0.0f && chance(700.0 * double(m_burst))) strike(0.5f, r(3500, 8000), 0.25, 0.7f);
                        break;
                    default:
                        if(type < 16) break;
                        if(m_made.burst > 0.0f) { burst(0.07, double(m_made.burst) * dens); if(chance(300.0 * double(m_burst))) strike(0.1f + heavy(1.0f), r(m_made.low, m_made.high), r(0.12, m_made.ring), 0.7f); }
                        if(chance(m_made.fine * dens)) strike(heavy(0.6f), r(m_made.low, m_made.high), r(0.12, m_made.ring), 0.7f);
                        if(chance(m_made.pops * dens)) strike(0.4f + heavy(1.6f), r(0.6 * m_made.low, m_made.low * 1.6), r(0.3, 0.5 + 1.5 * m_made.ring), 0.4f);
                        break;
                }
            }

            // A band of noise round `f` (0 .. about 0.5), narrower as `damp` falls.
            static float band(Channel& c, const float in, const float f, const float damp)
            {
                c.b3 += f * c.b4; const float high = in - c.b3 - damp * c.b4; c.b4 += f * high;
                return c.b4 * 1.6f;
            }

            // One sample of the bed's steady part and of its ringing ticks; the kinds are about equally loud (RMS 0.25).
            float bed(Channel& c, const int type)
            {
                const float w = uni(c.rng);
                const auto pink = [&]
                {
                    c.pink[0] = 0.99765f * c.pink[0] + w * 0.0990460f; c.pink[1] = 0.96300f * c.pink[1] + w * 0.2965164f; c.pink[2] = 0.57000f * c.pink[2] + w * 1.0526913f;
                    return (c.pink[0] + c.pink[1] + c.pink[2] + w * 0.1848f) * 0.22f;
                };
                float ring = 0;
                {
                    auto& d = c.drops; float y[kDrops], four[4];
                    for(int i = 0; i < kDrops; ++i) y[i] = d.a1[i] * d.y1[i] + d.a2[i] * d.y2[i];
                    for(int i = 0; i < kDrops; ++i) d.y2[i] = d.y1[i];
                    for(int i = 0; i < kDrops; ++i) d.y1[i] = y[i];
                    for(int i = 0; i < 4; ++i) four[i] = y[i] + y[i + 4];
                    ring = (four[0] + four[1]) + (four[2] + four[3]);
                }
                switch(type)
                {
                    case 1: c.n1 += (pink() - c.n1) * (0.18f + 0.25f * m_colour.value); return 2.0f * ring + 0.16f * c.n1;   // the groove: a soft rush
                    case 2: c.n1 += (pink() - c.n1) * 0.22f; return 1.6f * ring + 0.35f * c.n1;
                    case 3: c.n1 += (pink() - c.n1) * (0.25f + 0.35f * m_colour.value); return 1.7f * ring + (0.15f + 0.45f * m_busy.value) * c.n1;
                    case 4:   // shore: waves that rise and draw back, no two alike
                    {
                        const float s = m_wave0;
                        c.n1 += (pink() - c.n1) * (0.05f + 0.55f * s); c.n2 += (c.n1 - c.n2) * (0.08f + 0.7f * s);
                        return c.n2 * (0.10f + 1.1f * s);
                    }
                    case 5: return band(c, w * 0.42f, 0.12f + 0.20f * m_colour.value, 0.45f) * (0.5f + 0.9f * m_swell);   // air: breath through a slowly moving throat
                    case 6: c.n1 += (pink() - c.n1) * 0.08f; return 1.1f * ring + (0.25f + 0.65f * m_swell) * c.n1;
                    case 7:   // digital: held steps
                        if(u01(c.rng) < 0.02f + 0.16f * m_swell) c.held = float(int(w * 5.0f)) * 0.16f;
                        return 0.65f * (c.held * (0.25f + 0.75f * m_busy.value) + ring);
                    case 8:   // cassette: a softer hiss whose top comes and goes as the tape lies against the head
                        c.n1 += (w * 0.5f - c.n1) * (0.15f + 0.6f * m_gust.value); return c.n1 * (0.8f + 0.4f * m_colour.value);
                    case 9:   // a room: its air, with a colour that moves
                        c.n1 += (pink() - c.n1) * 0.12f; return 0.8f * c.n1 + 0.5f * band(c, w * 0.12f, 0.05f + 0.07f * m_colour.value, 0.25f);
                    case 10:  // radio: a narrow band that fades, a thin whistle that drifts through it
                    {
                        const float fade = 0.2f + 0.8f * m_busy.value;
                        return band(c, w * 0.40f, 0.12f + 0.16f * m_colour.value, 0.55f) * fade + 0.6f * ring + 0.05f * (1.0f - m_busy.value) * m_whS;
                    }
                    case 11:  // cloth: sleeves and strings brushed, grainy
                    {
                        c.held += (std::fabs(uni(c.rng)) - c.held) * 0.006f;
                        const float g = m_swell * m_swell * std::max(0.0f, c.held - 0.42f) * 9.0f;
                        return band(c, w * 0.5f, 0.22f + 0.25f * m_colour.value, 0.8f) * (0.06f + g);
                    }
                    case 12: c.n1 += (pink() - c.n1) * 0.6f; return 1.2f * ring + 0.5f * m_swell * m_swell * c.n1;
                    case 13: c.n1 += (w - c.n1) * 0.3f; return 1.5f * ring + (0.03f + 0.35f * m_burst) * c.n1;
                    case 14:  // steam: a jet that flutters
                    {
                        c.held += (uni(c.rng) - c.held) * 0.004f; const float y = w - c.n1; c.n1 = w;
                        c.n2 += (y - c.n2) * 0.45f; c.n3 += (c.n2 - c.n3) * 0.45f;
                        return c.n3 * 0.4f * (0.35f + 0.65f * m_swell) * (1.0f + 6.0f * c.held);
                    }
                    case 15: c.n1 += (w - c.n1) * 0.5f; return 1.6f * ring + 0.03f * c.n1;
                    case 16:   // hum and the made ones: the hum itself comes in behind the high pass
                        c.n1 += (w - c.n1) * m_made.tone; c.n2 += (c.n1 - c.n2) * std::min(1.0f, m_made.tone * 1.8f);
                        return m_made.crackle * ring + m_made.hiss * m_made.level() * c.n2 * (1.0f - 0.7f * m_made.gusty * (1.0f - m_swell));
                    default:   // tape: hiss that is rough where the sound is loud, a little hum on both sides
                    {
                        c.n2 += (uni(c.rng) - c.n2) * 0.02f;
                        const float y = (w - 0.55f * c.n1) * 0.34f * (1.0f + 5.0f * c.n2); c.n1 = w;
                        c.n3 += (y - c.n3) * 0.62f; c.n4 += (c.n3 - c.n4) * 0.45f;
                        return c.n4 * (1.1f + 0.5f * m_colour.value) + 0.05f * m_humNow;
                    }
                }
            }

            void chunk(float* l, float* r, const uint32_t m)
            {
                float* io[2] = {l, r};
                float peak = 0.0f;
                const float step = 1.0f / float(kChunk);
                const bool vary = m_cur[2] > 0.0f, noise = m_cur[0] > 0.0f, breathe = m_cur[1] > 0.0f, wear = m_cur[3] > 0.0f, late = m_delay != 0.0f || m_delayStep != 0.0f;
                const int type = int(m_p[wnType]);
                const float up = float(1.0 - std::exp(-1.0 / (0.180 * m_rate))), down = float(1.0 - std::exp(-1.0 / (2.5 / 3.0 * m_rate)));
                const double mainsHz = type > 15 ? m_made.base : 50.0;
                const float hc = float(std::cos(2 * pi * mainsHz / m_rate)), hs = float(std::sin(2 * pi * mainsHz / m_rate));
                for(uint32_t i = 0; i < m; ++i)
                {
                    const float t = float(m_phase + i) * step;
                    peak = std::max(peak, std::max(std::fabs(l[i]), std::fabs(r[i])));
                    if(vary)
                    {
                        const float g = m_level0 + (m_level - m_level0) * t;
                        for(int c = 0; c < 2; ++c) { m_ch[c].v1 += (io[c][i] - m_ch[c].v1) * m_darkK; io[c][i] = (m_bright < 0.999f ? m_ch[c].v1 : io[c][i]) * g; }
                    }
                    if(breathe)
                    {
                        const float g = m_gain0 + (m_gain - m_gain0) * t;
                        for(int c = 0; c < 2; ++c) { auto& h = m_ch[c]; h.b1 += (io[c][i] - h.b1) * m_breathK; h.b2 += (h.b1 - h.b2) * m_breathK; io[c][i] = h.b2 * g; }
                    }
                    if(noise)
                    {
                        const float now = 0.5f * (std::fabs(l[i]) + std::fabs(r[i]));
                        m_env += (now - m_env) * (now > m_env ? up : down);
                        if(m_env > 1.0e-6f)
                        {
                            const float hcN = m_humC * hc - m_humS * hs; m_humS = m_humC * hs + m_humS * hc; m_humC = hcN;
                            m_humNow = m_humS + 0.5f * (2.0f * m_humS * m_humC);
                            // the envelope of the sound is about 0.6 of its RMS; the bed's own RMS is about 0.25
                            const float g = m_bed * m_env * 4.0f;
                            events(type);
                            if(type == 10) { m_whC -= m_whistleStep * m_whS; m_whS += m_whistleStep * m_whC; }
                            float mains = 0;
                            if(m_made.hum > 0.0f && type > 15)
                            {
                                float below = m_humS, at = 2.0f * m_humS * m_humC;   // sin(kx) from the two before it
                                for(const float a : m_made.h) { mains += a * at; const float up2 = 2.0f * m_humC * at - below; below = at; at = up2; }
                                mains *= m_made.hum * (0.75f + 0.5f * m_colour.value);
                            }
                            for(int c = 0; c < 2; ++c)
                            {
                                auto& h = m_ch[c]; const float x = bed(h, std::min(type, 16));
                                h.h1 += (x - h.h1) * m_hp; const float y = x - h.h1; h.h2 += (y - h.h2) * m_hp;
                                io[c][i] += (y - h.h2 + mains) * g;
                            }
                        }
                    }
                    if(late)
                    {
                        const float d = std::max(0.0f, m_delay + m_delayStep * float(m_phase + i + 1));
                        for(int c = 0; c < 2; ++c)
                        {
                            auto& line = m_ch[c].line; line[(m_write + i) & m_mask] = io[c][i];
                            const float dd = std::max(1.0f, d); const size_t whole = size_t(dd); const float f = dd - float(whole);
                            const auto at = [&](const size_t k) { return line[(m_write + i + line.size() - k) & m_mask]; };
                            const float a = at(whole - 1), b = at(whole), e = at(whole + 1), h = at(whole + 2);
                            const float c1 = 0.5f * (e - a), c2 = a - 2.5f * b + 2.0f * e - 0.5f * h, c3 = 0.5f * (h - a) + 1.5f * (b - e);
                            const float y = ((c3 * f + c2) * f + c1) * f + b;
                            io[c][i] = d < 1.0f ? io[c][i] + (y - io[c][i]) * d : y;
                        }
                    }
                    if(wear)
                    {
                        const float g = m_drop0 + (m_drop - m_drop0) * t;
                        for(int c = 0; c < 2; ++c)
                        {
                            const float s = fastTanh(io[c][i] * m_drive * m_hot + 0.04f) - m_off;
                            m_ch[c].tone += (s * m_make / m_hot - m_ch[c].tone) * m_wearK; io[c][i] = m_ch[c].tone * g;
                        }
                    }
                }
                m_write = (m_write + m) & m_mask;
                if(peak > 1.0e-9f) m_since = 0; else m_since += m;
            }

            const TrigFeed* m_feed = nullptr;
            uint16_t m_track = 0;
            double m_rate = 44100.0, m_tick = 16.0 / 44100.0;
            std::array<float, wnCount> m_p{};
            float m_cur[4]{}, m_target[4]{};   // noise, breathe, vary, wear
            Channel m_ch[2];
            uint32_t m_rng = 1, m_noiseRng = 1, m_phase = 0;
            Walk m_busy{}, m_colour{}, m_gust{};
            Wave m_wave{};
            Blend m_made{};
            float m_burst = 0, m_dens = 1, m_hp = 0, m_whistleStep = 0, m_whC = 1, m_whS = 0, m_wave0 = 0;
            size_t m_mask = 0, m_write = 0;
            float m_env = 0, m_bed = 0, m_humC = 1, m_humS = 0, m_humNow = 0, m_swell = 0.5f;
            int m_wanderCount = 0, m_dropLeft = 0, m_dropLen = 0;
            Note m_note{};
            float m_onset = 1, m_bright = 1, m_level = 1, m_level0 = 1, m_darkK = 1, m_gain = 1, m_gain0 = 1, m_breathK = 1;
            Breath m_breath{};
            double m_open = 1, m_wowPhase = 0, m_flutPhase = 0, m_wander = 0, m_wanderTo = 0, m_slide = 0;
            float m_delay = 0, m_delayStep = 0, m_drop = 1, m_drop0 = 1, m_dropDepth = 0, m_drive = 1, m_make = 1, m_wearK = 1;
            static constexpr float m_hot = 3.0f, m_off = 0.0399787f;   // the input's level against the curve, and the curve's value for its bias of 0.04
            int64_t m_since = 1 << 30;
        };
    }
}
