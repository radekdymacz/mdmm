#pragma once

#include "fnaTrxArith.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace fna::e12writer
{
    // The control words of the E12 machines and the part of the CPU writers that all E12 writers share (docs/DSP-MD.md (E12 family (12-bit sample machines): shared playback core and the E12-BD review), "Control writers").
    // A writer reads eight effective 14-bit words w0..w7 (128 x knob when a knob sets them) and returns the ten words y1..y10 of the voice
    // record (y10 lands in record word 0x0a). PT(i) = round(2048 * 2^(i/127.5)), DT(i) = round(2^23 exp(-C exp(-12 i / 511))) are exact closed
    // forms of the CPU tables; K = 3000 (a constant of the firmware); tdiv truncates.
    inline constexpr size_t knobCount = 8;
    using KnobWords = std::array<uint16_t, knobCount>;
    using EffectiveWords = std::array<uint32_t, knobCount>;

    // The control words, signed 24-bit (y[0] unused): y1..y10 as every writer, and y11, which only the E12-CC writer ($202e9e) stores (record word 0x0b,
    // a copy of the fourth knob that no E12 routine reads; `hasY11` says the writer writes it: any other writer leaves that record word alone).
    // y2 (zero) and y7 (0x7fffff for the writers that fix it) are constants.
    struct Raw
    {
        std::array<int32_t, 12> y{};
        bool hasY11 = false;
        bool operator==(const Raw& o) const { return y == o.y && hasY11 == o.hasY11; }
    };
    // What a track stores: the eight effective knob words and the control words derived from them.
    struct Controls
    {
        KnobWords words{};
        Raw raw{};
    };

    inline bool validRaw(const Raw& r)
    {
        for(size_t i = 1; i < r.y.size(); ++i) if(!trxArith::validWord(r.y[i])) return false;
        return true;
    }
    inline bool validControls(const Controls& c)
    {
        for(const auto w : c.words) if(w > 16383) return false;
        return validRaw(c.raw);
    }
    inline bool validKnob(double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }

    inline int64_t pt(int64_t i) { return int64_t(trxArith::pitchCoefficient(uint32_t(i & 127))); }
    inline int64_t dt(int64_t i) { return int64_t(trxArith::decayCoefficient(uint32_t(i))); }

    // y1 PTCH: d = w0 >> 5; PT[d & 127] << ((d >> 7) + 8). Knob 64 is the native pitch (step 1.0).
    inline int64_t pitchWord(uint32_t w0) { const int64_t d = int64_t(w0) >> 5; return pt(d) << ((d >> 7) + 8); }
    // y3 DEC: DT[(tdiv(w1 << 2, 3) >> 6) + 100].
    inline int64_t decayWord(uint32_t w1) { return dt(((int64_t(w1) << 2) / 3 >> 6) + 100); }
    // y8 BEND (signed depth; knob 64: none): d = w7 >> 6; (PT[d & 127] << ((d >> 7) + 11)) - 0x800000.
    inline int64_t bendWord(uint32_t w7) { const int64_t d = int64_t(w7) >> 6; return (pt(d) << ((d >> 7) + 11)) - 0x800000; }
    // y9 RTRG, the repeat count.
    inline int64_t repeatWord(uint32_t w5)
    {
        if(w5 > 0x3f40) return int64_t(0x7f) << 16;
        if(w5 <= 0x1fff) return (int64_t(w5) + 0x40) >> 7;
        return ((int64_t(w5) * int64_t(w5)) >> 21) + 0x20;
    }
    // The divisor of the RTIM law is the CPU's tempo word T = BPM * 24 (recorded at 120 and 200 BPM: 2880 and 4800; the early gates ran at the boot tempo 125 = 3000,
    // which is the default here; docs/DSP-MD.md (MD unmodulated knob edits: mixer and machine words (review record))). The Engine sets it from its transport tempo and recomputes the E12 records (Engine::refreshE12TempoControls).
    inline std::atomic<int32_t>& tempoScalarStore() { static std::atomic<int32_t> value{3000}; return value; }
    inline void setTempoScalar(const int32_t t) { tempoScalarStore().store(t > 0 ? t : 3000, std::memory_order_relaxed); }
    inline int32_t tempoScalar() { return tempoScalarStore().load(std::memory_order_relaxed); }
    // y10 RTIM, the retrigger interval in samples (at least 0x11).
    inline int64_t intervalWord(uint32_t w6)
    {
        const int64_t K = tempoScalar();
        int64_t y;
        if(w6 <= 0x1fff)
        {
            const int64_t c = 0x10266000 / K;
            const int64_t d1 = ((c << 6) - (c << 2)) >> 12;
            y = (d1 * int64_t(w6)) >> 13;
        }
        else
        {
            const int64_t q = ((int64_t(w6) << 7) / 0x7f) >> 5;
            const int64_t v = pt(q) >> (5 - (q >> 7));
            const int64_t t = (v << 7) + (v << 5);
            const int64_t u1 = (t << 3) - t;
            const int64_t u2 = (u1 << 4) - u1;
            const int64_t u3 = (u2 << 6) - u2;
            const int64_t z = u3 / K;
            y = ((z << 6) - (z << 2)) >> 12;
        }
        return 0x10 < y ? y : 0x11;
    }
    inline void finish(Raw& r) { for(size_t i = 1; i < r.y.size(); ++i) r.y[i] = trxArith::wrap24(r.y[i]); }
}
