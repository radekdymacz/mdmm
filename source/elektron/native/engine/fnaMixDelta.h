#pragma once
// Delta listen (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 13, M45): the speakers hear what one slot adds, which is the slot's output minus its input, the input
// delayed by the slot's own latency so a delayed model lines up with the dry it came from. Monitor only: the session swaps it in at the very end of the
// live output (like Listen, M33) and hands the take recorder the mix as it was. One tap serves one slot at a time.
// The tap holds one internal block (32 frames) of delta, zeroed at the start of every block. A slot that did not run in the block (asleep, bypassed,
// neutral, skipped by the graph) leaves its part at exact zero, so a slot that changes nothing is exact silence. Calls land at `m_at`, which advances by
// the frames of each call; the owner seeks it for a segment that does not start at the block start (a track insert).
// Everything here is allocation free after construction and takes no lock; the arrays are fixed.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna
{
    namespace mix
    {
        class DeltaTap
        {
        public:
            static constexpr uint32_t blockFrames = 32;
            static constexpr uint32_t ringFrames = 512;   // longest slot latency the tap can align (the registry caps a return at 64)

            void beginBlock()
            {
                m_l.fill(0.0f); m_r.fill(0.0f);
                m_at = 0;
            }
            void seek(const uint32_t frame) { m_at = frame; }
            void clear()
            {
                beginBlock();
                m_dl.fill(0.0f); m_dr.fill(0.0f);
                m_w = 0;
            }

            // A whole block written by its owner (the analog summing, which has no slot): out - dry already taken, `n` frames from the block start.
            void setBlock(const float* l, const float* r, const uint32_t n)
            {
                for(uint32_t f = 0; f < n && f < blockFrames; ++f) { m_l[f] = l[f]; m_r[f] = r[f]; }
            }
            // The slot ran: `dry` is its input of this call (before processing), `out` its result. Delta = out - dry delayed by `latency` frames.
            void capture(const float* dryL, const float* dryR, const float* outL, const float* outR, const uint32_t n, const uint32_t latency)
            {
                const size_t lat = std::min<size_t>(latency, ringFrames - 1);
                for(uint32_t f = 0; f < n; ++f)
                {
                    m_dl[m_w] = dryL[f]; m_dr[m_w] = dryR[f];
                    const size_t rd = (m_w + ringFrames - lat) % ringFrames;
                    const uint32_t at = m_at + f;
                    if(at < blockFrames) { m_l[at] = outL[f] - m_dl[rd]; m_r[at] = outR[f] - m_dr[rd]; }
                    m_w = (m_w + 1) % ringFrames;
                }
                m_at += n;
            }
            // The slot left the signal untouched (neutral, bypassed): the delta of these frames stays exact zero, the dry history keeps moving.
            void passthrough(const float* dryL, const float* dryR, const uint32_t n)
            {
                for(uint32_t f = 0; f < n; ++f)
                {
                    m_dl[m_w] = dryL[f]; m_dr[m_w] = dryR[f];
                    m_w = (m_w + 1) % ringFrames;
                }
                m_at += n;
            }

            [[nodiscard]] const float* left() const { return m_l.data(); }
            [[nodiscard]] const float* right() const { return m_r.data(); }

        private:
            std::array<float, blockFrames> m_l{}, m_r{};
            std::array<float, ringFrames> m_dl{}, m_dr{};
            size_t m_w = 0;
            uint32_t m_at = 0;
        };
    }
}
