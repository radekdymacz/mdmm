#pragma once

#include "fnaMdLfo.h"

#include <cstdint>

namespace fna
{
    // FNA extension (NOT Machinedrum-exact): one extra per-track LFO, docs/MIXER.md (Extra LFOs (FNA extension, not Machinedrum-exact)). The oscillator core is
    // the MdLfo model unchanged (same shapes, modes, 15-bit phase, speed law, overlay law); this wrapper adds
    // optional tempo-synced divisions and an output slew (the destination is the slot's, fnaMod.h).
    // Deterministic, integer, allocation-free. Time is the owner's pass clock (every 384 internal frames).
    class ExtraLfo
    {
    public:
        static constexpr unsigned divisionCount = 14;   // 0 = free (speed word), 1..13 = divisions below
        static constexpr unsigned slewMax = 7;          // 0 = off, 1..7 = ceil(diff / 2^slew) per tick
        static constexpr uint32_t ticksPerBeatNumerator = 165375;   // control ticks per quarter note = 165375 / T

        void reset(unsigned seedIndex = 0)
        {
            m_core.reset();
            // Extras draw their own random sequence (the original keeps seeds 0 and 666).
            m_core.loadState(0, 0, 0, 0, 0, seedIndex * 0x9e37u, MdLfo::randomSeedB + seedIndex * 7919u, false);
            m_sync = m_slew = 0; m_acc = 0; m_sl[0] = m_sl[1] = 0;
        }

        void setShape(unsigned slot, unsigned shape) { m_core.setShape(slot, shape); }
        void setMode(unsigned mode) { m_core.setMode(mode); }
        void setSync(unsigned division) { m_sync = uint8_t(division >= divisionCount ? 0 : division); }
        void setSlew(unsigned slew) { m_slew = uint8_t(slew > slewMax ? slewMax : slew); }
        void trigger() { m_core.trigger(); }
        bool pending() const { return m_core.pending(); }

        // Cycles per beat (a beat is a quarter note, T = BPM * 24) of a division as num/den.
        static void divisionRatio(unsigned division, uint32_t& num, uint32_t& den)
        {
            static constexpr uint8_t table[divisionCount][2] = {{0, 1}, {1, 16}, {1, 8}, {1, 4}, {1, 2}, {1, 1}, {2, 1},
                {4, 1}, {8, 1}, {3, 2}, {3, 1}, {6, 1}, {2, 3}, {4, 3}};
            num = table[division][0]; den = table[division][1];
        }

        // One control-clock tick. speedWord is the effective speed word of this extra; ignored when synced.
        void clockTick(uint32_t speedWord, uint32_t T)
        {
            if(m_sync == 0) m_core.clockTick(speedWord, T);
            else
            {
                // Exact tempo lock: the fractional phase is carried in an integer remainder, so a division
                // keeps the beat grid of the control clock for any tempo without drift.
                uint32_t num, den;
                divisionRatio(m_sync, num, den);
                const uint64_t denominator = uint64_t(ticksPerBeatNumerator) * den;
                m_acc += uint64_t(32768u) * T * num;
                const uint64_t d = m_acc / denominator;
                m_acc -= d * denominator;
                m_core.clockTickDelta(uint32_t(d));
            }
            stepSlew();
        }

        void dispatch()
        {
            m_core.dispatch();
            if(m_slew == 0) { m_sl[0] = m_core.out(0); m_sl[1] = m_core.out(1); }
        }

        // The value the overlay uses: the core output, or its slewed follower.
        int32_t out(unsigned slot) const { return m_slew ? m_sl[slot & 1] : m_core.out(slot); }
        const MdLfo& core() const { return m_core; }
        MdLfo& core() { return m_core; }
        unsigned sync() const { return m_sync; }
        unsigned slew() const { return m_slew; }

    private:
        void stepSlew()
        {
            for(unsigned slot = 0; slot < 2; ++slot)
            {
                const int32_t target = m_core.out(slot);
                if(m_slew == 0) { m_sl[slot] = target; continue; }
                const int32_t diff = target - m_sl[slot], unit = int32_t(1) << m_slew;
                m_sl[slot] += diff >= 0 ? (diff + unit - 1) / unit : -((-diff + unit - 1) / unit);
            }
        }

        MdLfo m_core;
        uint8_t m_sync = 0, m_slew = 0;
        uint64_t m_acc = 0;
        int32_t m_sl[2] = {0, 0};
    };
}
