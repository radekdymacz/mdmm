#pragma once

#include <cstddef>

#include "fnaEfmArith.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

// Control laws of the eight EFM machines (docs/DSP-MD.md (EFM family (FM drum machines) review) section "Control laws"): the pure functions from the CPU's
// effective 14-bit parameter words to the DSP control record. No ROM data: the two CPU lookup tables have exact
// analytic forms (128 of 128 and 512 of 512 entries reproduced).
namespace fna
{
    enum class EfmKind : uint8_t { Bd, Sd, Xt, Cp, Rs, Cb, Hh, Cy };
    constexpr size_t efmKindCount = 8;

    // The control record of one EFM voice: the words y1..y14 as the CPU writer leaves them (signed 24-bit; index 0
    // unused) and the last effective parameter word of each knob position (law memory: a few records are derived from
    // two knobs, so setting one position recomputes the dependants from the other's last word).
    struct EfmControls
    {
        static constexpr size_t wordCount = 16;
        std::array<int32_t, wordCount> y{};
        std::array<uint16_t, 8> words{};
        bool operator==(const EfmControls& other) const { return y == other.y && words == other.words; }
    };

    class EfmLaws
    {
    public:
        static constexpr size_t parameterCount = 8;
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // Number of knobs a machine has (the Editor pages: CB and CY have seven).
        static constexpr size_t knobCount(const EfmKind kind) { return kind == EfmKind::Cb || kind == EfmKind::Cy ? 7 : 8; }

        // The CPU's pitch table PT(i) = round(2048 * 2^(i / 127.5)), i = 0..127, and decay table
        // DT(i) = round(2^23 * exp(-0.29643787191667104 * exp(-12 i / 511))), i = 0..511. Built once (first call),
        // so Engine::prepare calls warm() and the audio thread never initialises them.
        struct Tables
        {
            std::array<int32_t, 128> pitch{};
            std::array<int32_t, 512> decay{};
            Tables()
            {
                for(size_t i = 0; i < pitch.size(); ++i) pitch[i] = int32_t(std::round(2048.0 * std::exp2(double(i) / 127.5)));
                for(size_t i = 0; i < decay.size(); ++i)
                    decay[i] = int32_t(std::round(8388608.0 * std::exp(-0.29643787191667104 * std::exp(-12.0 * double(i) / 511.0))));
            }
        };
        static const Tables& tables() { static const Tables instance; return instance; }

        // The default control record of every machine, in EfmKind order (the FNA default knobs through the laws).
        static const std::array<EfmControls, efmKindCount>& defaultControlSets()
        {
            static const std::array<EfmControls, efmKindCount> sets = []
            {
                std::array<EfmControls, efmKindCount> result{};
                for(size_t k = 0; k < efmKindCount; ++k) fromKnobs(EfmKind(k), defaultKnobs(EfmKind(k)), result[k]);
                return result;
            }();
            return sets;
        }
        // Builds the tables once, off the audio thread (Engine::prepare calls it).
        static void warm() { (void)defaultControlSets(); }

        // The record the CPU holds before the first knob write: the constants of the machine and neutral parameters.
        static EfmControls defaultControls(const EfmKind kind)
        {
            EfmControls c;
            switch(kind)
            {
            case EfmKind::Bd: break;
            case EfmKind::Xt: c.y[6] = 0x7a1200; c.y[9] = 0x7de290; break;
            case EfmKind::Sd: c.y[6] = 0x7a1200; c.y[9] = 0x44aa20; break;
            case EfmKind::Cp: c.y[6] = 0x7a1200; c.y[7] = 0; c.y[8] = 0; break;
            case EfmKind::Rs: c.y[2] = c.y[6] = 0x600000; c.y[4] = c.y[8] = 0x7a1200; break;
            case EfmKind::Cb: break;
            case EfmKind::Hh: c.y[6] = 0; c.y[8] = 0xf4240; c.y[12] = wrap(0xffffff); break;
            case EfmKind::Cy: c.y[14] = 0x400000; break;
            }
            return c;
        }

        // One knob position: stores the effective 14-bit word and recomputes the record words that position owns.
        static bool setWord(const EfmKind kind, EfmControls& c, const size_t position, const uint32_t word)
        {
            if(position >= parameterCount || word > 16383) return false;
            c.words[position] = uint16_t(word);
            const auto& t = tables();
            const int64_t w = word;
            auto& y = c.y;
            const auto dec = [&](int64_t scale, int64_t offset, int64_t value) { return t.decay[size_t(((value * scale) >> 12) + offset)]; };
            switch(kind)
            {
            case EfmKind::Bd:
                switch(position)
                {
                case 0: { const int64_t q = (w >> 5) + 0x20; y[1] = wrap(int64_t(t.pitch[size_t(q & 127)]) << ((q >> 7) + 1)); break; }
                case 1: y[2] = wrap(dec(70, 147, w)); break;
                case 2: y[7] = wrap((w << 9) - 0x100000); break;
                case 3: y[8] = wrap(dec(75, 147, w)); break;
                case 4: y[4] = wrap((w << 9) & 0x1fffe00); break;
                case 5: y[3] = wrap(w << 9 > 0xffff ? w << 9 : 0x10000); break;
                case 6: y[5] = wrap(dec(82, 147, w)); break;
                default: y[6] = wrap((w << 9) & 0x1fffe00); break;
                }
                break;
            case EfmKind::Xt:
                switch(position)
                {
                case 0: { const int64_t q = w >> 6; y[1] = wrap(int64_t(t.pitch[size_t(q & 127)]) << ((q >> 7) + 2)); break; }
                case 1: y[2] = wrap(dec(70, 147, w)); break;
                case 2: y[7] = wrap((w << 9) - 0x100000); break;
                case 3: y[8] = wrap(dec(75, 147, w)); break;
                case 4: y[4] = wrap((w << 9) & 0x1fffe00); break;
                case 5: y[3] = wrap(w << 9 > 0xffff ? w << 9 : 0x10000); break;
                case 6: y[5] = wrap(dec(82, 147, w)); break;
                default: y[10] = wrap(w >> 1); break;
                }
                break;
            case EfmKind::Sd:
                switch(position)
                {
                case 0: { const int64_t d = ((w * 5) >> 8) + 0x40; y[1] = wrap(int64_t(t.pitch[size_t(d & 127)]) << ((d >> 7) + 3)); break; }
                case 1: y[2] = wrap(dec(70, 147, w)); break;
                case 2: y[7] = wrap((w << 8) & 0xffff00); break;
                case 3: y[8] = wrap(dec(50, 147, w)); break;
                case 4: y[4] = wrap((w << 9) & 0x1fffe00); break;
                case 5: y[3] = wrap(w << 9 > 0xffff ? w << 9 : 0x10000); break;
                case 6: y[5] = wrap(dec(82, 147, w)); break;
                default: y[10] = wrap(0x7fffff - (w << 8)); break;
                }
                break;
            case EfmKind::Cp:
                switch(position)
                {
                case 0: { const int64_t d = ((w * 11) >> 8) + 0x40; y[1] = wrap(int64_t(t.pitch[size_t(d & 127)]) << ((d >> 7) + 3)); break; }
                case 1: y[2] = wrap(dec(70, 147, w)); break;
                case 2: y[10] = wrap(w >> 10); break;
                case 3: y[11] = wrap(dec(40, 70, w)); break;
                case 4: y[4] = wrap((w << 9) & 0x1fffe00); break;
                case 5: y[3] = wrap(w << 7 > 0x3fff ? w << 7 : 0x4000); break;
                case 6: y[5] = wrap(dec(82, 147, w)); break;
                default: y[9] = wrap(0x7fffff - (w << 8)); break;
                }
                break;
            case EfmKind::Rs:
                switch(position)
                {
                case 0: { const int64_t d = (w >> 5) + 0x40; y[5] = wrap(int64_t(t.pitch[size_t(d & 127)]) << ((d >> 7) + 4)); break; }
                case 1: y[10] = wrap(dec(70, 147, w)); break;
                case 2: y[7] = wrap((w << 7) & 0x7fff80); break;
                case 3: y[12] = wrap(0x7fffff - (w << 8)); break;
                case 4: y[11] = wrap((w << 9) & 0x1fffe00); break;
                case 5: { const int64_t d = ((w * 5) >> 8) + 0x40; y[1] = wrap(int64_t(t.pitch[size_t(d & 127)]) << ((d >> 7) + 3)); break; }
                case 6: y[9] = wrap(dec(70, 147, w)); break;
                default: y[3] = wrap(w << 9 > 0xffff ? w << 9 : 0x10000); break;
                }
                break;
            case EfmKind::Cb:
                switch(position)
                {
                case 0:
                {
                    const int64_t d = (w * 5) >> 8;
                    y[1] = wrap(int64_t(t.pitch[size_t(d & 127)]) << ((d >> 7) + 4));
                    y[2] = wrap((379 * int64_t(y[1])) >> 8);
                    break;
                }
                case 1: y[8] = wrap(dec(70, 147, w)); y[10] = wrap(t.decay[size_t(((19 * w) >> 11) + 100)]); break;
                case 2: y[9] = wrap(w * 0x1a4); y[7] = wrap(0x7ffe00 - int64_t(y[9])); break;
                case 3: y[6] = wrap(w * 0xc0); break;
                case 4: y[4] = wrap((w << 8) & 0xffff00); break;
                case 5: y[3] = wrap(w << 9 > 0xffff ? w << 9 : 0x10000); break;
                case 6: y[5] = wrap(dec(82, 147, w)); break;
                default: break;   // the CB page has seven knobs
                }
                break;
            case EfmKind::Hh:
                switch(position)
                {
                case 0: { const int64_t d = ((w * 5) >> 8) + 0x40; y[1] = wrap(int64_t(t.pitch[size_t(d & 127)]) << ((d >> 7) + 4)); break; }
                case 1: y[2] = wrap(dec(70, 147, w)); break;
                case 2: y[9] = wrap(w << 8); y[10] = wrap(0x7fffff - (w << 8)); break;
                case 3: { const int64_t d = ((w * 12) >> 8) + 0x40; y[11] = wrap((int64_t(t.pitch[size_t(d & 127)]) << (d >> 7)) >> 4); break; }
                case 4: y[4] = wrap((w << 9) & 0x1fffe00); break;
                case 5: y[3] = wrap(w << 9 > 0xffff ? w << 9 : 0x10000); break;
                case 6: y[5] = wrap(dec(82, 147, w)); break;
                default: y[7] = wrap((w << 9) & 0x1fffe00); break;
                }
                break;
            case EfmKind::Cy:
                switch(position)
                {
                case 0: case 5: cyPitch(c); break;
                case 1: y[5] = wrap(dec(70, 147, w)); break;
                case 2: y[12] = wrap((205 * w) >> 8); break;
                case 3: y[13] = wrap(0x7dfffe - 186 * w); break;
                case 4: y[10] = wrap(3 * w + 0xc00); break;
                case 6: y[11] = wrap(dec(40, 350, w)); break;
                default: break;   // the CY page has seven knobs
                }
                break;
            }
            return true;
        }

        static bool fromEffectiveWords(const EfmKind kind, const EffectiveWords& words, EfmControls& out)
        {
            for(const auto word : words) if(word > 16383) return false;
            EfmControls next = defaultControls(kind);
            next.words = {};
            // CY derives its strides from two positions; everything else is independent.
            next.words[0] = uint16_t(words[0]); next.words[5] = uint16_t(words[5]);
            for(size_t i = 0; i < parameterCount; ++i) setWord(kind, next, i, words[i]);
            out = next;
            return true;
        }
        static bool validKnob(const double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const EfmKind kind, const std::array<double, parameterCount>& knobs, EfmControls& out)
        {
            EffectiveWords words{};
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                words[i] = uint32_t(knobs[i]) * 128;
            }
            return fromEffectiveWords(kind, words, out);
        }

        // FNA's defaults (not recovered): musically neutral positions chosen by ear on the kit, see docs/DSP-MD.md (EFM family (FM drum machines) review).
        static constexpr std::array<double, parameterCount> defaultKnobs(const EfmKind kind)
        {
            switch(kind)
            {
            case EfmKind::Bd: return {40, 70, 56, 40, 40, 32, 60, 0};
            case EfmKind::Sd: return {64, 60, 70, 60, 20, 40, 60, 40};
            case EfmKind::Xt: return {64, 80, 40, 50, 30, 40, 60, 20};
            case EfmKind::Cp: return {64, 60, 40, 70, 20, 40, 60, 64};
            case EfmKind::Rs: return {64, 40, 40, 40, 60, 64, 40, 40};
            case EfmKind::Cb: return {64, 50, 64, 20, 40, 40, 60, 0};
            case EfmKind::Hh: return {64, 30, 64, 64, 40, 40, 60, 20};
            case EfmKind::Cy: return {64, 80, 20, 60, 40, 40, 80, 0};
            }
            return {};
        }

        static bool validControls(const EfmKind kind, const EfmControls& c)
        {
            for(const auto word : c.y) if(word < efm::wordMinimum || word > efm::wordMaximum) return false;
            if(c.y[0] != 0) return false;
            if(kind == EfmKind::Xt && (c.y[10] < 0 || c.y[10] > 0x7fff)) return false;   // initial phase: a table index
            if(kind == EfmKind::Cy)
                for(size_t i = 6; i <= 9; ++i) if(c.y[i] < -0x7fff || c.y[i] > 0x7fff) return false;   // reader strides: modulo addressing
            return true;
        }

        // A pooled voice's pitch ratio scales the frequency words of the machine (the sweep depth and the FM ratio are
        // relative and follow). CY's reader strides are clamped to the modulo-addressing range.
        static EfmControls pitched(const EfmKind kind, EfmControls c, const double ratio)
        {
            if(ratio == 1.0) return c;
            const auto scale = [ratio](int32_t word, double limit) { return int32_t(std::clamp(std::floor(double(word) * ratio + 0.5), 0.0, limit)); };
            switch(kind)
            {
            case EfmKind::Bd: case EfmKind::Sd: case EfmKind::Xt: case EfmKind::Cp: case EfmKind::Hh:
                c.y[1] = scale(c.y[1], 8388607.0); break;
            case EfmKind::Rs: c.y[1] = scale(c.y[1], 8388607.0); c.y[5] = scale(c.y[5], 8388607.0); break;
            case EfmKind::Cb: c.y[1] = scale(c.y[1], 8388607.0); c.y[2] = scale(c.y[2], 8388607.0); break;
            case EfmKind::Cy:
                for(size_t i = 1; i <= 4; ++i) c.y[i] = scale(c.y[i], 8388607.0);
                for(size_t i = 6; i <= 9; ++i) c.y[i] = scale(c.y[i], 32767.0);
                break;
            }
            return c;
        }

    private:
        static int32_t wrap(const int64_t value) { return efm::wrapWord(value); }

        // CY: the four phase steps from the pitch word and the four reader strides from the pitch word and MFRQ.
        static void cyPitch(EfmControls& c)
        {
            const auto& t = tables();
            const int64_t d = ((int64_t(c.words[0]) * 5) >> 8) + 0x40;
            const int64_t p = int64_t(t.pitch[size_t(d & 127)]) << (d >> 7);
            const int64_t spread = int64_t(c.words[5]) + 0x400;
            auto& y = c.y;
            y[1] = wrap(p >> 4); y[2] = wrap((361 * p) >> 12); y[3] = wrap((461 * p) >> 12); y[4] = wrap((691 * p) >> 12);
            y[6] = wrap((p * spread) >> 15);
            y[7] = wrap((((361 * p) >> 8) * spread) >> 15);
            y[8] = wrap((((461 * p) >> 8) * spread) >> 15);
            y[9] = wrap((((691 * p) >> 8) * spread) >> 15);
        }
    };
}
