#pragma once

#include "fnaFilterPairCandidate.h"
#include "fnaMdTrackChainFloat.h"
#include "fnaProfile.h"
#include "fnaTrackAmplitudeModulation.h"
#include "fnaTrackAmAudioCandidate.h"
#include "fnaTrackDrive.h"
#include "fnaTrackDriveAudioCandidate.h"
#include "fnaTrackEq.h"
#include "fnaTrackEqAudioCandidate.h"
#include "fnaTrackRateReduction.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Fixed 32-frame, stereo, analysis-only composition of the shared MD track
    // candidates: AM -> EQ -> upper/lower filter pair -> SRR -> drive/DC.
    // It is not connected to live MdTrackProcessor, voices, locks or smoothing.
    // See MD-RECOVERED-CHAIN-COMPARISON.md and MD-FILTER-TRANSITIONS.md for the
    // bounded domains and known candidate residuals of the component stages.
    class MdTrackBlockCandidate
    {
    public:
        static constexpr double sampleRate = 44100.0;
        static constexpr size_t framesPerBlock = 32;
        using Controls = std::array<double, 9>; // AMD, AMF, EQF, EQG, FLTF, FLTW, FLTQ, SRR, DIST
        using Audio = std::array<float, framesPerBlock>;
        // K4 (docs/UI.md (Kit page UX, v2: the Kit page with the sampler merged (2026-10-24)) section 4.4): a real stage bypass. A bypassed stage is not run at all: its input is its output, and the stages after it see
        // the same signal as before. Bits: 1 AM, 2 EQ, 4 filter pair, 8 colour (SRR and drive). A stage that is newly bypassed forgets its history, so
        // it starts clean when it comes back. The mask is a per-track setting; it is not a control word and nothing here allocates.
        static constexpr uint8_t bypassAm = 1, bypassEq = 2, bypassFilter = 4, bypassColour = 8, bypassAll = 15;
        // The product renders `AudioPath::Float` (owner decision, Radek 2026-11-01: our own float maths, "sounds the same" is the bar): the live route
        // (generated AM, raw EQ, raw drive) runs fnaMdTrackChainFloat.h on the same plans, the control maths (words, plans, the filter transition) shared.
        // `AudioPath::Exact` is the recovered integer chain, kept as the test oracle (fnaMdChainFloatTest, the stage gates, `mdchain=exact` in the
        // benchmarks). The nominal analysis routes are always exact.
        enum class AudioPath : uint8_t { Float, Exact };
        // FNA_MDCHAIN=exact in the environment starts a process on the oracle (test and benchmark convenience; read once, never in the audio thread).
        static AudioPath& defaultPath()
        {
            static AudioPath path = [] { const char* e = std::getenv("FNA_MDCHAIN"); return e && std::strcmp(e, "exact") == 0 ? AudioPath::Exact : AudioPath::Float; }();
            return path;
        }
        void setAudioPath(const AudioPath path) { if(path == m_path) return; m_path = path; m_float.reset(); m_fixed = false; m_idleGlideDue = true; }
        AudioPath audioPath() const { return m_path; }
        void setBypass(uint8_t mask)
        {
            mask &= bypassAll;
            if(mask == m_bypass) return;
            const uint8_t now = uint8_t(mask & ~m_bypass);
            if(now & bypassAm) { m_am.reset(); m_generatedAm.reset(); }
            if(now & bypassEq) { m_eq.reset(); for(auto& eq : m_rawEq) eq.reset(); m_float.resetEq(); }
            if(now & bypassFilter) { for(auto& filter : m_filter) filter.reset(); m_float.resetFilter(); }
            if(now & bypassColour) { m_srr.reset(); m_drive.reset(); for(auto& drive : m_rawDrive) drive.reset(); m_float.resetDrive(); }
            m_bypass = mask;
            m_fixed = false;
            m_idleGlideDue = true;
        }
        uint8_t bypass() const { return m_bypass; }

        // Modular chain C5 (docs/MODULAR-CHAIN.md section 5, DSP-HANDOFF "C5"): the stages as units that can change places. The four stages keep their objects and their words; only the order they run
        // in changes (the float route, the product's). An order is a permutation of the stage ids 0 AM, 1 EQ, 2 filter pair, 3 colour (SRR then drive), written as its Lehmer index 0..23; 0 is the original
        // order AM -> EQ -> filter -> colour and runs the original code path bit for bit (fnaMixGoldenTest, fnaLiveBenchmark and fnaChainFreeTest pin it). A new order forgets every stage's history (the engine
        // makes the change at the bottom of the 10 ms dip, where the signal is 0) and never takes the silent-state shortcut (m_fixed), whose proof reads the original order. The recovered integer route
        // (AudioPath::Exact, the test oracle) ignores the order.
        static constexpr uint8_t orderCount = 24;
        static constexpr std::array<uint8_t, 4> orderOf(uint8_t index)
        {
            std::array<uint8_t, 4> pool{0, 1, 2, 3}, out{};
            const uint8_t digit[3] = {uint8_t(index / 6), uint8_t((index % 6) / 2), uint8_t(index % 2)};
            for(uint8_t i = 0; i < 4; ++i)
            {
                const uint8_t d = i < 3 ? digit[i] : uint8_t(0);
                out[i] = pool[d];
                for(uint8_t j = d; j + 1 < 4 - i; ++j) pool[j] = pool[j + 1];
            }
            return out;
        }
        bool setOrder(const uint8_t index)
        {
            if(index >= orderCount) return false;
            if(index == m_order) return true;
            m_order = index;
            m_stageOrder = orderOf(index);
            m_float.reset();
            m_srr.reset();
            m_fixed = false;
            m_idleGlideDue = true;
            return true;
        }
        uint8_t order() const { return m_order; }

        // Every stage swappable (docs/MODULAR-CHAIN.md 11b): effect nodes that sit among the four stages. The owner (the engine) runs them through the hook,
        // a range [first, last) of its node list on the block's own samples (in place, both channels). before[k] = how many nodes run before the stage at
        // order position k (non-decreasing); the nodes [before[3], end) run after the last stage (a track keeps end = before[3]: its later nodes run in the
        // mix graph as before; a layer lane, which has no mix graph place of its own, sets end to its node count). A split of all zeros with end 0 is the
        // plain chain: the original code path, bit for bit. Any other split takes the ordered route (as a new order does) and forgets no stage state:
        // the engine changes it at the bottom of the 10 ms dip. The recovered integer route (the test oracle) ignores it, as it ignores the order.
        using InsertHook = void (*)(void* context, uint8_t first, uint8_t last, float* left, float* right);
        struct Split
        {
            std::array<uint8_t, 4> before{};
            uint8_t end = 0;
            bool operator==(const Split& o) const { return before == o.before && end == o.end; }
            bool operator!=(const Split& o) const { return !(*this == o); }
            [[nodiscard]] bool active() const { return end != 0 || before[0] != 0 || before[1] != 0 || before[2] != 0 || before[3] != 0; }
        };
        void setInsertHook(const InsertHook hook, void* const context) { m_hook = hook; m_hookContext = context; }
        bool setSplit(const Split& split)
        {
            for(size_t k = 1; k < 4; ++k) if(split.before[k] < split.before[k - 1]) return false;
            if(split.end != 0 && split.end < split.before[3]) return false;
            if(split == m_split) return true;
            m_split = split;
            m_fixed = false;
            m_idleGlideDue = true;
            return true;
        }
        [[nodiscard]] const Split& split() const { return m_split; }

        // All nine values are immediate nominal integer controls in 0..127.
        // AM/SRR/drive use the documented 128x DSP-domain conversion; EQ uses
        // the recovered stage gain /8; filter controls use nominal*128 words.
        // No FNA control ramp is applied. FilterPairCandidate retains its own
        // evidence-derived 32-frame coefficient transition.
        bool configure(const Controls& controls, const TableSource filterSource = TableSource::Fna)
        {
            for(const auto value : controls)
                if(!std::isfinite(value) || value < 0 || value > 127 || std::floor(value) != value)
                    return false;

            auto am = m_am;
            auto generatedAm = m_generatedAm;
            auto eq = m_eq;
            auto pairs = m_filter;
            auto srr = m_srr;
            auto drive = m_drive;

            if(!am.configure(controls[0] * 128.0, controls[1] * 128.0, 0) ||
               !generatedAm.configure(static_cast<uint32_t>(controls[0] * 128),
                                      static_cast<uint32_t>(controls[1] * 128))) return false;
            TrackEqCandidate::Design eqDesign;
            if(!TrackEqCandidate::designFromReferenceControls(sampleRate, controls[2], controls[3], eqDesign))
                return false;
            eqDesign.gain /= 8.0;
            if(!eq.configure(sampleRate, eqDesign, 0)) return false;

            const std::array<uint16_t, 3> filterControls{
                static_cast<uint16_t>(controls[4] * 128.0),
                static_cast<uint16_t>(controls[5] * 128.0),
                static_cast<uint16_t>(controls[6] * 128.0)
            };
            FilterPairCandidate::Plan filterPlan;
            if(!FilterPairCandidate::prepare(filterControls, filterPlan, filterSource)) return false;
            for(auto& channel : pairs) if(!channel.setPlan(filterPlan)) return false;

            if(!srr.configure(controls[7] * 128.0, 0) ||
               !drive.configure(controls[8] * 128.0, 0)) return false;

            m_am = am;
            m_generatedAm = generatedAm;
            m_eq = eq;
            m_filter = pairs;
            m_filterPlan = filterPlan;
            m_idleGlideDue = true;
            m_srr = srr;
            m_drive = drive;
            m_controls = controls;
            m_configured = true;
            return true;
        }

        // Live route: AM, filter and SRR from published raw control words (the 128x DSP
        // domain, not nominal knobs: a smoothed word need not be a multiple of 128). Words
        // are AMD, AMF, EQF, EQG, FLTF, FLTW, FLTQ, SRR, DIST; EQF/EQG/DIST are ignored
        // here, the caller supplies EQ and drive through configureRawEq/configureRawDrive.
        // Requires a prior configure(). Atomic; invalid words leave everything untouched.
        bool configureWords(const std::array<uint16_t, 9>& words, const TableSource filterSource = TableSource::Fna)
        {
            if(!m_configured) return false;
            for(const auto word : words) if(word > 16383) return false;
            m_fixed = false;
            auto am = m_am;
            auto generatedAm = m_generatedAm;
            auto pairs = m_filter;
            auto srr = m_srr;
            if(!am.configure(double(words[0]), double(words[1]), 0) ||
               !generatedAm.configure(uint32_t(words[0]), uint32_t(words[1]))) return false;
            FilterPairCandidate::Plan filterPlan;
            if(!FilterPairCandidate::prepare({words[4], words[5], words[6]}, filterPlan, filterSource)) return false;
            for(auto& channel : pairs) if(!channel.setPlan(filterPlan)) return false;
            if(!srr.configure(double(words[7]), 0)) return false;
            m_am = am;
            m_generatedAm = generatedAm;
            m_filter = pairs;
            m_filterPlan = filterPlan;
            m_idleGlideDue = true;
            m_srr = srr;
            return true;
        }

        // Explicit original-domain experiment override. Coefficients are provided
        // by the caller, never stored reference assets. First selection starts at
        // zero EQ history; later coefficient edits preserve raw EQ state. Normal
        // configure() calls retain this override; prepare/new object clears it.
        bool configureRawEq(const TrackEqAudioCandidate::Coefficients& coefficients)
        {
            if(!m_configured) return false;
            for(auto value : coefficients) if(value < -8388608 || value > 8388607) return false;
            m_fixed = false;
            m_rawEqCoefficients = coefficients;
            m_rawEqEnabled = true;
            return true;
        }

        // Raw gain words are supplied by the analysis caller. First selection
        // starts zero history; subsequent plan/nominal edits preserve raw state.
        // No gain table or nominal-to-raw gain designer is embedded here.
        bool configureRawDrive(const TrackDriveAudioCandidate::Plan& plan)
        {
            if(!m_configured || plan.inputGain < -8388608 || plan.inputGain > 8388607 ||
               plan.outputGain < -8388608 || plan.outputGain > 8388607) return false;
            m_rawDrivePlan = plan;
            m_rawDriveEnabled = true;
            return true;
        }

        // Select recovered generated-wave AM for this experiment. First selection
        // uses its zero phase; subsequent configuration preserves the exact phase.
        // The shared prepared wave must be supplied to processBlock().
        bool enableGeneratedAm()
        {
            if(!m_configured) return false;
            m_fixed = false;
            m_generatedAmEnabled = true;
            return true;
        }

        // Exactly one full block is admitted. The arrays and component copies are
        // fixed-size; no allocation occurs. Invalid pointers or non-finite source
        // data leave processor state and caller outputs unchanged. Exact in-place
        // and swapped input-lane aliases are safe because writes happen after
        // compute; output lanes must be distinct to preserve stereo.
        bool processBlock(const float* inputLeft, const float* inputRight,
                          float* outputLeft, float* outputRight, const GeneratedMdWave* wave = nullptr)
        {
            if(!m_configured || !inputLeft || !inputRight || !outputLeft || !outputRight ||
               outputLeft == outputRight || (m_generatedAmEnabled && !wave))
                return false;
            for(size_t n = 0; n < framesPerBlock; ++n)
                if(!std::isfinite(inputLeft[n]) || !std::isfinite(inputRight[n])) return false;
            if(m_path == AudioPath::Float && m_generatedAmEnabled && m_rawEqEnabled && m_rawDriveEnabled)
                return processFloat(inputLeft, inputRight, outputLeft, outputRight, *wave);

            // M52: a track whose input is all zero and whose AM / EQ / filter state came back to itself after a block is at a fixed point: the same
            // block would give the same output, so that output is replayed (the AM phase is advanced) until the input or a control changes.
            // Only the live route (generated AM, raw EQ, raw drive) takes part. Bit-identical to computing the block.
            const bool fixedEligible = m_generatedAmEnabled && m_rawEqEnabled && m_rawDriveEnabled;
            bool zeroInput = fixedEligible;
            if(zeroInput)
                for(size_t n = 0; n < framesPerBlock; ++n) zeroInput = zeroInput && inputLeft[n] == 0.0f && inputRight[n] == 0.0f;
            if(!zeroInput) m_fixed = false;
            const bool replay = zeroInput && m_fixed;
            FNA_LAP_BEGIN(lap);
            auto am = m_am;
            auto generatedAm = m_generatedAm;
            auto eq = m_eq;
            auto pairs = m_filter;
            auto srr = m_srr;
            auto drive = m_drive;
            auto rawEq = m_rawEq;
            auto rawDrive = m_rawDrive;
            FilterPairCandidate::Audio filteredLeft{}, filteredRight{};
            if(replay)
            {
                if(!(m_bypass & bypassAm)) generatedAm.advance(uint32_t(framesPerBlock));
                filteredLeft = m_fixedLeft;
                filteredRight = m_fixedRight;
            }
            else
            {
                Audio eqLeft{}, eqRight{};
                TrackEqAudioCandidate::Audio amLeft{}, amRight{};
                FNA_LAP(lap, tcCopy);
                if(m_generatedAmEnabled)
                {
                    for(size_t n = 0; n < framesPerBlock; ++n)
                        if(!quantizePcm24(inputLeft[n], amLeft[n]) ||
                           !quantizePcm24(inputRight[n], amRight[n])) return false;
                    // Both lanes start from the same phase and consume the same
                    // number of samples. Commit one phase, never advance per lane.
                    auto rightAm = generatedAm;
                    if(!(m_bypass & bypassAm) &&
                       (!generatedAm.processBlock(*wave, amLeft, amLeft) ||
                        !rightAm.processBlock(*wave, amRight, amRight))) return false;
                }
                FNA_LAP(lap, tcGenAm);
                for(size_t n = 0; n < framesPerBlock; ++n)
                {
                    const bool skipAm = (m_bypass & bypassAm) != 0;
                    const float amplitudeLeft = m_generatedAmEnabled
                        ? static_cast<float>(double(amLeft[n]) * q23Inverse) : skipAm ? inputLeft[n] : am.process(inputLeft[n]);
                    const float amplitudeRight = m_generatedAmEnabled
                        ? static_cast<float>(double(amRight[n]) * q23Inverse) : skipAm ? inputRight[n] : am.process(inputRight[n]);
                    if(m_rawEqEnabled)
                    {
                        if(!m_generatedAmEnabled &&
                           (!quantizePcm24(amplitudeLeft, amLeft[n]) ||
                            !quantizePcm24(amplitudeRight, amRight[n]))) return false;
                    }
                    else
                    {
                        const bool skipEq = (m_bypass & bypassEq) != 0;
                        eqLeft[n] = skipEq ? amplitudeLeft : eq.process(amplitudeLeft, 0);
                        eqRight[n] = skipEq ? amplitudeRight : eq.process(amplitudeRight, 1);
                        if(!std::isfinite(eqLeft[n]) || !std::isfinite(eqRight[n])) return false;
                    }
                    if(!m_generatedAmEnabled && !(m_bypass & bypassAm)) am.advanceFrame();
                }

                FNA_LAP(lap, tcAmEq);
                FilterPairCandidate::Audio filterLeft{}, filterRight{};
                if(m_rawEqEnabled && (m_bypass & bypassEq))
                {
                    for(size_t n = 0; n < framesPerBlock; ++n) { filterLeft[n] = amLeft[n]; filterRight[n] = amRight[n]; }
                }
                else if(m_rawEqEnabled)
                {
                    if(!rawEq[0].processBlock(m_rawEqCoefficients, amLeft, filterLeft) ||
                       !rawEq[1].processBlock(m_rawEqCoefficients, amRight, filterRight)) return false;
                }
                else
                    for(size_t n = 0; n < framesPerBlock; ++n)
                    {
                        if(!quantizePcm24(eqLeft[n], filterLeft[n]) ||
                           !quantizePcm24(eqRight[n], filterRight[n])) return false;
                    }
                FNA_LAP(lap, tcQuant);
                if(m_bypass & bypassFilter) { filteredLeft = filterLeft; filteredRight = filterRight; }
                else if(!FilterPairCandidate::processBlockStereo(pairs[0], pairs[1], filterLeft, filteredLeft, filterRight, filteredRight)) return false;
                if(zeroInput)
                {
                    m_fixed = rawEq[0].state() == m_rawEq[0].state() && rawEq[1].state() == m_rawEq[1].state() &&
                              pairs[0].state() == m_filter[0].state() && pairs[1].state() == m_filter[1].state();
                    if(m_fixed) { m_fixedLeft = filteredLeft; m_fixedRight = filteredRight; }
                }
            }

            FNA_LAP(lap, tcFilter);
            Audio resultLeft{}, resultRight{};
            TrackDriveAudioCandidate::Audio driveLeft{}, driveRight{};
            for(size_t n = 0; n < framesPerBlock; ++n)
            {
                const float left = static_cast<float>(double(filteredLeft[n]) * q23Inverse);
                const float right = static_cast<float>(double(filteredRight[n]) * q23Inverse);
                if(m_bypass & bypassColour) { resultLeft[n] = left; resultRight[n] = right; continue; }
                const auto reducedLeft = srr.process(left, 0);
                const auto reducedRight = srr.process(right, 1);
                if(m_rawDriveEnabled)
                {
                    if(!quantizePcm24(reducedLeft, driveLeft[n]) ||
                       !quantizePcm24(reducedRight, driveRight[n])) return false;
                }
                else
                {
                    resultLeft[n] = drive.process(reducedLeft, 0);
                    resultRight[n] = drive.process(reducedRight, 1);
                    if(!std::isfinite(resultLeft[n]) || !std::isfinite(resultRight[n])) return false;
                }
            }

            FNA_LAP(lap, tcSrrDrive);
            if(m_rawDriveEnabled && !(m_bypass & bypassColour))
            {
                if(!rawDrive[0].processBlock(m_rawDrivePlan, driveLeft, driveLeft) ||
                   !rawDrive[1].processBlock(m_rawDrivePlan, driveRight, driveRight)) return false;
                for(size_t n = 0; n < framesPerBlock; ++n)
                {
                    resultLeft[n] = static_cast<float>(double(driveLeft[n]) * q23Inverse);
                    resultRight[n] = static_cast<float>(double(driveRight[n]) * q23Inverse);
                }
            }

            FNA_LAP(lap, tcRawDrive);
            m_am = am;
            m_generatedAm = generatedAm;
            m_eq = eq;
            m_rawEq = rawEq;
            m_rawDrive = rawDrive;
            m_filter = pairs;
            m_srr = srr;
            m_drive = drive;
            for(size_t n = 0; n < framesPerBlock; ++n)
            {
                outputLeft[n] = resultLeft[n];
                outputRight[n] = resultRight[n];
            }
            FNA_LAP(lap, tcCommit);
            return true;
        }

        // Analysis reset only: clears phase, recurrences, held samples and drive
        // history while retaining all configured nominal controls and filter plan.
        void reset()
        {
            m_fixed = false;
            m_idleGlideDue = true;
            m_am.reset();
            m_generatedAm.reset();
            m_eq.reset();
            for(auto& eq : m_rawEq) eq.reset();
            for(auto& filter : m_filter) filter.reset();
            m_srr.reset();
            m_drive.reset();
            for(auto& drive : m_rawDrive) drive.reset();
            m_float.reset();
        }

        // Idle rest (Engine::renderTracks): a chain whose input is zero and whose state is a fixed point still moves three things per block, the generated
        // AM phase and the two SRR phases (they count on whatever the input is). The engine skips such a block and runs just those counters instead
        // (advanceIdle: the same functions as the block uses, fed zeros), and its state comparison leaves the three phases out. Bit-exact by construction.
        // The filter transitions follow the words too (TASKS 17, 2026-11-01): a block that runs glides its coefficients from the last block's target to this
        // one's, so a word a modulator moved while the chain rested would otherwise meet the woken chain as a glide from a stale target. One skipped
        // block per call (the engine calls it once per 32-frame block); where the words did not move it changes nothing.
        void advanceIdle(const uint32_t frames)
        {
            if(m_generatedAmEnabled && !(m_bypass & bypassAm)) m_generatedAm.advance(frames);
            if(!(m_bypass & bypassColour)) m_srr.advanceZero(frames);
            if(m_idleGlideDue && !(m_bypass & bypassFilter) && m_configured)
            {
                if(m_path == AudioPath::Float && m_generatedAmEnabled && m_rawEqEnabled && m_rawDriveEnabled)
                    m_float.skipFilter(m_filterPlan.lowerIndex, m_filterPlan.lower.wide, m_filterPlan.upperIndex, m_filterPlan.upper.wide);
                else for(auto& pair : m_filter) pair.skipBlock();
                m_idleGlideDue = false;   // the transitions now stand on the plan: a further skipped block changes nothing until the plan or the filter state moves
            }
        }
        // True when skipping is sound once the block was silent and its state unchanged: with the SRR running, the stage before it must be at rest on
        // exact zeros too (a held sample taken from it would differ with the phase) and the SRR must hold zero.
        bool idleRestable() const
        {
            if(m_bypass & bypassColour) return true;
            if(!m_fixed) return false;
            for(size_t n = 0; n < framesPerBlock; ++n) if(m_fixedLeft[n] != 0 || m_fixedRight[n] != 0) return false;
            return m_srr.state(0).held == 0.0f && m_srr.state(1).held == 0.0f;
        }
        // `image` is a byte copy of this object taken earlier (the engine's shadow): true when every byte but the AM phase and the SRR phases is the same.
        bool sameStateIgnoringPhases(const unsigned char* image) const
        {
            const auto* self = reinterpret_cast<const unsigned char*>(this);
            const auto at = [&](const void* field) { return size_t(reinterpret_cast<const unsigned char*>(field) - self); };
            std::array<size_t, 3> begin{at(&m_generatedAm.state().phase), at(m_srr.phaseAddress(0)), at(m_srr.phaseAddress(1))};
            std::sort(begin.begin(), begin.end());
            size_t from = 0;
            for(const size_t b : begin)
            {
                if(std::memcmp(self + from, image + from, b - from) != 0) return false;
                from = b + sizeof(uint32_t);
            }
            return std::memcmp(self + from, image + from, sizeof(*this) - from) == 0;
        }
        bool configured() const { return m_configured; }
        const Controls& controls() const { return m_controls; }

    private:
        // The live route in float (AudioPath::Float). Same stage order, bypass bits, AM and SRR counters (shared with the exact objects, so the idle
        // rest's advanceIdle serves both paths) and the same plans; a zero block over a silent AM-to-filter state is replayed as zeros (M52's fixed point).
        bool processFloat(const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight, const GeneratedMdWave& wave)
        {
            const int32_t* waveData = wave.data();
            if(!waveData) return false;
            alignas(16) float l[framesPerBlock], r[framesPerBlock];
            bool zeroInput = true;
            for(size_t n = 0; n < framesPerBlock; ++n)
            {
                l[n] = inputLeft[n]; r[n] = inputRight[n];
                zeroInput = zeroInput && l[n] == 0.0f && r[n] == 0.0f;
            }
            if(!zeroInput) m_fixed = false;
            const bool amOn = !(m_bypass & bypassAm);
            if(m_order != 0 || m_split.active()) return processFloatOrdered(l, r, outputLeft, outputRight, waveData, amOn);
            if(zeroInput && m_fixed)
            {
                if(amOn) m_generatedAm.advance(uint32_t(framesPerBlock));
            }
            else
            {
                if(amOn && m_generatedAm.depthWord() != 0)
                    MdTrackChainFloat::am(l, r, waveData, m_generatedAm.state().phase, m_generatedAm.step(), m_generatedAm.depthWord());
                else MdTrackChainFloat::admit(l, r);
                if(amOn) m_generatedAm.advance(uint32_t(framesPerBlock));
                if(!(m_bypass & bypassEq)) m_float.eq(l, r, m_rawEqCoefficients);
                if(!(m_bypass & bypassFilter) &&
                   !m_float.filter(l, r, m_filterPlan.lowerIndex, m_filterPlan.lower.wide, m_filterPlan.upperIndex, m_filterPlan.upper.wide)) return false;
                if(zeroInput)
                {
                    m_float.flushTiny(1.0 / 1099511627776.0);   // 2^-40
                    m_fixed = m_float.preSrrSilent();
                    if(m_fixed) { m_fixedLeft.fill(0); m_fixedRight.fill(0); }
                }
            }
            if(!(m_bypass & bypassColour))
            {
                m_srr.processBlock(l, r, framesPerBlock);
                m_float.drive(l, r, m_rawDrivePlan.inputGain, TrackDriveAudioCandidate::gainWord(m_rawDrivePlan));
            }
            m_float.flushTiny(zeroInput ? 1.0 / 1099511627776.0 : 1.0e-30);
            for(size_t n = 0; n < framesPerBlock; ++n)
            {
                outputLeft[n] = l[n] * MdTrackChainFloat::kOutputLevel;
                outputRight[n] = r[n] * MdTrackChainFloat::kOutputLevel;
            }
            return true;
        }

        // The same stages in another order (C5). Every stage keeps its bypass bit, its words and its objects; the AM and SRR counters still count once per block.
        bool processFloatOrdered(float* l, float* r, float* outputLeft, float* outputRight, const int32_t* waveData, const bool amOn)
        {
            MdTrackChainFloat::admit(l, r);
            uint8_t ran = 0;   // the effect nodes run so far (11b)
            const bool hooked = m_hook != nullptr && m_split.active();
            for(size_t position = 0; position < 4; ++position)
            {
                const uint8_t stage = m_stageOrder[position];
                if(hooked && m_split.before[position] > ran) { m_hook(m_hookContext, ran, m_split.before[position], l, r); ran = m_split.before[position]; }
                switch(stage)
                {
                case 0:
                    if(amOn)
                    {
                        if(m_generatedAm.depthWord() != 0)
                            MdTrackChainFloat::am(l, r, waveData, m_generatedAm.state().phase, m_generatedAm.step(), m_generatedAm.depthWord());
                        m_generatedAm.advance(uint32_t(framesPerBlock));
                    }
                    break;
                case 1:
                    if(!(m_bypass & bypassEq)) m_float.eq(l, r, m_rawEqCoefficients);
                    break;
                case 2:
                    if(!(m_bypass & bypassFilter) &&
                       !m_float.filter(l, r, m_filterPlan.lowerIndex, m_filterPlan.lower.wide, m_filterPlan.upperIndex, m_filterPlan.upper.wide)) return false;
                    break;
                default:
                    if(!(m_bypass & bypassColour))
                    {
                        m_srr.processBlock(l, r, framesPerBlock);
                        m_float.drive(l, r, m_rawDrivePlan.inputGain, TrackDriveAudioCandidate::gainWord(m_rawDrivePlan));
                    }
                    break;
                }
            }
            if(hooked && m_split.end > ran) m_hook(m_hookContext, ran, m_split.end, l, r);
            m_float.flushTiny(1.0e-30);
            for(size_t n = 0; n < framesPerBlock; ++n)
            {
                outputLeft[n] = l[n] * MdTrackChainFloat::kOutputLevel;
                outputRight[n] = r[n] * MdTrackChainFloat::kOutputLevel;
            }
            return true;
        }

        static constexpr double q23Scale = 8388608.0;
        static constexpr double q23Inverse = 1.0 / 8388608.0;   // a power of two: x * q23Inverse equals x / q23Scale to the bit

        // Both original AM and EQ publish signed PCM24 at their stage boundaries.
        // Admit each floating candidate once with floor/saturation. EQ storage
        // is independently covered by half-LSB/overload probes; the preceding
        // floating AM/EQ algorithms still have measured approximation errors.
        static bool quantizePcm24(float value, int32_t& output)
        {
            if(!std::isfinite(value)) return false;
            const double scaled = double(value) * q23Scale;
            if(scaled <= -q23Scale) output = -8388608;
            else if(scaled >= q23Scale) output = 8388607;
            else output = static_cast<int32_t>(std::floor(scaled));
            return true;
        }

        TrackAmplitudeModulationCandidate m_am;
        TrackAmAudioCandidate m_generatedAm;
        bool m_generatedAmEnabled = false;
        TrackEqCandidate m_eq;
        std::array<TrackEqAudioCandidate, 2> m_rawEq{};
        TrackEqAudioCandidate::Coefficients m_rawEqCoefficients{};
        bool m_rawEqEnabled = false;
        std::array<FilterPairCandidate, 2> m_filter{
            FilterPairCandidate{}, FilterPairCandidate{}
        };
        TrackRateReductionCandidate m_srr;
        TrackDriveCandidate m_drive;
        std::array<TrackDriveAudioCandidate, 2> m_rawDrive{};
        TrackDriveAudioCandidate::Plan m_rawDrivePlan{};
        bool m_rawDriveEnabled = false;
        bool m_fixed = false;   // see processBlock
        bool m_idleGlideDue = true;   // advanceIdle: the filter transitions may stand off the plan (a new plan, a reset filter, another path)
        uint8_t m_bypass = 0;
        uint8_t m_order = 0;   // the Lehmer index of m_stageOrder (setOrder); 0 = the original order
        std::array<uint8_t, 4> m_stageOrder{0, 1, 2, 3};
        Split m_split{};                  // 11b: the effect nodes among the stages (setSplit)
        InsertHook m_hook = nullptr;
        void* m_hookContext = nullptr;
        FilterPairCandidate::Audio m_fixedLeft{}, m_fixedRight{};
        Controls m_controls{};
        bool m_configured = false;
        FilterPairCandidate::Plan m_filterPlan{};
        AudioPath m_path = defaultPath();
        MdTrackChainFloat m_float;
    };
}
