#pragma once

// One Monomachine LFO (three per track), recovered from the original's CPU side (OS 1.32b, docs/MACHINES.md (MM CPU side of the track chain (review record))). Independent code written from
// recorded behaviour: every state word (phase, speed remainder, output, held output, random generator, ramp value M, ramp step D, trigger offset O,
// interlace countdown and gate) was compared with the running original, pass by pass, in 100+ random configurations (all 11 waves, all 5 trigger
// modes, interlace, mult 1x..64x, speed, depth, bases near the clamps, PTCH ranges).
//
// Time is the CPU's "pass" (a handler run every 32 frames = two 16-frame chain blocks):
//   every even pass:      interlace countdown, then M += D            (every 64 frames)
//   every 8th pass:       the LFO clock: phase advance, wave, new D   (every 256 frames, together with the knob smoother)
// The destination word is `clamp(S + M, 0, 0x7effff)` (S the smoothed knob word, or the knob word itself for a modulated word).

#include <cstdint>

namespace fna
{
    namespace mmlfo
    {
        constexpr int32_t speedUnit = 992250;          // 0xf23fa: phase units are (speed knob * 64 * tempo word * clock blocks) / 992250
        constexpr int32_t interlaceReload = 0x78f00000;
        constexpr int32_t triggerCountdown = 0x791d0000;
        constexpr int32_t maxWord = 0x7effff;
        constexpr int ptchRange[8] = {2, 4, 14, 24, 48, 96, 192, 384};   // PTCH destinations 1/12 2/12 7/12 1OCT 2OCT 4OCT 8OCT 16OCT in 1/24 octave units
        constexpr int32_t startLevel[11] = {0, 0, -0x800000, 0x800000, 0x800000, -0x800000, 0x800000, -0x800000, 0, 0, 0};   // the wave's level at phase 0 (the trigger offset)

        enum Page : uint8_t { Ptch = 0, Syn = 1, Amp = 2, Flt = 3, Efx = 4, Lfo1 = 5, Lfo2 = 6, Lfo3 = 7, Midi = 8 };
        enum Trig : uint8_t { Free = 0, TrigMode = 1, Hold = 2, One = 3, Half = 4 };

        struct Params
        {
            uint8_t page = Midi, dest = 0, trig = Free, wave = 0, mult = 0, speed = 0, interlace = 0, depth = 0;   // enumerations are indices; speed, interlace and depth are knobs 0..127
        };
    }

    class MmLfo
    {
    public:
        mmlfo::Params p;
        int32_t phase = 0, remainder = 0, out = 0, held = 0, ra = 0x12d3d16, rb = 0x29a, step = 0;
        int32_t M = 0, D = 0, O = 0, countdown = 0;
        int gate = 1;

        [[nodiscard]] bool hasDestination() const { return p.page <= mmlfo::Efx; }
        [[nodiscard]] bool triggerMode() const { return p.trig == mmlfo::TrigMode || p.trig == mmlfo::One || p.trig == mmlfo::Half; }

        // A pass with a trigger pending: the offset replaces the ramp value until the next clock services the trigger (not while the interlace gate is closed).
        void pending() { if(triggerMode() && gate) M = O; }
        // The amount added to the destination word (0 while the interlace gate is closed).
        [[nodiscard]] int32_t amount() const { return gate ? M : 0; }

        // Even pass: interlace gate, then the ramp step.
        void evenPass(const int32_t tempo)
        {
            if(p.interlace == 0) gate = 1;
            else if(countdown < 0) { countdown = int32_t(uint32_t(countdown) + uint32_t(mmlfo::interlaceReload)); gate ^= 1; }
            else countdown = int32_t(uint32_t(countdown) - uint32_t(int32_t(int32_t(p.interlace) << 10) * tempo));
            M = int32_t(uint32_t(M) + uint32_t(D));
        }

        // The LFO clock: `blocks` is the number of 16-frame DSP blocks since the last clock (16 on the 256-frame lattice).
        void clock(const int32_t tempo, const int32_t blocks, const bool trigger)
        {
            const int64_t d2 = int64_t(int32_t(p.speed) * 64) * tempo * blocks;
            const int64_t q = (d2 + remainder + 496125) / mmlfo::speedUnit;
            remainder = int32_t(d2 + remainder - q * mmlfo::speedUnit);
            const int32_t delta = int32_t(uint32_t(q) << (6 + p.mult));
            bool flag = false;
            if(trigger && triggerMode()) { phase = 0; flag = true; }
            else
            {
                phase = int32_t(uint32_t(phase) + uint32_t(delta));
                if(p.trig == mmlfo::Half && phase > 0x400000) phase = 0x400000;
                else if(phase > 0x7fffff)
                {
                    if(p.trig == mmlfo::One) phase = 0x800000;
                    else { phase -= 0x800000; flag = true; }
                }
            }
            out = wave(flag, delta);
            D = (target(p.trig == mmlfo::Hold ? held : out) - M) >> 2;
            if(triggerMode()) O = target(mmlfo::startLevel[p.wave < 11 ? p.wave : 0]);
            if(trigger) { held = out; countdown = mmlfo::triggerCountdown; gate = 1; }
        }

    private:
        // The new ramp target for an output level: PTCH uses the 16-bit high word and the destination's range, the pages the 12-bit/11-bit split.
        [[nodiscard]] int32_t target(const int32_t level) const
        {
            if(p.page == mmlfo::Ptch) return ((int32_t(p.depth) * (level >> 16)) >> 2) * mmlfo::ptchRange[p.dest & 7];
            return int32_t(uint32_t(level >> 12) * uint32_t(int32_t(p.depth) * 32));
        }

        [[nodiscard]] int32_t wave(const bool flag, const int32_t delta)
        {
            const int32_t ph = phase;
            switch(p.wave)
            {
            case 0: return ph <= 0x1fffff ? 4 * ph : ph <= 0x5fffff ? 0x1000000 - 4 * ph : 4 * ph - 0x2000000;
            case 1: return ph <= 0x1fffff ? -4 * ph : ph <= 0x5fffff ? 4 * ph - 0x1000000 : 0x2000000 - 4 * ph;
            case 2: return 2 * ph - 0x800000;
            case 3: return 0x800000 - 2 * ph;
            case 4: return ph == 0x800000 || ph == 0x400000 ? 0 : ph <= 0x3fffff ? 0x800000 : -0x800000;
            case 5: return ph == 0x800000 || ph == 0x400000 ? 0 : ph <= 0x3fffff ? -0x800000 : 0x800000;
            case 6: case 7:
                if(flag) return p.wave == 6 ? 0x800000 : -0x800000;
                return int32_t(uint32_t(out) - uint32_t(int32_t(uint32_t(out >> 10) * uint32_t(delta >> 5)) >> 6));
            case 8: return ph <= 0x3fffff ? 2 * ph : ph == 0x400000 ? 0x800000 : 0;
            case 9: return ph <= 0x3fffff ? -2 * ph : ph == 0x400000 ? -0x800000 : 0;
            default:
                if(ph == 0x800000 || ph == 0x400000) return 0;
                if(flag || step != (ph >> 20))
                {
                    step = ph >> 20;
                    const int32_t next = int32_t(uint32_t(ra) + uint32_t(rb));
                    rb = ra; ra = next;
                    return (next & 0x7fffff) - 0x400000;
                }
                return out;
            }
        }
    };
}
