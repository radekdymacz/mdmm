#pragma once

// MiMmSource: a Mutable Instruments (or own) voice that feeds the Monomachine track chain (docs/MACHINES.md, Mutable Instruments machines, design 4.x:
// "any machine on any track; a machine brings its own chain": the MI machines choose the MM chain).
//
// One interface, one voice type. A source S provides
//     S::Raw, S::parameterCount, S::defaultControls(), S::validControls(raw)
//     bool prepare(double sampleRate); void init();
//     bool setControls(const S::Raw&, double pitchRatio);
//     void trigger(float velocity);
//     bool renderChainBlock(float* out16);       // 16 frames at the MD/MM internal level, silent when idle
// and MiMmVoice<S> is the cell state of the machine: a MmMachineCandidate (Kind::GndGnd, the silent machine: its pitch stage, key tracking, amplifier
// envelope, filters, EQ, distortion, sample-rate reduction, gain, pan and LFOs run as for any Monomachine track) whose 16-frame machine render is
// replaced by the source's. The track's chain controls are the track's Monomachine page (TrackParameters::mdGndFamily.mm); the source's own knobs
// are its own Raw. Nothing allocates in the audio callback. Not copyable by content: a copy is a fresh voice (as MiVaCandidate).

#include "fnaMmMachine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace fna
{
    template<class Source> class MiMmVoice
    {
    public:
        using Raw = typename Source::Raw;
        using Block = MmMachineCandidate::Block;
        // Source words: one 16-frame block of floats at the internal level becomes PCM24 machine words; FNA calibration so that a default hit of the
        // source peaks like a Monomachine track hit (about -24 dBFS after the chain, docs/MIXER.md gain staging).
        static constexpr float wordsPerUnit = 8388607.0f * 0.76f;

        MiMmVoice() = default;
        MiMmVoice(const MiMmVoice&) {}
        MiMmVoice& operator=(const MiMmVoice&) { m_prepared = false; return *this; }

        bool prepare(const double sampleRate, const MmSharedTables& tables)
        {
            if(!m_source.prepare(sampleRate) || !m_mm.prepare(sampleRate, tables)) return false;
            m_mm.init(MmMachineCandidate::Kind::GndGnd);
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        // Machine change: the source and the chain restart cold.
        void init() { m_source.init(); m_mm.init(MmMachineCandidate::Kind::GndGnd); }

        bool setControls(const Raw& source, const MmMachineCandidate::Raw& chain, const double pitchRatio = 1.0)
        {
            return m_prepared && m_source.setControls(source, pitchRatio) && m_mm.setControls(chain, pitchRatio);
        }
        void settleWords(const uint32_t mask) { m_mm.settleWords(mask); }
        void setTempo(const double beatsPerSecond) { m_mm.setTempo(beatsPerSecond); }
        void trigger(const float velocity, const bool legato = true, const uint8_t mask = 7)
        {
            if(!m_prepared) return;
            m_source.trigger(velocity);
            m_mm.trigger(int(std::lround(std::clamp(velocity, 0.0f, 1.0f) * 127.0f)), legato, mask);
        }
        [[nodiscard]] bool sounding() const { return m_mm.sounding(); }
        void setDelayMemory(int32_t* ram) { m_mm.setDelayMemory(ram); }

        bool processBlock(const MmSharedTables& tables, Block& out)
        {
            if(!m_prepared) return false;
            const MmMachineCandidate::ExternalSource external{&MiMmVoice::feed, this};
            return m_mm.processBlock(tables, out, &external);
        }
        // The pool's split renders (docs/POLYPHONY-AUDIT-2026-10-31.md section 8; Engine::PoolMode). Para: the source alone, 32 frames at the internal level
        // (the track's chain gets the sum of the voices). Poly: the source and the per-voice chain stages (fnaMmMachine.h processVoiceBlock); out: the gained
        // words of the 32 frames per channel, as floats (exact: 24-bit words), for the per-frame sum the track's sample-rate reduction and delay get.
        // Returns false when the voice is finished (Poly: its chain stopped sounding) or not prepared.
        bool setSourceControls(const Raw& source, const double pitchRatio = 1.0) { return m_prepared && m_source.setControls(source, pitchRatio); }
        bool renderSourceBlock(Block& out)
        {
            static_assert(Source::chainFrames == MmMachineCandidate::blockLength / 2, "a source renders half a block at a time");
            if(!m_prepared) return false;
            m_source.renderChainBlock(out.data());
            m_source.renderChainBlock(out.data() + Source::chainFrames);
            return true;
        }
        bool processVoiceBlock(const MmSharedTables& tables, std::array<float, MmMachineCandidate::blockLength>& left, std::array<float, MmMachineCandidate::blockLength>& right)
        {
            if(!m_prepared || !m_mm.sounding()) return false;
            const MmMachineCandidate::ExternalSource external{&MiMmVoice::feed, this};
            MmMachineCandidate::VoiceWords words;
            if(!m_mm.processVoiceBlock(tables, &external, words)) return false;
            for(size_t half = 0; half < 2; ++half)
                for(size_t k = 0; k < 16; ++k) { left[half * 16 + k] = float(words.left[half][k + 1]); right[half * 16 + k] = float(words.right[half][k + 1]); }
            return m_mm.sounding();
        }
        [[nodiscard]] MmMachineCandidate& chainState() { return m_mm; }
        [[nodiscard]] const std::array<float, MmMachineCandidate::blockLength>& stereoLeft() const { return m_mm.stereoLeft(); }
        [[nodiscard]] const std::array<float, MmMachineCandidate::blockLength>& stereoRight() const { return m_mm.stereoRight(); }
        [[nodiscard]] const MmMachineCandidate& chain() const { return m_mm; }
        [[nodiscard]] Source& source() { return m_source; }
        [[nodiscard]] const Source& source() const { return m_source; }

    private:
        static void feed(void* context, int32_t* words)
        {
            auto& self = *static_cast<MiMmVoice*>(context);
            std::array<float, Source::chainFrames> block;
            self.m_source.renderChainBlock(block.data());
            for(size_t i = 0; i < block.size(); ++i)
            {
                const float v = std::clamp(block[i] * wordsPerUnit, -8388607.0f, 8388607.0f);
                const int32_t w = int32_t(v);
                words[2 * i] = w; words[2 * i + 1] = w;
            }
        }
        Source m_source;
        MmMachineCandidate m_mm;
        bool m_prepared = false;
    };
}
