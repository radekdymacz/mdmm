// Thin adapter between the engine and the portable analog model in libs/fna-analog (docs/MIXER.md (Analog output and input model)).
// The engine's internal grid is fixed at 44.1 kHz, stereo. All circuit and filter work lives in the library.
#pragma once

#include "fna/analog/analog.h"

#include <cstddef>
#include <cstdint>

namespace fna
{
    using AnalogOutParams = analog::OutputParams;
    using AnalogInParams = analog::InputParams;

    // Output side: after Width, before the host resampler and the limiter (OUTPUT gain goes before it).
    class AnalogOut
    {
    public:
        static constexpr double internalRate = 44100.0;
        // 20-frame DAC interpolation + 18-frame decimation delay on the internal grid.
        static constexpr uint32_t latencyWhenOn = 38;
        // Gain staging (CLAUDE.md, docs/MIXER.md (OUTPUT and ANALOG) "Gain staging"): the mix runs at the MD/MM internal level (a default hit peaks near -24 dBFS), and the level
        // goes up in ONE place, the DA + ANALOG converter stage. The converter's LEVEL step is `daMakeupDb` (Session::setDaMakeupDb, applied always, the ANALOG switch
        // does not change it); the ANALOG switch only turns the analogue colour model on or off. The model itself adds about +5.8 to +6.3 dB (the hardware calibration, +6), so with the
        // model off the stage adds `modelOffCompensationDb` to keep the level. Measured on rolled grooves: about -14 LUFS before the limiter.
        static constexpr double daMakeupDb = 20.0;
        static constexpr double modelOffCompensationDb = 6.0;
        AnalogOut() { m_stage.prepare(internalRate, 64, 2, AnalogOutParams::mdMkiiMain()); }
        void configure(const AnalogOutParams& p) { m_stage.setParams(p); }
        [[nodiscard]] const AnalogOutParams& params() const { return m_stage.params(); }
        void setEnabled(const bool on) { m_stage.setEnabled(on); }
        [[nodiscard]] bool enabled() const { return m_stage.enabled(); }
        void reset() { m_stage.reset(); }
        [[nodiscard]] uint32_t latencyFrames() const { return uint32_t(m_stage.latencyFrames()); }
        void process(float* left, float* right, const size_t frames)
        { float* c[2] = {left, right}; m_stage.process(c, int(frames)); }
    private:
        analog::OutputStage m_stage;
    };

    // Input side: the host audio input before Engine::setInput (INP machines, RAM recording).
    class AnalogIn
    {
    public:
        AnalogIn() { m_stage.prepare(AnalogOut::internalRate, 64, 2, AnalogInParams::mdMkii()); }
        void configure(const AnalogInParams& p) { m_stage.setParams(p); }
        [[nodiscard]] const AnalogInParams& params() const { return m_stage.params(); }
        void setEnabled(const bool on) { m_stage.setEnabled(on); }
        [[nodiscard]] bool enabled() const { return m_stage.enabled(); }
        void reset() { m_stage.reset(); }
        [[nodiscard]] uint32_t latencyFrames() const { return uint32_t(m_stage.latencyFrames()); }
        void process(float* left, float* right, const size_t frames)
        { float* c[2] = {left, right}; m_stage.process(c, int(frames)); }
    private:
        analog::InputStage m_stage;
    };
}
