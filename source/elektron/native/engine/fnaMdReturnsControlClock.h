#pragma once

#include <array>
#include <cstdint>

namespace fna
{
    // Deterministic, allocation-free model of how a global returns / master panel value (Echo, Gate Box, master EQ,
    // Dynamix: 4 sections x 8 words) travels from a knob edit to the DSP words of its section, at the 44.1 kHz
    // internal clock. Independent realisation of a behavioural spec (docs/DSP-MD.md (Returns / master control clock (live recovered mode))); no original
    // code, table or constant beyond the cadences, the one integer recurrence and the section order stated there.
    //
    //   edit (target = knob, 0..127) -> pass every 384 frames: current = floor((3 * current + 128 * target) / 4)
    //   for all 32 words -> section writer, 25 frames after the pass, one section per pass, in the cycle
    //   Gate Box, Echo, Dynamix, master EQ (so each section is written every 1,536 frames from the words as they
    //   are at that moment).
    //
    // The returns passes sit 7 frames after the track smoother passes of MdControlClock (the same CPU pass: measured
    // 7/7/7/7 frames apart), so with the default phase 0 the passes fall at 7 + 384 n. The class owns the timeline and the
    // 32 current words; converting the words to DSP controls (LiveReturnsMap::sectionFromWords) is the caller's.
    // Forward only: advanceTo() names a frame, applies every queued edit and every pass up to it, and calls the writer
    // callback for each section write in order, with the current words as they are at that frame.
    class MdReturnsControlClock
    {
    public:
        // Sections in the Editor's knob order (LiveReturnsMap): Echo 0..7, Gate Box 8..15, master EQ 16..23, Dynamix 24..31.
        enum Section : unsigned { Echo, Gate, Eq, Dynamix, sectionCount };
        static constexpr unsigned sectionWords = 8;
        static constexpr unsigned wordCount = sectionCount * sectionWords;
        static constexpr uint32_t knobScale = 128;          // raw word = 128 * knob (14 bit)
        static constexpr uint32_t passPeriod = 384;         // measured gaps 383/384/385, mean 383.98 (as the track smoother)
        static constexpr uint32_t passOffset = 7;           // after the track smoother pass; measured 7 of 7
        static constexpr uint32_t writerLatency = 25;       // pass to DSP write; measured 25 or 26 (median 25)
        static constexpr unsigned maximumEdits = 64;
        using Words = std::array<uint32_t, sectionWords>;
        using Knobs = std::array<uint8_t, wordCount>;

        // The writer cycle: pass n (counted from the reset) writes section cycle[n % 4].
        static constexpr Section cycle[4] = {Gate, Echo, Dynamix, Eq};

        MdReturnsControlClock() { reset(Knobs{}); }

        // Every word and target at 128 * knob; passes at phase + passOffset + 384 n from frame 0 (phase < 384).
        void reset(const Knobs& knobs, const uint32_t phase = 0)
        {
            for(unsigned i = 0; i < wordCount; ++i) m_target[i] = m_word[i] = uint32_t(knobs[i]) * knobScale;
            m_phase = phase % passPeriod;
            m_now = 0;
            m_nextPass = m_phase + passOffset;
            m_passIndex = 0;
            m_writePending = false;
            m_nextWrite = 0;
            m_head = m_count = 0;
        }

        // Starts from explicit current words (a machine caught mid-glide); the targets stay at 128 * knob.
        void seedWords(const std::array<uint32_t, wordCount>& words) { m_word = words; }

        // A knob edit landing at `frame` (the target byte is written then). Frames must not go backwards across calls
        // of advanceTo. An edit of the same word at the same frame replaces the queued one; a full queue applies its
        // oldest edit to the target at once (a few frames early) so no word is ever lost.
        void edit(const uint64_t frame, const unsigned index, const uint8_t knob)
        {
            if(index >= wordCount) return;
            const uint64_t when = frame < m_now ? m_now : frame;
            for(unsigned k = 0; k < m_count; ++k)
            {
                Edit& e = m_edits[(m_head + k) % maximumEdits];
                if(e.frame == when && e.index == index) { e.knob = knob; return; }
            }
            if(m_count == maximumEdits)
            {
                m_target[m_edits[m_head].index] = uint32_t(m_edits[m_head].knob) * knobScale;
                m_head = (m_head + 1) % maximumEdits;
                --m_count;
            }
            m_edits[(m_head + m_count++) % maximumEdits] = {when, uint8_t(index), knob};
        }

        // Applies everything up to and including `frame`. At one frame: pass, then writer, then edit.
        // write(section, frameOfWrite) is called with the clock in the state of that frame.
        template<class Writer>
        void advanceTo(const uint64_t frame, Writer&& write)
        {
            for(;;)
            {
                uint64_t when = frame + 1;
                int kind = -1;   // 0 pass, 1 write, 2 edit
                if(m_nextPass <= frame && m_nextPass < when) { when = m_nextPass; kind = 0; }
                if(m_writePending && m_nextWrite <= frame && m_nextWrite < when) { when = m_nextWrite; kind = 1; }
                if(m_count && m_edits[m_head].frame <= frame && m_edits[m_head].frame < when) { when = m_edits[m_head].frame; kind = 2; }
                if(kind < 0) break;
                if(kind == 0)
                {
                    for(unsigned i = 0; i < wordCount; ++i) m_word[i] = (3u * m_word[i] + m_target[i]) / 4u;
                    m_writeSection = cycle[m_passIndex % 4];
                    ++m_passIndex;
                    m_writePending = true;
                    m_nextWrite = when + writerLatency;
                    m_nextPass += passPeriod;
                }
                else if(kind == 1)
                {
                    m_writePending = false;
                    m_now = when;
                    write(m_writeSection, when);
                }
                else
                {
                    const Edit e = m_edits[m_head];
                    m_head = (m_head + 1) % maximumEdits;
                    --m_count;
                    m_target[e.index] = uint32_t(e.knob) * knobScale;
                }
                m_now = when;
            }
            if(frame > m_now) m_now = frame;
        }

        void advanceTo(const uint64_t frame) { advanceTo(frame, [](Section, uint64_t) {}); }

        uint64_t now() const { return m_now; }
        uint32_t word(const unsigned index) const { return m_word[index]; }
        uint32_t target(const unsigned index) const { return m_target[index]; }
        Words sectionWordsOf(const Section s) const
        {
            Words w{};
            for(unsigned i = 0; i < sectionWords; ++i) w[i] = m_word[s * sectionWords + i];
            return w;
        }

    private:
        struct Edit { uint64_t frame = 0; uint8_t index = 0; uint8_t knob = 0; };
        std::array<uint32_t, wordCount> m_word{}, m_target{};
        std::array<Edit, maximumEdits> m_edits{};
        unsigned m_head = 0, m_count = 0;
        uint32_t m_phase = 0;
        uint64_t m_now = 0, m_nextPass = 0, m_nextWrite = 0;
        uint64_t m_passIndex = 0;
        bool m_writePending = false;
        Section m_writeSection = Gate;
    };
}
