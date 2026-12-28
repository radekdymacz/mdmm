#pragma once

#include <cstdint>

namespace fna
{
    // Independent, deterministic, allocation-free model of one Machinedrum-style per-track LFO.
    // Written from the behavioural spec in docs/DSP-MD.md (MD per-track LFO (candidate; wired into the live recovered mode)) (integer words and arithmetic only).
    // No original code, table or captured value is part of this file. Time is never a host
    // clock: the owner calls clockTick() once per control-clock pass (every 384 internal frames)
    // with the speed word it read, and dispatch() when a trigger is serviced. The destination (track,
    // parameter) is the owner's routing (mod::Slot::targets, fnaMod.h), not part of the oscillator.
    //
    // All shifts on signed values are arithmetic (floor). Words are 14-bit unless marked signed.
    class MdLfo
    {
    public:
        static constexpr uint32_t phaseMask = 0x7fff;       // 15-bit phase
        static constexpr int32_t envelopeStart = 0x4000;    // envelope shapes start here on a trigger
        static constexpr int32_t mixFull = 16256;           // 128 * 127, the mix span of the overlay law
        static constexpr int32_t wordMax = 16383;
        static constexpr uint32_t randomSeedB = 666;        // initial second random word; first is 0

        enum Shape : uint8_t { Triangle, DoubleSaw, Square, LinearEnvelope, ExpEnvelope, Random, shapeCount };
        enum Mode : uint8_t { Free, Trig, Hold };           // bit0 = reset phase on trigger, bit1 = hold output

        void reset()
        {
            m_shape[0] = m_shape[1] = 0; m_mode = 0; m_pending = false;
            m_phase = 0; m_live[0] = m_live[1] = m_out[0] = m_out[1] = 0; m_step[0] = m_step[1] = 0;
            m_ra = 0; m_rb = randomSeedB;
        }

        // Edit commands clamp: a shape request of 6 or 7 is stored as 4, a mode request of 3 as 1.
        void setShape(unsigned slot, unsigned shape)
        {
            if(slot < 2) m_shape[slot] = uint8_t(shape >= 6 ? 4 : shape);
        }
        void setMode(unsigned mode) { m_mode = uint8_t(mode >= 3 ? 1 : mode); }
        void trigger() { m_pending = true; }

        // Exact speed law. u is the effective 14-bit LFOS word, T = BPM * 24. Two branches, no table.
        static uint32_t speedDelta(uint32_t u, uint32_t T)
        {
            if(u <= 8191u) return uint32_t((uint64_t(16u * u + 16u) * T + 248062u) / 496125u);
            const uint64_t a = (uint64_t(u) * u) >> 13;
            const uint64_t b = (a * u) >> 17;
            const uint64_t c = (b * u) >> 10;
            return uint32_t((c * T) / 16537u);
        }

        // Shapes, signed, scale +-16384, evaluated from a 15-bit phase.
        static int32_t triangle(uint32_t p)
        {
            if(p <= 0x1fffu) return int32_t(2u * p);
            if(p <= 0x5fffu) return 0x8000 - int32_t(2u * p);
            return int32_t(2u * p) - 0x10000;
        }
        static int32_t doubleSaw(uint32_t p) { return p <= 0x3fffu ? 0x4000 - int32_t(2u * p) : 0xc000 - int32_t(2u * p); }
        static int32_t square(uint32_t p) { return p <= 0x3fffu ? 0x4000 : -0x4000; }

        // Output law: x = ((mixFull - M) * out1 - M * out2) >> 14 (second shape is subtracted),
        // result = clamp(S + ((x * D) >> 14), 0, 16383). S, D, M are 14-bit words.
        static uint16_t overlay(int32_t S, int32_t D, int32_t M, int32_t out1, int32_t out2)
        {
            const int32_t x = ((mixFull - M) * out1 - M * out2) >> 14;
            int32_t v = S + ((x * D) >> 14);
            if(v > wordMax) v = wordMax;
            if(v < 0) v = 0;
            return uint16_t(v);
        }

        // Evaluate both shapes from the current phase; used by clock ticks and trigger service.
        void dispatch()
        {
            if((m_mode & 1) && m_pending) m_phase = 0;
            for(unsigned slot = 0; slot < 2; ++slot) evaluate(slot);
            if(m_pending || !(m_mode & 2)) { m_out[0] = m_live[0]; m_out[1] = m_live[1]; }
            m_pending = false;
        }

        // One LFO clock tick: advance the phase by the speed law, dispatch, then decay envelopes.
        void clockTick(uint32_t speedWord, uint32_t T) { clockTickDelta(speedDelta(speedWord, T)); }

        // The same tick with the phase increment given directly (the FNA extra LFOs use it for tempo
        // sync, docs/MIXER.md (Extra LFOs (FNA extension, not Machinedrum-exact))); clockTick is exactly this with the speed law's delta.
        void clockTickDelta(uint32_t d)
        {
            m_phase = (m_phase + d) & phaseMask;
            dispatch();
            for(unsigned slot = 0; slot < 2; ++slot)
            {
                if(m_shape[slot] == LinearEnvelope)
                {
                    int32_t v = m_live[slot] - int32_t(d >> 3);
                    m_live[slot] = v < 0 ? 0 : v;
                }
                else if(m_shape[slot] == ExpEnvelope)
                {
                    int64_t v = (int64_t(m_live[slot]) * (0x8000 - int64_t(d >> 1))) >> 15;
                    m_live[slot] = v < 0 ? 0 : int32_t(v);
                }
            }
        }

        uint8_t shape(unsigned slot) const { return m_shape[slot & 1]; }
        uint8_t mode() const { return m_mode; }
        bool pending() const { return m_pending; }
        uint32_t phase() const { return m_phase; }
        int32_t live(unsigned slot) const { return m_live[slot & 1]; }
        int32_t out(unsigned slot) const { return m_out[slot & 1]; }
        uint32_t randomA() const { return m_ra; }
        uint32_t randomB() const { return m_rb; }

        // Restore a saved state (project load, private replay start).
        void loadState(uint32_t phase, int32_t live0, int32_t live1, int32_t out0, int32_t out1,
                       uint32_t ra, uint32_t rb, bool pending)
        {
            m_phase = phase & phaseMask; m_live[0] = live0; m_live[1] = live1; m_out[0] = out0; m_out[1] = out1;
            m_ra = ra; m_rb = rb; m_pending = pending;
            m_step[0] = m_step[1] = uint8_t(m_phase >> 12);
        }

    private:
        void evaluate(unsigned slot)
        {
            switch(m_shape[slot])
            {
            case Triangle: m_live[slot] = triangle(m_phase); break;
            case DoubleSaw: m_live[slot] = doubleSaw(m_phase); break;
            case Square: m_live[slot] = square(m_phase); break;
            case LinearEnvelope:
            case ExpEnvelope:
                if(m_pending) m_live[slot] = envelopeStart;
                break;
            case Random:
            {
                const uint8_t s = uint8_t(m_phase >> 12);
                if(((m_mode & 1) && m_pending) || s != m_step[slot])
                {
                    m_step[slot] = s;
                    const uint32_t v = m_ra + m_rb;           // 32-bit wrap, lagged sum
                    m_live[slot] = int32_t(v & 0x3fffu) - 0x2000;
                    m_rb = m_ra; m_ra = v;
                }
                break;
            }
            default: m_live[slot] = triangle(m_phase); break;
            }
        }

        uint8_t m_shape[2] = {0, 0};
        uint8_t m_mode = 0;
        bool m_pending = false;
        uint32_t m_phase = 0;
        int32_t m_live[2] = {0, 0}, m_out[2] = {0, 0};
        uint8_t m_step[2] = {0, 0};
        uint32_t m_ra = 0, m_rb = randomSeedB;
    };
}
