#pragma once

// The playable Monomachine machines of the plug-in's MM tracks (tracks 17..32): the product adapter around the recovered voices.
//
// Machines (C ABI id = engine machine id, OS 1.32B descriptor index in brackets), all with exact voices (docs/MACHINES.md (Monomachine machines on the MM tracks)):
//   64 GND-GND [0] silence, 65 GND-SIN [1], 66 GND-NOIS [2], 67 SID-6581 [3], 68 SWAVE-SAW [4], 69 SWAVE-PULS [5], 70 SWAVE-ENS [14], 75 FM+-STAT [8], 76 FM+-PAR [9], 77 FM+-DYN [10], 78 VO-6 [11], 71 DPRO-WAVE [6], 72 DPRO-BBOX [7], 73 DPRO-DDRW [32], 74 DPRO-DENS [33].
//
// What is exact and what is not. Each machine voice is checked against the original routine (oracle gates, docs/MACHINES.md (GND-GND / GND-SIN / GND-NOIS (Monomachine) DSP review),
// docs/MACHINES.md (FM+ machines (Monomachine) DSP review), docs/MACHINES.md (Machine status map)). The chain behind it (MmTrackChain, docs/MACHINES.md (Monomachine track chain and effects (OS 1.32b))) is exact stage by stage against the original DSP
// program: envelopes, cutoff indices, EQ, oversampled filters, distortion, resampler, gain and pan ramp, sample-rate reduction, delay
// (MmTrackChain::exact() is true; the stages' domains and what is still open are in MM-CHAIN.md and MM-EQ-FILTER-REVIEW.md). What is not
// recovered: the CPU side that turns knobs into the chain's words (the note-to-pitch law, calibrated off-line on GND-SIN so that C4 sounds at
// 261.6 Hz with TUNE at its centre, and the fixed chain words below are FNA choices) and the multi-envelope wiring.
//
// Interface: like every machine, a track voice renders 32 mono frames per call. They are two MM blocks of 16 frames; each block goes
// machine -> MmTrackChain -> left/right words, and the pair is summed to mono (the engine's track chain and mixer follow).

#include "fnaMmBus.h"
#include "fnaMmChain.h"
#include "fnaMmControl.h"
#include "fnaMmMachines.h"
#include "fnaSourceNoise.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fna
{
    // The tables of the Monomachine machines, built once off the audio thread and read by every voice.
    class MmSharedTables
    {
    public:
        void prepare(const TableSource requested = TableSource::Original)
        {
            if(m_ready) return;
            const TableSource source = effectiveTableSource(requested);   // the independent variant answers a request for the original tables with the alternatives
            m_source = source;
            m_sine.prepare();
            m_fm.prepare(source);
            m_pitch = std::make_unique<mm::PitchStage>(source);
            m_swave = std::make_unique<mm::SwaveRom>(m_sine.data(), source);
            (void)mm::sharedSineTable();   // the pan's sine: generated here, not in the audio callback
            m_romSet = &MmRomSet::get(source);
            // the FX machines read their ROM words (filter curves, delay curves, the reverb block) from the same source as the chain
            m_fxRom = mm::FxRomReader{};
            m_fxRom.filter = m_romSet->filter; m_fxRom.filterWords = m_romSet->filterWords; m_fxRom.delay = m_romSet->delay; m_fxRom.reverb = m_romSet->reverb; m_fxRom.reverbWords = m_romSet->reverbWords; m_fxRom.pitch = m_romSet->pitch; m_fxRom.pitchWords = m_romSet->pitchWords;
            m_context.fx.rom = &m_fxRom; m_context.fx.swave = m_swave.get();
            m_noiseTaps = mm::GndNois::taps(source);
            m_context.noiseTaps = &m_noiseTaps;
            m_context.sine = &m_sine;
            m_context.pitch = m_pitch.get();
            m_context.swave = m_swave.get();
            m_vo6 = std::make_unique<mm::Vo6Rom>(*m_swave, source);
            m_context.vo6 = m_vo6.get();
            m_context.fm = m_fm.view();
            m_context.fx.sine = m_sine.data();   // the FX machines' modulation sine (the 8192-word Monomachine sine)
            m_sidWave = std::make_unique<mm::SidWaveTable>(effectiveTableSource(source));
            m_sidFilter = std::make_unique<mm::SidFilterTable>(effectiveTableSource(source));
            m_context.sid = {&m_pitch->incrementTable(), m_sidWave.get(), m_sidFilter.get()};
            const mm::DproSet& dpro = *m_romSet->dpro;   // the DPRO tables ride on the same switch as the chain's (MmRomSet)
            m_context.dpro = {&m_pitch->incrementTable(), &dpro.audio, &dpro.filter, &dpro.waves, &dpro.kernel, &dpro.rows, &dpro.recip, m_swave.get()};
            if(m_waves) m_context.dpro.waves = m_waves.get();
            m_ready = true;
        }
        [[nodiscard]] bool ready() const { return m_ready; }
        [[nodiscard]] const mm::VoiceContext& context() const { return m_context; }
        [[nodiscard]] const mm::SineTable& sine() const { return m_sine; }
        // The track chain's lookup tables (envelopes, delay ROM, filter ROM) for the source this set was prepared with.
        [[nodiscard]] const MmRomSet& romSet() const { return *m_romSet; }
        // A source change after prepare: rebuild every table from the new source (control thread).
        void setSource(const TableSource source) { if(m_ready) { m_ready = false; prepare(source); } }
        [[nodiscard]] const mm::FmTableSet& fm() const { return m_fm; }
        // A wave of the player's own in DPRO-DDRW's and DPRO-DENS's memory (DproWaveMemory::frameWords words; null: the set's own wave again). The first
        // one makes this object's own copy of the memory (it allocates); never while a voice renders.
        void setDproWave(const uint32_t wave, const int32_t* const words)
        {
            if(!m_ready || wave >= mm::DproWaveMemory::frames || (words == nullptr && !m_waves)) return;
            if(!m_waves) m_waves = std::make_unique<mm::DproWaveMemory>(m_romSet->dpro->waves);
            m_waves->setFrame(wave, words != nullptr ? words : m_romSet->dpro->waves.frameData(wave));
            m_context.dpro.waves = m_waves.get();
        }
        MmSharedTables() = default;
        // The context points into this object: a copy builds its own tables (the engine is copied or assigned off the audio thread).
        MmSharedTables(const MmSharedTables& other) { if(other.m_ready) prepare(other.m_source); }
        MmSharedTables& operator=(const MmSharedTables& other)
        {
            if(this != &other) { m_ready = false; if(other.m_ready) prepare(other.m_source); }
            return *this;
        }

    private:
        mm::SineTable m_sine;
        const MmRomSet* m_romSet = &MmRomSet::standard();
        mm::GndNois::Taps m_noiseTaps{};
        mm::FmTableSet m_fm;
        std::unique_ptr<mm::PitchStage> m_pitch;
        std::unique_ptr<mm::DproWaveMemory> m_waves;   // setDproWave
        std::unique_ptr<mm::SwaveRom> m_swave;
        std::unique_ptr<mm::Vo6Rom> m_vo6;
        std::unique_ptr<mm::SidWaveTable> m_sidWave;
        std::unique_ptr<mm::SidFilterTable> m_sidFilter;
        mm::VoiceContext m_context{};
        mm::FxRomReader m_fxRom;
        TableSource m_source = TableSource::Original;
        bool m_ready = false;
    };

    class MmMachineCandidate
    {
    public:
        enum class Kind : uint8_t { GndGnd, GndSin, GndNois, SwaveSaw, FmStat, FmPar, FmDyn, Sid, SwavePuls, SwaveEns, Vo6, DproWave, DproBbox, DproDdrw, DproDens,
                                    FxThru, FxReverb, FxChorus, FxDynamix, FxRingmod, FxPhaser, FxFlanger, RecPlay };   // RecPlay (mdmm): our own, fnaMmRec.h
        static constexpr size_t kindCount = 23;
        static constexpr size_t blockLength = 32;
        static constexpr size_t mmBlockFrames = 16;
        static constexpr size_t parameterCount = 8;
        static constexpr size_t maxWord = 16383;
        using Block = std::array<float, blockLength>;

        // The effective 14-bit words (nominal word = 128 * knob), one per machine parameter, like the other positional machines.
        // The page controls of the track (docs/MACHINES.md (MM CPU side of the track chain (review record))): AMP, FLT and EFX knobs 0..127 (index = the CPU word, Y(B+0..$17)), the three LFOs and nothing else;
        // the defaults are the FNA patch (see setUpControl).
        static constexpr std::array<uint8_t, mmcpu::pageWords> defaultPage = {0, 0, 88, 60, 64, 64, 64, 0,   0, 127, 0, 0, 0, 32, 64, 64,   64, 64, 0, 64, 64, 28, 0, 127};
        struct Raw
        {
            std::array<uint16_t, parameterCount> words{};
            std::array<uint8_t, mmcpu::pageWords> page = defaultPage;
            std::array<mmlfo::Params, 3> lfo{};
            std::array<uint8_t, 4> multi = MmMultiControl::defaults;   // the multi envelope ATK DEC SUS REL
            uint8_t portMode = 0;   // PORTAMENTO: 0 ALWAYS, 1 ONLY LEGATO (kit byte 0x2aa; docs/MACHINES.md (Monomachine note sequencer))
            // Routing (docs/MACHINES.md (Monomachine FX machines and the bus model (review record)), kit bytes 0x1c7..0x1d0): the output buses the track adds to (bit 0 AB, 1 CD, 2 EF) and, for an FX machine, its input
            // (0 NEIGHBOR, 1 INP A, 2 INP B, 3 INP A+B, 4 BUS AB, 5 BUS CD, 6 BUS EF, 7 none).
            uint8_t outputs = 1, input = 0;
            uint8_t legato = 7;     // the envelopes a note played over a held one fires again (kit LEGATO: bit 0 AMP, 1 FLT, 2 LFO)
            uint8_t keyTrack = 0;   // the filters that follow the note (kit KEY: bit 0 LPF, 1 HPF)
            std::array<MmTrackControl::Assign, 12> assign{};   // the kit's ASSIGN slots
            std::array<uint8_t, 4> joystick{};                 // where the joystick stands: right, left, up, down
            // Mod 4 of the one slot model (fnaMmControl.h ModConfig): the engine derives it from the track's extra slot 2 (fna::syncMmMod).
            std::array<MmTrackControl::ModConfig, MmTrackControl::modSlots> mod{};   // Mod 2, Mod 3, Mod 4 (the perfect generator, 2026-11-08: three typed slots)
            // Source noise (docs/MODULAR-CHAIN.md "Source noise"): added to the machine's words in front of the chain; amount 0 = off, the path skipped. Every machine that runs through this chain has it.
            SourceNoiseSettings noise{};
            // Every stage swappable (docs/MODULAR-CHAIN.md 11b): the Monomachine groups taken out of the fused chain, bits of MmTrackChain::Bypass (1 filter, 2 EQ, 4 colour,
            // 8 amp, 16 delay). 0 = the chain as recovered (the float path untouched, bit for bit).
            uint8_t chainBypass = 0;
            bool operator==(const Raw& o) const
            {
                if(words != o.words || page != o.page || multi != o.multi || portMode != o.portMode || outputs != o.outputs || input != o.input || mod != o.mod || noise != o.noise ||
                   legato != o.legato || keyTrack != o.keyTrack || assign != o.assign || joystick != o.joystick ||
                   chainBypass != o.chainBypass) return false;
                for(size_t i = 0; i < lfo.size(); ++i)
                    if(lfo[i].page != o.lfo[i].page || lfo[i].dest != o.lfo[i].dest || lfo[i].trig != o.lfo[i].trig || lfo[i].wave != o.lfo[i].wave || lfo[i].mult != o.lfo[i].mult ||
                       lfo[i].speed != o.lfo[i].speed || lfo[i].interlace != o.lfo[i].interlace || lfo[i].depth != o.lfo[i].depth) return false;
                return true;
            }
        };
        static bool validLfo(const mmlfo::Params& p)
        {
            return p.page <= mmlfo::Midi && p.dest <= 7 && p.trig <= mmlfo::Half && p.wave <= 10 && p.mult <= 6 && p.speed <= 127 && p.interlace <= 127 && p.depth <= 127;
        }

        // C ABI / engine machine id and the OS descriptor index of a kind.
        static constexpr uint32_t abiId(const Kind kind)
        {
            constexpr uint32_t ids[kindCount] = {64, 65, 66, 68, 75, 76, 77, 67, 69, 70, 78, 71, 72, 73, 74, 79, 80, 81, 82, 83, 84, 85, 86};
            return ids[size_t(kind)];
        }
        static constexpr int32_t descriptor(const Kind kind)
        {
            constexpr int32_t ids[kindCount] = {0, 1, 2, 4, 8, 9, 10, 3, 5, 14, 11, 6, 7, 32, 33, 12, 13, 15, 16, 17, 18, 19, 40};
            return ids[size_t(kind)];
        }
        static constexpr bool kindOfAbiId(const uint32_t id, Kind& kind)
        {
            for(size_t i = 0; i < kindCount; ++i) if(abiId(Kind(i)) == id) { kind = Kind(i); return true; }
            return false;
        }
        static constexpr bool isFx(const Kind kind) { return size_t(kind) >= size_t(Kind::FxThru) && kind != Kind::RecPlay; }
        static constexpr uint8_t noInput = 7;
        // The routing word the CPU writes to Y(B-3) (docs/MACHINES.md (Monomachine FX machines and the bus model (review record)), the dispatcher's bus stages): the output buses in bits 0..2; for an FX machine its input, as the
        // kit stores it, becomes bit 4 (the tap: the track before) with the audio-input copy bits 6 and 7, or bit 3 (insert) with the flag of the input bus (12, 13, 14).
        static constexpr uint32_t routingWord(const uint8_t outputs, const uint8_t input, const bool fx)
        {
            uint32_t w = uint32_t(outputs) & 7u;
            if(!fx) return w;
            if(input <= 3)
            {
                w |= mm::MmBus::fromTap;
                if(input == 1) w |= mm::MmBus::audioA; else if(input == 2) w |= mm::MmBus::audioB; else if(input == 3) w |= mm::MmBus::audioA | mm::MmBus::audioB;
            }
            else if(input <= 6) w |= mm::MmBus::insert | (mm::MmBus::flagAb << (input - 4));
            return w;
        }
        static constexpr const char* name(const Kind kind)
        {
            constexpr const char* names[kindCount] = {"GND-GND", "GND-SIN", "GND-NOIS", "SWAVE-SAW", "FM+-STAT", "FM+-PAR", "FM+-DYN", "SID-6581", "SWAVE-PULS", "SWAVE-ENS", "VO-6", "DPRO-WAVE", "DPRO-BBOX", "DPRO-DDRW", "DPRO-DENS",
                                                      "FX-THRU", "FX-REVERB", "FX-CHORUS", "FX-DYNAMIX", "FX-RINGMOD", "FX-PHASER", "FX-FLANGER", "REC-PLAY"};
            return names[size_t(kind)];
        }
        // The eight knob names as the firmware's own SYN page shows them after assigning each machine ("-" is a slot the machine does not use;
        // the eighth is TUNE on every machine but GND-GND).
        static constexpr std::array<const char*, parameterCount> knobNames(const Kind kind)
        {
            switch(kind)
            {
            case Kind::GndGnd: return {"-", "-", "-", "-", "-", "-", "-", "-"};
            case Kind::GndSin: return {"-", "-", "-", "-", "-", "-", "-", "TUNE"};
            case Kind::GndNois: return {"ST", "RED", "STON", "-", "-", "-", "-", "TUNE"};
            case Kind::SwaveSaw: return {"UNIL", "UNIW", "UNIX", "-", "SUBX", "SUB1", "SUB2", "TUNE"};
            case Kind::FmStat: return {"1FRQ", "1FIN", "1ENV", "1FB", "2FRQ", "2VOL", "TONE", "TUNE"};
            case Kind::FmPar: return {"1FRQ", "1ENV", "2FRQ", "2ENV", "3FRQ", "3ENV", "TONE", "TUNE"};
            case Kind::FmDyn: return {"1FRQ", "1FEN", "1VOL", "1VEN", "2FRQ", "2ENV", "2FB", "TUNE"};
            case Kind::Sid: return {"PW", "PWAD", "PWRS", "WAVE", "MOD", "MSRC", "MFRQ", "TUNE"};
            case Kind::SwavePuls: return {"UNIL", "UNIW", "SUB1", "SUB2", "PW", "PWAD", "PWRS", "TUNE"};
            case Kind::SwaveEns: return {"PCH2", "PCH3", "PCH4", "WAVE", "PW", "CHRL", "CHRW", "TUNE"};
            case Kind::Vo6: return {"VOC1", "VOC2", "V-SW", "VOIC", "CONS", "CLEN", "CVOL", "TUNE"};
            case Kind::DproWave: return {"WAVE", "WP", "WPM", "WPRS", "SYNC", "SFRQ", "P7", "TUNE"};
            case Kind::DproBbox: return {"PTCH", "STRT", "P3", "P4", "RTRG", "RTIM", "P7", "P8"};
            case Kind::DproDdrw: return {"WAV1", "MIX", "WAV2", "TIME", "BR1", "WID", "BR2", "TUNE"};
            case Kind::DproDens: return {"PCH2", "PCH3", "PCH4", "WAVE", "P5", "CHRL", "CHRW", "TUNE"};
            case Kind::FxThru: return {"-", "-", "-", "-", "-", "-", "-", "INP"};
            case Kind::FxReverb: return {"DEC", "DAMP", "GATE", "MIX", "HP", "LP", "-", "INP"};
            case Kind::FxChorus: return {"DEL", "DEP", "SPD", "MIX", "FB", "WID", "LP", "INP"};
            case Kind::FxDynamix: return {"ATK", "REL", "THRS", "MIX", "RAT", "GAIN", "RMS", "INP"};
            case Kind::FxRingmod: return {"WAVE", "EXT", "-", "MIX", "-", "-", "-", "INP"};
            case Kind::FxPhaser: return {"CNTR", "DEP", "SPD", "MIX", "FB", "WID", "-", "INP"};
            case Kind::FxFlanger: return {"DEL", "DEP", "SPD", "MIX", "FB", "WID", "-", "INP"};
            case Kind::RecPlay: return {"REC", "STRT", "RAND", "LOOP", "KEY", "REV", "-", "TUNE"};
            }
            return {};
        }
        // Defaults are FNA's: the mid position of every knob (a kit-loaded record), except where a machine sounds only with a knob open.
        static constexpr std::array<double, parameterCount> defaultKnobs(const Kind kind)
        {
            switch(kind)
            {
            case Kind::GndNois: return {64, 64, 0, 0, 0, 0, 0, 64};
            case Kind::RecPlay: return {0, 0, 32, 64, 127, 0, 0, 64};
            case Kind::SwaveSaw: return {100, 40, 64, 0, 32, 32, 32, 64};
            case Kind::FmStat: return {64, 64, 100, 20, 64, 40, 64, 64};
            case Kind::FmPar: return {64, 100, 64, 100, 64, 100, 64, 64};
            case Kind::FmDyn: return {64, 100, 100, 100, 64, 100, 20, 64};
            case Kind::Sid: return {0, 0, 96, 0, 0, 0, 64, 64};
            case Kind::SwavePuls: return {64, 24, 40, 0, 64, 20, 0, 64};
            case Kind::SwaveEns: return {124, 108, 93, 64, 64, 64, 100, 64};
            case Kind::DproWave: return {0, 0, 0, 96, 0, 0, 0, 64};
            case Kind::DproBbox: return {64, 0, 0, 0, 0, 0, 0, 0};
            case Kind::DproDdrw: return {0, 64, 0, 0, 0, 0, 0, 64};
            case Kind::DproDens: return {63, 63, 63, 0, 0, 0, 0, 64};
            // FX machines (the Editor's own defaults after assigning: the input at 100, MIX 64, the reverb's DEC 64 with the gate open, the low-pass wide open)
            case Kind::FxThru: return {0, 0, 0, 0, 0, 0, 0, 100};
            case Kind::FxReverb: return {64, 0, 127, 64, 0, 127, 0, 100};
            case Kind::FxChorus: return {0, 0, 0, 64, 0, 0, 127, 100};
            case Kind::FxDynamix: case Kind::FxRingmod: case Kind::FxPhaser: case Kind::FxFlanger: return {0, 0, 0, 64, 0, 0, 0, 100};
            case Kind::Vo6: return {64, 64, 96, 0, 22, 64, 64, 64};   // the machine's defaults with CONS 22 (phoneme 3): every knob is audible, a consonant at each note then the vowel
            default: return {64, 64, 64, 64, 64, 64, 64, 64};
            }
        }

        static bool validControls(const Raw& raw)
        {
            for(const auto word : raw.words) if(word > maxWord) return false;
            for(const auto knob : raw.page) if(knob > 127) return false;
            for(const auto knob : raw.multi) if(knob > 127) return false;
            if(raw.outputs > 7 || raw.input > noInput || !raw.noise.valid() || (raw.chainBypass & ~MmTrackChain::Bypass::All) != 0) return false;
            for(const auto& l : raw.lfo) if(!validLfo(l)) return false;
            return true;
        }
        static bool setWord(Raw& raw, const size_t index, const uint32_t word)
        {
            if(index >= parameterCount || word > maxWord) return false;
            raw.words[index] = uint16_t(word);
            return true;
        }
        static bool validKnob(const double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out)
        {
            Raw next = out;
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                next.words[i] = uint16_t(uint32_t(knobs[i]) * 128);
            }
            out = next;
            return true;
        }
        static Raw defaultControls(const Kind kind)
        {
            Raw raw;
            fromKnobs(defaultKnobs(kind), raw);
            return raw;
        }

        // The settled word of a rising knob (docs/MACHINES.md (MM CPU side of the track chain (review record)): the CPU's target is knob << 16 and the smoother settles 3 below it when rising);
        // used for the first block of a record built without a control clock (calibration).
        static constexpr int32_t knobWord(const uint32_t knob) { return knob == 0 ? 0 : int32_t((knob << 16) - 3); }

        // Calibration of the note law, off the audio thread. GND-SIN's table step per frame at a pitch word gives the sounding frequency.
        static double calibratedBaseHz(const mm::VoiceContext& ctx)
        {
            mm::Record r;
            setUpRecord(r, Kind::GndSin, defaultControls(Kind::GndSin));
            r.y(mm::rec::kPitch) = referencePitch;
            r.x(-0x20) = referencePitch; r.x(-0x21) = referencePitch; r.x(-0x22) = referencePitch;
            const auto stage = ctx.pitch->run(r, r.y(mm::rec::kTune));
            constexpr int32_t scale = 0x17c6f9;
            int64_t scaled = mm::mulSU(scale, mm::loWord(stage.increment));
            scaled = mm::wrap56((scaled >> 24) + mm::mulSS(scale, mm::hiWord(stage.increment)));
            const double entriesPerFrame = double(scaled) / 16777216.0;
            return entriesPerFrame * 44100.0 / 8192.0;
        }

        MmMachineCandidate() = default;

        bool prepare(const double sampleRate, const MmSharedTables& tables)
        {
            if(sampleRate != 44100.0 || !tables.ready()) return false;
            m_baseHz = calibratedBaseHz(tables.context());
            m_controls = defaultControls(m_kind);
            m_noise.prepare(sampleRate);
            m_prepared = m_baseHz > 1.0;
            if(m_prepared) init(m_kind);
            return m_prepared;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        [[nodiscard]] Kind kind() const { return m_kind; }
        [[nodiscard]] bool exactChain() const { return mmChainIsExact(); }
        static constexpr bool mmChainIsExact() { return MmTrackChain::exact(); }

        static constexpr int firstStateWord = 0x10;   // below it the record holds the pitch stage and the knobs
        // Machine change: the knobs and the pitch stage of the record fresh, the chain cold and killed (silent until the first note).
        void init(const Kind kind)
        {
            m_kind = kind;
            const mm::VoicePath path = m_voice.path;
            // The original's track slot is never cleared: the track keeps its pitch, and a state word the last machine left stays until the new machine's own
            // init or render writes it. SID-6581's oscillators start from such words, so tracks with one sound are apart from each other after another
            // kit; from equal phases they add up in step and are too loud (mdmm, demo pattern 57 against OS 1.32b).
            const mm::Record before = m_voice.rec;
            m_voice = mm::Voice{};
            m_voice.path = path;
            m_ensRing = mm::swave::EnsRing{};
            m_sharedPitch = m_neighbourPitch = 0;
            m_voice.cachedMachine = -1;   // forces the machine's init on the first trigger
            setUpRecord(m_voice.rec, kind, m_controls);
            m_chain.reset();
            m_idleAt = 0;
            setUpControl();
            m_sounding = false;
            m_voice.rec.y(mm::rec::kPitch) = m_pitchWord;
            for(const int o : {-0x20, -0x21, -0x22}) m_voice.rec.x(o) = m_pitchWord;
            for(int o = firstStateWord; o < mm::Record::first + mm::Record::count; ++o) { m_voice.rec.x(o) = before.x(o); m_voice.rec.y(o) = before.y(o); }
            m_fxIn.fill(0); m_fxRx.fill(0); m_fxRing.fill(0); m_stereo.fill(0); m_stereoLeft.fill(0.0f); m_stereoRight.fill(0.0f);
        }

        // Live controls (a knob moves) and the semitone offset of a pooled voice.
        bool setControls(const Raw& raw, const double pitchRatio = 1.0)
        {
            if(!m_prepared || !validControls(raw) || !(pitchRatio > 0.0) || !std::isfinite(pitchRatio)) return false;
            if(!(raw == m_controls))
            {
                for(size_t k = 0; k < parameterCount; ++k)
                    if(raw.words[k] != m_controls.words[k]) m_control.setKnob(mmcpu::pageWords + int(k), int(uint32_t(raw.words[k]) >> 7));
                for(size_t k = 0; k < raw.page.size(); ++k)
                    if(raw.page[k] != m_controls.page[k]) m_control.setKnob(int(k), raw.page[k]);
                for(size_t k = 0; k < raw.lfo.size(); ++k) m_control.setLfo(int(k), raw.lfo[k]);
                for(size_t k = 0; k < raw.mod.size(); ++k) m_control.setMod(k, raw.mod[k]);
                for(size_t k = 0; k < raw.multi.size(); ++k) m_multi.setKnob(int(k), raw.multi[k]);
            }
            m_controls = raw;
            applyKit();
            m_chain.setBypass(raw.chainBypass);
            m_noise.set(raw.noise);
            m_semitones = pitchRatio == 1.0 ? 0.0 : 12.0 * std::log2(pitchRatio);
            return true;
        }
        // The kit's switches and ASSIGN slots: no knobs, so nothing to smooth. The routing of the key word: mode bits 9 and 11 (docs/MACHINES.md (MM filter cutoff indices)).
        void applyKit()
        {
            for(size_t k = 0; k < m_controls.assign.size(); ++k) m_control.setAssign(int(k), m_controls.assign[k]);
            for(size_t k = 0; k < m_controls.joystick.size(); ++k) m_control.setSource(int(k), m_controls.joystick[k]);
            m_chain.words().modeWord = ((m_controls.keyTrack & 1) ? 0x200 : 0) | ((m_controls.keyTrack & 2) ? 0x800 : 0);
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }
        [[nodiscard]] double pitchRatio() const { return m_semitones == 0.0 ? 1.0 : std::exp2(m_semitones / 12.0); }   // the ratio the last setControls named
        // The words in `mask` (bit i = AMP, FLT, EFX word i; 24..31 = the SYN page) at the knobs of the current controls at once, no smoothing: what the
        // original does to the words a parameter lock changes at its trig (docs/MACHINES.md (Monomachine page locks)). The LFO parameters of a lock are not smoothed anyway.
        void settleWords(const uint32_t mask)
        {
            if(!m_prepared) return;
            for(int i = 0; i < mmcpu::pageWords; ++i)
                if((mask >> i) & 1u) m_control.settleKnob(i, m_controls.page[size_t(i)]);
            for(size_t k = 0; k < parameterCount && k < 8; ++k)
                if((mask >> (24 + k)) & 1u) m_control.settleKnob(mmcpu::pageWords + int(k), int(uint32_t(m_controls.words[k]) >> 7));
        }

        // The page controls of the track (docs/MACHINES.md (MM CPU side of the track chain (review record))): index 0..23 = AMP, FLT, EFX knobs 0..127, the LFOs and the tempo (BPM).
        void setPageKnob(const int index, const int knob) { if(index >= 0 && index < mmcpu::pageWords) m_control.setKnob(index, knob); }
        void setLfo(const int lfo, const mmlfo::Params& params) { if(lfo >= 0 && lfo < 3) m_control.setLfo(lfo, params); }
        void setAssign(const int slot, const MmTrackControl::Assign& a) { if(slot >= 0 && slot < MmTrackControl::assignSlots()) m_control.setAssign(slot, a); }
        void setJoystick(const int source, const int value) { if(source >= 0 && source < 4) m_control.setSource(source, value); }
        // A note on / off on the multi-trig channel (mailbox 1 / 2 of the multi envelope, whose level scales the track); normal play never sends one.
        void multiNote(const bool on) { m_multi.note(on); }
        [[nodiscard]] const MmMultiControl& multi() const { return m_multi; }
        void setTempo(const double bpm) { m_tempoWord = mmcpu::tempoWord(bpm); m_control.setTempo(m_tempoWord); }
        [[nodiscard]] const MmTrackControl& control() const { return m_control; }

        // A note (docs/MACHINES.md (Monomachine note sequencer)): the CPU writes the target pitch (Y(B+$29)), the filter envelope reset, the amplifier mailbox $81 and the velocity; the glide to the
        // target is the DSP's pitch stage, whose rate is the PORT knob. A voice that is not sounding starts at its target (the stage has long finished the glide); a
        // voice that is still sounding glides from where its pitch is (PORT 0 and 1 jump within one stage run). The machine triggers and the amplifier envelope restarts.
        // `velocity` is the MIDI velocity 0..127 (the VELOCITY source of the assign slots).
        // `legato`: the note arrives while another is held (a played key); a sequencer trig is never legato. PORTAMENTO ONLY LEGATO glides only then (recorded on OS 1.32b).
        // `mask`: the envelopes the note fires (bit 0 AMP, 1 FLT, 2 LFO), all for a trig; an arpeggiator's later notes may leave some running (docs/MACHINES.md (Monomachine arpeggiator and transposes)).
        void trigger(const int velocity = 100, const bool legato = true, const uint8_t mask = 7, const bool patternStart = false)
        {
            if(!m_prepared) return;
            if(m_multi.envelope().state == 2) m_multi.open();   // a released multi envelope opens at an ordinary trig (a multi-trig note sets it going again right after)
            m_pitchWord = pitchWordOf(m_semitones);
            mm::Record& r = m_voice.rec;
            const int32_t p = m_pitchWord;
            r.y(mm::rec::kPitch) = p;
            const bool glide = m_sounding && (m_controls.portMode == 0 || (legato && m_held));
            const bool held = m_held;
            m_held = true;
            if(!glide) { r.x(-0x21) = p; r.x(-0x22) = p; r.x(-0x20) = p; r.x(-0x1f) = 0; }
            // a whole note over a held key: the kit's LEGATO switches say what starts again
            const bool over = mask == 7 && legato && held;
            const uint8_t fire = over ? m_controls.legato : m_sounding ? mask : uint8_t(7);
            if(!m_sounding && !(fire & 1)) return;   // its envelope has ended and does not start again
            if(!m_sounding) warm();
            if(fire & 1)
            {
                r.y(mm::rec::kPending) = mm::sext24(uint32_t(r.y(mm::rec::kPending)) | 0x80u);
                m_chain.command(MmTrackChain::Command::NoteOn);
            }
            if(fire & 2) m_chain.requestFilterReset();
            if(!m_sounding)
            {
                m_control.settleAll();   // a voice starts with the track's words at their knobs
                m_chain.settleDelay(m_control.target(19), mmcpu::holdUnit(m_tempoWord), m_tempoWord);   // and its delay time at the knob's time (the original's boot state), not slewing up from zero
            }
            m_control.setSource(4, velocity);
            m_control.setSource(5, 60 + int(std::lround(m_semitones)));
            if(fire & 4) { m_control.trigger(); if(patternStart) m_control.patternStart(); }   // patternStart: this trig is in the first step of the sequencer's pattern
            m_sounding = true;
            m_quietFrames = m_fxQuietFrames = 0;
            m_noise.reseed(++m_noteCount + uint32_t(int32_t(std::lround(m_semitones * 16.0))) * 0x10001u);   // the voices of a chord draw different streams (fixed family, deterministic)
        }
        // A trig on a NOTE OFF step (recorded on OS 1.32b): the pitch word and the filter envelope reset are written and the amplifier releases; no attack.
        void releaseTrig()
        {
            m_held = false;
            if(!m_prepared || !m_sounding) return;
            m_pitchWord = pitchWordOf(m_semitones);
            m_voice.rec.y(mm::rec::kPitch) = m_pitchWord;
            m_chain.requestFilterReset();
            m_chain.command(MmTrackChain::Command::Release);
            m_control.noteOff();
        }
        // NOTE OFF: the amplifier mailbox word 2 (recorded on OS 1.32b, docs/MACHINES.md (Monomachine note sequencer)); the envelope runs its release stage from the current level.
        void noteOff()
        {
            m_held = false;
            if(m_prepared && m_sounding) { m_chain.command(MmTrackChain::Command::Release); m_control.noteOff(); }
        }
        // The voice is taken away, faded out by the engine (Engine::dropTrack): the next note starts from silence, with its whole attack.
        void cut()
        {
            if(!m_prepared) return;
            if(m_held) m_control.noteOff();
            m_held = m_sounding = false;
            m_chain.cut();
        }
        // The sequencer's pattern started: the Mod 4 MSEG with the restart mode Pattern restarts (a sounding voice; a trig in the first step carries it, see trigger).
        void patternStart() { if(m_prepared) m_control.patternStart(); }
        // FX machines (docs/MACHINES.md (Monomachine FX machines and the bus model (review record))): the track's delay memory (0x4000 words, owned by the engine) and, before each 32-frame block, the two 16-frame input blocks
        // the routing selects (`bus`, L/R interleaved words) and the audio-input words of the same frames (`rx`; FX-RINGMOD's external ring).
        static constexpr size_t fxRamWords = 0x4000;
        // The memory is set before every block (a copied engine must not keep a pointer into the original); the engine clears it when the machine starts: the delay
        // lines of the original hold stale words until they are written, the product starts clean.
        void setFxMemory(int32_t* ram) { m_fxRam = ram; }
        // The track voice's delay lines (the chain's S13 delay, EFX DTIM / DSND / DFB / DBAS / DWID): 2 x 16384 words the engine owns, set before every block. Without
        // them a delay send other than neutral is ignored (MmTrackChain::delayAvailable()). The engine clears the memory when the voice starts fresh.
        static constexpr size_t delayRamWords = 2 * MmDelay::lineWords;
        void setDelayMemory(int32_t* ram) { m_chain.setDelayMemory(ram); }
        void setFxInput(const int32_t* bus, const int32_t* rx)
        {
            for(size_t i = 0; i < m_fxIn.size(); ++i) { m_fxIn[i] = bus != nullptr ? bus[i] : 0; m_fxRx[i] = rx != nullptr ? rx[i] : 0; }
        }
        // The chain's stereo output of the last block (the bus contribution of the track): words, two 16-frame halves of L/R interleaved, and the same as floats.
        [[nodiscard]] const std::array<int32_t, 64>& stereoWords() const { return m_stereo; }
        // The total pitch of the last block, and that of the track before (0: there is none)
        [[nodiscard]] int32_t sharedPitch() const { return m_sharedPitch; }
        void setNeighbourPitch(const int32_t _pitch) { m_neighbourPitch = _pitch; }
        [[nodiscard]] const std::array<float, blockLength>& stereoLeft() const { return m_stereoLeft; }
        [[nodiscard]] const std::array<float, blockLength>& stereoRight() const { return m_stereoRight; }
        [[nodiscard]] bool sounding() const { return m_sounding; }
        [[nodiscard]] int32_t pitchWord() const { return m_pitchWord; }
        [[nodiscard]] const MmTrackChain& chain() const { return m_chain; }
        // The probe (tests and gates only): with it enabled, each block keeps the chain's stage probe and the machine's own words of both 16-frame halves.
        // Off in the product: the copies (about 1 KB per 16 frames) are not made.
        void setProbe(const bool enabled) { m_probeEnabled = enabled; m_chain.setProbe(enabled); }
        // The chain's audio path (the product renders Float; tests select Exact, the integer oracle, to compare). Set before the first block.
        void setChainPath(const MmTrackChain::AudioPath path) { m_chain.setAudioPath(path); }
        // The machine's audio path (the product renders the float voices, fnaMm*Float.h; tests select Exact, the integer oracle). Set before init().
        void setVoicePath(const mm::VoicePath path) { m_voice.path = path; }
        // The stage probe of each of the last call's two 16-frame chain blocks (the delay's input and words, for the tests). Needs setProbe(true).
        [[nodiscard]] const MmTrackChain::Probe& halfProbe(const size_t half) const { return m_halfProbe[half]; }
        // The machine's own 32 output words of each of the last call's two chain blocks (before the chain), for the tests. Needs setProbe(true).
        [[nodiscard]] const std::array<int32_t, 32>& halfMachine(const size_t half) const { return m_halfMachine[half]; }
        [[nodiscard]] const mm::Record& record() const { return m_voice.rec; }

        // An external source (docs/MACHINES.md, Mutable Instruments machines, MiMmSource): a Mutable or own voice that feeds the track chain instead of a Monomachine voice.
        // Used with Kind::GndGnd (a silent machine whose pitch stage, key tracking and mono flag still run): after each 16-frame machine render `render` overwrites the 32 words
        // (16 frames, each sample written twice, left/right interleaved) and the chain, envelopes, filters, EQ, gain and pan follow as for any Monomachine machine.
        struct ExternalSource
        {
            void (*render)(void* context, int32_t* words) = nullptr;
            void* context = nullptr;
        };

        // The control's time while the voice is silent (TASKS 17, 2026-11-08): `blocks` 16-frame chain blocks of the control clock (fnaMmControl.h), no voice and
        // no chain, so the LFOs and Mod 4 meet the next note at the phase they would have had if the clock had never stopped. The engine calls it once per
        // 32-frame block for a silent voice, resting track or not; only a control whose words move with time runs (runsWhileSilent), so an unmodulated
        // track renders as before. Bounded (two control passes a block), allocation-free.
        void idleControl(const int blocks)
        {
            if(!m_prepared || m_sounding || !m_control.runsWhileSilent()) return;
            for(int b = 0; b < blocks; ++b) m_control.beginBlock();
        }

        // The machine while its envelope is shut (mdmm, 2026-12-29). The original runs a machine whether or not its track sounds: the oscillators are somewhere
        // in their cycles when a note opens the envelope, those of an ensemble apart from each other, and a reverb has taken in the tracks before it. The
        // machine and its control run, an FX machine on the input setFxInput() gave; of the chain only the filter envelope does (a note's start runs the rest, see warm()). An FX machine whose input and output have been
        // silent for as long as the delay memory lasts stops, its control goes on.
        void idle(const MmSharedTables& tables)
        {
            if(!m_prepared || m_sounding || !tables.ready()) return;
            const bool fxMachine = isFx(m_kind);
            bool quiet = fxMachine && std::all_of(m_fxIn.begin(), m_fxIn.end(), [](const int32_t w) { return w == 0; });
            for(size_t half = 0; half < blockLength / mmBlockFrames; ++half)
            {
                m_control.beginBlock();
                if(quiet && m_fxQuietFrames >= fxRamWords) continue;
                applyControl();
                if(m_kind == Kind::Vo6) m_voice.rec.y(0xaf) = m_chain.ampEnvelope().level;
                std::array<int32_t, 32> machine{};
                mm::FxContext fx = fxMachine ? fxContext(tables, half) : tables.context().fx;
                neighbourPitch();
                m_sharedPitch = m_voice.renderBlock(tables.context(), machine.data(), fxMachine ? m_fxIn.data() + half * 32 : nullptr, fxMachine ? &fx : nullptr).sharedPitch;
                quiet = quiet && std::all_of(machine.begin(), machine.end(), [](const int32_t w) { return std::abs(w) < 16; });
                m_idled[m_idleAt++ % idledBlocks] = {machine, m_voice.rec.x(-0x1d), m_voice.rec.x(-0x27), (m_voice.rec.x(-0x19) & 1) != 0};
                m_chain.setRomSet(tables.romSet());
                m_chain.idle();
                if(m_chain.ringsLong()) warm();   // 23 ms are not enough: its filters run all the time
                if(m_voice.rec.x(-0x1c) == int32_t(mm::swave::EnsVoice::continuation))   // the ensemble's own LFO
                {
                    if(m_voice.path == mm::VoicePath::Float) { std::array<float, 16> left{}, right{}; ensembleStageFloat(this, left.data(), right.data(), 0, 0); }
                    else { std::array<int32_t, 32> lanes{}; ensembleStage(this, lanes, 0, 0); }
                }
            }
            m_fxQuietFrames = quiet ? std::min<uint32_t>(m_fxQuietFrames + uint32_t(blockLength), fxRamWords) : 0u;
        }

        // Renders the next 32 frames. Returns false when the voice is not prepared.
        bool processBlock(const MmSharedTables& tables, Block& out, const ExternalSource* external = nullptr)
        {
            if(!m_prepared || !tables.ready()) return false;
            if(!m_sounding)
            {
                out.fill(0.0f);
                m_stereo.fill(0); m_stereoLeft.fill(0.0f); m_stereoRight.fill(0.0f);
                return true;
            }
            // Live pitch: the note (and a pooled voice's transposition) follows the pitch word every block, the stage glides nothing.
            const int32_t live = pitchWordOf(m_semitones);
            if(live != m_pitchWord)
            {
                m_pitchWord = live;
                mm::Record& r = m_voice.rec;
                r.y(mm::rec::kPitch) = live; r.x(-0x21) = live; r.x(-0x22) = live; r.x(-0x20) = live; r.x(-0x1f) = 0;
            }
            double sum = 0.0;
            for(size_t half = 0; half < blockLength / mmBlockFrames; ++half)
            {
                std::array<int32_t, 32> machine{}, chained{};
                m_control.beginBlock();
                applyControl();
                m_chain.setMultiLevel(m_multi.step());
                // VO-6 reads the amplifier envelope level (Y(B+$d7)) the chain left at the end of the previous block (docs/MACHINES.md (VO-6 (Monomachine) machine DSP review))
                if(m_kind == Kind::Vo6) m_voice.rec.y(0xaf) = m_chain.ampEnvelope().level;
                const bool fxMachine = isFx(m_kind);
                mm::FxContext fx = fxMachine ? fxContext(tables, half) : tables.context().fx;
                neighbourPitch();
                const mm::Voice::Result stage = m_voice.renderBlock(tables.context(), machine.data(), fxMachine ? m_fxIn.data() + half * 32 : nullptr, fxMachine ? &fx : nullptr);
                m_sharedPitch = stage.sharedPitch;
                if(external != nullptr && external->render != nullptr) external->render(external->context, machine.data());
                if(m_noise.active() && !fxMachine) m_noise.addWords(machine.data(), mmBlockFrames);   // source noise: into the words in front of the chain (docs/MODULAR-CHAIN.md "Source noise")
                m_chain.words().machineScale = m_voice.rec.x(-0x1d);   // X(B+$b): the machine init's output scale
                m_chain.words().keyWord = m_voice.rec.x(-0x27);        // X(B+1): the pitch stage's total pitch (the key-tracking input of the cutoff)
                m_chain.words().mono = (m_voice.rec.x(-0x19) & 1) != 0;   // X(B+$f): set at every machine change by the dispatcher, cleared by a stereo machine's render (fnaMmBus.h)
                m_chain.setRomSet(tables.romSet());
                // the machine's own chain stage (the SWAVE-ENS and DPRO-DENS ensemble): the original runs it when the voice left its address in x(-0x1c)
                MmTrackChain::StageHook hook;
                if(m_voice.rec.x(-0x1c) == int32_t(mm::swave::EnsVoice::continuation))
                {
                    hook.run = &ensembleStage; hook.context = this;
                    if(m_voice.path == mm::VoicePath::Float) hook.runFloat = &ensembleStageFloat;   // the oracle voices keep the oracle stage
                }
                m_chain.render(machine.data(), chained.data(), hook.run != nullptr ? &hook : nullptr);
                if(m_probeEnabled) { m_halfProbe[half] = m_chain.probe(); m_halfMachine[half] = machine; }
                for(size_t frame = 0; frame < mmBlockFrames; ++frame)
                {
                    const float mono = float(chained[2 * frame] + chained[2 * frame + 1]) * (0.5f / 8388608.0f);
                    out[half * mmBlockFrames + frame] = mono;
                    m_stereo[half * 32 + 2 * frame] = chained[2 * frame]; m_stereo[half * 32 + 2 * frame + 1] = chained[2 * frame + 1];
                    m_stereoLeft[half * mmBlockFrames + frame] = float(chained[2 * frame]) * (1.0f / 8388608.0f);
                    m_stereoRight[half * mmBlockFrames + frame] = float(chained[2 * frame + 1]) * (1.0f / 8388608.0f);
                    sum += double(mono) * double(mono);
                }
            }
            // The voice is finished once the amplifier envelope has died away and the output has been silent for as long as the delay can stay silent between repeats
            // (nothing for a neutral send: the first silent block ends it; with a send, the time to the next repeat: the delay's time over its rate, plus a margin).
            m_quietFrames = sum < 1.0e-14 ? m_quietFrames + uint32_t(blockLength) : 0u;
            if(m_chain.ampEnvelope().level < 64 && m_quietFrames > 0 && m_quietFrames >= delayGapFrames()) { m_sounding = false; m_chain.emptyDelay(); }
            return true;
        }

        // The split chain of a Poly track (fnaMmChain.h, renderVoiceStages / renderTrackStages; docs/POLYPHONY-AUDIT-2026-10-31.md section 8). A voice renders
        // processVoiceBlock: its control, the (silent GND-GND) voice stage, the external source and the per-voice chain stages, leaving the gained words of
        // the two halves (17 per channel, word 0 = the previous half's last). The track renders processTrackBlock on the summed words of its voices: its own
        // control (the SRR and delay words, their LFOs), the sample-rate reduction and the delay; `voicesSounding` keeps the track chain alive while a voice
        // still plays. Both allocate nothing.
        struct VoiceWords { std::array<std::array<int32_t, 17>, 2> left{}, right{}; };
        bool processVoiceBlock(const MmSharedTables& tables, const ExternalSource* external, VoiceWords& out)
        {
            if(!m_prepared || !tables.ready()) return false;
            if(!m_sounding) { out = VoiceWords{}; return true; }
            livePitch();
            double sum = 0.0;
            for(size_t half = 0; half < blockLength / mmBlockFrames; ++half)
            {
                std::array<int32_t, 32> machine{};
                m_control.beginBlock();
                applyControl();
                m_chain.setMultiLevel(m_multi.step());
                neighbourPitch();
                const mm::Voice::Result stage = m_voice.renderBlock(tables.context(), machine.data(), nullptr, nullptr);
                m_sharedPitch = stage.sharedPitch;
                if(external != nullptr && external->render != nullptr) external->render(external->context, machine.data());
                if(m_noise.active()) m_noise.addWords(machine.data(), mmBlockFrames);   // Poly: each voice has its own noise in front of its own filter and envelope
                m_chain.words().machineScale = m_voice.rec.x(-0x1d);
                m_chain.words().keyWord = m_voice.rec.x(-0x27);
                m_chain.words().mono = (m_voice.rec.x(-0x19) & 1) != 0;
                m_chain.setRomSet(tables.romSet());
                m_chain.renderVoiceStages(machine.data(), out.left[half], out.right[half]);
                for(size_t k = 1; k < 17; ++k)
                {
                    const double l = double(out.left[half][k]) * (1.0 / 8388608.0), r = double(out.right[half][k]) * (1.0 / 8388608.0);
                    sum += l * l + r * r;
                }
            }
            // A voice has no delay of its own: once the amplifier envelope has died away and the gained words are silent, it is finished.
            m_quietFrames = sum < 1.0e-14 ? m_quietFrames + uint32_t(blockLength) : 0u;
            if(m_chain.ampEnvelope().level < 64 && m_quietFrames > 0) m_sounding = false;
            return true;
        }
        bool processTrackBlock(const MmSharedTables& tables, const VoiceWords& in, Block& out, const bool voicesSounding)
        {
            if(!m_prepared || !tables.ready()) return false;
            if(!m_sounding)
            {
                out.fill(0.0f);
                m_stereo.fill(0); m_stereoLeft.fill(0.0f); m_stereoRight.fill(0.0f);
                return true;
            }
            livePitch();
            double sum = 0.0;
            for(size_t half = 0; half < blockLength / mmBlockFrames; ++half)
            {
                std::array<int32_t, 32> chained{};
                m_control.beginBlock();
                applyControl();
                m_chain.setMultiLevel(m_multi.step());
                m_chain.setRomSet(tables.romSet());
                m_chain.renderTrackStages(in.left[half], in.right[half], chained.data());
                for(size_t frame = 0; frame < mmBlockFrames; ++frame)
                {
                    const float mono = float(chained[2 * frame] + chained[2 * frame + 1]) * (0.5f / 8388608.0f);
                    out[half * mmBlockFrames + frame] = mono;
                    m_stereo[half * 32 + 2 * frame] = chained[2 * frame]; m_stereo[half * 32 + 2 * frame + 1] = chained[2 * frame + 1];
                    m_stereoLeft[half * mmBlockFrames + frame] = float(chained[2 * frame]) * (1.0f / 8388608.0f);
                    m_stereoRight[half * mmBlockFrames + frame] = float(chained[2 * frame + 1]) * (1.0f / 8388608.0f);
                    sum += double(mono) * double(mono);
                }
            }
            m_quietFrames = (sum < 1.0e-14 && !voicesSounding) ? m_quietFrames + uint32_t(blockLength) : 0u;
            if(!voicesSounding && m_quietFrames > 0 && m_quietFrames >= delayGapFrames()) { m_sounding = false; m_chain.emptyDelay(); }
            return true;
        }

    private:
        // Live pitch: the note (and a pooled voice's transposition) follows the pitch word every block, the stage glides nothing.
        void livePitch()
        {
            const int32_t live = pitchWordOf(m_semitones);
            if(live != m_pitchWord)
            {
                m_pitchWord = live;
                mm::Record& r = m_voice.rec;
                r.y(mm::rec::kPitch) = live; r.x(-0x21) = live; r.x(-0x22) = live; r.x(-0x20) = live; r.x(-0x1f) = 0;
            }
        }
        // SID-6581 (MSRC PRCH) and DPRO-WAVE (SYNC) read the pitch of the track before (word -1); without one it is 0, as on the original.
        void neighbourPitch() { m_voice.rec.x(-1) = m_neighbourPitch; }
        // Frames of silence that the chain's delay can produce between two repeats: 0 without a send, once the lines are empty. A long time at a slow tempo is up
        // to 4 s (DTIM 127 at 30 BPM: the line at a rate below 0.1); a voice that ended before that lost every repeat. The repeats of a send that has gone back to
        // neutral (a lock, an LFO) ring on.
        [[nodiscard]] uint32_t delayGapFrames() const
        {
            if(!m_chain.delayAvailable()) return 0;
            const double rate = std::max(1.0 / 16.0, m_chain.delayRate());
            const auto gap = uint32_t(m_chain.delayTimeSamples() / rate + 512.0);
            return m_chain.probe().delayWords.send != MmTrackChain::neutralSend || m_chain.delayQuietFrames() < gap ? gap : 0u;
        }
        static constexpr int32_t referencePitch = 0x3000;   // calibration pitch word (6 octaves)
        // C4 (MIDI 60) is the sounding reference; the sequencer or a pooled voice moves it by semitones.
        static constexpr double referenceNoteHz = 261.6255653005986;

        // The CPU's note law (docs/MACHINES.md (MM CPU side of the track chain (review record))): pitch word = floor(note * 2048 / 12), the note counted from MIDI 60 = C4 plus the semitones of a pooled
        // voice (checked: the old calibration to 261.6 Hz gave the same word 0x2800 for C4).
        [[nodiscard]] int32_t pitchWordOf(const double semitones) const
        {
            const double word = std::floor((60.0 + semitones) * 2048.0 / 12.0 + 1.0e-9);
            return int32_t(std::clamp(word, 0.0, 22527.0));   // 0x57ff: below the stage's own 0x5800 limit
        }

        // SWAVE-ENS' ensemble stage, called by the chain between the sample-rate reduction and the delay (MmTrackChain::StageHook).
        static void ensembleStage(void* context, std::array<int32_t, 32>& lanes, const int32_t panSine, const int32_t panCosine)
        {
            auto* self = static_cast<MmMachineCandidate*>(context);
            mm::swave::EnsEnsemble::run(self->m_voice.rec, self->m_ensRing, lanes, panSine, panCosine);
        }

        static void ensembleStageFloat(void* context, float* left, float* right, const int32_t panSine, const int32_t panCosine)
        {
            auto* self = static_cast<MmMachineCandidate*>(context);
            mm::swave::EnsEnsemble::runFloat(self->m_voice.rec, self->m_ensRing, left, right, panSine, panCosine);
        }

        static void writeKnobs(mm::Record& r, const Raw& raw)
        {
            for(size_t k = 0; k < parameterCount; ++k) r.y(4 + int(k)) = knobWord(uint32_t(raw.words[k]) >> 7);
        }

        // The CPU words the pitch stage and the lifecycle need, at their neutral (no portamento, no pitch modulation) values.
        // What an FX machine reads besides its input: the track's delay memory and, for FX-RINGMOD, the external ring.
        mm::FxContext fxContext(const MmSharedTables& tables, const size_t half)
        {
            mm::FxContext fx = tables.context().fx;
            fx.ram = m_fxRam; fx.ramBase = 0x114000; fx.ramWords = m_fxRam != nullptr ? uint32_t(fxRamWords) : 0u; fx.inputAddress = 0x300;
            if(m_kind == Kind::FxRingmod)
            {
                // the external ring: the receive pointer stays inside the 64-word ring at $100 and this block's audio-input words are written where the machine reads them
                mm::Record& r = m_voice.rec;
                const uint32_t position = uint32_t(r.y(0x11)) & 63u;
                r.y(0x11) = int32_t(0x100u | position);
                for(size_t i = 0; i < 32; ++i) m_fxRing[(position + i) & 63u] = m_fxRx[half * 32 + i];
                fx.external = m_fxRing.data();
            }
            return fx;
        }

        static void setUpRecord(mm::Record& r, const Kind kind, const Raw& raw)
        {
            r.clear();
            r.y(mm::rec::kMachine) = descriptor(kind);
            r.y(mm::rec::kFlags) = int32_t(routingWord(raw.outputs, raw.input, isFx(kind)));
            r.y(mm::rec::kTuneModDepth) = 0x400000;   // 64 << 16: the modulation term cancels the stage's -0x5800 offset
            r.y(mm::rec::kPitchRate) = mmcpu::clampTempo(2880);   // Y(B+$2a): the tempo word, the glide's rate gain (the engine sets the live tempo)
            r.y(mm::rec::kPitch) = referencePitch;
            r.x(-0x20) = referencePitch; r.x(-0x21) = referencePitch; r.x(-0x22) = referencePitch;
            writeKnobs(r, raw);
        }

        // The control clock of the track (fnaMmControl.h): the page words start at the Monomachine's neutral kit, except the amplifier envelope and level,
        // which keep the FNA patch (instant attack, no hold, a long decay of about 4 s; volume 64 = the kit default, peaks 0.18..0.59 of full scale, 127 would clip) until the page controls reach the engine.
        void setUpControl()
        {
            m_control.reset();
            for(int i = 0; i < mmcpu::pageWords; ++i) m_control.settleKnob(i, m_controls.page[size_t(i)]);
            for(int l = 0; l < 3; ++l) m_control.setLfo(l, m_controls.lfo[size_t(l)]);
            for(size_t k = 0; k < m_controls.mod.size(); ++k) m_control.setMod(k, m_controls.mod[k]);
            for(size_t k = 0; k < parameterCount; ++k) m_control.settleKnob(mmcpu::pageWords + int(k), int(uint32_t(m_controls.words[k]) >> 7));
            m_control.settleKnob(mmcpu::wordLevel, 127);
            m_control.setTempo(m_tempoWord);
            applyKit();
            m_multi.reset();
            for(int k = 0; k < 4; ++k) m_multi.setKnob(k, m_controls.multi[size_t(k)]);
        }

        // The original's filters run on while a track is silent, so a note opens its envelope on a settled sound. Ours stood still since the last note: with
        // its memory and its values each note began with a false sound of some 15 ms. The blocks the machine played unheard just before the note go through
        // the filters now: the same sound, without the load of filters that nobody hears.
        void warm()
        {
            const auto count = std::min<uint32_t>(m_idleAt, idledBlocks);
            if(count == 0) return;
            applyControl();
            for(uint32_t k = m_idleAt - count; k != m_idleAt; ++k)
            {
                const auto& block = m_idled[k % idledBlocks];
                auto words = block.words;
                if(const auto at = k - (m_idleAt - count); m_idleAt > idledBlocks && at < idledFade)   // what came before is gone: not a start of its own
                    for(size_t i = 0; i < words.size(); ++i) words[i] = int32_t(int64_t(words[i]) * int64_t(at * words.size() + i) / int64_t(idledFade * words.size()));
                m_chain.words().machineScale = block.scale; m_chain.words().keyWord = block.key; m_chain.words().mono = block.mono;
                m_chain.warm(words.data());
            }
            m_idleAt = 0;
        }

        // The words of the control clock into the chain's CPU block and the record (once per 16-frame chain block).
        void applyControl()
        {
            auto& w = m_chain.words();
            const auto& c = m_control;
            w.ampAttack = c.word(0); w.ampHold = c.word(1); w.ampDecay = c.word(2); w.ampRelease = c.word(3); w.dist = c.word(4); w.volume = c.word(5);
            w.pan = c.word(6); w.portamento = c.word(7);
            w.fltBase = c.word(8); w.fltWidth = c.word(9); w.fltHpq = c.word(10); w.fltLpq = c.word(11); w.fltAttack = c.word(12); w.fltDecay = c.word(13);
            w.fltBaseOffset = c.word(14); w.fltWidthOffset = c.word(15);
            w.eqFrequency = c.word(16); w.eqGain = c.word(17); w.srr = c.word(18); w.delayTime = c.word(19); w.delaySend = c.word(20); w.delayFeedback = c.word(21);
            w.delayBase = c.word(22); w.delayWidth = c.word(23);
            w.trackLevel = c.word(mmcpu::wordLevel) == mmcpu::knobWord(127) ? 0x7fffff : c.word(mmcpu::wordLevel);
            w.tempo = m_tempoWord; w.holdUnit = mmcpu::holdUnit(m_tempoWord);
            mm::Record& r = m_voice.rec;
            for(int k = 0; k < int(parameterCount); ++k) r.y(4 + k) = c.word(mmcpu::pageWords + k);
            r.y(mm::rec::kPitchRate) = m_tempoWord;
            r.y(mm::rec::kRateA) = c.word(7);   // the portamento knob selects the glide rate
            r.y(mm::rec::kTuneModDepth) = c.word(mmcpu::wordPitchMod);
            r.y(mm::rec::kFlags) = int32_t(routingWord(m_controls.outputs, m_controls.input, isFx(m_kind)));   // the CPU's routing word (the pitch stage reads bits 3 and 4)
        }

        Kind m_kind = Kind::GndSin;
        Raw m_controls = defaultControls(Kind::GndSin);
        mm::Voice m_voice;
        mm::swave::EnsRing m_ensRing;
        MmTrackChain m_chain;
        // What the machine played unheard just before a note (idle(), warm()): 23 ms
        static constexpr uint32_t idledBlocks = 64, idledFade = 32;
        struct Idled { std::array<int32_t, 32> words; int32_t scale, key; bool mono; };
        std::array<Idled, idledBlocks> m_idled{};
        uint32_t m_idleAt = 0;
        std::array<MmTrackChain::Probe, 2> m_halfProbe{};
        std::array<std::array<int32_t, 32>, 2> m_halfMachine{};
        MmTrackControl m_control;
        MmMultiControl m_multi;
        int32_t m_tempoWord = 2880;
        double m_baseHz = 0.0;
        double m_semitones = 0.0;
        int32_t m_pitchWord = referencePitch;
        bool m_sounding = false;
        bool m_held = false;   // a key is down: the next note is legato
        bool m_prepared = false;
        bool m_probeEnabled = false;
        SourceNoise m_noise;   // the source noise of this chain (Raw::noise)
        uint32_t m_noteCount = 0;
        uint32_t m_fxQuietFrames = 0; // idle: frames without anything in or out
        uint32_t m_quietFrames = 0;   // consecutive silent frames of the output (the end of a voice with a delay)
        // FX machines: the delay memory (owned by the engine), the input blocks of the next 32 frames, the external ring and the last block's stereo output
        int32_t* m_fxRam = nullptr;
        std::array<int32_t, 64> m_fxIn{}, m_fxRx{}, m_fxRing{}, m_stereo{};
        std::array<float, blockLength> m_stereoLeft{}, m_stereoRight{};
        int32_t m_sharedPitch = 0, m_neighbourPitch = 0;
    };
}
