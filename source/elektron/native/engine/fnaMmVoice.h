#pragma once

#include <cstddef>
// Monomachine voice stage: the per-track record, the pitch stage that turns the CPU's pitch words into the phase increment
// every pitched machine receives, and the lifecycle (init on machine change, trigger, render) of one 32-sample block.
//
// Shared by every Monomachine machine family (GND, SID, SWAVE, DPRO, FM+, VO). A machine is three functions over the
// record (see fnaMmMachines.h); the stage owns everything the machines do not: pending trigger flag, machine change,
// glide and slew of the pitch words, the tuning word and the octave/increment law.
//
// The record is the original's per-track memory seen as two parallel arrays (x and y), addressed by a signed offset from the
// record base ("r6"). Offsets -0x28..-1 and 0..11 are written by the controlling processor (parameter words, pitch, flags);
// 0x10 and up are the machine's private state. Words are signed 24-bit.
#include "fnaMmDsp.h"
#include "fnaMmRecord.h"
#include "fnaMmTables.h"
#include <array>
#include <cstdint>

namespace fna::mm
{
    // Record: the per-track record shared by every Monomachine machine family (fnaMmRecord.h).

    // Record word offsets used by the stage (named by role; the controlling processor writes the y words).
    namespace rec
    {
        constexpr int kPending = 0;        // y: bit 7 = trigger pending (cleared by the stage)
        constexpr int kPitch = 1;          // y: target pitch, 2048 steps per octave
        constexpr int kPitchRate = 2;      // y: gain of the pitch glide
        constexpr int kFlags = -3;         // y: routing flags (bits 3 and 4 select the fixed tuning word)
        constexpr int kMachine = -4;       // y: machine id
        constexpr int kSecond = -6;        // y: second glided value (pitch modulation source)
        constexpr int kTuneModDepth = -0x0a; // y: depth word multiplied into the pitch (0xb000 weight)
        constexpr int kRateB = -0x0c;      // y: rate selector of the second glide (top byte indexes the slew curve)
        constexpr int kFine = -2;          // y: fine pitch word added to the pitch
        constexpr int kRateA = -0x21;      // y: rate selector of the pitch glide (top byte indexes the slew curve)
        constexpr int kTune = 0x0b;        // y: tuning word (scaled by 0x2ab and added to the pitch)
    }

    // The pitch stage. `tuneWord` is the tuning word the lifecycle selected (y(+0xb) or the fixed 0x40).
    // Returns the phase increment handed to the machine; `sharedPitch` receives the word the original also hands to the
    // next track of the same processor (valid when `trackInGroup` is 0 or 1).
    struct PitchStageResult { int64_t increment; int32_t sharedPitch; int64_t total; };

    class PitchStage
    {
    public:
        explicit PitchStage(TableSource _source = TableSource::Original) : m_increment(_source), m_slew(_source) {}

        PitchStageResult run(Record& r, int32_t _tuneWord) const
        {
            // 1. pitch glide bookkeeping: remember where the current value was when the target crossed it.
            const int32_t target = r.y(rec::kPitch);
            const int32_t lastTarget = r.x(-0x21);
            if(target != lastTarget)
            {
                const int32_t current = r.x(-0x20);
                if((target >= current) != (lastTarget >= current)) r.x(-0x22) = lastTarget;
            }
            r.x(-0x21) = target;
            // 2. the same for the second glided value.
            const int32_t target2 = r.y(rec::kSecond);
            const int32_t lastTarget2 = r.x(-0x26);
            if(target2 != lastTarget2)
            {
                const int32_t current2 = r.x(-0x24);
                if((target2 >= current2) != (lastTarget2 >= current2)) r.x(-0x25) = lastTarget2;
            }
            r.x(-0x26) = target2;
            // 3. rates from the slew curve; a negative product falls back to a small constant.
            const int32_t idxA = r.y(rec::kRateA) >> 16;
            const int32_t idxB = r.y(rec::kRateB) >> 16;
            const int32_t gain = r.y(rec::kPitchRate);
            int64_t pa = mulSS(m_slew[idxA], gain);
            if(pa < 0) pa = fromWord(0x7f);
            pa = asr(pa, 8);
            int64_t pb = mulSS(gain, m_slew[idxB]);
            if(pb < 0) pb = fromWord(0x7f);
            pb = asr(pb, 8);
            const int32_t rateA = sext24(loWord(pa));
            const int32_t rateB = sext24(loWord(pb));
            // 4. second value glides towards its target.
            int64_t acc;
            {
                const int64_t distance = fromWord(target2) - fromWord(r.x(-0x25));
                acc = fromPair(r.x(-0x24), uint32_t(r.x(-0x23)));
                acc = wrap56(acc + mulSS(limitWord(distance), rateB));
                const int64_t tgt = fromWord(target2);
                if(distance >= 0) { if(acc > tgt) { r.x(-0x25) = target2; acc = tgt; } }
                else if(acc < tgt) { r.x(-0x25) = target2; acc = tgt; }
            }
            const int64_t second = limitPair(acc);
            r.x(-0x24) = hiWord(acc);
            r.x(-0x23) = sext24(loWord(acc));
            // 5. pitch glides towards its target.
            {
                const int64_t distance = fromWord(r.x(-0x21)) - fromWord(r.x(-0x22));
                acc = fromPair(r.x(-0x20), uint32_t(r.x(-0x1f)));
                acc = wrap56(acc + mulSS(rateA, limitWord(distance)));
                const int64_t tgt = fromWord(r.y(rec::kPitch));
                if(distance >= 0) { if(acc > tgt) { r.x(-0x22) = r.y(rec::kPitch); acc = tgt; } }
                else if(acc < tgt) { r.x(-0x22) = r.y(rec::kPitch); acc = tgt; }
            }
            // 6. total pitch: glided pitch + fine + tuning + depth term + second value, clamped to 0..0x5800.
            const int64_t tune = mulSS(0x2ab, _tuneWord);
            r.x(-0x20) = hiWord(acc);
            r.x(-0x1f) = sext24(loWord(acc));
            acc = addWord(acc, r.y(rec::kFine));
            acc = wrap56(acc + tune);
            acc = wrap56(acc + mulSS(0xb000, r.y(rec::kTuneModDepth)));
            acc = addWord(acc, -0x5800);
            acc = wrap56(acc + second);
            const int64_t unclamped = acc;
            if(acc < 0) acc = 0;
            if(acc >= fromWord(0x5800)) acc = fromWord(0x5800);
            r.x(-0x27) = limitWord(acc);
            const int32_t shared = limitWord(acc);
            // 7. pitch -> phase increment: 2048 steps per octave table, shifted by the octave.
            const int32_t word = hiWord(acc);
            const int octave = int(limitWord(asr(acc, 11)) & 0x3f);
            const int32_t index = word & 0x7ff;
            int64_t inc = fromWord(m_increment[size_t(index)]);
            inc = asr(inc, 10);
            inc = asl(inc, octave);
            inc = mulSS(0x1d22a, limitWord(inc));
            inc = asr(inc, 3);
            return {inc, shared, unclamped};
        }
        [[nodiscard]] const PitchIncrementTable& incrementTable() const { return m_increment; }
    private:
        PitchIncrementTable m_increment;
        SlewCurveTable m_slew;
    };
}
