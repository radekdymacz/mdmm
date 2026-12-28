#pragma once

#include <cstddef>

#include "fnaGndControlCandidate.h"
#include <array>
#include <cstdint>

namespace fna
{
    // Independent GND-NS (noise) raw source: a free-running per-track Fibonacci
    // recurrence modulo 2^24 multiplied by a decaying 48-bit gain. Block
    // arithmetic is specified in MD-GND-NS.md; no original code, listing or
    // table is used. DEC comes from the same inferred lookup law as GND-SIN.
    // Controls apply at block boundaries; no allocation anywhere.
    class GndNsRawSourceCandidate
    {
    public:
        using Block = std::array<float, 32>;
        struct Raw { uint32_t decay = 0; };               // 0..0x7fffff
        struct State
        {
            int32_t first = 0, second = 1;                // signed 24-bit recurrence pair
            uint64_t gain = 0;                            // nonnegative Q47 (hi*2^24 + lo)
        };
        static constexpr uint32_t triggerGain = 0x7ffcb9;
        static bool validControls(const Raw& raw) { return raw.decay <= 0x7fffff; }
        // Effective 14-bit DEC word (0..16383) -> raw coefficient; false when out of range.
        static bool fromEffectiveWord(uint32_t word, Raw& out)
        {
            if(word > 16383) return false;
            out.decay = GndControlCandidate::decayCoefficientForWord(word);
            return true;
        }
        // Nominal integer knob (word = 128 * knob).
        static bool fromKnob(double knob, Raw& out)
        {
            if(!(knob >= 0 && knob <= 127) || knob != double(uint32_t(knob))) return false;
            return fromEffectiveWord(uint32_t(knob) * 128, out);
        }
        static Raw defaultControls() { Raw r; fromKnob(64, r); return r; }

        bool prepare(double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_state = {}; m_controls = defaultControls(); m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        bool setControls(const Raw& raw)
        {
            if(!m_prepared || !validControls(raw)) return false;
            m_controls = raw;
            return true;
        }
        // Machine-change initialisation: seeds only; the gain is untouched.
        bool initSeeds()
        {
            if(!m_prepared) return false;
            m_state.first = 0; m_state.second = 1;
            return true;
        }
        // Plain trigger: gain only. The noise phase continues.
        bool trigger()
        {
            if(!m_prepared) return false;
            m_state.gain = uint64_t(triggerGain) << 24;
            return true;
        }
        [[nodiscard]] State state() const { return m_state; }
        // Testing/continuation seam: restore an arbitrary valid state.
        bool setState(const State& state)
        {
            if(!m_prepared || state.first < -0x800000 || state.first > 0x7fffff ||
               state.second < -0x800000 || state.second > 0x7fffff ||
               state.gain >= (uint64_t(1) << 47)) return false;
            m_state = state;
            return true;
        }
        // Advances the noise by 32 words and renders 32 outputs. Failure leaves
        // state and output untouched. Runs the same whether or not audible.
        bool processBlock(Block& output)
        {
            if(!m_prepared) return false;
            auto state = m_state;
            std::array<int32_t, 32> noise{};
            for(auto& word : noise)
            {
                word = wrap24(state.first + state.second);
                state.first = state.second;
                state.second = word;
            }
            const int64_t decay = m_controls.decay;
            Block next{};
            for(size_t i = 0; i < next.size(); ++i)
            {
                const int64_t high = int64_t(state.gain >> 24), low = int64_t(state.gain & 0xffffff);
                next[i] = float(floorDivide(high * noise[i], 8388608)) / 8388608.0f;
                state.gain = uint64_t(2 * high * decay + floorDivide(low * decay, 8388608));
            }
            m_state = state;
            output = next;
            return true;
        }
    private:
        static int32_t wrap24(int32_t value) { return ((value + 0x800000) & 0xffffff) - 0x800000; }
        static int64_t floorDivide(int64_t value, int64_t divisor)
        {
            return value / divisor - (value < 0 && value % divisor != 0);
        }
        Raw m_controls{};
        State m_state{};
        bool m_prepared = false;
    };
}
