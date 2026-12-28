#include "fna/analog/analog.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <chowdsp_wdf/chowdsp_wdf.h>   // third_party/chowdsp_wdf, BSD-3, unchanged

namespace fna::analog
{
namespace
{
    constexpr double pi = 3.14159265358979323846;

    double besselI0(const double x)
    {
        double sum = 1, term = 1;
        for(int k = 1; k < 60; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; if(term < 1e-18 * sum) break; }
        return sum;
    }
    double kaiser(const int n, const int count, const double beta)
    {
        const double c = (count - 1) * 0.5, r = (n - c) / c;
        return besselI0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / besselI0(beta);
    }
    int oddAtLeast(int n) { return n % 2 == 0 ? n + 1 : n; }

    struct MaskPoint { double f; double db; };   // f in cycles per converter sample (0 .. 0.5 is the baseband)

    double maskAmplitude(const std::vector<MaskPoint>& m, const double f)
    {
        if(f <= m.front().f) return std::pow(10.0, m.front().db / 20.0);
        for(size_t i = 1; i < m.size(); ++i)
            if(f <= m[i].f)
            {
                const double t = (f - m[i - 1].f) / (m[i].f - m[i - 1].f);
                return std::pow(10.0, (m[i - 1].db + t * (m[i].db - m[i - 1].db)) / 20.0);
            }
        return std::pow(10.0, m.back().db / 20.0);
    }

    // Linear-phase FIR with the given magnitude mask (frequency sampling, Kaiser window, DC gain 1).
    // The mask is in cycles per CONVERTER sample, so the same mask serves any host rate.
    std::vector<double> designFir(const std::vector<MaskPoint>& mask, const double hostRate, const double converterRate,
                                  const int taps, const double beta)
    {
        constexpr int grid = 2048;
        std::vector<double> amp(grid);
        for(int g = 0; g < grid; ++g)
            amp[g] = maskAmplitude(mask, (g + 0.5) / grid * 0.5 * hostRate / converterRate);
        const int centre = taps / 2;
        std::vector<double> h(taps, 0.0);
        double sum = 0;
        for(int q = 0; q <= centre; ++q)
        {
            double acc = 0;
            for(int g = 0; g < grid; ++g) acc += amp[g] * std::cos(pi * (g + 0.5) / grid * q);
            double v = acc / grid;
            v *= kaiser(centre + q, taps, beta);
            h[centre + q] = v; h[centre - q] = v;
        }
        for(const double v : h) sum += v;
        for(double& v : h) v /= sum;
        return h;
    }

    // AK4626 datasheet: DAC filter flat to 0.454 fs (-0.1 dB), -6 dB at 0.5 fs, stop band from 0.546 fs (>= 54 dB).
    const std::vector<MaskPoint>& dacMask()
    {
        static const std::vector<MaskPoint> m{{0.0, 0.0}, {0.30, 0.0}, {0.4535, -0.1}, {0.5, -6.0}, {0.546, -54.0}, {0.75, -64.0}, {1.0, -70.0}};
        return m;
    }
    // AK4626 datasheet: ADC filter -0.1 dB to 18.9 kHz (0.394 fs at 48 kHz), -0.2 dB 20.0 kHz, -3 dB 23.0 kHz, stop band 28 kHz (0.583 fs) 68 dB.
    const std::vector<MaskPoint>& adcMask()
    {
        static const std::vector<MaskPoint> m{{0.0, 0.0}, {0.30, 0.0}, {0.394, -0.1}, {0.4167, -0.2}, {0.479, -3.0}, {0.5, -4.5}, {0.583, -68.0}, {1.0, -72.0}};
        return m;
    }

    double logCosh(const double t)
    {
        const double a = std::fabs(t);
        return a + std::log1p(std::exp(-2.0 * a)) - 0.6931471805599453;
    }

    // Static curve of an op-amp near its rails: linear up to knee * rail, then a tanh approach to the rail.
    // Only the excess g = f - x (zero below the knee) goes through first-order antiderivative anti-aliasing, so the
    // linear path is not low-passed.
    struct RailCurve
    {
        double ap = 8, bp = 2, an = 8, bn = 2;
        void set(const double railP, const double railN, const double knee)
        {
            const double k = std::clamp(knee, 0.05, 0.999);
            ap = k * railP; bp = railP - ap; an = k * railN; bn = railN - an;
        }
        static double f1(const double u, const double a, const double b) { return u <= a ? u : a + b * std::tanh((u - a) / b); }
        static double F1(const double u, const double a, const double b)
        { return u <= a ? 0.5 * u * u : 0.5 * a * a + a * (u - a) + b * b * logCosh((u - a) / b); }
        double f(const double x) const { return x >= 0 ? f1(x, ap, bp) : -f1(-x, an, bn); }
        double F(const double x) const { return x >= 0 ? F1(x, ap, bp) : F1(-x, an, bn); }
        double g(const double x) const { return f(x) - x; }
        double G(const double x) const { return F(x) - 0.5 * x * x; }
        double apply(const double x, const double x1) const
        {
            const double lim = std::min(ap, an);
            if(std::fabs(x) <= lim && std::fabs(x1) <= lim) return x;   // both below the knee: exactly linear
            const double dx = x - x1;
            return x + (std::fabs(dx) < 1e-9 ? g(0.5 * (x + x1)) : (G(x) - G(x1)) / dx);
        }
    };

    // source (root) -> series resistance -> capacitor -> load resistor; output = voltage across the load.
    struct Coupling
    {
        chowdsp::wdft::ResistorT<double> rs{100.0};
        chowdsp::wdft::CapacitorT<double> c{1.0e-6};
        chowdsp::wdft::ResistorT<double> rl{10.0e3};
        chowdsp::wdft::WDFSeriesT<double, decltype(rs), decltype(c)> s1{rs, c};
        chowdsp::wdft::WDFSeriesT<double, decltype(s1), decltype(rl)> s2{s1, rl};
        chowdsp::wdft::IdealVoltageSourceT<double, decltype(s2)> vs{s2};

        void prepare(const double rSeries, const double farads, const double rLoad, const double rate)
        {
            rs.setResistanceValue(rSeries); c.setCapacitanceValue(farads); rl.setResistanceValue(rLoad);
            c.prepare(rate);
            c.reset();
        }
        void reset() { c.reset(); }
        double process(const double x)
        {
            vs.setVoltage(x);
            vs.incident(s2.reflected());
            s2.incident(vs.reflected());
            return chowdsp::wdft::voltage<double>(rl);
        }
    };

    struct Biquad   // transposed direct form II
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void reset() { z1 = z2 = 0; }
        double process(const double x)
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
        void lowPass(const double fc, const double q, const double fs)
        {
            const double w = 2 * pi * std::min(fc, 0.45 * fs) / fs, cw = std::cos(w), al = std::sin(w) / (2 * q);
            const double a0 = 1 + al;
            b0 = (1 - cw) / 2 / a0; b1 = (1 - cw) / a0; b2 = b0; a1 = -2 * cw / a0; a2 = (1 - al) / a0;
        }
        // first-order shelf H(s) = (1 + s t2) / (1 + s t1), bilinear
        void shelf(const double t1, const double t2, const double fs)
        {
            const double k = 2 * fs, d = 1 + k * t1;
            b0 = (1 + k * t2) / d; b1 = (1 - k * t2) / d; b2 = 0; a1 = (1 - k * t1) / d; a2 = 0;
        }
    };

    struct Rng
    {
        uint32_t s = 2463534242u;
        void seed(const uint32_t v) { s = v ? v : 2463534242u; }
        double uniform()
        {
            s ^= s << 13; s ^= s >> 17; s ^= s << 5;
            return double(s >> 8) * (1.0 / 16777216.0);
        }
        // triangular noise with unit RMS
        double next() { return (uniform() - uniform()) * 2.449489742783178; }
    };

    int oversampleFactor(const double rate) { return rate >= 176000.0 ? 1 : rate >= 88000.0 ? 2 : 4; }

    int roundUp4(int n) { return (n + 3) & ~3; }

    // Dot product with four independent accumulators (n is a multiple of 4), so the compiler can vectorise it.
    inline float dot4(const float* a, const float* b, const int n)
    {
        float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
        for(int k = 0; k < n; k += 4) { s0 += a[k] * b[k]; s1 += a[k + 1] * b[k + 1]; s2 += a[k + 2] * b[k + 2]; s3 += a[k + 3] * b[k + 3]; }
        return (s0 + s1) + (s2 + s3);
    }
    // Two dot products of the same form in one loop (two independent chains, so the adds overlap instead of waiting on one accumulator):
    // each result is exactly dot4(a0, b0, n) and dot4(a1, b1, n), the same lanes added in the same order.
    inline void dot4x2(const float* a0, const float* b0, const float* a1, const float* b1, const int n, float& r0, float& r1)
    {
        float p0 = 0, p1 = 0, p2 = 0, p3 = 0, q0 = 0, q1 = 0, q2 = 0, q3 = 0;
        for(int k = 0; k < n; k += 4)
        {
            p0 += a0[k] * b0[k]; p1 += a0[k + 1] * b0[k + 1]; p2 += a0[k + 2] * b0[k + 2]; p3 += a0[k + 3] * b0[k + 3];
            q0 += a1[k] * b1[k]; q1 += a1[k + 1] * b1[k + 1]; q2 += a1[k + 2] * b1[k + 2]; q3 += a1[k + 3] * b1[k + 3];
        }
        r0 = (p0 + p1) + (p2 + p3);
        r1 = (q0 + q1) + (q2 + q3);
    }
    // Four phases of a polyphase filter over one history (g holds the four phases P apart): out[ph] is exactly dot4(g + ph * P, h, n).
    inline void dot4x4(const float* g, const size_t P, const float* h, const int n, float* out)
    {
        const float* g0 = g; const float* g1 = g + P; const float* g2 = g + 2 * P; const float* g3 = g + 3 * P;
        float a0 = 0, a1 = 0, a2 = 0, a3 = 0, b0 = 0, b1 = 0, b2 = 0, b3 = 0, c0 = 0, c1 = 0, c2 = 0, c3 = 0, d0 = 0, d1 = 0, d2 = 0, d3 = 0;
        for(int k = 0; k < n; k += 4)
        {
            const float h0 = h[k], h1 = h[k + 1], h2 = h[k + 2], h3 = h[k + 3];
            a0 += g0[k] * h0; a1 += g0[k + 1] * h1; a2 += g0[k + 2] * h2; a3 += g0[k + 3] * h3;
            b0 += g1[k] * h0; b1 += g1[k + 1] * h1; b2 += g1[k + 2] * h2; b3 += g1[k + 3] * h3;
            c0 += g2[k] * h0; c1 += g2[k + 1] * h1; c2 += g2[k + 2] * h2; c3 += g2[k + 3] * h3;
            d0 += g3[k] * h0; d1 += g3[k + 1] * h1; d2 += g3[k + 2] * h2; d3 += g3[k + 3] * h3;
        }
        out[0] = (a0 + a1) + (a2 + a3); out[1] = (b0 + b1) + (b2 + b3); out[2] = (c0 + c1) + (c2 + c3); out[3] = (d0 + d1) + (d2 + d3);
    }

    int ceilPow2(int n) { int p = 1; while(p < n) p <<= 1; return p; }
}

// ---------------------------------------------------------------------------------------------------------------------
// Signal flow at host rate R (1x) and oversampled rate Ro = F * R (F = 4 below 88 kHz, 2 below 176 kHz, else 1):
//   1x:  words -> [de-emphasis] -> + noise -> channel mismatch / crosstalk -> x DAC volts -> input coupling (WDF)
//   Ro:  -> DAC interpolation filter (polyphase FIR with the datasheet mask) -> op-amp gain -> rail curve (ADAA)
//        -> slew limit -> analog low-pass -> closed-loop GBW pole -> sharp decimation filter
//   1x:  -> output coupling + output impedance + load (WDF) -> calibration
// The two coupling networks are linear, so they commute with the FIR and run at 1x.
struct OutputStage::Impl
{
    struct Channel
    {
        std::vector<float> hist;         // 2 * phaseTaps: last 1x samples, newest first at [pos], mirrored
        size_t pos = 0;
        std::vector<float> ring;         // 2 * decimTaps: oversampled samples, mirrored
        size_t rpos = 0;
        std::vector<float> dry;          // crossfade delay line
        size_t dpos = 0;
        Coupling input, output;
        Biquad deemph, lp;
        double lastAmp = 0, slew = 0, gbw = 0;
        Rng rng;
        void clearCircuit()
        {
            input.reset(); output.reset(); deemph.reset(); lp.reset();
            lastAmp = slew = gbw = 0;
            std::fill(hist.begin(), hist.end(), 0.0f); std::fill(ring.begin(), ring.end(), 0.0f);
        }
    };

    OutputParams p;
    double rate = 44100;
    int channels = 0, factor = 4, daTaps = 129, phaseTaps = 33, decimTaps = 153, decimPad = 156, latency = 35, dryMask = 63;
    std::vector<double> dacFir;          // at Ro, DC gain F
    std::vector<float> phase;            // factor x phaseTaps
    std::vector<float> decim;            // at Ro, DC gain 1
    std::unique_ptr<Channel[]> ch;
    std::vector<double> gainCh;
    RailCurve curve;
    double scale = 1, slewStep = 1e30, gbwA = 1, noiseRms = 0, xt = 0;
    bool target = false;
    float mix = 0;

    void apply()
    {
        curve.set(p.railPositiveVolts, p.railNegativeVolts, p.kneeFraction);
        scale = std::pow(10.0, p.calibrationDb / 20.0) / (p.dacPeakVolts * p.stageGain);
        noiseRms = p.noiseOn ? std::pow(10.0, p.noiseDb / 20.0) : 0.0;
        xt = std::pow(10.0, p.crosstalkDb / 20.0);
        const double fsOs = rate * factor;
        slewStep = p.slewVoltsPerMicrosecond > 0 ? p.slewVoltsPerMicrosecond * 1e6 / fsOs : 1e30;
        const double pole = p.gainBandwidthHz > 0 ? p.gainBandwidthHz / std::max(1.0, p.stageGain) : 0.0;
        gbwA = pole > 0 ? 1.0 - std::exp(-2 * pi * pole / fsOs) : 1.0;
        for(int c = 0; c < channels; ++c)
        {
            auto& s = ch[c];
            s.input.prepare(p.dacOutputOhms, p.inputCouplingFarads, p.inputBiasOhms, rate);
            s.output.prepare(p.outputOhms, p.outputCouplingFarads, p.loadOhms, rate);
            s.lp.lowPass(p.lowPassHz, p.lowPassQ, fsOs);
            s.deemph.shelf(p.deemphasisTau1, p.deemphasisTau2, rate);
            gainCh[c] = std::pow(10.0, ((c % 2 == 0) ? 0.5 : -0.5) * p.channelMismatchDb / 20.0);
            s.clearCircuit();
        }
    }
};

OutputStage::OutputStage() = default;
OutputStage::~OutputStage() = default;
OutputStage::OutputStage(OutputStage&&) noexcept = default;
OutputStage& OutputStage::operator=(OutputStage&&) noexcept = default;

bool OutputStage::prepare(const double sampleRate, const int maxBlock, const int channels, const OutputParams& params)
{
    if(!(sampleRate >= 32000.0 && sampleRate <= 400000.0) || channels < 1 || channels > 64 || maxBlock < 0) return false;
    auto impl = std::make_unique<Impl>();
    auto& s = *impl;
    const int F = oversampleFactor(sampleRate);
    const double Ro = sampleRate * F;
    s.p = params; s.rate = sampleRate; s.channels = channels; s.factor = F;
    // DAC interpolation filter at Ro: its delay is a whole number of host frames
    const int perPhase = std::max(2, int(std::ceil(40.0 * Ro / 44100.0 / (2.0 * F))) * 2);
    s.daTaps = perPhase * F + 1;
    s.phaseTaps = roundUp4(perPhase + 1);   // padded with zero taps
    s.dacFir = designFir(dacMask(), Ro, params.converterRate, s.daTaps, 5.65);
    for(double& v : s.dacFir) v *= F;
    s.phase.assign(size_t(F) * size_t(s.phaseTaps), 0.0f);
    for(int i = 0; i < s.daTaps; ++i)
        s.phase[size_t(i % F) * size_t(s.phaseTaps) + size_t(i / F)] = float(s.dacFir[size_t(i)]);
    if(F > 1)
    {
        // the DAC stage already stops everything above 0.546 fs by 54 dB, so this one only adds about 40 dB more
        s.decimTaps = 18 * 2 * F + 1;
        const std::vector<MaskPoint> m{{0.0, 0.0}, {0.53, 0.0}, {0.65, -45.0}, {1.0, -60.0}};
        const auto d = designFir(m, Ro, sampleRate, s.decimTaps, 3.8);
        s.decim.assign(size_t(roundUp4(s.decimTaps)), 0.0f);
        std::copy(d.begin(), d.end(), s.decim.begin());
    }
    else s.decimTaps = 1;
    s.decimPad = F > 1 ? roundUp4(s.decimTaps) : 4;
    s.latency = (s.daTaps - 1) / 2 / F + (F > 1 ? (s.decimTaps - 1) / 2 / F : 0);
    const int ring = ceilPow2(s.latency + 2);
    s.dryMask = ring - 1;
    s.ch = std::make_unique<Impl::Channel[]>(size_t(channels));
    s.gainCh.assign(size_t(channels), 1.0);
    for(int c = 0; c < channels; ++c)
    {
        auto& x = s.ch[c];
        x.hist.assign(size_t(2 * s.phaseTaps + 4), 0.0f);
        x.ring.assign(size_t(2 * s.decimPad), 0.0f);
        x.dry.assign(size_t(ring), 0.0f);
        x.rng.seed(0x9e3779b9u * uint32_t(c + 1));
    }
    s.apply();
    m_impl = std::move(impl);
    return true;
}

void OutputStage::setParams(const OutputParams& params)
{
    if(!m_impl) return;
    auto& s = *m_impl;
    OutputParams q = params; q.converterRate = s.p.converterRate;
    s.p = q; s.apply();
}
const OutputParams& OutputStage::params() const { static const OutputParams none; return m_impl ? m_impl->p : none; }
bool OutputStage::enabled() const { return m_impl && m_impl->target; }
int OutputStage::latencyFrames() const { return enabled() ? m_impl->latency : 0; }
double OutputStage::fullScaleVolts() const { const auto& p = params(); return p.dacPeakVolts * p.stageGain; }
double OutputStage::fullScaleDbu() const { return 20.0 * std::log10(fullScaleVolts() / std::sqrt(2.0) / 0.7745966692414834); }

double OutputStage::linearResponseDb(const double hz) const
{
    if(!m_impl) return 0.0;
    const auto& s = *m_impl;
    const double Ro = s.rate * s.factor, w = 2 * pi * hz / Ro;
    double re = 0, im = 0;
    for(int k = 0; k < s.daTaps; ++k) { re += s.dacFir[size_t(k)] / s.factor * std::cos(w * k); im -= s.dacFir[size_t(k)] / s.factor * std::sin(w * k); }
    double db = 20 * std::log10(std::hypot(re, im));
    if(s.factor > 1)
    {
        re = im = 0;
        for(int k = 0; k < s.decimTaps; ++k) { re += s.decim[size_t(k)] * std::cos(w * k); im -= s.decim[size_t(k)] * std::sin(w * k); }
        db += 20 * std::log10(std::hypot(re, im));
    }
    const auto& b = s.ch[0].lp;   // analog low-pass biquad evaluated at Ro
    const double cw = std::cos(w), sw = std::sin(w), c2 = std::cos(2 * w), s2 = std::sin(2 * w);
    const double nr = b.b0 + b.b1 * cw + b.b2 * c2, ni = -(b.b1 * sw + b.b2 * s2);
    const double dr = 1 + b.a1 * cw + b.a2 * c2, di = -(b.a1 * sw + b.a2 * s2);
    db += 20 * std::log10(std::hypot(nr, ni) / std::hypot(dr, di));
    return db;
}

void OutputStage::reset()
{
    if(!m_impl) return;
    auto& s = *m_impl;
    s.mix = 0;   // a reset restarts the fade exactly like a freshly prepared stage
    for(int c = 0; c < s.channels; ++c)
    {
        auto& x = s.ch[c];
        std::fill(x.dry.begin(), x.dry.end(), 0.0f);
        x.pos = x.rpos = x.dpos = 0;
        x.rng.seed(0x9e3779b9u * uint32_t(c + 1));
        x.clearCircuit();
    }
}

void OutputStage::setEnabled(const bool on)
{
    if(!m_impl) return;
    auto& s = *m_impl;
    if(on == s.target) return;
    if(on && s.mix == 0.0f) for(int c = 0; c < s.channels; ++c) s.ch[c].clearCircuit();
    s.target = on;
}

void OutputStage::process(float* const* const channels, const int frames)
{
    if(!m_impl || frames <= 0) return;
    auto& s = *m_impl;
    const int C = s.channels, F = s.factor, P = s.phaseTaps, Td = s.decimPad;
    const float step = 1.0f / float(fadeFrames);
    const float goal = s.target ? 1.0f : 0.0f;
    constexpr int maxPair = 64;
    double dac[maxPair], raw[maxPair];
    for(int n = 0; n < frames; ++n)
    {
        for(int c = 0; c < C; ++c)   // the dry delay always runs, so switching on starts warm
        {
            auto& x = s.ch[c];
            x.dpos = (x.dpos + 1) & size_t(s.dryMask);
            x.dry[x.dpos] = channels[c][n];
        }
        if(s.mix == goal && goal == 0.0f) continue;   // off: nothing is touched
        if(s.mix < goal) s.mix = std::min(goal, s.mix + step); else if(s.mix > goal) s.mix = std::max(goal, s.mix - step);

        for(int c = 0; c < C; ++c)
        {
            auto& x = s.ch[c];
            double a = double(channels[c][n]);
            if(s.p.deemphasis) a = x.deemph.process(a);
            if(s.noiseRms > 0) a += s.noiseRms * x.rng.next();
            raw[c] = a;
        }
        for(int c = 0; c < C; ++c)   // converter pair: gain mismatch and crosstalk
        {
            const int partner = c ^ 1;
            dac[c] = s.gainCh[size_t(c)] * raw[c] + (partner < C ? s.xt * raw[partner] : 0.0);
        }
        // The four phases of each channel's interpolation filter are independent dot products of one history, and the two channels' decimation
        // filters are independent too: they are computed side by side (dot4x4, dot4x2), each exactly as dot4 computes it, so the output is the same to the bit.
        double outs[maxPair];
        if(C == 2 && F == 4)
        {   // the usual stereo pair at 44.1 / 48 kHz: the two channels' circuit recurrences side by side, on local copies of their state (each channel's
            // arithmetic is the general path's, statement for statement; only the interleaving differs, so the out-of-order core overlaps the two chains)
            auto& x0 = s.ch[0]; auto& x1 = s.ch[1];
            const float vin0 = float(x0.input.process(dac[0] * s.p.dacPeakVolts));
            const float vin1 = float(x1.input.process(dac[1] * s.p.dacPeakVolts));
            x0.pos = x0.pos == 0 ? size_t(P - 1) : x0.pos - 1; x0.hist[x0.pos] = vin0; x0.hist[x0.pos + size_t(P)] = vin0;
            x1.pos = x1.pos == 0 ? size_t(P - 1) : x1.pos - 1; x1.hist[x1.pos] = vin1; x1.hist[x1.pos + size_t(P)] = vin1;
            float a0[4], a1[4];
            dot4x4(s.phase.data(), size_t(P), x0.hist.data() + x0.pos, P, a0);
            dot4x4(s.phase.data(), size_t(P), x1.hist.data() + x1.pos, P, a1);
            double la0 = x0.lastAmp, la1 = x1.lastAmp, sl0 = x0.slew, sl1 = x1.slew, gb0 = x0.gbw, gb1 = x1.gbw;
            Biquad lp0 = x0.lp, lp1 = x1.lp;
            size_t rp0 = x0.rpos, rp1 = x1.rpos;
            float* const ring0 = x0.ring.data(); float* const ring1 = x1.ring.data();
            const double gain = s.p.stageGain, slewStep = s.slewStep, gbwA = s.gbwA;
            for(int ph = 0; ph < 4; ++ph)
            {
                const double amp0 = gain * double(a0[ph]), amp1 = gain * double(a1[ph]);
                double y0 = s.curve.apply(amp0, la0), y1 = s.curve.apply(amp1, la1);
                la0 = amp0; la1 = amp1;
                const double d0 = std::clamp(y0 - sl0, -slewStep, slewStep), d1 = std::clamp(y1 - sl1, -slewStep, slewStep);
                sl0 += d0; sl1 += d1;
                y0 = lp0.process(sl0); y1 = lp1.process(sl1);
                gb0 += gbwA * (y0 - gb0); gb1 += gbwA * (y1 - gb1);
                rp0 = rp0 == 0 ? size_t(Td - 1) : rp0 - 1; rp1 = rp1 == 0 ? size_t(Td - 1) : rp1 - 1;
                ring0[rp0] = float(gb0); ring0[rp0 + size_t(Td)] = float(gb0);
                ring1[rp1] = float(gb1); ring1[rp1 + size_t(Td)] = float(gb1);
            }
            x0.lastAmp = la0; x1.lastAmp = la1; x0.slew = sl0; x1.slew = sl1; x0.gbw = gb0; x1.gbw = gb1;
            x0.lp = lp0; x1.lp = lp1; x0.rpos = rp0; x1.rpos = rp1;
        }
        else for(int c = 0; c < C; ++c)
        {
            auto& x = s.ch[c];
            const float vin = float(x.input.process(dac[c] * s.p.dacPeakVolts));
            x.pos = x.pos == 0 ? size_t(P - 1) : x.pos - 1;
            x.hist[x.pos] = vin; x.hist[x.pos + size_t(P)] = vin;
            const float* h = x.hist.data() + x.pos;
            float accs[4];
            if(F == 4) dot4x4(s.phase.data(), size_t(P), h, P, accs);
            else for(int ph = 0; ph < F; ++ph) accs[ph] = dot4(s.phase.data() + size_t(ph) * size_t(P), h, P);
            double last = 0;
            for(int ph = 0; ph < F; ++ph)
            {
                const double amp = s.p.stageGain * double(accs[ph]);
                double y = s.curve.apply(amp, x.lastAmp);
                x.lastAmp = amp;
                const double d = std::clamp(y - x.slew, -s.slewStep, s.slewStep);   // op-amp output slew limit
                x.slew += d;
                y = x.lp.process(x.slew);
                x.gbw += s.gbwA * (y - x.gbw);                                      // closed-loop pole GBW / gain
                last = x.gbw;
                if(F > 1)
                {
                    x.rpos = x.rpos == 0 ? size_t(Td - 1) : x.rpos - 1;
                    x.ring[x.rpos] = float(last); x.ring[x.rpos + size_t(Td)] = float(last);
                }
            }
            outs[c] = last;
        }
        if(F > 1)
        {
            int c = 0;
            for(; c + 1 < C; c += 2)
            {
                float r0, r1;
                dot4x2(s.decim.data(), s.ch[c].ring.data() + s.ch[c].rpos, s.decim.data(), s.ch[c + 1].ring.data() + s.ch[c + 1].rpos, Td, r0, r1);
                outs[c] = double(r0); outs[c + 1] = double(r1);
            }
            for(; c < C; ++c) outs[c] = double(dot4(s.decim.data(), s.ch[c].ring.data() + s.ch[c].rpos, Td));
        }
        for(int c = 0; c < C; ++c)
        {
            auto& x = s.ch[c];
            const double vload = x.output.process(outs[c]);
            const float model = float(vload * s.scale);
            const float dryDelayed = x.dry[(x.dpos - size_t(s.latency)) & size_t(s.dryMask)];
            channels[c][n] = s.mix >= 1.0f ? model : s.mix * model + (1.0f - s.mix) * dryDelayed;
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
struct InputStage::Impl
{
    struct Channel
    {
        std::vector<float> hist;
        size_t pos = 0;
        Coupling input;
        double lastIn = 0, hpState = 0;
        Rng rng;
        void clearCircuit() { input.reset(); lastIn = 0; hpState = 0; }
    };
    InputParams p;
    double rate = 44100;
    int channels = 0, taps = 33, centre = 16, tapsPad = 36;
    std::vector<double> fir;
    std::vector<float> firF;
    std::unique_ptr<Channel[]> ch;
    std::vector<double> gainCh;
    RailCurve curve;
    double bufferGain = 1, hpG = 0, noiseRms = 0, xt = 0;
    bool target = false;
    float mix = 0;

    void apply()
    {
        bufferGain = p.adcPeakVolts / p.hostFullScaleVolts;
        curve.set(p.adcPeakVolts, p.adcPeakVolts, p.kneeFraction);
        const double fc = p.highPassHz * (p.converterRate / 48000.0);
        hpG = std::tan(pi * std::min(fc, 0.45 * rate) / rate);
        noiseRms = p.noiseOn ? std::pow(10.0, p.noiseDb / 20.0) : 0.0;
        xt = std::pow(10.0, p.crosstalkDb / 20.0);
        for(int c = 0; c < channels; ++c)
        {
            ch[c].input.prepare(p.sourceOhms, p.couplingFarads, p.inputOhms, rate);
            gainCh[c] = std::pow(10.0, ((c % 2 == 0) ? 0.5 : -0.5) * p.channelMismatchDb / 20.0);
            ch[c].clearCircuit();
        }
    }
};

InputStage::InputStage() = default;
InputStage::~InputStage() = default;
InputStage::InputStage(InputStage&&) noexcept = default;
InputStage& InputStage::operator=(InputStage&&) noexcept = default;

bool InputStage::prepare(const double sampleRate, const int maxBlock, const int channels, const InputParams& params)
{
    if(!(sampleRate >= 32000.0 && sampleRate <= 400000.0) || channels < 1 || channels > 64 || maxBlock < 0) return false;
    auto impl = std::make_unique<Impl>();
    auto& s = *impl;
    s.p = params; s.rate = sampleRate; s.channels = channels;
    s.taps = std::clamp(oddAtLeast(int(std::lround(33.0 * sampleRate / params.converterRate))), 25, 401);
    s.centre = s.taps / 2;
    s.fir = designFir(adcMask(), sampleRate, params.converterRate, s.taps, 4.0);
    s.tapsPad = roundUp4(s.taps);
    s.firF.assign(size_t(s.tapsPad), 0.0f);
    for(int i = 0; i < s.taps; ++i) s.firF[size_t(i)] = float(s.fir[size_t(i)]);
    s.ch = std::make_unique<Impl::Channel[]>(size_t(channels));
    s.gainCh.assign(size_t(channels), 1.0);
    for(int c = 0; c < channels; ++c) { s.ch[c].hist.assign(size_t(2 * s.tapsPad + 4), 0.0f); s.ch[c].rng.seed(0x85ebca6bu * uint32_t(c + 1)); }
    s.apply();
    m_impl = std::move(impl);
    return true;
}

void InputStage::setParams(const InputParams& params)
{
    if(!m_impl) return;
    InputParams q = params; q.converterRate = m_impl->p.converterRate;
    m_impl->p = q; m_impl->apply();
}
const InputParams& InputStage::params() const { static const InputParams none; return m_impl ? m_impl->p : none; }
bool InputStage::enabled() const { return m_impl && m_impl->target; }
int InputStage::latencyFrames() const { return enabled() ? m_impl->centre : 0; }
double InputStage::linearResponseDb(const double hz) const
{
    if(!m_impl) return 0.0;
    const auto& s = *m_impl;
    const double w = 2 * pi * hz / s.rate;
    double re = 0, im = 0;
    for(int k = 0; k < s.taps; ++k) { re += s.fir[size_t(k)] * std::cos(w * k); im -= s.fir[size_t(k)] * std::sin(w * k); }
    return 20 * std::log10(std::hypot(re, im));
}

void InputStage::reset()
{
    if(!m_impl) return;
    auto& s = *m_impl;
    s.mix = 0;   // a reset restarts the fade exactly like a freshly prepared stage
    for(int c = 0; c < s.channels; ++c)
    {
        auto& x = s.ch[c];
        std::fill(x.hist.begin(), x.hist.end(), 0.0f); x.pos = 0;
        x.rng.seed(0x85ebca6bu * uint32_t(c + 1));
        x.clearCircuit();
    }
}

void InputStage::setEnabled(const bool on)
{
    if(!m_impl) return;
    auto& s = *m_impl;
    if(on == s.target) return;
    if(on && s.mix == 0.0f) for(int c = 0; c < s.channels; ++c) s.ch[c].clearCircuit();
    s.target = on;
}

void InputStage::process(float* const* const channels, const int frames)
{
    if(!m_impl || frames <= 0) return;
    auto& s = *m_impl;
    const int C = s.channels, T = s.tapsPad;
    const float step = 1.0f / float(fadeFrames);
    const float goal = s.target ? 1.0f : 0.0f;
    constexpr int maxPair = 64;
    double adc[maxPair];
    const double norm = 1.0 / s.p.adcPeakVolts;
    for(int n = 0; n < frames; ++n)
    {
        if(s.mix == goal && goal == 0.0f)
        {
            // off: keep the history warm only (the dry sample of a later fade-in)
            for(int c = 0; c < C; ++c)
            {
                auto& x = s.ch[c];
                const float in = channels[c][n];
                x.pos = x.pos == 0 ? size_t(T - 1) : x.pos - 1;
                x.hist[x.pos] = in; x.hist[x.pos + size_t(T)] = in;
            }
            continue;
        }
        if(s.mix < goal) s.mix = std::min(goal, s.mix + step); else if(s.mix > goal) s.mix = std::max(goal, s.mix - step);
        for(int c = 0; c < C; ++c)
        {
            auto& x = s.ch[c];
            const double in = double(channels[c][n]);
            // host float -> volts -> input coupling -> buffer -> soft clip at the ADC full scale -> ADC high-pass
            const double v = x.input.process(in * s.p.hostFullScaleVolts) * s.bufferGain;
            const double clipped = s.curve.apply(v, x.lastIn);
            x.lastIn = v;
            const double hv = (clipped - x.hpState) * s.hpG / (1.0 + s.hpG);   // TPT one-pole
            const double lp = hv + x.hpState;
            x.hpState = lp + hv;
            const double hp = clipped - lp;
            adc[c] = hp * norm;
            // the history keeps the converter-side signal; the dry path needs the raw host sample at the centre
            x.pos = x.pos == 0 ? size_t(T - 1) : x.pos - 1;
            x.hist[x.pos] = float(adc[c]); x.hist[x.pos + size_t(T)] = float(adc[c]);
        }
        float dots[maxPair];   // the channels' decimation filters side by side (dot4x2: each exactly dot4)
        {
            int c = 0;
            for(; c + 1 < C; c += 2) dot4x2(s.firF.data(), s.ch[c].hist.data() + s.ch[c].pos, s.firF.data(), s.ch[c + 1].hist.data() + s.ch[c + 1].pos, T, dots[c], dots[c + 1]);
            for(; c < C; ++c) dots[c] = dot4(s.firF.data(), s.ch[c].hist.data() + s.ch[c].pos, T);
        }
        for(int c = 0; c < C; ++c)
        {
            auto& x = s.ch[c];
            const float* h = x.hist.data() + x.pos;
            double acc = double(dots[c]);
            const int partner = c ^ 1;
            if(partner < C)
            {
                const float* hp = s.ch[partner].hist.data() + s.ch[partner].pos;
                acc += s.xt * double(hp[s.centre]);
            }
            acc *= s.gainCh[size_t(c)];
            if(s.noiseRms > 0) acc += s.noiseRms * x.rng.next();
            const float wet = float(acc);
            // dry for the crossfade: the ADC-side signal at the centre tap, i.e. the same signal without the filter
            channels[c][n] = s.mix >= 1.0f ? wet : s.mix * wet + (1.0f - s.mix) * float(h[s.centre]);
        }
    }
}
}
