#pragma once

#include <cstddef>

#include "fnaEfmFloat.h"
#include "fnaEfmLaws.h"

#include <array>
#include <cstdint>

// Independent integer implementations of the eight EFM (FM drum) machines, written from the arithmetic specified in
// docs/DSP-MD.md (EFM family (FM drum machines) review): 24-bit words, 56-bit accumulators in int64, the machines' exact limiter, rounding and word-wrap
// points. They need no ROM data: the only table is the 32768-word sine (FNA's generated recurrence), supplied through
// Tables. Each class owns the whole per-voice DSP state, renders 32-sample blocks, and exposes the original record
// layout (setRecord / record) for comparison. No allocation, no locks.
//
// Lifecycle (docs/DSP-MD.md (EFM family (FM drum machines) review)): init() runs when the machine changed, trigger() on a note, render every block.
// Some machines add the trigger level to what is left (BD, XT, SD, HH, CY), others set it (RS, CB, CP); the SD noise
// pair and the RS high-pass state outlive a trigger.
namespace fna
{
    namespace efm
    {
        inline Acc phaseFromWords(const int32_t high, const int32_t low) { return atHigh(high) + (low & 0xffffff); }
        // The single record: index 0 unused, then y1.. in the original record order.
        using Record = std::array<int32_t, 40>;
        inline void putPhase(Record& r, const size_t index, const Acc phase) { r[index] = highWord(phase); r[index + 1] = wrapWord(lowWord(phase)); }
        inline Acc getPhase(const Record& r, const size_t index) { return phaseFromWords(r[index], r[index + 1]); }
        inline void putWord(Record& r, const size_t index, const int32_t word) { r[index] = word; }
        inline void controlWords(const EfmControls& c, Record& r, const size_t count)
        {
            for(size_t i = 1; i <= count; ++i) r[i] = c.y[i];
        }
        inline void loadControls(EfmControls& c, const Record& r, const size_t count)
        {
            for(size_t i = 1; i <= count; ++i) c.y[i] = r[i];
        }
        constexpr uint32_t sineBase = 0x148000;   // the original's sine table address, CY's readers point into it
    }

    // The one table the EFM machines read: the 32768-word sine (signed 24-bit words), borrowed.
    struct EfmTables
    {
        const int32_t* sine = nullptr;
        [[nodiscard]] bool valid() const { return sine != nullptr; }
    };

    // Common surface of the machines. Derived classes provide kind, controlCount, recordWords, resetState(), init(),
    // trigger(), render(), exportState() and importState().
    template<class Derived> class EfmMachine
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr int32_t minimumWord = efm::wordMinimum, maximumWord = efm::wordMaximum;
        using WordBlock = std::array<int32_t, blockLength>;
        using Block = std::array<float, blockLength>;
        using Record = efm::Record;
        using Tables = EfmTables;

        bool prepare(const double sampleRate)
        {
            if(sampleRate != 44100.0) return false;
            m_controls = EfmLaws::defaultControls(Derived::kind);
            static_cast<Derived*>(this)->resetState();
            m_prepared = true;
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        bool setControls(const EfmControls& controls)
        {
            if(!m_prepared || !EfmLaws::validControls(Derived::kind, controls)) return false;
            m_controls = controls;
            return true;
        }
        [[nodiscard]] const EfmControls& controls() const { return m_controls; }

        // Renders the next 32 output words. Returns false (state and output untouched) when unprepared or without a sine table.
        bool processWords(const Tables& tables, WordBlock& output)
        {
            if(!m_prepared || !tables.valid()) return false;
            static_cast<Derived*>(this)->render(tables.sine, output);
            return true;
        }
        // The product path (mdvoice::VoicePath::Float, the default): the control path as integer words, the audio in float (fnaEfmFloat.h); Exact renders
        // the recovered integer machine, the oracle. A machine without a float path (hasFloat false) always renders the integer words.
        static constexpr bool hasFloat = false;
                void setVoicePath(const mdvoice::VoicePath path) { m_path = path; }
        [[nodiscard]] mdvoice::VoicePath voicePath() const { return m_path; }

        // Float output: word / 2^23.
        bool processBlock(const Tables& tables, Block& output)
        {
            if constexpr(Derived::hasFloat)
                if(m_path == mdvoice::VoicePath::Float)
                {
                    if(!m_prepared || !tables.valid()) return false;
                    static_cast<Derived*>(this)->renderFloat(tables.sine, output);
                    return true;
                }
            WordBlock words{};
            if(!processWords(tables, words)) return false;
            for(size_t i = 0; i < blockLength; ++i) output[i] = float(words[i]) / 8388608.0f;
            return true;
        }

        // Comparison seam: the whole record (controls and state) in the original layout.
        bool setRecord(const Record& r)
        {
            if(!m_prepared) return false;
            EfmControls c = m_controls;
            efm::loadControls(c, r, Derived::controlCount);
            if(!EfmLaws::validControls(Derived::kind, c)) return false;
            for(size_t i = 1; i <= Derived::recordWords; ++i) if(r[i] < minimumWord || r[i] > maximumWord) return false;
            if(!static_cast<Derived*>(this)->importState(r)) return false;
            m_controls = c;
            return true;
        }
        void record(Record& r) const
        {
            r = {};
            efm::controlWords(m_controls, r, Derived::controlCount);
            static_cast<const Derived*>(this)->exportState(r);
        }

    protected:
        [[nodiscard]] bool floatPath() const { return m_path == mdvoice::VoicePath::Float; }
        EfmControls m_controls{};
        mdvoice::VoicePath m_path = mdvoice::defaultPath();
        bool m_prepared = false;
    };

    // ------------------------------------------------------------------------------------------------------------
    // EFM-BD (original id 32): FM kick with a pitch sweep.
    // Controls y1 pitch, y2 dec, y3 mfrq, y4 mod, y5 mdec, y6 mfb, y7 ramp, y8 rdec.
    class EfmBdCandidate : public EfmMachine<EfmBdCandidate>
    {
    public:
        static constexpr EfmKind kind = EfmKind::Bd;
        static constexpr size_t controlCount = 8, recordWords = 0x11;
        static constexpr bool hasFloat = true;
        void init() { m_level = 0; m_levelF.clear(); }
        // The carrier level is added to what is left (a retrigger on a ringing note accumulates, saturating).
        void trigger()
        {
            const auto& c = m_controls.y;
            m_core.pair.phase1 = m_core.pair.phase2 = efm::phaseFromWords(0xfa0, 0);
            m_core.pair.feedback = 0;
            m_core.sweep = c[7];
            m_core.modulatorEnvelope = 0x7fffff;
            m_level = efm::limitWord(efm::atHigh(0x50c335) + efm::atHigh(m_level));
            m_levelF.add(0x50c335);
        }
        [[nodiscard]] int32_t level() const { return m_level; }

    private:
        friend class EfmMachine<EfmBdCandidate>;
        void resetState() { m_core = {}; m_level = 0; m_levelF.clear(); }
        void renderFloat(const int32_t* sine, Block& out)
        {
            const auto& c = m_controls.y;
            efm::flt::Row carrier, level;
            efm::flt::coreBlock(sine, m_core, c[1], c[3], c[4], c[5], c[6], c[8], carrier);
            m_levelF.fill(level, c[2]);
            for(size_t i = 0; i < blockLength; ++i) out[i] = level[i] * carrier[i] * kOutputLevel;
        }
        void render(const int32_t* sine, WordBlock& out)
        {
            const auto& c = m_controls.y;
            for(size_t i = 0; i < blockLength; ++i)
            {
                const int32_t carrier = m_core.step(sine, c[1], c[3], c[4], c[5], c[6], c[8]);
                out[i] = efm::highWord(efm::productRounded(m_level, carrier));
                m_level = efm::highWord(efm::product(c[2], m_level));
            }
        }
        void exportState(Record& r) const
        {
            efm::putPhase(r, 9, m_core.pair.phase1); efm::putPhase(r, 11, m_core.pair.phase2);
            r[13] = m_core.sweep; r[14] = m_core.modulatorEnvelope; r[15] = m_level; efm::putPhase(r, 16, m_core.pair.feedback);
        }
        bool importState(const Record& r)
        {
            m_core.pair.phase1 = efm::getPhase(r, 9); m_core.pair.phase2 = efm::getPhase(r, 11);
            m_core.sweep = r[13]; m_core.modulatorEnvelope = r[14]; m_level = r[15]; m_core.pair.feedback = efm::getPhase(r, 16);
            return true;
        }
        efm::FmCore m_core;
        int32_t m_level = 0;
        efm::flt::Level m_levelF;
    public:
        static constexpr float kOutputLevel = 1.0f;   // 1.0 = the original's word scale
    };

    // ------------------------------------------------------------------------------------------------------------
    // EFM-XT (id 34): FM tom/conga with a DC-blocking output high-pass.
    // Controls as BD, y9 high-pass pole, ya clic (the initial phase of both oscillators, a table index).
    class EfmXtCandidate : public EfmMachine<EfmXtCandidate>
    {
    public:
        static constexpr EfmKind kind = EfmKind::Xt;
        static constexpr size_t controlCount = 10, recordWords = 0x15;
        static constexpr bool hasFloat = true;
        static constexpr float kOutputLevel = 1.0f;
        void init() { m_level = 0; m_levelF.clear(); }
        void trigger()
        {
            const auto& c = m_controls.y;
            m_core.pair.phase1 = m_core.pair.phase2 = efm::phaseFromWords(c[10], 0);
            m_core.pair.feedback = 0;
            m_core.sweep = c[7];
            m_core.modulatorEnvelope = 0x7fffff;
            m_filter = {};
            m_level = efm::limitWord(efm::atHigh(0x400000) + efm::atHigh(m_level));
            m_levelF.add(0x400000); m_filterF.clear();
        }

    private:
        friend class EfmMachine<EfmXtCandidate>;
        void resetState() { m_core = {}; m_level = 0; m_filter = {}; m_levelF.clear(); m_filterF.clear(); }
        void renderFloat(const int32_t* sine, Block& out)
        {
            const auto& c = m_controls.y;
            efm::flt::Row carrier, level;
            efm::flt::coreBlock(sine, m_core, c[1], c[3], c[4], c[5], c[6], c[8], carrier);
            m_levelF.fill(level, c[2]);
            for(size_t i = 0; i < blockLength; ++i) carrier[i] *= level[i];
            m_filterF.run(carrier.data(), out.data(), c[9]);
            if(kOutputLevel != 1.0f) for(auto& v : out) v *= kOutputLevel;
        }
        void render(const int32_t* sine, WordBlock& out)
        {
            const auto& c = m_controls.y;
            WordBlock raw{};
            for(size_t i = 0; i < blockLength; ++i)
            {
                const int32_t carrier = m_core.step(sine, c[1], c[3], c[4], c[5], c[6], c[8]);
                raw[i] = efm::highWord(efm::productRounded(m_level, carrier));
                m_level = efm::highWord(efm::product(c[2], m_level));
            }
            const int32_t coefficient = efm::HighPass::coefficient(c[9]);
            for(size_t i = 0; i < blockLength; ++i) out[i] = m_filter.step(raw[i], c[9], coefficient, true);
        }
        void exportState(Record& r) const
        {
            efm::putPhase(r, 11, m_core.pair.phase1); efm::putPhase(r, 13, m_core.pair.phase2);
            r[15] = m_core.sweep; r[16] = m_core.modulatorEnvelope; r[17] = m_level; efm::putPhase(r, 18, m_core.pair.feedback);
            r[20] = m_filter.state; r[21] = m_filter.previous;
        }
        bool importState(const Record& r)
        {
            m_core.pair.phase1 = efm::getPhase(r, 11); m_core.pair.phase2 = efm::getPhase(r, 13);
            m_core.sweep = r[15]; m_core.modulatorEnvelope = r[16]; m_level = r[17]; m_core.pair.feedback = efm::getPhase(r, 18);
            m_filter.state = r[20]; m_filter.previous = r[21];
            return true;
        }
        efm::FmCore m_core;
        int32_t m_level = 0;
        efm::HighPass m_filter;
        efm::flt::Level m_levelF;
        efm::flt::HighPassF m_filterF;
    };

    // ------------------------------------------------------------------------------------------------------------
    // EFM-SD (id 33): FM tone plus high-passed Fibonacci noise, the sum high-passed again.
    // Controls y1 pitch, y2 dec, y3 mfrq, y4 mod, y5 mdec, y6 mfb, y7 noise level, y8 noise decay, y9 noise high-pass
    // pole, ya output high-pass pole. No pitch sweep (m = pitch).
    class EfmSdCandidate : public EfmMachine<EfmSdCandidate>
    {
    public:
        static constexpr EfmKind kind = EfmKind::Sd;
        static constexpr size_t controlCount = 10, recordWords = 0x19;
        static constexpr bool hasFloat = true;
        static constexpr float kOutputLevel = 1.0f;
        // Machine change: levels cleared and the first noise word reseeded. The second word of the pair is NOT touched:
        // the Fibonacci pair starts from whatever the record held (a fresh voice holds 0).
        void init() { m_level = 0; m_noiseEnvelope = 0; m_noiseU = 0x789abc; m_levelF.clear(); m_noiseLevelF.clear(); }
        void trigger()
        {
            m_core.pair.phase1 = m_core.pair.phase2 = efm::phaseFromWords(0x1f4, 0);
            m_core.pair.feedback = 0;
            m_core.modulatorEnvelope = 0x7fffff;
            m_noiseEnvelope = 0x7fffff;
            m_noiseFilter = m_outputFilter = {};
            m_level = efm::limitWord(efm::atHigh(0x50c335) + efm::atHigh(m_level));
            m_noiseLevelF.v = 0x7fffff; m_levelF.add(0x50c335);
            m_noiseFilterF.clear(); m_outputFilterF.clear();
        }

    private:
        friend class EfmMachine<EfmSdCandidate>;
        void resetState()
        {
            m_core = {}; m_level = m_noiseEnvelope = 0; m_noiseU = m_noiseV = 0; m_noiseFilter = m_outputFilter = {};
            m_levelF.clear(); m_noiseLevelF.clear(); m_noiseFilterF.clear(); m_outputFilterF.clear();
        }
        void renderFloat(const int32_t* sine, Block& out)
        {
            const auto& c = m_controls.y;
            using namespace efm::flt;
            // the Fibonacci noise pair: 32 distinct words of s(k+1) = s(k) + s(k-1) modulo 2^24 (integer, exact), then the noise high-pass
            Row noise, filtered, carrier, tone, burst, mix;
            {
                int32_t previous = m_noiseV, current = efm::wrapWord(int64_t(m_noiseU) + m_noiseV), last = 0;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    noise[i] = w(current);
                    if(i == 30) m_noiseU = current;
                    if(i == 31) m_noiseV = current;
                    last = efm::wrapWord(int64_t(current) + previous);
                    previous = current; current = last;
                }
            }
            m_noiseFilterF.run(noise.data(), filtered.data(), c[9]);
            coreBlock(sine, m_core, c[1], c[3], c[4], c[5], c[6], 0, carrier);
            m_levelF.fill(tone, c[2]);
            m_noiseLevelF.fill(burst, c[8]);
            const float noiseGain = w(c[7]);
            for(size_t i = 0; i < blockLength; ++i) mix[i] = mdvoice::sat(burst[i] * filtered[i] * noiseGain + tone[i] * carrier[i]);
            m_outputFilterF.run(mix.data(), out.data(), c[10]);
            if(kOutputLevel != 1.0f) for(auto& v : out) v *= kOutputLevel;
        }
        void render(const int32_t* sine, WordBlock& out)
        {
            const auto& c = m_controls.y;
            WordBlock noise{}, filtered{}, mix{};
            // 32 distinct words of s(k+1) = s(k) + s(k-1) modulo 2^24, starting at u + v; the pair advances by 30 and 31.
            {
                int32_t previous = m_noiseV, current = efm::wrapWord(int64_t(m_noiseU) + m_noiseV);
                for(size_t i = 0; i < blockLength; ++i)
                {
                    noise[i] = current;
                    const int32_t next = efm::wrapWord(int64_t(current) + previous);
                    previous = current; current = next;
                }
                m_noiseU = noise[30]; m_noiseV = noise[31];
            }
            const int32_t noiseCoefficient = efm::HighPass::coefficient(c[9]);
            for(size_t i = 0; i < blockLength; ++i) filtered[i] = m_noiseFilter.step(noise[i], c[9], noiseCoefficient, false);
            for(size_t i = 0; i < blockLength; ++i)
            {
                const int32_t carrier = m_core.step(sine, c[1], c[3], c[4], c[5], c[6], 0);
                const int32_t tone = efm::highWord(efm::productRounded(m_level, carrier));
                m_level = efm::highWord(efm::product(c[2], m_level));
                const int32_t burst = efm::highWord(efm::productRounded(m_noiseEnvelope, filtered[i]));
                m_noiseEnvelope = efm::highWord(efm::product(c[8], m_noiseEnvelope));
                mix[i] = efm::limitWord(efm::productRounded(burst, c[7]) + efm::atHigh(tone));
            }
            const int32_t outputCoefficient = efm::HighPass::coefficient(c[10]);
            for(size_t i = 0; i < blockLength; ++i) out[i] = m_outputFilter.step(mix[i], c[10], outputCoefficient, false);
        }
        void exportState(Record& r) const
        {
            efm::putPhase(r, 11, m_core.pair.phase1); efm::putPhase(r, 13, m_core.pair.phase2);
            r[15] = m_core.modulatorEnvelope; r[16] = m_level; r[17] = m_noiseEnvelope; efm::putPhase(r, 18, m_core.pair.feedback);
            r[20] = m_noiseU; r[21] = m_noiseV;
            r[22] = m_noiseFilter.state; r[23] = m_noiseFilter.previous; r[24] = m_outputFilter.state; r[25] = m_outputFilter.previous;
        }
        bool importState(const Record& r)
        {
            m_core.pair.phase1 = efm::getPhase(r, 11); m_core.pair.phase2 = efm::getPhase(r, 13);
            m_core.sweep = 0;
            m_core.modulatorEnvelope = r[15]; m_level = r[16]; m_noiseEnvelope = r[17]; m_core.pair.feedback = efm::getPhase(r, 18);
            m_noiseU = r[20]; m_noiseV = r[21];
            m_noiseFilter.state = r[22]; m_noiseFilter.previous = r[23]; m_outputFilter.state = r[24]; m_outputFilter.previous = r[25];
            return true;
        }
        efm::FmCore m_core;
        int32_t m_level = 0, m_noiseEnvelope = 0, m_noiseU = 0, m_noiseV = 0;
        efm::HighPass m_noiseFilter, m_outputFilter;
        efm::flt::Level m_levelF, m_noiseLevelF;
        efm::flt::HighPassF m_noiseFilterF, m_outputFilterF;
    };

    // ------------------------------------------------------------------------------------------------------------
    // EFM-CP (id 35): FM tone with a multi-burst clap envelope, high-passed.
    // Controls as BD without MFB (y6 constant, y7 ramp and y8 rdec are 0 in the product), y9 high-pass pole, ya claps,
    // yb burst decay.
    class EfmCpCandidate : public EfmMachine<EfmCpCandidate>
    {
    public:
        static constexpr EfmKind kind = EfmKind::Cp;
        static constexpr size_t controlCount = 11, recordWords = 0x18;
        static constexpr bool hasFloat = true;
        static constexpr float kOutputLevel = 1.0f;
        void init() { m_burst = 0; }
        void trigger()
        {
            const auto& c = m_controls.y;
            m_core.pair.phase1 = m_core.pair.phase2 = 0;
            m_core.pair.feedback = 0;
            m_core.sweep = c[7];
            m_core.modulatorEnvelope = 0x7fffff;
            m_burst = 0x50c335;
            m_remaining = c[10];
            m_filter = {};
            m_filterF.clear();
        }

    private:
        friend class EfmMachine<EfmCpCandidate>;
        void resetState() { m_core = {}; m_burst = m_remaining = m_spare = 0; m_filter = {}; m_filterF.clear(); }
        // The float path: the FM tone and the burst envelope are the original's words (the clap counter and its thresholds are control), the
        // multiply and the high-pass are float.
        void renderFloat(const int32_t* sine, Block& out)
        {
            const auto& c = m_controls.y;
            using namespace efm::flt;
            Row bursts;
            coreBlock(sine, m_core, c[1], c[3], c[4], c[5], c[6], c[8], bursts);
            int32_t decay = m_remaining != 0 ? c[11] : c[2];
            int32_t envelope = m_burst;
            for(size_t i = 0; i < blockLength; ++i)
            {
                const int32_t next = efm::limitWord(efm::product(envelope, decay));
                bursts[i] *= w(envelope);
                if(m_remaining == 0 || next >= 0x66666) { envelope = next; continue; }
                m_remaining = efm::wrapWord(int64_t(m_remaining) - 1);
                envelope = 0x50c335;
                if(m_remaining == 0) decay = c[2];
            }
            m_burst = envelope;
            m_filterF.run(bursts.data(), out.data(), c[9]);
            if(kOutputLevel != 1.0f) for(auto& v : out) v *= kOutputLevel;
        }
        void render(const int32_t* sine, WordBlock& out)
        {
            const auto& c = m_controls.y;
            WordBlock raw{}, bursts{};
            for(size_t i = 0; i < blockLength; ++i) raw[i] = m_core.step(sine, c[1], c[3], c[4], c[5], c[6], c[8]);
            // A burst decays by cdec until it falls below 0.05 full scale, then the next one is armed at 0.63; the last
            // burst's tail decays by dec. With no bursts left (or none requested) the envelope is the plain dec tail.
            int32_t decay = m_remaining != 0 ? c[11] : c[2];
            int32_t envelope = m_burst;
            for(size_t i = 0; i < blockLength; ++i)
            {
                const int32_t next = efm::limitWord(efm::product(envelope, decay));
                bursts[i] = efm::highWord(efm::productRounded(raw[i], envelope));
                if(m_remaining == 0 || next >= 0x66666) { envelope = next; continue; }
                m_remaining = efm::wrapWord(int64_t(m_remaining) - 1);
                envelope = 0x50c335;
                if(m_remaining == 0) decay = c[2];
            }
            m_burst = envelope;
            const int32_t coefficient = efm::HighPass::coefficient(c[9]);
            for(size_t i = 0; i < blockLength; ++i) out[i] = m_filter.step(bursts[i], c[9], coefficient, false);
        }
        void exportState(Record& r) const
        {
            efm::putPhase(r, 12, m_core.pair.phase1); efm::putPhase(r, 14, m_core.pair.phase2);
            r[16] = m_core.sweep; r[17] = m_core.modulatorEnvelope; r[18] = m_burst; efm::putPhase(r, 19, m_core.pair.feedback);
            r[21] = m_remaining; r[22] = m_spare; r[23] = m_filter.state; r[24] = m_filter.previous;
        }
        bool importState(const Record& r)
        {
            m_core.pair.phase1 = efm::getPhase(r, 12); m_core.pair.phase2 = efm::getPhase(r, 14);
            m_core.sweep = r[16]; m_core.modulatorEnvelope = r[17]; m_burst = r[18]; m_core.pair.feedback = efm::getPhase(r, 19);
            m_remaining = r[21]; m_spare = r[22]; m_filter.state = r[23]; m_filter.previous = r[24];
            return true;
        }
        efm::FmCore m_core;
        int32_t m_burst = 0, m_remaining = 0, m_spare = 0;
        efm::HighPass m_filter;
        efm::flt::HighPassF m_filterF;
    };

    // ------------------------------------------------------------------------------------------------------------
    // EFM-RS (id 36): two plain FM voices (a body and a snare, no sweep, no modulator envelope) mixed and high-passed.
    // Controls y1..y4 snare (pitch, ratio, index, feedback), y5..y8 body, y9 snare decay, ya body decay, yb snare level,
    // yc high-pass pole.
    class EfmRsCandidate : public EfmMachine<EfmRsCandidate>
    {
    public:
        static constexpr EfmKind kind = EfmKind::Rs;
        static constexpr size_t controlCount = 12, recordWords = 0x1c;
        static constexpr bool hasFloat = true;
        static constexpr float kOutputLevel = 1.0f;
        void init() { m_snareLevel = m_bodyLevel = 0; m_snareLevelF.clear(); m_bodyLevelF.clear(); }
        // Both levels are SET (not added); the high-pass state is NOT cleared, it carries across triggers.
        void trigger()
        {
            m_snare.phase1 = m_snare.phase2 = m_body.phase1 = m_body.phase2 = efm::phaseFromWords(0x2000, 0);
            m_snare.feedback = m_body.feedback = 0;
            m_snareLevel = m_bodyLevel = 0x50c335;
            m_snareLevelF.v = m_bodyLevelF.v = 0x50c335;
        }

    private:
        friend class EfmMachine<EfmRsCandidate>;
        void resetState() { m_snare = {}; m_body = {}; m_snareLevel = m_bodyLevel = 0; m_filter = {}; m_snareLevelF.clear(); m_bodyLevelF.clear(); m_filterF.clear(); }
        // The float path: both FM voices run as the original's integer phases and sine words; the two decaying levels, the mix and the high-pass are float.
        void renderFloat(const int32_t* sine, Block& out)
        {
            const auto& c = m_controls.y;
            using namespace efm::flt;
            Row snare, body, snareLevel, bodyLevel, mix;
            for(size_t i = 0; i < blockLength; ++i)
            {
                snare[i] = w(m_snare.carrier(sine, m_snare.modulator(sine, c[1], c[2], c[4]), c[1], c[3]));
                body[i] = w(m_body.carrier(sine, m_body.modulator(sine, c[5], c[6], c[8]), c[5], c[7]));
            }
            m_snareLevelF.fill(snareLevel, c[9]);
            m_bodyLevelF.fill(bodyLevel, c[10]);
            const float snareGain = w(c[11]);
            for(size_t i = 0; i < blockLength; ++i) mix[i] = mdvoice::sat(bodyLevel[i] * body[i] + snareGain * snareLevel[i] * snare[i]);
            m_filterF.run(mix.data(), out.data(), c[12]);
            if(kOutputLevel != 1.0f) for(auto& v : out) v *= kOutputLevel;
        }
        void render(const int32_t* sine, WordBlock& out)
        {
            const auto& c = m_controls.y;
            WordBlock mix{};
            for(size_t i = 0; i < blockLength; ++i)
            {
                const int32_t snareModulator = m_snare.modulator(sine, c[1], c[2], c[4]);
                const int32_t snare = m_snare.carrier(sine, snareModulator, c[1], c[3]);
                const int32_t snareScaled = efm::highWord(efm::productRounded(m_snareLevel, snare));
                m_snareLevel = efm::highWord(efm::product(c[9], m_snareLevel));
                const int32_t bodyModulator = m_body.modulator(sine, c[5], c[6], c[8]);
                const int32_t body = m_body.carrier(sine, bodyModulator, c[5], c[7]);
                const efm::Acc bodyScaled = efm::productRounded(m_bodyLevel, body);
                m_bodyLevel = efm::highWord(efm::product(c[10], m_bodyLevel));
                mix[i] = efm::limitWord(bodyScaled + efm::productRounded(c[11], snareScaled));
            }
            // The first two samples of the block use the rounded recursion, the rest truncate.
            const int32_t coefficient = efm::HighPass::coefficient(c[12]);
            for(size_t i = 0; i < blockLength; ++i) out[i] = m_filter.step(mix[i], c[12], coefficient, i < 2);
        }
        void exportState(Record& r) const
        {
            efm::putPhase(r, 13, m_snare.phase1); efm::putPhase(r, 15, m_snare.phase2);
            efm::putPhase(r, 17, m_body.phase1); efm::putPhase(r, 19, m_body.phase2);
            r[21] = m_snareLevel; r[22] = m_bodyLevel;
            efm::putPhase(r, 23, m_snare.feedback); efm::putPhase(r, 25, m_body.feedback);
            r[27] = m_filter.state; r[28] = m_filter.previous;
        }
        bool importState(const Record& r)
        {
            m_snare.phase1 = efm::getPhase(r, 13); m_snare.phase2 = efm::getPhase(r, 15);
            m_body.phase1 = efm::getPhase(r, 17); m_body.phase2 = efm::getPhase(r, 19);
            m_snareLevel = r[21]; m_bodyLevel = r[22];
            m_snare.feedback = efm::getPhase(r, 23); m_body.feedback = efm::getPhase(r, 25);
            m_filter.state = r[27]; m_filter.previous = r[28];
            return true;
        }
        efm::FmPair m_snare, m_body;
        int32_t m_snareLevel = 0, m_bodyLevel = 0;
        efm::HighPass m_filter;
        efm::flt::Level m_snareLevelF, m_bodyLevelF;
        efm::flt::HighPassF m_filterF;
    };

    // ------------------------------------------------------------------------------------------------------------
    // EFM-CB (id 37): cowbell, two fixed-ratio FM pairs (the second at 1.48x); the carriers are averaged and scaled by
    // two decaying levels. Free-running modulators (amplitude env1), carriers with self-feedback.
    // Controls y1 pitch, y2 second pitch, y3 ratio, y4 index, y5 env1 decay, y6 feedback, y7 env2 gain, y8 env2 decay,
    // y9 env3 gain, ya env3 decay.
    class EfmCbCandidate : public EfmMachine<EfmCbCandidate>
    {
    public:
        static constexpr EfmKind kind = EfmKind::Cb;
        static constexpr size_t controlCount = 10, recordWords = 0x19;
        static constexpr bool hasFloat = true;
        static constexpr float kOutputLevel = 1.0f;
        void init() { m_level2 = m_level3 = 0; m_level2F.clear(); m_level3F.clear(); }
        // env1 restarts at full scale; env2 and env3 are SET to 0.707 (not added).
        void trigger()
        {
            m_first = m_second = {};
            m_level1 = 0x7fffff;
            m_level2 = m_level3 = 0x5a8279;
            m_level2F.v = m_level3F.v = 0x5a8279;
        }

    private:
        friend class EfmMachine<EfmCbCandidate>;
        // One FM pair: the modulator is free-running (no feedback, amplitude env1), the carrier feeds itself back.
        struct Pair
        {
            efm::Acc modulatorPhase = 0, carrierPhase = 0, feedback = 0;
            int32_t step(const int32_t* sine, const int32_t frequency, const int32_t ratio, const int32_t index,
                         const int32_t feedbackGain, const int32_t envelope)
            {
                const int32_t modulatorWord = sine[efm::sineIndex(modulatorPhase)];
                modulatorPhase = efm::storedPhase(efm::maskHigh(modulatorPhase + efm::shiftRight(efm::product(frequency, ratio), 5), efm::sineMask));
                const int32_t output = efm::highWord(efm::productRounded(envelope, modulatorWord));
                const int32_t depth = efm::highWord(efm::productRounded(output, frequency));
                const efm::Acc increment = efm::shiftRight(efm::shiftLeft(efm::product(depth, index), 3) + efm::atHigh(frequency), 8);
                efm::Acc sum = efm::maskHigh(carrierPhase + feedback, efm::sineMask);
                const uint32_t at = uint32_t(efm::highWord(sum)) & efm::sineMask;
                sum = sum - feedback + increment;
                const int32_t carrier = sine[at];
                carrierPhase = efm::storedPhase(sum);
                feedback = efm::storedPhase(efm::shiftRight(efm::product(feedbackGain, carrier), 8));
                return carrier;
            }
        };
        void resetState() { m_first = m_second = {}; m_level1 = m_level2 = m_level3 = 0; m_level2F.clear(); m_level3F.clear(); }
        // The float path: the two FM pairs and the modulator level run as the original's words; the two gain levels, the average and the product are float.
        void renderFloat(const int32_t* sine, Block& out)
        {
            const auto& c = m_controls.y;
            using namespace efm::flt;
            Row average, level2, level3;
            for(size_t i = 0; i < blockLength; ++i)
            {
                const int32_t carrier1 = m_first.step(sine, c[1], c[3], c[4], c[6], m_level1);
                const int32_t carrier2 = m_second.step(sine, c[2], c[3], c[4], c[6], m_level1);
                m_level1 = efm::highWord(efm::product(c[5], m_level1));
                average[i] = float(carrier1 + carrier2) * (0.5f * wordScale);
            }
            m_level2F.fill(level2, c[8]);
            m_level3F.fill(level3, c[10]);
            const float g2 = w(c[7]), g3 = w(c[9]);
            for(size_t i = 0; i < blockLength; ++i) out[i] = (g3 * level3[i] + g2 * level2[i]) * average[i] * kOutputLevel;
        }
        void render(const int32_t* sine, WordBlock& out)
        {
            const auto& c = m_controls.y;
            for(size_t i = 0; i < blockLength; ++i)
            {
                const int32_t carrier1 = m_first.step(sine, c[1], c[3], c[4], c[6], m_level1);
                const int32_t carrier2 = m_second.step(sine, c[2], c[3], c[4], c[6], m_level1);
                m_level1 = efm::highWord(efm::product(c[5], m_level1));
                const int32_t average = efm::limitWord(efm::shiftRight(efm::atHigh(carrier1) + efm::atHigh(carrier2), 1));
                const int32_t level2 = m_level2, level3 = m_level3;
                m_level2 = efm::highWord(efm::product(c[8], m_level2));
                m_level3 = efm::highWord(efm::product(c[10], m_level3));
                // both gains read the levels from before their update
                const int32_t second = efm::highWord(efm::productRounded(c[7], level2));
                const int32_t gain = efm::highWord(efm::productRounded(c[9], level3) + efm::atHigh(second));
                out[i] = efm::highWord(efm::productRounded(gain, average));
            }
        }
        void exportState(Record& r) const
        {
            efm::putPhase(r, 11, m_first.modulatorPhase); efm::putPhase(r, 13, m_first.carrierPhase);
            efm::putPhase(r, 15, m_second.modulatorPhase); efm::putPhase(r, 17, m_second.carrierPhase);
            r[19] = m_level1; r[20] = m_level2; r[21] = m_level3;
            efm::putPhase(r, 22, m_first.feedback); efm::putPhase(r, 24, m_second.feedback);
        }
        bool importState(const Record& r)
        {
            m_first.modulatorPhase = efm::getPhase(r, 11); m_first.carrierPhase = efm::getPhase(r, 13);
            m_second.modulatorPhase = efm::getPhase(r, 15); m_second.carrierPhase = efm::getPhase(r, 17);
            m_level1 = r[19]; m_level2 = r[20]; m_level3 = r[21];
            m_first.feedback = efm::getPhase(r, 22); m_second.feedback = efm::getPhase(r, 24);
            return true;
        }
        Pair m_first, m_second;
        int32_t m_level1 = 0, m_level2 = 0, m_level3 = 0;
        efm::flt::Level m_level2F, m_level3F;
    };

    // ------------------------------------------------------------------------------------------------------------
    // EFM-HH (id 38): an FM pair (modulator with envelope env1, carrier with feedback) multiplied by a fast sine tremolo,
    // high-passed with a fixed 0.12 pole. The carrier is driven by 2*env2 saturating (an unsigned gain word of full scale).
    // Controls y1 pitch, y2 dec, y3 ratio, y4 index, y5 env1 decay, y6 modulator feedback (0), y7 carrier feedback,
    // y8 high-pass pole, y9 tremolo depth, ya tremolo offset, yb tremolo step, yc unsigned gain word.
    class EfmHhCandidate : public EfmMachine<EfmHhCandidate>
    {
    public:
        static constexpr EfmKind kind = EfmKind::Hh;
        static constexpr size_t controlCount = 12, recordWords = 0x1b;
        static constexpr bool hasFloat = true;
        static constexpr float kOutputLevel = 1.0f;
        void init() { m_level2 = 0; m_level2F.clear(); }
        void trigger()
        {
            m_modulatorPhase = m_carrierPhase = 0;
            m_tremoloPhase = efm::phaseFromWords(0x2000, 0);
            m_modulatorFeedback = m_carrierFeedback = 0;
            m_filter = {};
            m_level1 = 0x7fffff;
            m_level2 = efm::limitWord(efm::atHigh(0x50c335) + efm::atHigh(m_level2));
            m_level2F.add(0x50c335); m_filterF.clear();
        }

    private:
        friend class EfmMachine<EfmHhCandidate>;
        void resetState()
        {
            m_modulatorPhase = m_carrierPhase = m_tremoloPhase = m_modulatorFeedback = m_carrierFeedback = 0;
            m_spare = m_level1 = m_level2 = 0; m_filter = {}; m_level2F.clear(); m_filterF.clear();
        }
        // The float path: the modulator and carrier oscillators run as the original's integer phases (the carrier feeds back through the sine table); the
        // tremolo oscillator phase is an integer, its depth, the drive level and the product are float, then the high-pass.
        void renderFloat(const int32_t* sine, Block& out)
        {
            const auto& c = m_controls.y;
            using namespace efm::flt;
            Row carrier, tremolo, level, mix;
            for(size_t i = 0; i < blockLength; ++i)
            {
                efm::Acc sum = efm::maskHigh(m_modulatorPhase + m_modulatorFeedback, efm::sineMask);
                const uint32_t modulatorAt = uint32_t(efm::highWord(sum)) & efm::sineMask;
                sum = sum - m_modulatorFeedback + efm::shiftRight(efm::product(c[1], c[3]), 5);
                const int32_t modulatorWord = sine[modulatorAt];
                m_modulatorPhase = efm::storedPhase(sum);
                m_modulatorFeedback = efm::storedPhase(efm::shiftRight(efm::product(c[6], modulatorWord), 8));
                const int32_t modulated = efm::highWord(efm::productRounded(m_level1, modulatorWord));
                m_level1 = efm::highWord(efm::product(c[5], m_level1));
                const int32_t depth = efm::highWord(efm::productRounded(modulated, c[1]));
                const efm::Acc increment = efm::shiftRight(efm::shiftLeft(efm::product(depth, c[4]), 3) + efm::atHigh(c[1]), 8);
                sum = efm::maskHigh(m_carrierPhase + m_carrierFeedback, efm::sineMask);
                const uint32_t carrierAt = uint32_t(efm::highWord(sum)) & efm::sineMask;
                sum = sum - m_carrierFeedback + increment;
                const int32_t carrierWord = sine[carrierAt];
                m_carrierPhase = efm::storedPhase(sum);
                m_carrierFeedback = efm::storedPhase(efm::shiftRight(efm::product(c[7], carrierWord), 8));
                carrier[i] = w(carrierWord);
                tremolo[i] = w(sine[efm::sineIndex(m_tremoloPhase)]);
                m_tremoloPhase = efm::storedPhase(efm::maskHigh(m_tremoloPhase + efm::shiftRight(efm::atHigh(c[11]), 8), efm::sineMask));
            }
            m_level2F.fill(level, c[2]);
            const float unsignedGain = float(uint32_t(c[12]) & 0xffffffu) * wordScale, depthGain = w(c[9]), offset = w(c[10]);
            for(size_t i = 0; i < blockLength; ++i)
                mix[i] = mdvoice::sat(depthGain * tremolo[i] + offset) * mdvoice::sat(level[i] * unsignedGain) * carrier[i];
            m_filterF.run(mix.data(), out.data(), c[8]);
            if(kOutputLevel != 1.0f) for(auto& v : out) v *= kOutputLevel;
        }
        void render(const int32_t* sine, WordBlock& out)
        {
            const auto& c = m_controls.y;
            WordBlock mix{};
            for(size_t i = 0; i < blockLength; ++i)
            {
                // modulator oscillator with feedback c6, amplitude env1
                efm::Acc sum = efm::maskHigh(m_modulatorPhase + m_modulatorFeedback, efm::sineMask);
                const uint32_t modulatorAt = uint32_t(efm::highWord(sum)) & efm::sineMask;
                sum = sum - m_modulatorFeedback + efm::shiftRight(efm::product(c[1], c[3]), 5);
                const int32_t modulatorWord = sine[modulatorAt];
                m_modulatorPhase = efm::storedPhase(sum);
                m_modulatorFeedback = efm::storedPhase(efm::shiftRight(efm::product(c[6], modulatorWord), 8));
                const int32_t modulated = efm::highWord(efm::productRounded(m_level1, modulatorWord));
                m_level1 = efm::highWord(efm::product(c[5], m_level1));
                // carrier with feedback c7
                const int32_t depth = efm::highWord(efm::productRounded(modulated, c[1]));
                const efm::Acc increment = efm::shiftRight(efm::shiftLeft(efm::product(depth, c[4]), 3) + efm::atHigh(c[1]), 8);
                sum = efm::maskHigh(m_carrierPhase + m_carrierFeedback, efm::sineMask);
                const uint32_t carrierAt = uint32_t(efm::highWord(sum)) & efm::sineMask;
                sum = sum - m_carrierFeedback + increment;
                const int32_t carrierWord = sine[carrierAt];
                m_carrierPhase = efm::storedPhase(sum);
                m_carrierFeedback = efm::storedPhase(efm::shiftRight(efm::product(c[7], carrierWord), 8));
                // amplitude: 2*env2 saturating through the unsigned gain word, then env2 decays
                const int32_t drive = efm::limitWord(efm::productUnsigned(m_level2, c[12]));
                const int32_t car = efm::highWord(efm::productRounded(drive, carrierWord));
                m_level2 = efm::highWord(efm::product(c[2], m_level2));
                // free-running tremolo oscillator around the offset ya
                const int32_t tremoloWord = sine[efm::sineIndex(m_tremoloPhase)];
                m_tremoloPhase = efm::storedPhase(efm::maskHigh(m_tremoloPhase + efm::shiftRight(efm::atHigh(c[11]), 8), efm::sineMask));
                const int32_t tremolo = efm::limitWord(efm::productRounded(c[9], tremoloWord) + efm::atHigh(c[10]));
                mix[i] = efm::highWord(efm::productRounded(tremolo, car));
            }
            const int32_t coefficient = efm::HighPass::coefficient(c[8]);
            for(size_t i = 0; i < blockLength; ++i) out[i] = m_filter.step(mix[i], c[8], coefficient, true);
        }
        void exportState(Record& r) const
        {
            efm::putPhase(r, 13, m_modulatorPhase); efm::putPhase(r, 15, m_carrierPhase); efm::putPhase(r, 17, m_tremoloPhase);
            r[19] = m_spare; r[20] = m_level1; r[21] = m_level2;
            efm::putPhase(r, 22, m_modulatorFeedback); efm::putPhase(r, 24, m_carrierFeedback);
            r[26] = m_filter.state; r[27] = m_filter.previous;
        }
        bool importState(const Record& r)
        {
            m_modulatorPhase = efm::getPhase(r, 13); m_carrierPhase = efm::getPhase(r, 15); m_tremoloPhase = efm::getPhase(r, 17);
            m_spare = r[19]; m_level1 = r[20]; m_level2 = r[21];
            m_modulatorFeedback = efm::getPhase(r, 22); m_carrierFeedback = efm::getPhase(r, 24);
            m_filter.state = r[26]; m_filter.previous = r[27];
            return true;
        }
        efm::Acc m_modulatorPhase = 0, m_carrierPhase = 0, m_tremoloPhase = 0, m_modulatorFeedback = 0, m_carrierFeedback = 0;
        int32_t m_spare = 0, m_level1 = 0, m_level2 = 0;
        efm::HighPass m_filter;
        efm::flt::Level m_level2F;
        efm::flt::HighPassF m_filterF;
    };

    // ------------------------------------------------------------------------------------------------------------
    // EFM-CY (id 39): four circular sine-table readers at different strides, four feedback phase-modulated oscillators
    // driven by them, an exponential envelope and two cascaded high-passes.
    // Controls y1..y4 oscillator phase steps, y5 envelope decay, y6..y9 reader strides, ya reader gain, yb reader-gain
    // decay, yc oscillator feedback, yd high-pass pole, ye unsigned envelope gain word.
    class EfmCyCandidate : public EfmMachine<EfmCyCandidate>
    {
    public:
        static constexpr EfmKind kind = EfmKind::Cy;
        static constexpr size_t controlCount = 14, recordWords = 0x20;
        static constexpr bool hasFloat = true;
        static constexpr float kOutputLevel = 1.0f;
        void init() { m_envelope = 0; m_envelopeF.clear(); }
        void trigger()
        {
            m_readerPosition = {};
            m_oscillatorPhase = {};
            m_feedback = {};
            m_filters = {};
            m_readerGain = 0x7fffff;
            m_envelope = efm::limitWord(efm::atHigh(0x50c335) + efm::atHigh(m_envelope));
            m_envelopeF.add(0x50c335); m_filtersF = {};
        }

    private:
        friend class EfmMachine<EfmCyCandidate>;
        void resetState()
        {
            m_readerPosition = {}; m_oscillatorPhase = {}; m_feedback = {}; m_filters = {};
            m_readerGain = m_envelope = 0;
            m_envelopeF.clear(); m_filtersF = {};
        }
        // The float path: the readers, the reader gain and the four feedback oscillators are the original's integer words (the oscillator phases ride on
        // them and feed back through the sine table), the four oscillators run interleaved (independent serial chains: the table loads overlap); the
        // average, the envelope gain and the two high-passes are float.
        void renderFloat(const int32_t* sine, Block& out)
        {
            const auto& c = m_controls.y;
            using namespace efm::flt;
            std::array<std::array<int32_t, blockLength>, 4> stream{};
            for(size_t i = 0; i < blockLength; ++i)
                for(size_t r = 0; r < 4; ++r)
                {
                    const int32_t word = sine[m_readerPosition[r]];
                    m_readerPosition[r] = (m_readerPosition[r] + uint32_t(c[6 + r])) & efm::sineMask;
                    stream[r][i] = efm::highWord(efm::productRounded(c[10], word));
                }
            {
                int32_t gain = m_readerGain;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    for(size_t r = 0; r < 4; ++r) stream[r][i] = efm::highWord(efm::productRounded(gain, stream[r][i]));
                    gain = efm::highWord(efm::product(c[11], gain));
                }
                m_readerGain = gain;
            }
            efm::Acc phase[4], feedback[4];
            for(size_t r = 0; r < 4; ++r) { phase[r] = efm::atHigh(m_oscillatorPhase[r]); feedback[r] = efm::atHigh(m_feedback[r]); }
            const efm::Acc step[4] = {efm::atHigh(c[1]), efm::atHigh(c[2]), efm::atHigh(c[3]), efm::atHigh(c[4])};
            const int32_t feedbackGain = c[12];
            Row average;
            for(size_t i = 0; i < blockLength; ++i)
            {
                int32_t total = 0;
                for(size_t r = 0; r < 4; ++r)
                {
                    feedback[r] += efm::atHigh(stream[r][i]);
                    phase[r] = efm::maskHigh(phase[r] + feedback[r], efm::sineMask);
                    const uint32_t at = uint32_t(efm::highWord(phase[r])) & efm::sineMask;
                    phase[r] = phase[r] - feedback[r] + step[r];
                    const int32_t word = sine[at];
                    total += word;
                    feedback[r] = efm::productRounded(word, feedbackGain);
                }
                average[i] = float(total) * (0.25f * wordScale);
            }
            for(size_t r = 0; r < 4; ++r) { m_oscillatorPhase[r] = efm::highWord(phase[r]); m_feedback[r] = efm::highWord(feedback[r]); }
            Row level, shaped, mid;
            m_envelopeF.fill(level, c[5]);
            const float drive = 2.0f * float(uint32_t(c[14]) & 0xffffffu) * wordScale;
            for(size_t i = 0; i < blockLength; ++i) shaped[i] = mdvoice::sat(level[i] * drive) * average[i];
            m_filtersF[0].run(shaped.data(), mid.data(), c[13]);
            m_filtersF[1].run(mid.data(), out.data(), c[13]);
            if(kOutputLevel != 1.0f) for(auto& v : out) v *= kOutputLevel;
        }
        void render(const int32_t* sine, WordBlock& out)
        {
            const auto& c = m_controls.y;
            std::array<WordBlock, 4> stream{};
            for(size_t i = 0; i < blockLength; ++i)
                for(size_t r = 0; r < 4; ++r)
                {
                    const int32_t word = sine[m_readerPosition[r]];
                    m_readerPosition[r] = (m_readerPosition[r] + uint32_t(c[6 + r])) & efm::sineMask;
                    stream[r][i] = efm::highWord(efm::productRounded(c[10], word));
                }
            // the decaying reader gain applies to all four streams, one step per sample
            {
                int32_t gain = m_readerGain;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    for(size_t r = 0; r < 4; ++r) stream[r][i] = efm::highWord(efm::productRounded(gain, stream[r][i]));
                    gain = efm::highWord(efm::product(c[11], gain));
                }
                m_readerGain = gain;
            }
            // four feedback phase-modulated oscillators, each over one stream: the accumulated sum carries its low bits
            // across the block, only the high words are stored
            for(size_t r = 0; r < 4; ++r)
            {
                efm::Acc phase = efm::atHigh(m_oscillatorPhase[r]), feedback = efm::atHigh(m_feedback[r]);
                for(size_t i = 0; i < blockLength; ++i)
                {
                    feedback += efm::atHigh(stream[r][i]);
                    phase = efm::maskHigh(phase + feedback, efm::sineMask);
                    const uint32_t at = uint32_t(efm::highWord(phase)) & efm::sineMask;
                    phase = phase - feedback + efm::atHigh(c[1 + r]);
                    const int32_t word = sine[at];
                    stream[r][i] = word;
                    feedback = efm::productRounded(word, c[12]);
                }
                m_oscillatorPhase[r] = efm::highWord(phase);
                m_feedback[r] = efm::highWord(feedback);
            }
            // envelope: the average of the four oscillators scaled by the exponential level (unsigned gain word)
            WordBlock shaped{};
            {
                int32_t level = m_envelope;
                for(size_t i = 0; i < blockLength; ++i)
                {
                    const int32_t average = efm::limitWord(efm::shiftRight(efm::atHigh(stream[0][i]) + efm::atHigh(stream[1][i]) +
                                                                          efm::atHigh(stream[2][i]) + efm::atHigh(stream[3][i]), 2));
                    const int32_t gain = efm::limitWord(efm::shiftLeft(efm::productUnsigned(level, c[14]), 1));
                    level = efm::highWord(efm::product(c[5], level));
                    shaped[i] = efm::highWord(efm::productRounded(gain, average));
                }
                m_envelope = level;
            }
            const int32_t coefficient = efm::HighPass::coefficient(c[13]);
            for(size_t i = 0; i < blockLength; ++i)
                out[i] = m_filters[1].step(m_filters[0].step(shaped[i], c[13], coefficient, true), c[13], coefficient, true);
            // the cascade runs stage by stage over the whole block in the original; the stages are independent, so
            // sample-wise interleaving gives the same words
        }
        void exportState(Record& r) const
        {
            r[15] = int32_t(efm::sineBase | m_readerPosition[0]); r[16] = m_oscillatorPhase[0];
            r[17] = int32_t(efm::sineBase | m_readerPosition[1]); r[18] = m_oscillatorPhase[1];
            r[19] = int32_t(efm::sineBase | m_readerPosition[2]); r[20] = m_oscillatorPhase[2];
            r[21] = int32_t(efm::sineBase | m_readerPosition[3]); r[22] = m_oscillatorPhase[3];
            r[23] = m_readerGain; r[24] = m_envelope;
            for(size_t k = 0; k < 4; ++k) r[25 + k] = m_feedback[k];
            r[29] = m_filters[0].state; r[30] = m_filters[0].previous; r[31] = m_filters[1].state; r[32] = m_filters[1].previous;
        }
        bool importState(const Record& r)
        {
            for(size_t k = 0; k < 4; ++k)
            {
                // the reader address word holds the table base plus the position; only the position matters
                m_readerPosition[k] = uint32_t(r[15 + 2 * k]) & efm::sineMask;
                m_oscillatorPhase[k] = r[16 + 2 * k];
                m_feedback[k] = r[25 + k];
            }
            m_readerGain = r[23]; m_envelope = r[24];
            m_filters[0].state = r[29]; m_filters[0].previous = r[30]; m_filters[1].state = r[31]; m_filters[1].previous = r[32];
            return true;
        }
        std::array<uint32_t, 4> m_readerPosition{};
        std::array<int32_t, 4> m_oscillatorPhase{}, m_feedback{};
        std::array<efm::HighPass, 2> m_filters{};
        int32_t m_readerGain = 0, m_envelope = 0;
        efm::flt::Level m_envelopeF;
        std::array<efm::flt::HighPassF, 2> m_filtersF{};
    };

    // ------------------------------------------------------------------------------------------------------------
    // One voice that can run any EFM machine: the engine keeps one per track and per pool voice. Only the machine named
    // in each call is touched; the others keep their (stale) state, which is how the original's per-track record behaves
    // when the machine changes back and forth.
    class EfmVoice
    {
    public:
        static constexpr size_t blockLength = 32;
        using Tables = EfmTables;
        using Block = std::array<float, blockLength>;
        using WordBlock = std::array<int32_t, blockLength>;

        bool prepare(const double sampleRate)
        {
            return m_bd.prepare(sampleRate) && m_sd.prepare(sampleRate) && m_xt.prepare(sampleRate) && m_cp.prepare(sampleRate) &&
                   m_rs.prepare(sampleRate) && m_cb.prepare(sampleRate) && m_hh.prepare(sampleRate) && m_cy.prepare(sampleRate);
        }
        [[nodiscard]] bool prepared() const { return m_bd.prepared(); }
        void setVoicePath(const mdvoice::VoicePath path)
        {
            m_bd.setVoicePath(path); m_sd.setVoicePath(path); m_xt.setVoicePath(path); m_cp.setVoicePath(path);
            m_rs.setVoicePath(path); m_cb.setVoicePath(path); m_hh.setVoicePath(path); m_cy.setVoicePath(path);
        }
        bool setControls(const EfmKind kind, const EfmControls& controls)
        {
            switch(kind)
            {
            case EfmKind::Bd: return m_bd.setControls(controls);
            case EfmKind::Sd: return m_sd.setControls(controls);
            case EfmKind::Xt: return m_xt.setControls(controls);
            case EfmKind::Cp: return m_cp.setControls(controls);
            case EfmKind::Rs: return m_rs.setControls(controls);
            case EfmKind::Cb: return m_cb.setControls(controls);
            case EfmKind::Hh: return m_hh.setControls(controls);
            case EfmKind::Cy: return m_cy.setControls(controls);
            }
            return false;
        }
        void init(const EfmKind kind)
        {
            switch(kind)
            {
            case EfmKind::Bd: m_bd.init(); break;
            case EfmKind::Sd: m_sd.init(); break;
            case EfmKind::Xt: m_xt.init(); break;
            case EfmKind::Cp: m_cp.init(); break;
            case EfmKind::Rs: m_rs.init(); break;
            case EfmKind::Cb: m_cb.init(); break;
            case EfmKind::Hh: m_hh.init(); break;
            case EfmKind::Cy: m_cy.init(); break;
            }
        }
        void trigger(const EfmKind kind)
        {
            switch(kind)
            {
            case EfmKind::Bd: m_bd.trigger(); break;
            case EfmKind::Sd: m_sd.trigger(); break;
            case EfmKind::Xt: m_xt.trigger(); break;
            case EfmKind::Cp: m_cp.trigger(); break;
            case EfmKind::Rs: m_rs.trigger(); break;
            case EfmKind::Cb: m_cb.trigger(); break;
            case EfmKind::Hh: m_hh.trigger(); break;
            case EfmKind::Cy: m_cy.trigger(); break;
            }
        }
        bool processBlock(const EfmKind kind, const Tables& tables, Block& out)
        {
            switch(kind)
            {
            case EfmKind::Bd: return m_bd.processBlock(tables, out);
            case EfmKind::Sd: return m_sd.processBlock(tables, out);
            case EfmKind::Xt: return m_xt.processBlock(tables, out);
            case EfmKind::Cp: return m_cp.processBlock(tables, out);
            case EfmKind::Rs: return m_rs.processBlock(tables, out);
            case EfmKind::Cb: return m_cb.processBlock(tables, out);
            case EfmKind::Hh: return m_hh.processBlock(tables, out);
            case EfmKind::Cy: return m_cy.processBlock(tables, out);
            }
            return false;
        }

    private:
        EfmBdCandidate m_bd;
        EfmSdCandidate m_sd;
        EfmXtCandidate m_xt;
        EfmCpCandidate m_cp;
        EfmRsCandidate m_rs;
        EfmCbCandidate m_cb;
        EfmHhCandidate m_hh;
        EfmCyCandidate m_cy;
    };
}
