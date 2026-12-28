// fna-analog: a self-contained model of the analog converter path of the Elektron Machinedrum / Monomachine
// (AK4626A codec, OPA4134 stages), as DSP stages that sit after (OutputStage) or before (InputStage) the
// emulated digital audio. No dependency on any other part of this repository; the only third-party code is the
// vendored chowdsp_wdf (BSD-3, third_party/). See README.md for the parameter table and a usage example.
//
// Rules: prepare() allocates and may fail (returns false); everything else (process, reset, setEnabled, setParams)
// allocates nothing, takes no locks and throws nothing. Disabled stages leave the buffers untouched (bit exact).
// Any sample rate from 32 kHz up works: the converter rate (44.1 kHz for the MD/MM) is a parameter, the stage runs at
// the host rate and designs its filters for it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

namespace fna::analog
{
    // Provenance tags used in the README table: DATASHEET (AK4626 / OPA4134 datasheet), CONFIRMED (Elektron manual or
    // board photo), DERIVED (arithmetic on confirmed numbers), ASSUMED (no source; tune from recordings).
    struct OutputParams
    {
        // --- converter ---
        double converterRate = 44100.0;        // CONFIRMED: the DAC runs at the DSP rate
        double dacPeakVolts = 1.5;             // DATASHEET: 3.0 Vpp typ at VREFH 5 V
        bool deemphasis = false;               // DATASHEET option (50/15 us); ASSUMED off on the hardware (see README)
        double deemphasisTau1 = 50e-6;         // DATASHEET
        double deemphasisTau2 = 15e-6;         // DATASHEET
        bool noiseOn = true;                   // product default ON
        double noiseDb = -100.0;               // CONFIRMED: MKII outputs 100 dBFS S/N (RMS, dBFS of the word scale)
        double crosstalkDb = -110.0;           // DATASHEET: interchannel isolation 110 dB typ (90 dB min)
        double channelMismatchDb = 0.2;        // DATASHEET: interchannel gain mismatch 0.2 dB typ; split +/- half
        // --- circuit ---
        double dacOutputOhms = 100.0;          // ASSUMED
        double inputCouplingFarads = 1.0e-6;   // existence CONFIRMED (photo), value ASSUMED
        double inputBiasOhms = 47.0e3;         // ASSUMED
        double stageGain = 4.1;                // DERIVED: +15 dBu main out (manual) from 1.5 V DAC peak
        double railPositiveVolts = 9.0;        // ASSUMED
        double railNegativeVolts = 9.0;        // ASSUMED
        double kneeFraction = 0.7;             // ASSUMED: linear to 6.3 V = +15.2 dBu, soft clip above
        double lowPassHz = 45.0e3;             // ASSUMED: 2nd-order RC fields around the op-amps
        double lowPassQ = 0.7071;              // ASSUMED
        double slewVoltsPerMicrosecond = 20.0; // DATASHEET OPA4134 (0 = off)
        double gainBandwidthHz = 8.0e6;        // DATASHEET OPA4134 (closed-loop pole = GBW / stageGain; 0 = off)
        double outputOhms = 100.0;             // CONFIRMED: manual
        double outputCouplingFarads = 2.2e-6;  // ASSUMED
        double loadOhms = 10.0e3;              // ASSUMED: line input of an audio interface
        // Mid-band gain from the words to the host float scale for a perfect load (the 100 ohm / load divider is
        // modelled on top, about -0.09 dB at 10 kOhm). ASSUMED; part of the default loudness.
        double calibrationDb = 6.0;

        // Presets. MKII main L/R (+15 dBu), assignable outputs (+10 dBu), Monomachine MKII main (same manual wording).
        static OutputParams mdMkiiMain() { return OutputParams{}; }
        static OutputParams mdMkiiIndividual() { OutputParams p; p.stageGain = 2.3; return p; }
        static OutputParams mmMkiiMain() { return OutputParams{}; }
    };

    struct InputParams
    {
        double converterRate = 44100.0;        // CONFIRMED
        double hostFullScaleVolts = 2.455;     // DERIVED: host 1.0 = +7 dBu peak, the MKII maximum input level (manual)
        double sourceOhms = 100.0;             // ASSUMED: driving interface
        double inputOhms = 9.0e3;              // CONFIRMED: MKII manual (MKI prints 100 kOhm)
        double couplingFarads = 10.0e-6;       // existence CONFIRMED, value ASSUMED (corner 1.8 Hz)
        double adcPeakVolts = 1.55;            // DATASHEET: 3.1 Vpp typ
        double kneeFraction = 0.85;            // ASSUMED: soft clip starts at 85 % of the ADC full scale
        double highPassHz = 1.0;               // DATASHEET: ADC high-pass -3 dB at 1 Hz (fs 48 kHz; scales with the rate)
        bool noiseOn = true;                   // product default ON
        double noiseDb = -98.0;                // CONFIRMED: MKII inputs 98 dBFS S/N
        double crosstalkDb = -110.0;           // DATASHEET
        double channelMismatchDb = 0.2;        // DATASHEET

        static InputParams mdMkii() { return InputParams{}; }
        static InputParams mmMkii() { return InputParams{}; }
    };

    class OutputStage
    {
    public:
        static constexpr size_t fadeFrames = 256;   // ON/OFF crossfade, at any rate

        OutputStage();
        ~OutputStage();
        OutputStage(OutputStage&&) noexcept;
        OutputStage& operator=(OutputStage&&) noexcept;
        OutputStage(const OutputStage&) = delete;
        OutputStage& operator=(const OutputStage&) = delete;

        // Allocates. channels: any count; neighbours (0,1), (2,3)... are a converter pair (crosstalk, mismatch).
        bool prepare(double sampleRate, int maxBlock, int channels, const OutputParams& params = OutputParams{});
        // Realtime safe; clears the circuit state. Filters are designed in prepare(), so converterRate,
        // and the model rate cannot change here.
        void setParams(const OutputParams& params);
        [[nodiscard]] const OutputParams& params() const;
        void setEnabled(bool on);               // OFF = bit exact bypass; a change fades over fadeFrames
        [[nodiscard]] bool enabled() const;
        void reset();                           // clears state and re-seeds the noise
        [[nodiscard]] int latencyFrames() const;   // 0 while off, host frames while on
        void process(float* const* channels, int frames);   // in place, frames <= any size
        // Peak output voltage of a full-scale word, and the level of a full-scale sine in dBu (+15 main, +10 individual).
        [[nodiscard]] double fullScaleVolts() const;
        [[nodiscard]] double fullScaleDbu() const;
        // Linear small-signal magnitude in dB (DAC interpolation filter, decimation filter, analog low-pass; the
        // coupling networks are not included) at a frequency in Hz. For tests and documentation plots.
        [[nodiscard]] double linearResponseDb(double hz) const;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };

    class InputStage
    {
    public:
        static constexpr size_t fadeFrames = 256;

        InputStage();
        ~InputStage();
        InputStage(InputStage&&) noexcept;
        InputStage& operator=(InputStage&&) noexcept;
        InputStage(const InputStage&) = delete;
        InputStage& operator=(const InputStage&) = delete;

        bool prepare(double sampleRate, int maxBlock, int channels, const InputParams& params = InputParams{});
        void setParams(const InputParams& params);
        [[nodiscard]] const InputParams& params() const;
        void setEnabled(bool on);
        [[nodiscard]] bool enabled() const;
        void reset();
        [[nodiscard]] int latencyFrames() const;
        void process(float* const* channels, int frames);
        [[nodiscard]] double linearResponseDb(double hz) const;   // decimation filter magnitude in dB, at a frequency in Hz

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
