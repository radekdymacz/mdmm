#pragma once

#include <cstddef>

#include <array>
#include <cstdint>

namespace fna
{
    // Independent GND-IM (impulse) raw source: UVAL for UP samples, then DVAL
    // for DOWN samples, then silence. Lengths and levels are latched at the
    // trigger. Specified in MD-GND-IM.md; integer arithmetic only, no tables,
    // no allocation.
    class GndImRawSourceCandidate
    {
    public:
        using Block = std::array<float, 32>;
        // Signed 24-bit DSP words. CPU-derived controls are nonnegative; negative counts and levels
        // are accepted as raw words only (a nonzero negative count never reaches zero within 2^23 samples).
        struct Raw { int32_t up = 0, upValue = 0, down = 0, downValue = 0; };
        using EffectiveWords = std::array<uint32_t, 4>;   // UP, UVAL, DOWN, DVAL (14-bit)
        struct State
        {
            int32_t up = 0, upValue = 0, down = 0, downValue = 0; // latched copies
        };
        static constexpr int32_t minimumWord = -0x800000, maximumWord = 0x7fffff;
        static bool validWord(int32_t word) { return word >= minimumWord && word <= maximumWord; }
        static bool validControls(const Raw& raw)
        {
            return validWord(raw.up) && validWord(raw.upValue) && validWord(raw.down) && validWord(raw.downValue);
        }
        static uint32_t countLaw(uint32_t word)
        {
            if(word <= 0x1fff) return word >> 7;
            const uint32_t offset = word - 0x2000;
            return ((offset * offset) >> 14) + 64;
        }
        static uint32_t levelLaw(uint32_t word) { return (word * word) >> 5; }
        static bool fromEffectiveWords(const EffectiveWords& words, Raw& out)
        {
            for(auto word : words) if(word > 16383) return false;
            out = {int32_t(countLaw(words[0])), int32_t(levelLaw(words[1])), int32_t(countLaw(words[2])), int32_t(levelLaw(words[3]))};
            return true;
        }
        static bool fromKnobs(const std::array<double, 4>& knobs, Raw& out)
        {
            EffectiveWords words{};
            for(size_t i = 0; i < 4; ++i)
            {
                if(!(knobs[i] >= 0 && knobs[i] <= 127) || knobs[i] != double(uint32_t(knobs[i]))) return false;
                words[i] = uint32_t(knobs[i]) * 128;
            }
            return fromEffectiveWords(words, out);
        }
        static Raw defaultControls() { Raw r; fromKnobs({10, 64, 0, 0}, r); return r; }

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
        // Copies the four control words into the latched state. Nothing else.
        bool trigger()
        {
            if(!m_prepared) return false;
            m_state = {m_controls.up, m_controls.upValue, m_controls.down, m_controls.downValue};
            return true;
        }
        [[nodiscard]] State state() const { return m_state; }
        bool processBlock(Block& output)
        {
            if(!m_prepared) return false;
            auto state = m_state;
            for(auto& sample : output)
            {
                int32_t word = 0;
                if(state.up) { state.up = wrap24(state.up - 1); word = state.upValue; }
                else if(state.down) { state.down = wrap24(state.down - 1); word = state.downValue; }
                sample = float(word) / 8388608.0f;
            }
            m_state = state;
            return true;
        }
    private:
        static int32_t wrap24(int32_t value) { return ((value + 0x800000) & 0xffffff) - 0x800000; }
        Raw m_controls{};
        State m_state{};
        bool m_prepared = false;
    };
}
