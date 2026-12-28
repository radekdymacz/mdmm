#pragma once
// RateConverter (R1 of docs/HOSTING.md 7a, 2026-10-28): the one rational converter between the fixed 44,100 Hz internal clock and a project or host
// rate P in {44100, 48000, 88200, 96000}, in either direction, mono or stereo. It generalises the two converters it replaces and keeps their arithmetic
// to the bit: HostResampler (44.1 -> P, pull model, 80-tap Kaiser sinc, docs/HOSTING.md (Host output resampler)) and HostInputResampler (P -> 44.1, eager push model,
// 88 / 176-tap Kaiser sinc with the cutoff at the internal Nyquist, docs/HOSTING.md (Host audio input (INP machines and the RAM recorder))); both are thin wrappers over it now, and fnaHostResamplerTest,
// fnaHostInputResamplerTest and fnaMixGoldenTest (golden48) prove nothing moved. New here: 88.2 kHz (147/294: an up table of 294 rows, a down
// kernel of 160 taps), one channel, a pull face for the down direction (inputFramesFor + process), and the down direction's delay as a parameter
// (44 internal frames for the host input's causality margin, 40 for a pull chain where the margin is not needed).
//
// * 44,100 to 44,100 is an exact, zero-latency bit-for-bit pass-through in both directions.
// * Up (44.1 -> P): output k is the input evaluated at 147 k / den input frames; the phase is the integer remainder (k * 147) mod den, never a float
//   accumulator; one row of the table per phase (den rows), each an 80-tap windowed sinc with unity DC gain; group delay exactly 40 input frames.
// * Down (P -> 44.1): internal frame m is the host signal at (m - delay) * den / 147 host frames; the phase is the integer remainder; 147 rows, each
//   2 * half taps (half = 44 at 48 kHz, 80 at 88.2 kHz, 88 at 96 kHz: the same 40 internal frames of transition rounded up to eights); the frame is
//   produced as soon as its kernel window has arrived (eager), into a FIFO.
// * prepare() allocates (the table); everything else is allocation- and lock-free.
#include "fnaHostFrameClock.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace fna
{
    class RateConverter
    {
    public:
        static constexpr uint32_t internalRate = HostFrameClock::internalRate;   // 44100
        static constexpr uint32_t upHalfTaps = 40, upTaps = 2 * upHalfTaps;
        static constexpr uint32_t downPhases = 147;
        static constexpr uint32_t downDelayHostInput = 44;   // HostInputResampler's causality margin (docs/HOSTING.md (Host audio input (INP machines and the RAM recorder)))
        static constexpr uint32_t downDelayPull = 40;        // a pull chain needs none
        static constexpr double kaiserBeta = 11.0;
        static constexpr uint32_t maxChannels = 2;
        static constexpr uint32_t fifoCapacity = 4096;       // down direction: output frames the FIFO holds

        static constexpr bool validRate(const uint32_t rate) { return rate == 44100 || rate == 48000 || rate == 88200 || rate == 96000; }

        // from -> to; exactly one of them is 44,100 (or both: pass-through); 1 or 2 channels; downDelay only matters for P -> 44.1.
        // Rejects anything else and then changes nothing.
        bool prepare(const uint32_t from, const uint32_t to, const uint32_t channels, const uint32_t downDelay = downDelayPull)
        {
            if(!validRate(from) || !validRate(to) || (from != internalRate && to != internalRate) || channels < 1 || channels > maxChannels) return false;
            if(downDelay < upHalfTaps || downDelay > 64) return false;
            const bool up = from == internalRate;
            const uint32_t other = up ? to : from;
            std::vector<float> table;
            uint32_t den = 1, half = 0;
            if(other != internalRate)
            {
                den = other / 300;                           // 160, 294, 320 (147 = 44100 / 300)
                if(up)
                {
                    table.assign(size_t(den) * upTaps, 0.0f);
                    buildUpTable(table.data(), den);
                }
                else
                {
                    half = downHalfFor(other);
                    table.assign(size_t(downPhases) * 2 * half, 0.0f);
                    buildDownTable(table.data(), half, double(internalRate) / double(other));
                }
            }
            m_table.swap(table);
            m_from = from; m_to = to; m_channels = channels; m_up = up; m_den = den; m_half = half; m_delay = downDelay;
            clearState();
            return true;
        }
        // Back to frame zero with silent history (a new epoch); keeps the rates.
        bool reset()
        {
            if(!m_from) return false;
            clearState();
            return true;
        }

        [[nodiscard]] bool prepared() const { return m_from != 0; }
        [[nodiscard]] uint32_t inputRate() const { return m_from; }
        [[nodiscard]] uint32_t outputRate() const { return m_to; }
        [[nodiscard]] uint32_t channels() const { return m_channels; }
        [[nodiscard]] bool isUp() const { return m_up; }
        [[nodiscard]] bool passThrough() const { return m_from == m_to; }
        [[nodiscard]] uint64_t inputFramesConsumed() const { return m_pushed; }
        [[nodiscard]] uint64_t outputFramesProduced() const { return m_produced; }
        // The converter's fixed group delay in internal (44.1 kHz) frames: 40 up, the chosen delay down, 0 in pass-through.
        [[nodiscard]] uint32_t latencyInternalFrames() const { return !m_from || passThrough() ? 0 : m_up ? upHalfTaps : m_delay; }
        // Up: ceil((internalPipelineFrames + 40) * P / 44100) in host frames, rounded once (host latency reporting). 0 if unprepared / overflow / not up.
        [[nodiscard]] uint32_t totalLatencyOutputFrames(const uint32_t internalPipelineFrames) const
        {
            if(!m_from || !m_up) return 0;
            const uint64_t internal = uint64_t(internalPipelineFrames) + latencyInternalFrames();
            const uint64_t frames = passThrough() ? internal : scaleCeil(internal, m_den, 147);
            return frames > 0xffffffffu ? 0 : uint32_t(frames);
        }

        // ---- the pull face (both directions): exactly this many input frames for the next `outFrames` outputs ---------------------------------
        [[nodiscard]] uint32_t inputFramesFor(const uint32_t outFrames) const
        {
            if(!m_from || !outFrames) return 0;
            if(passThrough()) return outFrames;
            if(m_up)
            {
                const uint64_t last = scaleCeil(m_produced + outFrames - 1, 147, m_den);   // ceil(k * 147 / den), k = index of the last output
                return uint32_t(last - m_pushed);
            }
            // down: the last wanted internal frame m needs host frames up to q(m) + half (its whole kernel window)
            const int64_t m = int64_t(m_produced) + int64_t(outFrames) - 1 - int64_t(m_count);   // the FIFO already holds m_count of them
            if(outFrames <= m_count) return 0;
            const int64_t need = hostIndexOf(m) + int64_t(m_half) + 1 - int64_t(m_pushed);
            return need > 0 ? uint32_t(need) : 0;
        }
        [[nodiscard]] uint32_t maxInputFramesFor(const uint32_t outFrames) const
        {
            if(!m_from) return 0;
            if(passThrough()) return outFrames;
            if(m_up) return uint32_t((uint64_t(outFrames) * 147 + m_den - 1) / m_den);
            return uint32_t((uint64_t(outFrames) * m_den + downPhases - 1) / downPhases) + 2 * m_half + 2;
        }
        // in / out: one pointer per channel (channels() of them; a stereo converter accepts out[1] == nullptr to drop the right channel). inFrames must
        // equal inputFramesFor(outFrames) exactly, else nothing happens and false is returned. Output may alias input only in pass-through.
        bool process(const float* const* in, const uint32_t inFrames, float* const* out, const uint32_t outFrames)
        {
            if(!m_from) return false;
            if(!outFrames && !inFrames) return true;   // nothing to do (a zero-length host block)
            if(!out || !out[0] || inFrames != inputFramesFor(outFrames)) return false;
            if(inFrames && (!in || !in[0] || (m_channels == 2 && !in[1]))) return false;
            if(passThrough())
            {
                for(uint32_t c = 0; c < m_channels; ++c) if(out[c] && out[c] != in[c]) std::memmove(out[c], in[c], size_t(outFrames) * sizeof(float));
                m_pushed += outFrames; m_produced += outFrames;
                return true;
            }
            if(m_up) return processUp(in, inFrames, out, outFrames);
            if(!push(in, inFrames)) return false;
            return pull(out, outFrames);
        }

        // ---- the push / pull face (down direction; up accepts push for symmetry but produces only through process) --------------------------------
        // Takes `frames` input frames (null `in` or a null channel is silence; a stereo converter with in[1] null repeats the left channel).
        // False and nothing happens when unprepared, when up, or when the FIFO could not hold the result.
        bool push(const float* const* in, const uint32_t frames)
        {
            if(!m_from || (m_up && !passThrough()) || m_count + frames > fifoCapacity) return false;   // pass-through serves both faces
            const float* l = in ? in[0] : nullptr;
            const float* r = in ? (m_channels == 2 ? (in[1] ? in[1] : l) : nullptr) : nullptr;
            if(passThrough())
            {
                for(uint32_t n = 0; n < frames; ++n) put(l ? l[n] : 0.0f, r ? r[n] : 0.0f);
                m_pushed += frames; m_produced += frames;
                return true;
            }
            for(uint32_t n = 0; n < frames; ++n)
            {
                pushInput(l ? l[n] : 0.0f, r ? r[n] : 0.0f);
                m_silentRun = l ? 0 : m_silentRun + 1;   // trailing input frames that were supplied as silence
                const int64_t newest = int64_t(m_pushed) - 1;
                for(;;)
                {
                    const int64_t t = (int64_t(m_produced) - int64_t(m_delay)) * int64_t(m_den);
                    int64_t q = t / int64_t(downPhases);
                    int64_t rest = t - q * int64_t(downPhases);
                    if(rest < 0) { rest += downPhases; --q; }
                    if(q + int64_t(m_half) > newest) break;   // the kernel reaches an input frame that has not arrived yet
                    const uint32_t taps = 2 * m_half;
                    // the whole kernel window lies in the trailing silence: the dot product is exactly 0
                    if(int64_t(m_silentRun) >= newest - q + int64_t(m_half)) { put(0.0f, 0.0f); ++m_produced; continue; }
                    const float* row = m_table.data() + size_t(rest) * taps;
                    const uint32_t start = uint32_t(uint64_t(q - int64_t(m_half) + 1) & (ringSize - 1));
                    put(dot(row, m_ring[0] + start, taps), m_channels == 2 ? dot(row, m_ring[1] + start, taps) : 0.0f);
                    ++m_produced;
                }
            }
            return true;
        }
        [[nodiscard]] uint32_t available() const { return m_count; }
        // Moves `frames` output frames out of the FIFO (frames <= available(), else false and nothing happens); out[1] may be null.
        bool pull(float* const* out, const uint32_t frames)
        {
            if(!m_from || (m_up && !passThrough()) || frames > m_count || (frames && (!out || !out[0]))) return false;
            for(uint32_t n = 0; n < frames; ++n)
            {
                out[0][n] = m_fifo[0][m_read];
                if(m_channels == 2 && out[1]) out[1][n] = m_fifo[1][m_read];
                m_read = (m_read + 1) & (fifoCapacity - 1);
            }
            m_count -= frames;
            return true;
        }

        // Frequency response magnitude of one kernel row (measurement only): up at phase p (1..den) and cycles per input frame; down at rest (0..146) and
        // cycles per input (host) frame.
        [[nodiscard]] double kernelResponse(const uint32_t phaseOrRest, const double cyclesPerInputFrame) const
        {
            if(m_table.empty()) return 0.0;
            const uint32_t taps = m_up ? upTaps : 2 * m_half;
            const float* row = nullptr;
            if(m_up) { if(phaseOrRest < 1 || phaseOrRest > m_den) return 0.0; row = m_table.data() + size_t(phaseOrRest - 1) * taps; }
            else { if(phaseOrRest >= downPhases) return 0.0; row = m_table.data() + size_t(phaseOrRest) * taps; }
            double re = 0, im = 0;
            for(uint32_t j = 0; j < taps; ++j)
            {
                const double a = 6.283185307179586 * cyclesPerInputFrame * double(j);
                re += row[j] * std::cos(a); im -= row[j] * std::sin(a);
            }
            return std::sqrt(re * re + im * im);
        }
        [[nodiscard]] uint32_t upPhases() const { return m_up ? m_den : 0; }
        [[nodiscard]] uint32_t downHalf() const { return m_up ? 0 : m_half; }
        static constexpr uint32_t downHalfFor(const uint32_t rate) { return rate == 48000 ? 44 : rate == 88200 ? 80 : rate == 96000 ? 88 : 0; }

    private:
        static constexpr uint32_t ringSize = 256;   // power of two >= the longest kernel (176 taps)
        static_assert((ringSize & (ringSize - 1)) == 0 && ringSize >= 176, "ring");

        static double besselI0(const double x)
        {
            double sum = 1, term = 1;
            const double q = x * x * 0.25;
            for(int k = 1; k < 80; ++k) { term *= q / (double(k) * k); sum += term; if(term < sum * 1e-18) break; }
            return sum;
        }
        // Up: row k (1..den) holds the kernel for the fractional position f = k / den (input frames). Taps oldest-first: tap j sits at d = j - 39 - f
        // from the interpolation point. Rows are normalised to unity DC gain. (HostResampler built the same rows on a 320 grid at p = k * 320 / den:
        // f = p / 320 = k / den exactly, so the coefficients are the same bits.)
        static void buildUpTable(float* table, const uint32_t den)
        {
            const double pi = 3.141592653589793;
            const double invI0 = 1.0 / besselI0(kaiserBeta);
            for(uint32_t k = 1; k <= den; ++k)
            {
                const double f = double(k) / double(den);
                double h[upTaps], sum = 0;
                for(uint32_t j = 0; j < upTaps; ++j)
                {
                    const double d = double(j) - double(upHalfTaps - 1) - f;
                    const double u = d / upHalfTaps;
                    const double sinc = d == 0.0 ? 1.0 : std::sin(pi * d) / (pi * d);
                    const double w = std::fabs(u) >= 1.0 ? 0.0 : besselI0(kaiserBeta * std::sqrt(1.0 - u * u)) * invI0;
                    h[j] = sinc * w; sum += h[j];
                }
                for(uint32_t j = 0; j < upTaps; ++j) table[size_t(k - 1) * upTaps + j] = float(h[j] / sum);
            }
        }
        // Down: row `rest` (0..146) holds the kernel for the fractional input position f = rest / 147; tap j at d = f + half - 1 - j; cutoff = the
        // internal Nyquist as a fraction of the input rate, times two. Unity DC gain per row.
        static void buildDownTable(float* const table, const uint32_t half, const double cutoff)
        {
            const double pi = 3.141592653589793;
            const double invI0 = 1.0 / besselI0(kaiserBeta);
            const uint32_t taps = 2 * half;
            std::vector<double> h(taps);
            for(uint32_t rest = 0; rest < downPhases; ++rest)
            {
                const double f = double(rest) / downPhases;
                double sum = 0;
                for(uint32_t j = 0; j < taps; ++j)
                {
                    const double d = f + double(half) - 1.0 - double(j);
                    const double u = d / double(half);
                    const double x = pi * cutoff * d;
                    const double sinc = d == 0.0 ? 1.0 : std::sin(x) / x;
                    const double w = std::fabs(u) >= 1.0 ? 0.0 : besselI0(kaiserBeta * std::sqrt(1.0 - u * u)) * invI0;
                    h[j] = sinc * w; sum += h[j];
                }
                for(uint32_t j = 0; j < taps; ++j) table[size_t(rest) * taps + j] = float(h[j] / sum);
            }
        }
        // Eight explicit accumulators: fixed summation order on every compiler/target.
        static float dot(const float* a, const float* b, const uint32_t taps)
        {
            float s[8] = {0, 0, 0, 0, 0, 0, 0, 0};
            for(uint32_t i = 0; i < taps; i += 8)
                for(uint32_t j = 0; j < 8; ++j) s[j] += a[i + j] * b[i + j];
            return ((s[0] + s[4]) + (s[1] + s[5])) + ((s[2] + s[6]) + (s[3] + s[7]));
        }

        // ceil(frames * multiplier / divisor) with every intermediate in uint64_t (divide first, then the remainder's share).
        static uint64_t scaleCeil(const uint64_t frames, const uint32_t multiplier, const uint32_t divisor)
        {
            const uint64_t whole = frames / divisor, rest = frames % divisor;
            return whole * multiplier + (rest * multiplier + divisor - 1) / divisor;
        }
        bool processUp(const float* const* in, const uint32_t inFrames, float* const* out, const uint32_t outFrames)
        {
            uint32_t consumed = 0;
            for(uint32_t n = 0; n < outFrames; ++n)
            {
                const uint64_t need = m_q + (m_r != 0);       // inputs required: ceil(k * 147 / den)
                while(m_pushed < need && consumed < inFrames)
                {
                    pushInput(in[0][consumed], m_channels == 2 ? in[1][consumed] : 0.0f);
                    ++consumed;
                }
                const uint32_t k = m_r ? m_r : m_den;        // 1..den
                const float* row = m_table.data() + size_t(k - 1) * upTaps;
                const uint32_t start = (m_write + ringSize - upTaps) & (ringSize - 1);
                out[0][n] = dot(row, m_ring[0] + start, upTaps);
                if(m_channels == 2 && out[1]) out[1][n] = dot(row, m_ring[1] + start, upTaps);
                m_r += 147;
                if(m_r >= m_den) { m_r -= m_den; ++m_q; }
            }
            m_produced += outFrames;
            return true;
        }
        // Down: the input (host) frame index the kernel of internal frame m is centred on, q(m) = floor((m - delay) * den / 147).
        [[nodiscard]] int64_t hostIndexOf(const int64_t m) const
        {
            const int64_t t = (m - int64_t(m_delay)) * int64_t(m_den);
            int64_t q = t / int64_t(downPhases);
            if(t - q * int64_t(downPhases) < 0) --q;
            return q;
        }
        void pushInput(const float l, const float r)
        {
            m_ring[0][m_write] = m_ring[0][m_write + ringSize] = l;
            m_ring[1][m_write] = m_ring[1][m_write + ringSize] = r;
            m_write = (m_write + 1) & (ringSize - 1);
            ++m_pushed;
        }
        void put(const float l, const float r)
        {
            const uint32_t at = (m_read + m_count) & (fifoCapacity - 1);
            m_fifo[0][at] = l; m_fifo[1][at] = r;
            ++m_count;
        }
        void clearState()
        {
            std::memset(m_ring, 0, sizeof m_ring);
            std::memset(m_fifo, 0, sizeof m_fifo);
            m_write = 0; m_q = 0; m_r = 0; m_pushed = 0; m_produced = 0; m_read = 0; m_count = 0; m_silentRun = 0;
        }

        std::vector<float> m_table;
        uint32_t m_from = 0, m_to = 0, m_channels = 2, m_den = 1, m_half = 0, m_delay = downDelayPull;
        bool m_up = true;
        uint64_t m_q = 0;              // up: floor(k * 147 / den) for the next output k
        uint32_t m_r = 0;              // up: (k * 147) mod den
        uint64_t m_pushed = 0;         // input frames consumed (both directions; the ring's write index when masked)
        uint64_t m_produced = 0;       // output frames produced (the index of the next one), both directions
        uint32_t m_write = 0;
        uint32_t m_read = 0, m_count = 0;
        uint32_t m_silentRun = 0;      // down: trailing input frames supplied as silence (the exact all-zero shortcut)
        float m_ring[maxChannels][2 * ringSize] = {};
        float m_fifo[maxChannels][fifoCapacity] = {};
    };
}
