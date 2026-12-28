#pragma once
// G7 Duck: an insert kind (tracks and buses) that ducks its signal on the triggers of a source track, the classic kick sidechain, and the only ducking in the
// product (the per-track Duck extras were removed 2026-10-24). The envelope is fnaExtraFx.h DuckState ( the source's trig velocity sets it, about 1.5 ms down, Release 20 ms .. 1 s back up, Depth the
// largest dip), driven by the engine's trigger bits of the block (TrigFeed, set by the engine every block and pointed at by the graph). Its gain
// reduction feeds the meter probe. Our own code, no port.
// CAP5 audio key: with Key = Audio the dip follows the level of the source's signal instead of its trigs. The source is a track (1..64: its signal after the
// channel strip, before its inserts and fader) or a bus (65..: its sum after its inserts, before the fader); the engine writes one rectified block per source
// into the TrigFeed key buffers. A track keyed by a track that is processed later in the block, and a bus keyed by a bus that renders later, read the previous
// block of that source (32 frames, 0.7 ms at 44.1 kHz). The follower rises with Attack and falls with Release; the dip starts at Threshold and reaches Depth
// 12 dB above it (a linear ramp of the level, no log in the loop). Trig mode is unchanged.
// Normal levels (2026-11-01): the knob keeps its law on the word scale (-48..0 dB) and the engine hands the Duck its keys x mixToWord (fnaMixGraph.h), so the
// sound is the one it had; the page shows the Threshold at the mix level (contract/schema/effect-kinds.json `show` -35.96..+12.04 dB), the number a meter shows.
#include "fnaExtraFx.h"
#include "fnaMixProcessor.h"
#include "fnaTrackMask.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertDuck = 42;
        inline constexpr int duckSourceBuses = 16;   // sources maxTrackCount + 1 .. maxTrackCount + 16 (129..144) are the buses A..P
        inline constexpr int duckTrackSources = int(maxTrackCount);   // sources 1..128 are the tracks
        // Song form v2 (the continuous bed): source 145 keys on the main mix (everything summed into Main before the master chain) of the previous block, so a
        // track ducked by it rises when the mix is quiet (an inverse sidechain). Audio key only.
        inline constexpr int duckMainSource = duckTrackSources + duckSourceBuses + 1;
        // source: 0 = none, n = track n (1..64), 64 + k = bus k (1 = A); depth 0..127 (127 = silence on a full-level key); release 0..127 (the extras' DREL law, 20 ms .. 1 s);
        // key 0 = the source's trigs, 1 = its audio (CAP5); attack 0..127 = 0.5 .. 50 ms (audio key only); threshold 0..127 = -48 .. 0 dB (audio key only).
        inline constexpr std::array<ParamSpec, 6> insertDuckParams{{
            {0, "source", 0, duckMainSource, 1, 0.0f, ParamSpec::Step},
            {1, "depth", 0, 127, 80, 0.0f, ParamSpec::Lin},
            {2, "release", 0, 127, 64, 0.0f, ParamSpec::Lin},
            {3, "key", 0, 1, 0, 0.0f, ParamSpec::Step},
            {4, "attack", 0, 127, 30, 0.0f, ParamSpec::Lin},
            {5, "threshold", 0, 127, 27, 0.0f, ParamSpec::Lin},   // gain staging: -38 dB on the word scale (was knob 64 = -24 dB at the old track level); the page shows it at the mix level, -25.8 dB
        }};
        // The triggers of the current 32-frame block: bit t of bits[f] = track t triggered at frame f, vel[f * stride + t] its velocity 0..1. begin = the
        // block frame of the segment being processed (a track insert runs in segments).
        struct TrigFeed
        {
            const TrackMask* bits = nullptr;
            const float* vel = nullptr;
            size_t stride = 0;
            uint32_t begin = 0;
            // CAP5: the rectified signal of the current block, keyFrames per source (track t at keyTrack[t * keyFrames], bus k at keyBus[k * keyFrames]).
            const float* keyTrack = nullptr;
            const float* keyBus = nullptr;
            const float* keyMain = nullptr;   // the main mix of the previous block (source duckMainSource)
            size_t keyTracks = 0, keyBuses = 0, keyFrames = 0;
            // Amp envelopes (docs/MODULAR-CHAIN.md 11c): bit t of offBits[f] = track t got a note off at frame f; noted[t] != 0 = the track's last trig ends
            // by a note off (a Monomachine track, a played note), else its gate is computed (an MD trig has no note off).
            const TrackMask* offBits = nullptr;
            const uint8_t* noted = nullptr;
        };

        class InsertDuck final : public MixProcessor
        {
        public:
            void setFeed(const TrigFeed* feed) { m_feed = feed; }
            bool prepare(const double rate, const uint32_t) override { m_rate = rate > 0 ? rate : 44100.0; design(); reset(); return true; }
            void reset() override { m_state.reset(); m_minGain = 1.0f; m_env = 0.0f; m_audioGain = 1.0f; }
            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                if(id == 0) m_source = int(std::lround(std::clamp(value, 0.0f, float(duckMainSource))));
                else if(id == 1) m_depth = std::clamp(value, 0.0f, 127.0f);
                else if(id == 2) m_release = std::clamp(value, 0.0f, 127.0f);
                else if(id == 3) m_audioKey = value >= 0.5f;
                else if(id == 4) m_attack = std::clamp(value, 0.0f, 127.0f);
                else if(id == 5) m_threshold = std::clamp(value, 0.0f, 127.0f);
                else return;
                design();
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                if(m_audioKey) { processAudio(l, r, n); return; }
                float minGain = 1.0f;
                const bool fed = m_feed && m_feed->bits && m_source > 0 && m_source <= duckTrackSources;   // a bus source (129..) has no trigs
                const uint32_t bit = uint32_t(m_source - 1);
                for(uint32_t i = 0; i < n; ++i)
                {
                    const size_t f = size_t(m_feed ? m_feed->begin : 0) + i;
                    const bool trigger = fed && f < 32 && m_feed->bits[f].test(bit);
                    if(!trigger && m_state.idle()) continue;
                    const float g = m_state.step(m_plan, trigger, trigger && m_feed->vel ? m_feed->vel[f * m_feed->stride + bit] : 0.0f);
                    l[i] *= g; r[i] *= g;
                    if(g < minGain) minGain = g;
                }
                if(!m_state.settle()) m_state.reset();
                m_minGain = minGain;
            }
            bool tailActive() const override { return m_audioKey ? (m_env > 1e-6f || m_audioGain != 1.0f) : !m_state.idle(); }
            bool neutral() const override { return m_source == 0 || m_depth == 0.0f; }
            float gainReduction() const override { return m_minGain; }   // the meter probe
        private:
            // The audio-keyed path: follow the rectified key, dip by Depth over the span above Threshold.
            void processAudio(float* l, float* r, const uint32_t n)
            {
                const float* key = nullptr;
                if(m_feed && m_source > 0)
                {
                    if(m_source <= duckTrackSources) { const size_t t = size_t(m_source - 1); if(t < m_feed->keyTracks && m_feed->keyTrack) key = m_feed->keyTrack + t * m_feed->keyFrames; }
                    else if(m_source == duckMainSource) key = m_feed->keyMain;
                    else { const size_t b = size_t(m_source - duckTrackSources - 1); if(b < m_feed->keyBuses && m_feed->keyBus) key = m_feed->keyBus + b * m_feed->keyFrames; }
                }
                const size_t begin = m_feed ? m_feed->begin : 0;
                const size_t frames = m_feed ? m_feed->keyFrames : 0;
                float minGain = 1.0f;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const size_t f = begin + i;
                    const float k = key && f < frames ? key[f] : 0.0f;
                    if(k == 0.0f && m_env == 0.0f) continue;
                    m_env += (k > m_env ? m_attackCoef : m_releaseCoef) * (k - m_env);
                    if(m_env < 1e-7f) m_env = 0.0f;
                    const float x = std::clamp((m_env - m_thr) * m_invSpan, 0.0f, 1.0f);
                    const float g = 1.0f - m_depthLin * x;
                    l[i] *= g; r[i] *= g;
                    if(g < minGain) minGain = g;
                }
                if(!fx::settleState(m_env)) m_env = 0.0f;
                m_audioGain = minGain < 1.0f ? minGain : 1.0f;
                m_minGain = minGain;
            }
            void design()
            {
                m_plan = fx::DuckPlan::from(m_depth, m_release, m_rate);
                m_depthLin = m_depth / 127.0f;
                const double attackMs = 0.5 * std::pow(100.0, double(m_attack) / 127.0);
                m_attackCoef = float(1.0 - std::exp(-1.0 / (attackMs * 0.001 * m_rate)));
                m_releaseCoef = float(1.0 - double(m_plan.releaseCoef));
                m_thr = float(std::pow(10.0, (-48.0 + 48.0 * double(m_threshold) / 127.0) / 20.0));
                m_invSpan = 1.0f / (3.0f * m_thr);   // full depth 12 dB above the threshold (the level ratio 4)
            }
            const TrigFeed* m_feed = nullptr;
            fx::DuckPlan m_plan{};
            fx::DuckState m_state{};
            double m_rate = 44100.0;
            int m_source = 1;
            float m_depth = 80.0f, m_release = 64.0f, m_minGain = 1.0f;
            bool m_audioKey = false;
            float m_attack = 30.0f, m_threshold = 27.0f;
            float m_env = 0.0f, m_audioGain = 1.0f, m_depthLin = 0.0f, m_attackCoef = 0.0f, m_releaseCoef = 0.0f, m_thr = 0.0f, m_invSpan = 0.0f;
        };
    }
}
