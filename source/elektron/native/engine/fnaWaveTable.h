#pragma once

// WAVE: the wavetable of the instrument packs (docs/CONTENT.md (Instrument packs: load ready instruments, not just samples (design, 2026-10-25)) section 7, machine id 109). Independently written FNA code: no MD/MM DSP, no compatibility claim.
//
//   WaveTable      up to 64 frames of one cycle each, stored at 2048 samples, with band-limited copies: one level per octave (11 levels), level n keeps the harmonics up to
//                  (1024 >> n) - 1 (at least 1) and is stored at max(64, 2048 >> n) samples. Built on the message thread from a pool buffer of frames x 2048 samples
//                  (the DC of every frame removed); the voice (fnaWave.h) only reads it.
//   buildWaveTable the plan words (below) and the pool -> a table, or null when the buffer is missing or too short.
//   normaliseCycle one single cycle of 64..4096 samples (any length) -> a 2048-sample frame for a table: DC removed, the fundamental's phase aligned (so frames morph without
//                  clicks), the harmonics kept up to the shorter Nyquist, peak -1 dBFS; also the spectral centroid (in harmonics) to order a set from dark to bright.
//                  The pack pipeline's build_wavetables.py does the same in numpy; the page runs this one (engine/fnaStretchWasm.cpp).
//
// Plan words (the same ABI call as a MULTI instrument, load-instrument; the magic says which):
//   [0] magic 'WAVT'   [1] version 1   [2] frames 1..64   [3] decay knob 0..127   [4] level knob 0..127   [5] gain in 1/100 dB   [6] release ms   [7] reserved
//   [8] pool key low 32 bits   [9] pool key high 32 bits
// The pool buffer holds frames x 2048 mono samples (frame 0 first).

#include "fnaSamplePool.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace fna
{
    constexpr int32_t waveTableMagic = 0x57415654;
    constexpr size_t waveTableWords = 10, waveFrameSize = 2048, waveMaxFrames = 64, waveLevels = 11;

    class WaveTable
    {
    public:
        size_t frames = 0;
        // Level `l`: frames x size(l) samples, frame after frame.
        std::array<std::vector<float>, waveLevels> level;
        static constexpr size_t size(const size_t l) { return std::max<size_t>(64, waveFrameSize >> l); }
        // The highest harmonic level `l` still holds.
        static constexpr int kmax(const size_t l) { return std::max(1, int(1024 >> l) - 1); }
        // The richest level whose highest harmonic stays below Nyquist at `hz` (a little under, so the interpolation has room). Always valid.
        [[nodiscard]] static size_t levelFor(const double hz, const double sampleRate)
        {
            const double harmonics = hz > 0.0 ? 0.5 * sampleRate * 0.92 / hz : 1024.0;
            for(size_t l = 0; l < waveLevels; ++l) if(double(kmax(l)) <= harmonics) return l;
            return waveLevels - 1;
        }
        [[nodiscard]] const float* frame(const size_t l, const size_t f) const { return level[l].data() + std::min(f, frames - 1) * size(l); }
    };

    namespace wavedetail
    {
        // In-place radix-2 FFT (size a power of two). `inverse` divides by n.
        inline void fft(std::vector<std::complex<double>>& a, const bool inverse)
        {
            const size_t n = a.size();
            for(size_t i = 1, j = 0; i < n; ++i)
            {
                size_t bit = n >> 1;
                for(; j & bit; bit >>= 1) j ^= bit;
                j ^= bit;
                if(i < j) std::swap(a[i], a[j]);
            }
            for(size_t len = 2; len <= n; len <<= 1)
            {
                const double angle = 2.0 * 3.14159265358979323846 / double(len) * (inverse ? 1.0 : -1.0);
                const std::complex<double> wlen(std::cos(angle), std::sin(angle));
                for(size_t i = 0; i < n; i += len)
                {
                    std::complex<double> w(1.0, 0.0);
                    for(size_t k = 0; k < len / 2; ++k)
                    {
                        const std::complex<double> u = a[i + k], v = a[i + k + len / 2] * w;
                        a[i + k] = u + v; a[i + k + len / 2] = u - v; w *= wlen;
                    }
                }
            }
            if(inverse) for(auto& v : a) v /= double(n);
        }
    }

    // Builds the band-limited levels of `frames` frames of 2048 samples. Message thread.
    inline std::shared_ptr<const WaveTable> makeWaveTable(const int16_t* pcm, const size_t frames)
    {
        if(!pcm || frames == 0 || frames > waveMaxFrames) return nullptr;
        auto table = std::make_shared<WaveTable>();
        table->frames = frames;
        for(size_t l = 0; l < waveLevels; ++l) table->level[l].assign(frames * WaveTable::size(l), 0.0f);
        std::vector<std::complex<double>> spectrum(waveFrameSize);
        for(size_t f = 0; f < frames; ++f)
        {
            for(size_t i = 0; i < waveFrameSize; ++i) spectrum[i] = std::complex<double>(double(pcm[f * waveFrameSize + i]) / 32768.0, 0.0);
            wavedetail::fft(spectrum, false);
            for(size_t l = 0; l < waveLevels; ++l)
            {
                const size_t n = WaveTable::size(l), kmax = size_t(WaveTable::kmax(l));
                std::vector<std::complex<double>> y(n, std::complex<double>(0.0, 0.0));
                const double scale = double(n) / double(waveFrameSize);   // the same harmonic amplitude at a shorter length
                for(size_t k = 1; k <= kmax && k < n / 2; ++k) { y[k] = spectrum[k] * scale; y[n - k] = std::conj(y[k]); }   // the DC (bin 0) stays out
                wavedetail::fft(y, true);
                float* out = table->level[l].data() + f * n;
                for(size_t i = 0; i < n; ++i) out[i] = float(y[i].real());
            }
        }
        return table;
    }

    // `missing` (when given) is 1 if the table's buffer was not in the pool or held fewer than frames x 2048 samples.
    inline std::shared_ptr<const WaveTable> buildWaveTable(const SamplePool& pool, const int32_t* words, const size_t count, size_t* missing = nullptr)
    {
        if(missing) *missing = 0;
        if(!words || count < waveTableWords || words[0] != waveTableMagic || words[1] != 1) return nullptr;
        const size_t frames = size_t(std::clamp<int32_t>(words[2], 0, int32_t(waveMaxFrames)));
        const uint64_t key = uint64_t(uint32_t(words[8])) | (uint64_t(uint32_t(words[9])) << 32);
        const auto buffer = pool.get(key);
        if(!frames || !buffer || buffer->pcm.size() < frames * waveFrameSize) { if(missing) *missing = 1; return nullptr; }
        return makeWaveTable(buffer->pcm.data(), frames);
    }

    // `out` receives waveFrameSize floats. False for a length outside 64..4096 or a silent cycle.
    inline bool normaliseCycle(const float* x, const size_t n, float* out, double* centroid = nullptr)
    {
        if(!x || !out || n < 64 || n > 4096) return false;
        const size_t top = std::min<size_t>(n / 2, waveFrameSize / 2 - 1);
        std::vector<double> cosT(n), sinT(n);
        for(size_t j = 0; j < n; ++j) { const double a = 2.0 * 3.14159265358979323846 * double(j) / double(n); cosT[j] = std::cos(a); sinT[j] = std::sin(a); }
        std::vector<std::complex<double>> X(top + 1, std::complex<double>(0.0, 0.0));
        double sum = 0.0, weighted = 0.0, biggest = 0.0;
        for(size_t k = 1; k <= top; ++k)
        {
            double re = 0.0, im = 0.0;
            for(size_t i = 0; i < n; ++i) { const size_t j = (k * i) % n; re += double(x[i]) * cosT[j]; im -= double(x[i]) * sinT[j]; }
            X[k] = std::complex<double>(re, im);
            const double m = std::abs(X[k]); sum += m; weighted += double(k) * m; biggest = std::max(biggest, m);
        }
        if(!(sum > 1e-9)) return false;
        double theta = 0.0;
        if(top >= 1 && std::abs(X[1]) > 1e-6 * biggest) theta = std::arg(X[1]) + 1.57079632679489661923;   // the fundamental becomes a sine: a rising zero crossing at the start
        std::vector<std::complex<double>> Y(waveFrameSize, std::complex<double>(0.0, 0.0));
        const double scale = double(waveFrameSize) / double(n);
        for(size_t k = 1; k <= top; ++k)
        {
            Y[k] = X[k] * std::polar(scale, -double(k) * theta);
            Y[waveFrameSize - k] = std::conj(Y[k]);
        }
        wavedetail::fft(Y, true);
        double peak = 0.0;
        for(size_t i = 0; i < waveFrameSize; ++i) peak = std::max(peak, std::abs(Y[i].real()));
        if(!(peak > 1e-12)) return false;
        const double gain = std::pow(10.0, -1.0 / 20.0) / peak;
        for(size_t i = 0; i < waveFrameSize; ++i) out[i] = float(Y[i].real() * gain);
        if(centroid) *centroid = weighted / sum;
        return true;
    }
}
