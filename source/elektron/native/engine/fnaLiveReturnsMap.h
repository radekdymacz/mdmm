#pragma once

#include <cstddef>

#include "fnaReturnsMasterCandidate.h"
#include "fnaMasterEqControlCandidate.h"
#include "fnaDynamixControlCandidate.h"
#include "fnaReverbCoefficientCandidate.h"
#include "fnaReverbDiffusionCandidate.h"
#include "fnaReverbRemainingControlCandidate.h"
#include "fnaMdReturnsControlClock.h"
#include "fnaTableSourceKind.h"
#include "fnaRomAlternatives.h"
#include "romTables/echoFilterCoefficient.h"
#include "romTables/reverbDamping.h"
#include "romTables/reverbDecay.h"
#include "romTables/reverbDiffusionBase.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    // UI value -> raw plan mapping for the live recovered returns/master chain
    // (Rhythm Echo, Gate Box reverb, master EQ, Dynamix). The 32 inputs are the Editor's
    // 0..127 panel values in the original parameter order. Everything here is pure
    // arithmetic on a prepared plan: no allocation, no I/O, bounded work (about 70
    // libm calls with the FNA source, none with the original tables), so a host may call it between
    // render blocks. The plan is applied by Session at a 32-frame block boundary
    // (docs/STATUS.md (Now), "Returns controls").
    //
    // Every panel value is first expressed as the original machine's current control word
    // (nominal 128 * knob; the *FromWords functions take the actual words of a captured machine),
    // then converted by the recovered CPU writer arithmetic. The lookups come from the original
    // machine's tables (TableSource::Original, the default; engine/romTables/, docs/ROM-TABLES.md)
    // or from the product's own laws (TableSource::Fna, the table-free alternative):
    //   Echo   TIME (CPU arithmetic, the whole range: distance plus write speed), MOD, MFRQ, FB, MONO, LEV  recovered
    //          FILTF, FILTW  indexing recovered, coefficient table T: original table | FNA one-pole law
    //   Gate   DVOL, PRED  recovered; DEC, DAMP  tank decay/damping and diffusion base tables: original | inferred laws
    //          HP, LP  table T (independent indices); GATE, LEV  maps E, A: original | inferred laws
    //   EQ     eight controls, recovered writer arithmetic, lookup families: original tables | inferred laws
    //   Dynamix  ATCK, REL, TRHD, RTIO, KNEE, OUTG, MIX  recovered arithmetic, lookups: original | inferred laws
    //          HP  table T read at 255 - word / 64: original | FNA one-pole law
    class LiveReturnsMap
    {
    public:
        static constexpr size_t knobCount = 32;
        using Knobs = std::array<uint8_t, knobCount>;
        using Plan = ReturnsMasterCandidate::Plan;
        // The eight current CPU words of one section, in the Editor's parameter order.
        using Words = std::array<uint32_t, 8>;
        // Stable order, grouped as the Editor shows them.
        enum Knob : size_t
        {
            EchoTime, EchoMod, EchoMfrq, EchoFb, EchoFiltf, EchoFiltw, EchoMono, EchoLev,
            GateDvol, GatePred, GateDec, GateDamp, GateHp, GateLp, GateGate, GateLev,
            EqLf, EqLg, EqHf, EqHg, EqPf, EqPg, EqPq, EqGain,
            DynAtck, DynRel, DynTrhd, DynRtio, DynKnee, DynHp, DynOutg, DynMix
        };

        // The Editor's default Echo/Gate/EQ/Dynamix panel values.
        static Knobs defaultKnobs()
        {
            return {24, 0, 0, 48, 0, 127, 20, 100,
                    0, 10, 60, 50, 20, 110, 70, 90,
                    30, 76, 100, 70, 64, 54, 60, 64,
                    20, 60, 80, 50, 40, 10, 30, 127};
        }

        static bool valid(const Knobs& k)
        {
            for(const auto value : k) if(value > 127) return false;
            return true;
        }

        // Fixed topology, observed on the original (docs/DSP-MD.md (Gate Box original audio review and isolated C++ candidate)): five diffusion
        // allpass lengths with alternating sign, six tank rings with observed read offsets.
        static constexpr std::array<uint32_t, 5> diffusionLengths{47, 67, 101, 149, 223};
        static constexpr std::array<bool, 5> diffusionNegative{true, false, true, false, true};
        static constexpr std::array<uint32_t, 6> tankLengths{2695, 2479, 1843, 1653, 2048, 1024};
        static constexpr std::array<uint32_t, 6> tankReadOffsets{32, 32, 32, 32, 649, 411};

        // Echo address model (docs/DSP-MD.md): the distance is 96988 - delay frames at the
        // fixed write speed 16385 up to 96987 frames, then a fixed distance of 32 with a slower write speed.
        static constexpr uint32_t echoGapBase = 96988;
        static constexpr uint32_t echoWriteSpeed = 16385;
        static constexpr uint32_t echoLongGap = 32;

        // Original tempo word: BPM * 24, the value the Echo writer divides by.
        static uint32_t tempoWord(const double bpm)
        {
            const double word = std::floor(std::clamp(bpm, 20.0, 300.0) * 24.0);
            return uint32_t(word);
        }

        // Recovered TIME duration in 44.1 kHz frames (docs/DSP-MD.md) from the current TIME word.
        static uint64_t echoDurationFrames(const uint32_t timeWord, const uint32_t word)
        {
            const uint64_t current = timeWord;
            const uint64_t adjustment = current > 16189 ? 5644800 : 0;
            const uint64_t scaled = (44100 * current + adjustment) / 1024;
            return (360 * scaled) / std::max<uint32_t>(word, 1);
        }

        // FNA alternative of the original CPU table T[0..255] (docs/DSP-MD.md (Echo filter map: original data traced, analytic law unresolved), docs/ROM-TABLES.md): the fitted law of
        // romAlt::EchoFilterWords (two polynomials of the one-pole's ln(cutoff) in the index; at most 5,041 words off, 0.21 % in the cutoff; the table
        // generator is unresolved), built once. The Echo / Gate HP and LP planes consume the coefficient a = 1 - pole as a Q23 word (original word
        // 8388607 - T[i]); the Dynamix sidechain word is the table word itself, T[255 - index].
        static const std::array<int32_t, 256>& approximateTable()
        {
            static const std::array<int32_t, 256> table = [] { romAlt::EchoFilterWords w; w.generate(); return w.words; }();
            return table;
        }
        static uint32_t approximateFilterWord(const unsigned index)
        {
            return uint32_t(8388607 - approximateTable()[std::min(index, 255u)]);
        }

        // Echo / Gate Box HP and LP coefficient plane for table index `index` (0..255): the original word
        // 8388607 - T[index], or the FNA approximation.
        static uint32_t filterWord(const TableSource source, const unsigned index)
        {
            if(source == TableSource::Fna) return approximateFilterWord(index);
            return uint32_t(8388607 - romTables::echoFilterCoefficient[std::min(index, 255u)]);
        }

        // FNA alternative of the Dynamix sidechain word: the original reads T[255 - word / 64] directly, so does this, from the fitted table.
        static uint32_t approximateDynamixHighpass(const uint32_t hpWord)
        {
            return uint32_t(approximateTable()[255 - std::min<uint32_t>(hpWord / 64, 255)]);
        }

        static uint32_t dynamixHighpassWord(const TableSource source, const uint32_t hpWord)
        {
            if(source == TableSource::Fna) return approximateDynamixHighpass(hpWord);
            return uint32_t(romTables::echoFilterCoefficient[255 - std::min<uint32_t>(hpWord / 64, 255)]);
        }

        // Gate Box level. Original: the map A (index 1 included). FNA: recovered writer + inferred
        // exponential for indices 0 and 2..127; index 1 evaluates the same exponential (approximation)
        // instead of refusing the control.
        static uint32_t gateLevelWord(const TableSource source, const uint32_t word)
        {
            uint32_t out = 0;
            if(ReverbRemainingControlCandidate::levelFromEffectiveWord(word, out, source)) return out;
            const unsigned index = word / 128;
            return uint32_t(std::round(65535.0 * std::exp(9.0 * (double(index) / 127.0 - 1.0)))) * 128;
        }

        // ---- word level (the actual current CPU words of one section) -----------------------------------

        // Rhythm Echo: DSP words Y:$150..$158 from TIME, MOD, MFRQ, FB, FILTF, FILTW, MONO, LEV and the tempo word.
        static bool echoFromWords(const Words& p, const uint32_t tempo, const TableSource source,
                                  EchoCandidate::Controls& out)
        {
            for(const auto w : p) if(w > 16383) return false;
            EchoCandidate::Controls c;
            const uint64_t duration = echoDurationFrames(p[0], tempo);
            if(duration <= echoGapBase - 1)
            {
                c.gap = echoGapBase - uint32_t(duration);
                c.step = echoWriteSpeed;
            }
            else
            {
                c.gap = echoLongGap;
                c.step = uint32_t(1589575680ull / duration);
            }
            c.modulationDepth = 2 * p[1];
            c.modulationRate = 16 * p[2] + 512;
            c.feedback = 512 * p[3];
            const unsigned high = p[4] / 64;                                  // 0..255
            const unsigned low = std::min(255u, high + p[5] / 64);
            c.highpass = filterWord(source, high);
            c.lowpass = filterWord(source, low);
            c.crossfeed = 512 * (16383 - p[6]);
            c.level = 256 * p[7];
            out = c;
            return true;
        }

        // Gate Box: DVOL, PRED, DEC, DAMP, HP, LP, GATE, LEV words -> the reverb plan (topology kept).
        static bool gateFromWords(const Words& p, const TableSource source, ReverbCandidate::Plan& out)
        {
            for(const auto w : p) if(w > 16383) return false;
            ReverbCandidate::Plan r = out;
            r.echoFeed = 512 * p[0];
            r.predelayWords = p[1] & 65534u;
            const unsigned dec = p[2] / 256, damp = p[3] / 256;                // 0..63
            for(size_t j = 0; j < 5; ++j)
            {
                r.diffusion[j].length = diffusionLengths[j];
                if(source == TableSource::Original)
                {
                    constexpr int64_t scale = 8388608;
                    constexpr int64_t initial = int64_t(.7 * double(scale) + .5);
                    constexpr int64_t slope = int64_t(.05 * double(scale) + .5);
                    const int64_t factor = initial + slope * dec / 64;
                    const int64_t product = int64_t(romTables::reverbDiffusionBase[j]) * factor;
                    r.diffusion[j].gain = int32_t(product / scale - (product < 0 && product % scale != 0));
                }
                else if(!ReverbDiffusionCandidate::effectiveGain(diffusionLengths[j], diffusionNegative[j], dec,
                                                                  r.diffusion[j].gain)) return false;
            }
            for(size_t j = 0; j < 6; ++j)
            {
                r.tank[j].length = tankLengths[j];
                r.initialReadOffsets[j] = tankReadOffsets[j];
                if(source == TableSource::Original)
                {
                    r.tank[j].decay = romTables::reverbDecay[6 * dec + j];
                    r.tank[j].damping = romTables::reverbDamping[6 * damp + j];
                }
                else
                {
                    const uint32_t effective = tankLengths[j] - tankReadOffsets[j];
                    if(!ReverbCoefficientCandidate::decay(dec, effective, r.tank[j].decay) ||
                       !ReverbCoefficientCandidate::damping(damp, effective, r.tank[j].damping)) return false;
                }
            }
            r.highpass = filterWord(source, p[4] / 64);
            r.lowpass = filterWord(source, p[5] / 64);
            if(!ReverbRemainingControlCandidate::gateFromEffectiveWord(p[6], r.gateBlocks, source)) return false;
            r.level = gateLevelWord(source, p[7]);
            out = r;
            return true;
        }

        static bool eqFromWords(const Words& p, const TableSource source, MasterEqCandidate::Controls& out)
        {
            MasterEqControlCandidate::CurrentControls current{};
            for(size_t i = 0; i < 8; ++i) current[i] = uint16_t(std::min<uint32_t>(p[i], 65535));
            return MasterEqControlCandidate::convert(current, out, source);
        }

        // Dynamix: ATCK, REL, TRHD, RTIO, KNEE, HP, OUTG, MIX words -> the eleven DSP words (24-bit).
        static bool dynamixFromWords(const Words& p, const TableSource source, DynamixCandidate::Controls& out)
        {
            DynamixControlCandidate::Controls raw{};
            if(!DynamixControlCandidate::fromEffectiveWords(p, dynamixHighpassWord(source, p[5]), raw, source)) return false;
            for(size_t i = 0; i < raw.size(); ++i) out[i] = raw[i] & 0xffffffu;
            return true;
        }

        // One section of a plan from its eight current words, as the section's writer converts them (the writer of
        // MdReturnsControlClock). Echo takes the tempo word of that moment. False (plan untouched) when a recovered
        // converter refuses the words; the section then keeps its previous DSP controls.
        static bool sectionFromWords(const MdReturnsControlClock::Section section, const Words& words, const uint32_t tempo,
                                     const TableSource source, Plan& plan)
        {
            switch(section)
            {
                case MdReturnsControlClock::Echo: return echoFromWords(words, tempo, source, plan.echo);
                case MdReturnsControlClock::Gate: return gateFromWords(words, source, plan.reverb);
                case MdReturnsControlClock::Eq: return eqFromWords(words, source, plan.eq);
                case MdReturnsControlClock::Dynamix: return dynamixFromWords(words, source, plan.dynamix);
                default: return false;
            }
        }

        // ---- panel level -----------------------------------------------------------------------------

        static Plan echoPlan(const Knobs& k, const double bpm, const TableSource source = defaultTableSource())
        {
            Plan p = skeleton();
            echoFromWords(nominalWords(k, EchoTime), tempoWord(bpm), source, p.echo);
            return p;
        }

        // Builds the whole plan. Returns false (output untouched) for an out-of-range knob or a
        // control a recovered converter refuses; the caller keeps its previous plan then.
        static bool plan(const Knobs& k, const double bpm, Plan& out, const TableSource source = defaultTableSource())
        {
            if(!valid(k) || !std::isfinite(bpm)) return false;
            Plan p = skeleton();
            if(!echoFromWords(nominalWords(k, EchoTime), tempoWord(bpm), source, p.echo) ||
               !gateFromWords(nominalWords(k, GateDvol), source, p.reverb) ||
               !eqFromWords(nominalWords(k, EqLf), source, p.eq) ||
               !dynamixFromWords(nominalWords(k, DynAtck), source, p.dynamix)) return false;
            out = p;
            return true;
        }

        // The nominal current words of a section: 128 * knob (the machine's settled value after a falling
        // edge; a rising edge can settle up to three words lower, which the *FromWords functions take as-is).
        static Words nominalWords(const Knobs& k, const size_t first)
        {
            Words w{};
            for(size_t i = 0; i < 8; ++i) w[i] = uint32_t(k[first + i]) * 128u;
            return w;
        }

    private:
        // Topology and the fields no UI control reaches.
        static Plan skeleton()
        {
            Plan p;
            for(size_t j = 0; j < 5; ++j) p.reverb.diffusion[j].length = diffusionLengths[j];
            for(size_t j = 0; j < 6; ++j)
            {
                p.reverb.tank[j].length = tankLengths[j];
                p.reverb.initialReadOffsets[j] = tankReadOffsets[j];
            }
            return p;
        }
    };
}
