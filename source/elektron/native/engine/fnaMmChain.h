#pragma once

#include "fnaMmArith.h"
#include "fnaMmChainFloat.h"
#include "fnaMmCutoff.h"
#include "fnaMmDelay.h"
#include "fnaMmEnvelope.h"
#include "fnaMmFilter.h"
#include "fnaMmGainApply.h"
#include "fnaMmPan.h"
#include "fnaMmSrr.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace fna
{
    // One Monomachine track's post-oscillator chain (docs/MACHINES.md (Monomachine track chain and effects (OS 1.32b))). A machine voice renders one 16-frame block
    // (32 PCM24 words, left/right interleaved; a mono machine writes each sample twice) and hands it to render(); the chain
    // applies the track controls and returns the 32 words that are added to the track's output bus.
    //
    // Status (docs/MACHINES.md (Monomachine track chain and effects (OS 1.32b)) section 9, docs/MACHINES.md (MM EQ, oversampled filters, distortion and resampler (review record))): every stage of the DSP chain is recovered and exact against the
    // DSP56300 interpreter inside the domains stated there: the three envelopes, the cutoff indices, the EQ, the oversampled low-pass and
    // high-pass filters, the distortion and resampler (S4..S9), the gain and pan ramp, the sample-rate reduction and the delay (S12, S13).
    // The product renders `AudioPath::Float` (the default since 2026-10-31, owner decision "as long as it sounds the same"): the audio stages in our own float
    // maths (fnaMmChainFloat.h), the control step (envelopes, cutoff law, pan law) shared. `AudioPath::Exact` is the recovered integer transliteration, kept as
    // the test oracle only (fnaMmFloatTest, the stage gates); `AudioPath::Bypass` keeps the old plain multiply for A/B listening. The delay needs lines only
    // when its send is used: `prepare()`, or the engine's `setDelayMemory`.
    class MmTrackChain
    {
    public:
        static constexpr int blockFrames = 16, blockWords = 32;

        // The CPU block of the track (docs/MACHINES.md (Monomachine track chain and effects (OS 1.32b)) section 3): raw DSP words. The defaults are a neutral track: filters open, EQ flat,
        // no distortion, no sample-rate reduction, no delay send, full level.
        struct Words
        {
            int32_t ampAttack = 0, ampHold = 0, ampDecay = 0, ampRelease = 0, dist = 64 << 16, volume = 0, pan = 64 << 16, portamento = 0;
            int32_t fltBase = 0, fltWidth = 127 << 16, fltHpq = 0, fltLpq = 0, fltAttack = 0, fltDecay = 0, fltBaseOffset = 64 << 16, fltWidthOffset = 64 << 16;
            int32_t eqFrequency = 64 << 16, eqGain = 64 << 16, srr = 0, delayTime = 0, delaySend = 64 << 16, delayFeedback = 0, delayBase = 0, delayWidth = 0;   // the send is centred (none)
            int32_t tempo = 0;       // Y(B+$2a): the tempo word of the delay's tempo sync
            int32_t trackLevel = 0x7fffff;   // Y(B+$1f): the track (kit) level
            int32_t keyWord = 0;     // X(B+1)
            int32_t modeWord = 0;    // Y(B+$25)
            int32_t holdUnit = 0;    // Y(B+$23)
            int32_t machineScale = 0x200000;   // X(B+$b): the machine's output scale (the machine init sets it; the dispatcher's default is $200000)
            bool mono = false;       // X(B+$f) bit 0 = record x(-0x19): the machine is mono (the stages skip the right channel; see MmFilterChain::block)
        };

        static constexpr int32_t neutralSend = 64 << 16;   // DSND: no send

        enum class Command : int32_t { None = 0, NoteOn = 1, Release = 2, Kill = 3 };
        enum class AudioPath { Float, Exact, Bypass };

        // A machine's own stage inside the chain: SWAVE-ENS (and DPRO-DENS) leave the address of a routine in x(-0x1c) which the original chain
        // calls at P:$97c, at the start of the delay stage, on the 16 left and 16 right words as the sample-rate reduction leaves them (x:0..0x1f)
        // with the pan sine and cosine of the gain stage in Y:$0 / Y:$1. The hook is that call: it may change the 32 words (left, then right).
        struct StageHook
        {
            void (*run)(void* context, std::array<int32_t, 32>& lanes, int32_t panSine, int32_t panCosine) = nullptr;
            void* context = nullptr;
            // the float chain's form of the same stage on its 16 left and right samples (fractions); null: the float chain converts to words and calls run
            void (*runFloat)(void* context, float* left, float* right, int32_t panSine, int32_t panCosine) = nullptr;
        };

        static constexpr bool exact() { return true; }

        MmTrackChain() { m_amp.state = 4; m_path = defaultPath(); }   // a cold track is killed: silent until the first note on
        // The path a new chain takes: Float in the product; benches and A/B renders may set Exact (the integer oracle) before the chains are made.
        static AudioPath& defaultPath() { static AudioPath path = AudioPath::Float; return path; }
        // The delay lines (2 x 16384 words, 128 KB) are only needed when the delay send is used (delaySend other than 64 << 16): prepare() allocates
        // them and must run on the control thread, never in the audio callback. Without lines the exact path is complete for a neutral send (the
        // delay is then the output stage only, see MmDelay::step); a send other than neutral is ignored until prepare() (delayAvailable() says).
        void prepare() { m_delay.prepare(); m_ownLines.assign(size_t(2 * MmFloatDelay::lineFrames), 0); }
        // Or borrow 2 x 16384 words the engine owns (set before every block; nullptr returns to the own lines): the delay of a track voice without 128 KB per voice.
        // The float path keeps float samples in them (bit patterns; all-zero words are 0.0f).
        void setDelayMemory(int32_t* memory) { m_delay.setMemory(memory); m_externalLines = memory; }
        // A voice that starts from silence: the delay time starts at its target, as the original's boot state (the track's DTIM word, tempo unit and tempo word).
        void settleDelay(const int32_t time, const int32_t holdUnit, const int32_t tempo)
        {
            MmDelay::Words d;
            d.time = time; d.holdUnit = holdUnit; d.tempo = tempo;
            m_delay.settleTime(d);
            MmFloatDelay::Words f;
            f.time = time; f.holdUnit = holdUnit; f.tempo = tempo;
            m_floatDelay.settle(f, m_rom->delay);
        }
        [[nodiscard]] bool ready() const { return m_path == AudioPath::Float ? floatLines() != nullptr : m_delay.ready(); }
        // The delay's current time in frames and its line rate (the voice's end-of-tail estimate), from the path that renders.
        [[nodiscard]] double delayTimeSamples() const { return m_path == AudioPath::Float ? m_floatDelay.time : double(m_delay.time.value()) / 16777216.0; }
        [[nodiscard]] double delayRate() const { return m_path == AudioPath::Float ? m_floatDelay.rate : double(m_delay.rate.value()) / 16777216.0; }
        // Frames since the lines last held anything (the float path; the oracle path does not count).
        [[nodiscard]] uint32_t delayQuietFrames() const { return m_path == AudioPath::Float ? m_floatDelay.quietFrames : 1u << 30; }
        [[nodiscard]] bool delayAvailable() const { return m_delayAvailable; }
        // Back to a cold, killed track with default words; allocation-free (the delay lines stay allocated and are cleared).
        void reset()
        {
            m_words = Words{};
            m_command = 0;
            m_filter = MmFilterEnvelope{};
            m_amp = MmAmpEnvelope{}; m_amp.state = 4;
            m_pan = MmPanGain{};
            m_cutoff = MmCutoff::Result{};
            m_multiLevel = 0x7fffff;
            m_delayAvailable = true;
            m_gainApply = MmGainApply{};
            m_srr = MmSrr{};
            m_delay.resetState();
            m_signal = MmFilterChain{};
            m_externalLines = nullptr;   // as the integer delay: the engine sets its memory again before the next block (and clears it itself)
            m_floatFilter.reset();
            m_floatSrr = MmFloatSrr{};
            m_floatDelay.resetState(m_ownLines.empty() ? nullptr : m_ownLines.data());
            m_heldGained[0] = m_heldGained[1] = 0.0f;
        }
        // The note ends here, unheard (the caller faded it out): the words stay, the envelopes, the filters and the delay start from nothing at the next note.
        void cut()
        {
            m_command = 0;
            m_filter = MmFilterEnvelope{};
            m_amp = MmAmpEnvelope{}; m_amp.state = 4;
            m_gainApply = MmGainApply{};
            m_srr = MmSrr{};
            m_signal = MmFilterChain{};
            m_floatFilter.reset();
            m_floatSrr = MmFloatSrr{};
            auto* const lines = m_externalLines != nullptr ? m_externalLines : m_ownLines.empty() ? nullptr : m_ownLines.data();
            m_delay.resetState();
            m_floatDelay.resetState(lines);
            m_heldGained[0] = m_heldGained[1] = 0.0f;
        }
        // The voice has ended and its delay is silent. On the original the lines run on and empty; ours stand still, and what an older sound left behind a short
        // delay time came back at the next note with a longer one.
        void emptyDelay()
        {
            if(m_path != AudioPath::Float || m_floatDelay.quietFrames >= 1u << 30) return;   // nothing in them
            m_floatDelay.resetState(floatLines());
        }
        // The lookup tables the stages read: the original words or the independent alternatives (fnaMmRomSet.h); the default follows the build variant.
        void setRomSet(const MmRomSet& rom) { m_rom = &rom; }
        [[nodiscard]] const MmRomSet& romSet() const { return *m_rom; }
        void setAudioPath(AudioPath path) { m_path = path; }
        [[nodiscard]] AudioPath audioPath() const { return m_path; }
        // The multi-envelope level (Y:$4ff, shared by the three tracks of a DSP); the multi envelope itself is not wired into this class.
        void setMultiLevel(int32_t level) { m_multiLevel = level; }
        // Every stage swappable (docs/MODULAR-CHAIN.md 11b): a group taken out of the fused chain. The groups have no seam inside the fused routine (C6), so a group
        // out is the group held at its neutral words inside the block, on both paths: Filter open (BASE 0, WDTH 127, HPQ and LPQ 0, the envelope offsets centred), EQ
        // at unity gain (EQG 63), Colour clean (DIST 64, SRR 0), Delay without send (DSND 64). The words the page and the modulators write are kept, untouched, for
        // the group's return. The amplifier envelope starts, holds and ends the note: it has no bit. 0 = nothing out: the recovered chain, bit for bit.
        struct Bypass { static constexpr uint8_t Filter = 1, Eq = 2, Colour = 4, Delay = 16, All = Filter | Eq | Colour | Delay; };
        void setBypass(const uint8_t bypass) { m_bypass = uint8_t(bypass & Bypass::All); }
        [[nodiscard]] uint8_t bypass() const { return m_bypass; }
        Words& words() { return m_words; }
        const Words& words() const { return m_words; }
        void command(Command c) { m_command = int32_t(c); }
        void requestFilterReset() { m_filter.reset = 1; }

        // The control-side state after the last block (exact stages).
        // The mono words (left + right) / 2 the delay stage wrote for the mono bus in the last exact block (docs/MACHINES.md (Monomachine FX machines and the bus model (review record)), fnaMmBus.h).
        [[nodiscard]] const std::array<int32_t, 16>& mono() const { return m_mono; }
        // The stage outputs of the last exact block between the gain application, the sample-rate reduction and the delay (for the gates and tests).
        // The arrays are copied only with the probe enabled (setProbe, tests and gates); `delayWords` is always current (the voice reads its send).
        struct Probe { std::array<int32_t, 17> gainedLeft{}, gainedRight{}; std::array<int32_t, 16> reducedLeft{}, reducedRight{};
                       std::array<int32_t, 32> delayInput{}; MmDelay::Words delayWords{}; };   // what the delay stage was given: the 32 dry words (after the ensemble hook) and its words
        [[nodiscard]] const Probe& probe() const { return m_probe; }
        void setProbe(const bool enabled) { m_probeEnabled = enabled; }
        [[nodiscard]] bool probeEnabled() const { return m_probeEnabled; }
        const MmFilterEnvelope& filterEnvelope() const { return m_filter; }
        const MmAmpEnvelope& ampEnvelope() const { return m_amp; }
        const MmCutoff::Result& cutoff() const { return m_cutoff; }

        // The stages' state, for the oracle gates and the tests that load a track block (docs/MACHINES.md (MM EQ, oversampled filters, distortion and resampler (review record))); not a control interface.
        MmFilterEnvelope& filterEnvelopeState() { return m_filter; }
        MmAmpEnvelope& ampEnvelopeState() { return m_amp; }
        MmPanGain& panState() { return m_pan; }
        MmGainApply& gainApplyState() { return m_gainApply; }
        MmSrr& srrState() { return m_srr; }
        MmDelay& delayState() { return m_delay; }
        MmFilterChain& signalState() { return m_signal; }
        [[nodiscard]] const MmDelay& delayState() const { return m_delay; }
        [[nodiscard]] const MmFilterChain& signalState() const { return m_signal; }
        [[nodiscard]] const MmPanGain& panState() const { return m_pan; }
        [[nodiscard]] const MmGainApply& gainApplyState() const { return m_gainApply; }
        [[nodiscard]] const MmSrr& srrState() const { return m_srr; }

        // in/out: 32 words each (they may alias).
        void render(const int32_t* in, int32_t* out, const StageHook* hook = nullptr)
        {
            const auto gains = stepControl();
            if(m_path == AudioPath::Float)
            {
                float left[17], right[17];
                floatVoiceStages(in, gains.ramp, left, right);
                floatTrackStages(left, right, out, hook, gains.sine, gains.cosine);
                return;
            }
            if(m_path == AudioPath::Exact)
            {
                renderExact(in, out, gains.ramp, hook, gains.sine, gains.cosine);
                return;
            }
            // Bypass path (A/B only): left x cosine-side ramp, right x sine-side ramp, no EQ, filters, distortion, rate reduction or delay
            for(int k = 0; k < blockFrames; ++k)
            {
                const int64_t left = int64_t(in[2 * k]) * gains.ramp[2 * k + 1];
                const int64_t right = int64_t(in[2 * k + 1]) * gains.ramp[2 * k];
                out[2 * k] = mmArith::wrap24(left >> 23);
                out[2 * k + 1] = mmArith::wrap24(right >> 23);
            }
            if(hook != nullptr && hook->run != nullptr)
            {
                std::array<int32_t, 32> lanes;
                for(size_t k = 0; k < 16; ++k) { lanes[k] = out[2 * k]; lanes[16 + k] = out[2 * k + 1]; }
                hook->run(hook->context, lanes, gains.sine, gains.cosine);
                for(size_t k = 0; k < 16; ++k) { out[2 * k] = lanes[k]; out[2 * k + 1] = lanes[16 + k]; }
            }
        }

        // The split chain of a polyphonic own-machine track (docs/POLYPHONY-AUDIT-2026-10-31.md, Poly mode): the stages up to and including the gain
        // application (EQ, filters, distortion, resampler, amplifier envelope x pan ramp) run per voice, the sample-rate reduction and the delay once per
        // track over the summed voices. The stage order of the original chain is kept: the amplifier envelope sits after the distortion, so the EQ and the
        // distortion stay per voice. `renderVoiceStages` is the per-voice half (the envelopes, cutoff and pan step as in render(); out: the 17 gained words
        // per channel, word 0 = the previous block's last), `renderTrackStages` the per-track half (its own envelope step keeps the amp state and the pan
        // ramp of the track chain current; the 17-word inputs are the summed voices). render() = both halves on one voice, bit for bit as before.
        void renderVoiceStages(const int32_t* in, std::array<int32_t, 17>& gainedLeft, std::array<int32_t, 17>& gainedRight)
        {
            const auto gains = stepControl();
            if(m_path == AudioPath::Float)
            {
                float left[17], right[17];
                floatVoiceStages(in, gains.ramp, left, right);
                for(size_t k = 0; k < 17; ++k) { gainedLeft[k] = toWord(left[k]); gainedRight[k] = toWord(right[k]); }
                return;
            }
            voiceStages(in, gains.ramp, gainedLeft, gainedRight);
        }
        // A silent track's block: the filter envelope runs on.
        void idle() { const Words& w = renderWords(); m_filter.step(w.fltAttack, w.fltDecay, *m_rom); }
        // A resonance that goes on ringing longer than what MmMachineCandidate keeps of a silent machine.
        [[nodiscard]] bool ringsLong() const { return std::max(m_words.fltHpq, m_words.fltLpq) > (32 << 16); }
        // A block nobody hears, right before a note (MmMachineCandidate::warm): through the EQ, the filters and the distortion, the envelopes as they are.
        void warm(const int32_t* in)
        {
            const Words& w = renderWords();
            m_cutoff = MmCutoff::compute(w.fltBase, w.fltWidth, w.fltBaseOffset, w.fltWidthOffset, m_filter.level, w.keyWord, w.modeWord);
            static constexpr std::array<int32_t, 32> shut{};
            if(m_path == AudioPath::Float)
            {
                float left[17], right[17];
                floatVoiceStages(in, shut, left, right);
                return;
            }
            std::array<int32_t, 17> left, right;
            voiceStages(in, shut, left, right);
        }
        void renderTrackStages(const std::array<int32_t, 17>& gainedLeft, const std::array<int32_t, 17>& gainedRight, int32_t* out)
        {
            const auto gains = stepControl();
            if(m_path == AudioPath::Float)
            {
                float left[17], right[17];
                for(size_t k = 0; k < 17; ++k) { left[k] = float(gainedLeft[k]) * (1.0f / 8388608.0f); right[k] = float(gainedRight[k]) * (1.0f / 8388608.0f); }
                floatTrackStages(left, right, out, nullptr, gains.sine, gains.cosine);
                return;
            }
            trackStages(gainedLeft, gainedRight, out, nullptr, gains.sine, gains.cosine);
        }

    private:
        static int32_t toWord(const float v)
        {
            const float scaled = v * 8388608.0f;
            return scaled >= 8388607.0f ? 0x7fffff : (scaled <= -8388608.0f ? -0x800000 : int32_t(std::lrint(scaled)));
        }
        [[nodiscard]] int32_t* floatLines() const { return m_externalLines != nullptr ? m_externalLines : (m_ownLines.empty() ? nullptr : const_cast<int32_t*>(m_ownLines.data())); }
        // Float S4..S11: the filters (fnaMmChainFloat.h), then the gain stage: 16 x the ramped envelope / pan gain, one frame late (sample 0 = the previous block's last).
        void floatVoiceStages(const int32_t* in, const std::array<int32_t, 32>& ramp, float* gainedLeft, float* gainedRight)
        {
            const Words& w = renderWords();
            MmFloatFilter::Controls c;
            c.eqFrequency = w.eqFrequency; c.eqGain = w.eqGain;
            c.highPassResonance = w.fltHpq; c.lowPassResonance = w.fltLpq;
            c.distortion = w.dist; c.machineScale = w.machineScale; c.mono = w.mono;
            c.highPassIndex = m_cutoff.highPass; c.lowPassIndex = m_cutoff.lowPass;
            float left[16], right[16];
            m_floatFilter.process(c, in, left, right);
            constexpr float gainScale = 16.0f / 8388608.0f;
            gainedLeft[0] = m_heldGained[0]; gainedRight[0] = m_heldGained[1];
            for(int k = 0; k < blockFrames; ++k)
            {
                gainedLeft[k + 1] = mmfloat::clampf(gainScale * float(ramp[size_t(2 * k + 1)]) * left[k], -1.0f, 1.0f);
                gainedRight[k + 1] = mmfloat::clampf(gainScale * float(ramp[size_t(2 * k)]) * right[k], -1.0f, 1.0f);
            }
            m_heldGained[0] = gainedLeft[16]; m_heldGained[1] = gainedRight[16];
        }
        // Float S12, the machine's own stage (ensemble), S13.
        void floatTrackStages(const float* gainedLeft, const float* gainedRight, int32_t* out, const StageHook* hook, const int32_t panSine, const int32_t panCosine)
        {
            const Words& w = renderWords();
            float reducedLeft[16], reducedRight[16];
            const float* const in[2] = {gainedLeft, gainedRight};
            float* const reduced[2] = {reducedLeft, reducedRight};
            m_floatSrr.process(w.srr, in, reduced, 2);
            if(hook != nullptr && hook->runFloat != nullptr) hook->runFloat(hook->context, reducedLeft, reducedRight, panSine, panCosine);
            else if(hook != nullptr && hook->run != nullptr)
            {
                std::array<int32_t, 32> lanes;
                for(size_t k = 0; k < 16; ++k) { lanes[k] = toWord(reducedLeft[k]); lanes[16 + k] = toWord(reducedRight[k]); }
                hook->run(hook->context, lanes, panSine, panCosine);
                for(size_t k = 0; k < 16; ++k) { reducedLeft[k] = float(lanes[k]) * (1.0f / 8388608.0f); reducedRight[k] = float(lanes[16 + k]) * (1.0f / 8388608.0f); }
            }
            int32_t* const lines = floatLines();
            m_delayAvailable = lines != nullptr || w.delaySend == neutralSend;
            MmFloatDelay::Words d;
            d.time = w.delayTime; d.send = m_delayAvailable ? w.delaySend : neutralSend; d.feedback = w.delayFeedback; d.base = w.delayBase; d.width = w.delayWidth;
            d.holdUnit = w.holdUnit; d.tempo = w.tempo; d.level = w.trackLevel; d.multiLevel = m_multiLevel; d.killed = m_amp.state == 4;
            m_probe.delayWords.time = d.time; m_probe.delayWords.send = d.send; m_probe.delayWords.feedback = d.feedback; m_probe.delayWords.base = d.base;
            m_probe.delayWords.width = d.width; m_probe.delayWords.holdUnit = d.holdUnit; m_probe.delayWords.tempo = d.tempo; m_probe.delayWords.level = d.level;
            m_probe.delayWords.multiLevel = d.multiLevel; m_probe.delayWords.killed = d.killed;
            float left[16], right[16], mono[16];
            m_floatDelay.step(d, m_rom->delay, reducedLeft, reducedRight, lines, left, right, mono);
            for(size_t k = 0; k < 16; ++k) { out[2 * k] = toWord(left[k]); out[2 * k + 1] = toWord(right[k]); m_mono[k] = toWord(mono[k]); }
        }
        // The control step of a block: the filter envelope and cutoff, the amplifier envelope and the pan ramp (render()'s preamble).
        MmPanGain::Result stepControl()
        {
            const Words& w = renderWords();
            m_filter.step(w.fltAttack, w.fltDecay, *m_rom);
            m_cutoff = MmCutoff::compute(w.fltBase, w.fltWidth, w.fltBaseOffset, w.fltWidthOffset, m_filter.level, w.keyWord, w.modeWord);
            m_amp.step(m_command, w.ampAttack, w.ampHold, w.ampDecay, w.ampRelease, w.holdUnit, *m_rom);
            m_command = 0;
            return m_pan.step(w.pan, w.volume, m_amp.level);
        }
        // S1, S4..S9 (EQ, 2x filters, distortion, resampler), then the gain application, sample-rate reduction and delay (S12, S13).
        void renderExact(const int32_t* in, int32_t* out, const std::array<int32_t, 32>& ramp, const StageHook* hook, const int32_t panSine, const int32_t panCosine)
        {
            std::array<int32_t, 17> gainedLeft, gainedRight;
            voiceStages(in, ramp, gainedLeft, gainedRight);
            trackStages(gainedLeft, gainedRight, out, hook, panSine, panCosine);
        }
        void voiceStages(const int32_t* in, const std::array<int32_t, 32>& ramp, std::array<int32_t, 17>& gainedLeft, std::array<int32_t, 17>& gainedRight)
        {
            const Words& w = renderWords();
            MmFilterChain::Controls c;
            c.eqFrequency = w.eqFrequency; c.eqGain = w.eqGain;
            c.highPassResonance = w.fltHpq; c.lowPassResonance = w.fltLpq;
            c.distortion = w.dist; c.machineScale = w.machineScale; c.mono = w.mono;
            c.highPassIndex = m_cutoff.highPass; c.lowPassIndex = m_cutoff.lowPass;
            m_signal.tables = m_rom;
            m_signal.block(c, in);
            MmGainApply::Block left, right;
            for(int k = 0; k < blockFrames; ++k)
            {
                left[size_t(k)] = {m_signal.outputHigh(0, k), m_signal.outputLow(0, k)};
                right[size_t(k)] = w.mono ? left[size_t(k)] : MmGainApply::Sample{m_signal.outputHigh(1, k), m_signal.outputLow(1, k)};
            }
            m_gainApply.step(left, right, ramp, gainedLeft, gainedRight);
        }
        void trackStages(const std::array<int32_t, 17>& gainedLeft, const std::array<int32_t, 17>& gainedRight, int32_t* out, const StageHook* hook, const int32_t panSine, const int32_t panCosine)
        {
            const Words& w = renderWords();
            m_delay.tables = m_rom;
            std::array<int32_t, 16> reducedLeft, reducedRight;
            m_srr.step(w.srr, gainedLeft, gainedRight, reducedLeft, reducedRight);
            if(m_probeEnabled) { m_probe.gainedLeft = gainedLeft; m_probe.gainedRight = gainedRight; m_probe.reducedLeft = reducedLeft; m_probe.reducedRight = reducedRight; }
            MmDelay::Block dry, wet;
            for(size_t k = 0; k < 16; ++k) { dry[k] = reducedLeft[k]; dry[16 + k] = reducedRight[k]; }
            if(hook != nullptr && hook->run != nullptr) hook->run(hook->context, dry, panSine, panCosine);
            MmDelay::Words d;
            m_delayAvailable = m_delay.ready() || w.delaySend == neutralSend;
            d.time = w.delayTime; d.send = m_delayAvailable ? w.delaySend : neutralSend; d.feedback = w.delayFeedback; d.base = w.delayBase; d.width = w.delayWidth;
            d.holdUnit = w.holdUnit; d.tempo = w.tempo; d.level = w.trackLevel; d.multiLevel = m_multiLevel; d.killed = m_amp.state == 4;
            if(m_probeEnabled) m_probe.delayInput = dry;
            m_probe.delayWords = d;
            m_delay.step(d, dry, wet, m_mono);
            for(size_t k = 0; k < 3; ++k) m_signal.y[0x6d + k] = m_delay.scratchY6d[k];   // the delay's leftovers in the shared scratch (MM-EQ-FILTER-REVIEW.md)
            for(size_t k = 0; k < 32; ++k) out[k] = wet[k];
        }

        Words m_words;
        uint8_t m_bypass = 0;   // Bypass bits (setBypass): the groups held neutral
        Words m_forced;         // m_words with the bypassed groups' words neutral (renderWords)
        const Words& renderWords()
        {
            if(m_bypass == 0) return m_words;
            m_forced = m_words;
            if(m_bypass & Bypass::Filter) { m_forced.fltBase = 0; m_forced.fltWidth = 127 << 16; m_forced.fltHpq = 0; m_forced.fltLpq = 0; m_forced.fltBaseOffset = 64 << 16; m_forced.fltWidthOffset = 64 << 16; }
            if(m_bypass & Bypass::Eq) m_forced.eqGain = 63 << 16;
            if(m_bypass & Bypass::Colour) { m_forced.dist = 64 << 16; m_forced.srr = 0; }
            if(m_bypass & Bypass::Delay) m_forced.delaySend = neutralSend;
            return m_forced;
        }
        int32_t m_command = 0;
        std::array<int32_t, 16> m_mono{};
        Probe m_probe;
        MmFilterEnvelope m_filter;
        MmAmpEnvelope m_amp;
        MmPanGain m_pan;
        MmCutoff::Result m_cutoff;
        AudioPath m_path = AudioPath::Float;
        bool m_probeEnabled = false;
        const MmRomSet* m_rom = &MmRomSet::standard();
        int32_t m_multiLevel = 0x7fffff;
        bool m_delayAvailable = true;
        MmGainApply m_gainApply;
        MmSrr m_srr;
        MmDelay m_delay;
        MmFilterChain m_signal;   // EQ, filters, distortion, resampler: the DSP's scratch and the track block state (the Exact oracle path)
        // The float path (the product)
        MmFloatFilter m_floatFilter;
        MmFloatSrr m_floatSrr;
        MmFloatDelay m_floatDelay;
        float m_heldGained[2] = {0.0f, 0.0f};
        int32_t* m_externalLines = nullptr;
        std::vector<int32_t> m_ownLines;
    };
}
