#pragma once
// Amp envelope (docs/MODULAR-CHAIN.md 11c, Radek 2026-11-07): an insert kind for a track's chain, the node the Amp stage swaps to. On a mono track it is a
// VCA at its place in the chain, driven by its own envelope (fnaAmpEnv.h) that starts on the owner track's trigs and releases on its note offs (the
// engine's TrigFeed: the Duck's trig bits plus the note-off bits and the noted flags). On a pooled track (voice pool, Layers) the engine runs one envelope
// per voice at the voice output instead (Engine::renderPolyTrack) and this node is neutral (skipped bit for bit). Gain (the depth of the gain target) 0
// is ungated: neutral. Own code, no port.
#include "fnaAmpEnv.h"
#include "fnaMixDuck.h"
#include "fnaMixProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        inline constexpr uint16_t kindInsertAmpEnv = 72;
        enum AmpEnvParam : uint16_t { ampShape = 0, ampAttack, ampHold, ampDecay, ampSustain, ampRelease, ampCurve, ampGain, ampVel, ampMod };
        // Engine units: shape 0..3 (Pluck, ADSR, AHDSR, MSEG); attack / hold / decay / release the E1 time knobs 0..127; sustain, vel 0..100 %;
        // curve -64..63; gain -100..100 % (the gain target's depth); mod 0..3 (Off, Mod 2, Mod 3, Mod 4: the slot that carries the envelope to more targets,
        // and the MSEG the MSEG shape plays).
        inline constexpr std::array<ParamSpec, 10> ampEnvParams{{
            {ampShape,   "ampshape",   0,   3,   1,   0.0f, ParamSpec::Step},
            {ampAttack,  "ampatk",  0,   127, 0,   0.0f, ParamSpec::Step},
            {ampHold,    "amphold",    0,   127, 0,   0.0f, ParamSpec::Step},
            {ampDecay,   "ampdec",   0,   127, 64,  0.0f, ParamSpec::Step},
            {ampSustain, "ampsus", 0,   100, 100, 0.0f, ParamSpec::Lin},
            {ampRelease, "amprel", 0,   127, 50,  0.0f, ParamSpec::Step},
            {ampCurve,   "ampcurve",   -64, 63,  0,   0.0f, ParamSpec::Step},
            {ampGain,    "ampgain",    -100, 100, 100, 0.0f, ParamSpec::Lin},
            {ampVel,     "ampvel",     0,   100, 0,   0.0f, ParamSpec::Lin},
            {ampMod,     "ampmod",     0,   3,   0,   0.0f, ParamSpec::Step},
        }};

        class AmpEnvInsert final : public MixProcessor
        {
        public:
            // The block's trigger feed (the graph's) and the track whose trigs drive it (the owner of the list it sits in).
            void setFeed(const TrigFeed* feed, const uint16_t track) { m_feed = feed; m_track = track; }
            // Engine, control rate: the owner plays through the voice pool (each voice its own envelope): this node passes the sound.
            void setPooled(const bool pooled) { m_pooled = pooled; }
            // Engine, control rate: the MSEG the MSEG shape plays (the slot named by Mod; null = the type's default points) and its beat sync.
            void setMseg(const mod::mseg::Fields* mseg, const bool sync) { if(mseg != m_mseg || sync != m_sync) { m_mseg = mseg; m_sync = sync; m_dirty = true; } }
            [[nodiscard]] const ampenv::Fields& fields() const { return m_fields; }
            [[nodiscard]] uint8_t modSlot() const { return m_mod; }   // 0 Off, 1..3 = Mod 2..4
            // Once a block (the engine for a pooled owner, process() otherwise): the plan is rebuilt when a knob, the tempo or the MSEG source changed; the
            // MSEG points are re-read every block (an edit of the MSEG lands at the next block; a few copies).
            void refresh()
            {
                if(m_dirty || m_fields.shape == ampenv::Mseg) { m_plan = ampenv::plan(m_fields, m_rate, m_bpm, m_mseg, m_sync); m_dirty = false; }
            }
            [[nodiscard]] const ampenv::Plan& planned() const { return m_plan; }
            bool prepare(const double rate, const uint32_t) override { m_rate = rate > 0 ? rate : 44100.0; m_dirty = true; reset(); return true; }
            void reset() override { m_state = ampenv::State{}; }
            void setTempo(const double bpm) override { if(std::isfinite(bpm) && bpm > 0 && bpm != m_bpm) { m_bpm = bpm; m_dirty = true; } }
            void setParam(const uint16_t id, const float value) override
            {
                if(!std::isfinite(value)) return;
                const auto knob = [&](const int lo, const int hi) { return std::clamp(int(std::lround(value)), lo, hi); };
                switch(id)
                {
                case ampShape: m_fields.shape = uint8_t(knob(0, 3)); break;
                case ampAttack: m_fields.attack = uint8_t(knob(0, 127)); break;
                case ampHold: m_fields.hold = uint8_t(knob(0, 127)); break;
                case ampDecay: m_fields.decay = uint8_t(knob(0, 127)); break;
                case ampSustain: m_fields.sustain = std::clamp(value, 0.0f, 100.0f) * 0.01f; break;
                case ampRelease: m_fields.release = uint8_t(knob(0, 127)); break;
                case ampCurve: m_fields.curve = int8_t(knob(-64, 63)); break;
                case ampGain: m_fields.depth = std::clamp(value, -100.0f, 100.0f) * 0.01f; break;
                case ampVel: m_fields.vel = std::clamp(value, 0.0f, 100.0f) * 0.01f; break;
                case ampMod: m_mod = uint8_t(knob(0, 3)); break;
                default: return;
                }
                m_dirty = true;
            }
            void process(float* l, float* r, const uint32_t n) override
            {
                refresh();
                const auto& p = m_plan;
                const TrigFeed* feed = m_feed;
                const bool fed = feed && feed->bits;
                const float depth = m_fields.depth;
                for(uint32_t i = 0; i < n; ++i)
                {
                    const size_t f = size_t(feed ? feed->begin : 0) + i;
                    if(fed && f < 32)
                    {
                        if(feed->offBits && feed->offBits[f].test(m_track)) ampenv::noteOff(m_state);
                        if(feed->bits[f].test(m_track))
                            ampenv::trigger(m_state, p, feed->vel ? feed->vel[f * feed->stride + m_track] : 1.0f, feed->noted && feed->noted[m_track] != 0);
                    }
                    const float g = ampenv::gainOf(ampenv::step(m_state, p), depth);
                    l[i] *= g; r[i] *= g;
                }
            }
            bool tailActive() const override { return false; }   // it holds no sound; the level check of the chain decides the rest
            bool neutral() const override { return m_pooled || m_fields.depth == 0.0f; }
            [[nodiscard]] const ampenv::State& state() const { return m_state; }
        private:
            const TrigFeed* m_feed = nullptr;
            const mod::mseg::Fields* m_mseg = nullptr;
            uint16_t m_track = 0;
            uint8_t m_mod = 0;
            bool m_pooled = false, m_sync = false, m_dirty = true;
            double m_rate = 44100.0, m_bpm = 120.0;
            ampenv::Fields m_fields{};
            ampenv::Plan m_plan{};
            ampenv::State m_state{};
        };
    }
}
