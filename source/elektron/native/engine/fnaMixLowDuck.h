#pragma once
// Low Duck: a band-split sidechain duck, an insert kind (id 52, key "ins-lowduck"). Our own code. The classic techno move (docs/genres/11-techno-sound-design-gaps.md rows 12 and
// 51): the kick dips only the low end of this sound (everything below Split) so the bass gets out of the kick's way and the highs keep playing, with a drawn dip instead of a
// compressor.
//   * Split: a Linkwitz-Riley 4th order crossover (two Butterworth biquads per branch). The two branches sum back to an all-pass, so with no dip the sound keeps its level
//     at every frequency; only the phase of the low end turns around the split frequency.
//   * The dip: a trig (Key Trigs: the trigs of the source track, scaled by their velocity) or the level of the source track or bus rising through Threshold (Key Audio,
//     fnaMixDuck.h's keys) starts a dip of Depth (low band) and Top (above the split; 0 keeps the highs untouched, a little duck of 2 to 4 dB suits the mids):
//     Attack ramps down linearly, Hold keeps it there, then Release brings it back over its time along the Curve (0 = a straight line, + returns fast at first, - stays
//     down first and returns late: u (1 - c + c u) of the remaining fraction u, c = Curve / 100). A new trig during the hold restarts it; during the release it
//     starts from where the dip is, so nothing jumps.
//   * Attack is fixed at 1 ms and the audio key's Threshold at -38 dB (the Duck's default), because an insert has at most 8 knobs; the phase of the low end (flip,
//     delay) is the separate Low Align (fnaMixLowAlign.h).
// Nothing in process() allocates or calls libm; the filters are designed in setParam. No part of the result depends on how the host splits the blocks.
#include "fnaMixBiquad.h"
#include "fnaMixDuck.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertLowDuck = 52;

        enum LowDuckParam : uint16_t { ldSource, ldKey, ldSplit, ldDepth, ldTop, ldHold, ldRelease, ldCurve, ldCount };

        inline constexpr std::array<ParamSpec, ldCount> lowDuckParams{{
            {ldSource,  "ldsrc",   0,   float(duckMainSource), 1,   0.0f, ParamSpec::Step},
            {ldKey,     "ldkey",   0,   1,     0,      0.0f, ParamSpec::Step},
            {ldSplit,   "ldsplit", 40,  400,   121.0f, 0.0f, ParamSpec::Log},
            {ldDepth,   "lddepth", 0,   100,   90.0f,  0.0f, ParamSpec::Lin},
            {ldTop,     "ldtop",   0,   100,   0,      0.0f, ParamSpec::Lin},
            {ldHold,    "ldhold",  0,   300,   19.0f,  0.0f, ParamSpec::Lin},
            {ldRelease, "ldrel",   20,  1000,  148.0f, 0.0f, ParamSpec::Log},
            {ldCurve,   "ldcurve", -100, 100,  0,      0.0f, ParamSpec::Lin},
        }};

        class LowDuck final : public MixProcessor
        {
        public:
            static constexpr double attackMs = 1.0, thresholdDb = -38.0;
            void setFeed(const TrigFeed* feed) { m_feed = feed; }
            bool prepare(const double rate, const uint32_t) override
            {
                if(!(rate > 0)) return false;
                m_rate = rate;
                m_keyRel = float(1.0 - std::exp(-1.0 / (0.010 * rate)));
                for(size_t i = 0; i < ldCount; ++i) m_p[i] = lowDuckParams[i].def;
                design();
                clearState();
                return true;
            }
            void reset() override { clearState(); }
            void setParam(const uint16_t id, const float value) override
            {
                if(id >= ldCount || !std::isfinite(value)) return;
                m_p[id] = std::clamp(value, lowDuckParams[id].min, lowDuckParams[id].max);
                design();
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                const bool audio = m_p[ldKey] >= 0.5f;
                const int source = int(std::lround(m_p[ldSource]));
                const float* key = audio ? keyOf(source) : nullptr;
                const size_t begin = m_feed ? m_feed->begin : 0, frames = m_feed ? m_feed->keyFrames : 0;
                const bool fed = !audio && m_feed && m_feed->bits && source > 0 && source <= duckTrackSources;
                const size_t bit = size_t(source - 1);
                float minGain = 1.0f, peak = 0.0f;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const size_t f = begin + i;
                    bool trig = false;
                    float vel = 1.0f;
                    if(audio)
                    {
                        const float k = key && f < frames ? key[f] : 0.0f;
                        m_follow = k > m_follow ? k : m_follow + (k - m_follow) * m_keyRel;
                        if(!m_armed && m_follow > m_thr) { m_armed = true; trig = true; }
                        else if(m_armed && m_follow < 0.5f * m_thr) m_armed = false;
                    }
                    else if(fed && f < 32 && m_feed->bits[f].test(bit))
                    {
                        trig = true;
                        if(m_feed->vel) vel = std::clamp(m_feed->vel[f * m_feed->stride + bit], 0.0f, 1.0f);
                    }
                    const float a = stepEnvelope(trig, vel);
                    const float gLow = 1.0f - m_depth * a, gTop = 1.0f - m_top * a;
                    if(gLow < minGain) minGain = gLow;
                    float* io[2] = {l, r};
                    for(int c = 0; c < 2; ++c)
                    {
                        const float x = io[c][i];
                        auto& s = m_f[c];
                        const float low = s.lp2.tick(m_lp, s.lp1.tick(m_lp, x)), high = s.hp2.tick(m_hp, s.hp1.tick(m_hp, x));
                        const float y = low * gLow + high * gTop;
                        io[c][i] = y;
                        peak = std::max(peak, std::fabs(y));
                    }
                }
                for(auto& s : m_f) { s.lp1.flush(); s.lp2.flush(); s.hp1.flush(); s.hp2.flush(); }
                if(!std::isfinite(peak)) { clearState(); return; }
                m_minGain = minGain;
                m_quiet = peak > 1e-9f || m_phase != Idle;
            }
            [[nodiscard]] bool tailActive() const override { return m_quiet; }
            [[nodiscard]] bool neutral() const override { return m_p[ldDepth] < 0.05f && m_p[ldTop] < 0.05f; }
            [[nodiscard]] float gainReduction() const override { return m_minGain; }

        private:
            enum Phase : uint8_t { Idle, Attack, Hold, Release };
            const float* keyOf(const int source) const
            {
                if(!m_feed || source <= 0) return nullptr;
                if(source <= duckTrackSources) { const size_t t = size_t(source - 1); return t < m_feed->keyTracks && m_feed->keyTrack ? m_feed->keyTrack + t * m_feed->keyFrames : nullptr; }
                if(source == duckMainSource) return m_feed->keyMain;
                const size_t b = size_t(source - duckTrackSources - 1);
                return b < m_feed->keyBuses && m_feed->keyBus ? m_feed->keyBus + b * m_feed->keyFrames : nullptr;
            }
            float stepEnvelope(const bool trig, const float vel)
            {
                if(trig)
                {
                    if(m_phase == Hold) { m_holdLeft = m_holdSamples; m_target = std::max(m_target, vel); }
                    else { m_target = vel; m_phase = Attack; }
                }
                switch(m_phase)
                {
                    case Idle: break;
                    case Attack:
                        m_a += m_target * m_attackStep;
                        if(m_a >= m_target) { m_a = m_target; m_phase = Hold; m_holdLeft = m_holdSamples; }
                        break;
                    case Hold:
                        if(m_holdLeft-- <= 0) { m_phase = Release; m_u = 1.0f; m_from = m_a; }
                        break;
                    case Release:
                        m_u -= m_releaseStep;
                        if(m_u <= 0.0f) { m_a = 0.0f; m_phase = Idle; }
                        else m_a = m_from * m_u * (1.0f - m_curve + m_curve * m_u);   // one formula for both signs of the curve
                        break;
                }
                return m_a;
            }
            void design()
            {
                m_lp = BiquadCoef::lowPass(m_p[ldSplit], butterworthQ(1, 0), m_rate);
                m_hp = BiquadCoef::highPass(m_p[ldSplit], butterworthQ(1, 0), m_rate);
                m_depth = m_p[ldDepth] * 0.01f; m_top = m_p[ldTop] * 0.01f;
                m_attackStep = float(1.0 / std::max(1.0, attackMs * 0.001 * m_rate));
                m_holdSamples = int(double(m_p[ldHold]) * 0.001 * m_rate);
                m_releaseStep = float(1.0 / std::max(1.0, double(m_p[ldRelease]) * 0.001 * m_rate));
                m_curve = m_p[ldCurve] * 0.01f;
                m_thr = float(std::pow(10.0, thresholdDb / 20.0));
            }
            void clearState()
            {
                for(auto& s : m_f) s = Filters{};
                m_phase = Idle; m_a = 0.0f; m_u = 0.0f; m_from = 0.0f; m_target = 0.0f; m_holdLeft = 0; m_follow = 0.0f; m_armed = false;
                m_minGain = 1.0f; m_quiet = false;
            }
            struct Filters { BiquadState lp1, lp2, hp1, hp2; };
            const TrigFeed* m_feed = nullptr;
            double m_rate = 44100.0;
            std::array<float, ldCount> m_p{};
            BiquadCoef m_lp{}, m_hp{};
            std::array<Filters, 2> m_f{};
            float m_depth = 0, m_top = 0, m_attackStep = 1, m_releaseStep = 1, m_curve = 0, m_keyRel = 0.01f, m_thr = 0.01f;
            int m_holdSamples = 0, m_holdLeft = 0;
            Phase m_phase = Idle;
            float m_a = 0, m_u = 0, m_from = 0, m_target = 0, m_follow = 0, m_minGain = 1.0f;
            bool m_armed = false, m_quiet = false;
        };
    }
}
