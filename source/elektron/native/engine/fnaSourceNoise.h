#pragma once
// Source noise (docs/MODULAR-CHAIN.md "Source noise"; Radek 2026-11-05: "some noise should be mixed in the source").
//
// A little noise added to a track's source, BEFORE the track chain, so the chain's filter, envelope, drive and inserts shape it like the voice:
// a pad gets air and breath without a second track. Own code; one small object per source (a track's MD path in the engine, every Monomachine
// chain cell inside MmMachineCandidate), no allocation, no lock, a fixed-seed xorshift PRNG, block processing (colour switch outside the sample loop).
//
// The three controls (kit words, 0..127 whole numbers):
//   Noise   0 = off and the code path skipped (bit-exact, nothing is read or written); amount law taper = (n / 127)^1.9, smoothed 5 ms.
//   Colour  0 White, 1 Pink, 2 Air (white high-passed around 2 kHz), 3 Crackle (sparse clicks, short tail), 4 Hiss (pink, high-shelved, slowly modulated).
//   Follow  0 = the noise follows the voice: its level is levelScale x taper x the envelope follower of the source (attack ~1 ms, release ~60 ms), so Noise 127
//           sits about 18 dB under the source's own peak (felt more than heard) and swells and dies with every note of every machine; 127 = constant while the note is held
//           (gated, 3 ms ramp) at levelScale x taper x `ref`, `ref` being the nominal source peak of the path (word scale: -24 dBFS for a Machinedrum voice);
//           between: the two levels blend linearly by follow / 127.
// Every colour is normalised so its peak (99.9th percentile over 10 s) is about 1.0: the level law holds for every colour (the RMS differs, see fnaSourceNoiseTest).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    struct SourceNoiseSettings
    {
        uint8_t amount = 0, colour = 0, follow = 0, seed = 0;
        bool operator==(const SourceNoiseSettings& o) const { return amount == o.amount && colour == o.colour && follow == o.follow && seed == o.seed; }
        bool operator!=(const SourceNoiseSettings& o) const { return !(*this == o); }
        [[nodiscard]] bool valid() const { return amount <= 127 && colour < 5 && follow <= 127; }
    };

    class SourceNoise
    {
    public:
        SourceNoise() { prepare(44100.0); }
        static constexpr size_t colourCount = 5;
        static constexpr size_t maxBlock = 32;
        // The law (Radek 2026-11-05, "felt more than heard"): Noise 127 with Follow 0 puts the noise's peak (99.9th percentile) 18 dB under the source's peak (levelScale = -18 dB),
        // Noise 64 about 29 dB, Noise 32 about 40 dB under: levelScale x (n / 127)^taperExponent.
        static constexpr float levelScale = 0.1259f, taperExponent = 1.9f;
        enum Colour : uint8_t { White, Pink, Air, Crackle, Hiss };
        // The nominal source peak (fraction of full scale) of the paths the noise is added to: a default Machinedrum hit at the word scale, and the
        // Monomachine machine words in front of the chain (the 24-bit words / 2^23). Follow 127 puts the noise at 0.5 of it.
        static constexpr float mdNominalPeak = 0.0625f;
        static constexpr float mmNominalPeak = 0.25f;

        void prepare(const double sampleRate)
        {
            m_sampleRate = sampleRate > 1000.0 ? sampleRate : 44100.0;
            const auto onePole = [&](const double hz) { return float(1.0 - std::exp(-2.0 * 3.14159265358979323846 * hz / m_sampleRate)); };
            m_envAttack = float(1.0 - std::exp(-1.0 / (0.001 * m_sampleRate)));
            m_envRelease = float(1.0 - std::exp(-1.0 / (0.060 * m_sampleRate)));
            m_smooth = float(1.0 - std::exp(-1.0 / (0.005 * m_sampleRate)));
            m_gateSmooth = float(1.0 - std::exp(-1.0 / (0.003 * m_sampleRate)));
            m_airCoef = onePole(2000.0);
            m_shelfCoef = onePole(3000.0);
            m_clickProbability = float(40.0 / m_sampleRate);   // 40 clicks a second
            m_clickDecay = float(std::exp(-1.0 / (0.00075 * m_sampleRate)));
            m_lfoStepA = float(0.35 / m_sampleRate);
            m_lfoStepB = float(0.13 / m_sampleRate);
            reset(m_seed);
        }
        // Back to the start: the PRNG at `seed`, the filters, the follower and the smoothers at rest.
        void reset(const uint32_t seed)
        {
            m_seed = seed;
            m_rng = 0x9E3779B9u ^ (seed * 0x85EBCA6Bu + 0x7F4A7C15u);
            if(m_rng == 0) m_rng = 0x1u;
            m_pink = {}; m_airLp = {}; m_shelfLp = 0.0f; m_click = 0.0f; m_lfoA = m_lfoB = 0.0f;
            m_env = 0.0f; m_gain = 0.0f; m_hold = 0.0f;
        }
        // A new note: another stream of the same fixed-seed family, so the voices of a chord do not add up coherently. Filters and the follower keep running.
        void reseed(const uint32_t salt)
        {
            uint32_t x = (m_seed * 0x27D4EB2Fu + 0x165667B1u) ^ (salt * 0x9E3779B1u + 0x632BE5ABu);   // from the seed and the salt alone
            x ^= x >> 15; x *= 0x2C1B3C6Du; x ^= x >> 12; x *= 0x297A2D39u; x ^= x >> 15;
            m_rng = x ? x : 1u;
        }
        // Control rate: the settings of the track (an invalid set is ignored, the last stays).
        void set(const SourceNoiseSettings& s)
        {
            if(!s.valid()) return;
            if(s.seed != m_seed) m_seed = s.seed;
            m_amount = s.amount;
            m_colour = s.colour;
            m_follow = float(s.follow) * (1.0f / 127.0f);
            const float n = float(s.amount) * (1.0f / 127.0f);
            m_target = s.amount ? std::pow(n, taperExponent) : 0.0f;   // the taper: (n / 127)^1.9
            if(m_colourLast != m_colour) { m_colourLast = m_colour; }
        }
        // False while the object has nothing to do: the amount is 0 and the smoothed gain has died away. Callers skip the whole path then.
        [[nodiscard]] bool active() const { return m_amount != 0 || m_gain > 1.0e-6f; }
        [[nodiscard]] float gain() const { return m_gain; }

        // `n` (<= maxBlock) frames: writes the noise into `out`; `left` / `right` are the source the follower listens to (`right` may be the same pointer as `left`);
        // `gate` is whether a note is held (Follow); `ref` the nominal peak of the path. The source is read, never written.
        void block(const float* left, const float* right, float* out, const size_t n, const bool gate, const float ref)
        {
            std::array<float, maxBlock> unit;
            generate(unit.data(), n);
            const float target = m_target;
            const float follow = m_follow, hold = gate ? 1.0f : 0.0f;
            for(size_t i = 0; i < n; ++i)
            {
                m_gain += (target - m_gain) * m_smooth;
                const float peak = std::max(std::fabs(left[i]), std::fabs(right[i]));
                m_env += (peak - m_env) * (peak > m_env ? m_envAttack : m_envRelease);
                m_hold += (hold - m_hold) * m_gateSmooth;
                const float level = levelScale * ((1.0f - follow) * m_env + follow * ref * m_hold);
                out[i] = unit[i] * m_gain * level;
            }
            if(m_amount == 0 && m_gain < 1.0e-6f) { m_gain = 0.0f; }
            if(m_env < 1.0e-9f) m_env = 0.0f;
            if(m_hold < 1.0e-6f) m_hold = 0.0f;
        }

        // The Monomachine chain's machine words: `frames` frames of interleaved left / right 24-bit words; the noise (mono, centred) is added to both.
        void addWords(int32_t* words, const size_t frames, const float ref = mmNominalPeak)
        {
            constexpr float scale = 8388608.0f;
            std::array<float, maxBlock> l, r, noise;
            const size_t n = std::min(frames, maxBlock);
            for(size_t i = 0; i < n; ++i) { l[i] = float(words[2 * i]) * (1.0f / scale); r[i] = float(words[2 * i + 1]) * (1.0f / scale); }
            block(l.data(), r.data(), noise.data(), n, true, ref);
            for(size_t i = 0; i < n; ++i)
            {
                const int32_t add = int32_t(std::lround(noise[i] * scale));
                words[2 * i] = std::clamp(words[2 * i] + add, -8388607, 8388607);
                words[2 * i + 1] = std::clamp(words[2 * i + 1] + add, -8388607, 8388607);
            }
        }

    private:
        // Unit noise of the colour, peak about 1.
        void generate(float* out, const size_t n)
        {
            switch(m_colour)
            {
            case Pink:
                for(size_t i = 0; i < n; ++i) out[i] = pink(white()) * 0.185f;
                break;
            case Air:
                for(size_t i = 0; i < n; ++i)
                {
                    const float x = white();
                    m_airLp[0] += (x - m_airLp[0]) * m_airCoef;
                    const float a = x - m_airLp[0];
                    m_airLp[1] += (a - m_airLp[1]) * m_airCoef;
                    out[i] = (a - m_airLp[1]) * 1.0f;
                }
                break;
            case Crackle:
                for(size_t i = 0; i < n; ++i)
                {
                    const float u = uniform01();
                    if(u < m_clickProbability)
                    {
                        const float amplitude = 0.5f + 0.7f * uniform01();
                        m_click = (nextBits() & 0x100u) ? amplitude : -amplitude;
                    }
                    out[i] = m_click;
                    m_click *= m_clickDecay;
                    if(std::fabs(m_click) < 1.0e-7f) m_click = 0.0f;
                }
                break;
            case Hiss:
                for(size_t i = 0; i < n; ++i)
                {
                    const float p = pink(white());
                    m_shelfLp += (p - m_shelfLp) * m_shelfCoef;
                    const float shelved = p + (p - m_shelfLp);   // +6 dB above ~3 kHz
                    m_lfoA += m_lfoStepA; m_lfoA -= std::floor(m_lfoA);
                    m_lfoB += m_lfoStepB; m_lfoB -= std::floor(m_lfoB);
                    out[i] = shelved * (1.0f + 0.22f * paraSine(m_lfoA) + 0.12f * paraSine(m_lfoB)) * 0.143f;
                }
                break;
            default:
                for(size_t i = 0; i < n; ++i) out[i] = white();
                break;
            }
        }
        uint32_t nextBits() { uint32_t x = m_rng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; m_rng = x; return x; }
        float white() { return float(int32_t(nextBits())) * (1.0f / 2147483648.0f); }
        float uniform01() { return float(nextBits() >> 8) * (1.0f / 16777216.0f); }
        // Paul Kellet's economy pink filter (three poles + a direct term), the standard -3 dB/octave approximation.
        float pink(const float w)
        {
            m_pink[0] = 0.99765f * m_pink[0] + w * 0.0990460f;
            m_pink[1] = 0.96300f * m_pink[1] + w * 0.2965164f;
            m_pink[2] = 0.57000f * m_pink[2] + w * 1.0526913f;
            return m_pink[0] + m_pink[1] + m_pink[2] + w * 0.1848f;
        }
        // Parabolic sine of a phase in turns [0, 1).
        static float paraSine(const float turns)
        {
            const float x = turns < 0.5f ? turns * 4.0f - 1.0f : 3.0f - turns * 4.0f;   // triangle -1..1
            return x * (1.5f - 0.5f * x * x);
        }

        double m_sampleRate = 44100.0;
        uint32_t m_seed = 0, m_rng = 1;
        uint8_t m_amount = 0, m_colour = 0, m_colourLast = 0;
        float m_follow = 0.0f, m_target = 0.0f;
        float m_envAttack = 0.04f, m_envRelease = 0.0004f, m_smooth = 0.005f, m_gateSmooth = 0.007f;
        float m_airCoef = 0.2f, m_shelfCoef = 0.3f, m_clickProbability = 0.001f, m_clickDecay = 0.97f, m_lfoStepA = 0.0f, m_lfoStepB = 0.0f;
        std::array<float, 3> m_pink{};
        std::array<float, 2> m_airLp{};
        float m_shelfLp = 0.0f, m_click = 0.0f, m_lfoA = 0.0f, m_lfoB = 0.0f;
        float m_env = 0.0f, m_gain = 0.0f, m_hold = 0.0f;
    };
}
