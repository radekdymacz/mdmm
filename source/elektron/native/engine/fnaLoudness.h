#pragma once
// Loudness and true peak of the master output (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 8, milestone M14): ITU-R BS.1770-4 K-weighting and gated
// loudness, EBU R128 / Tech 3341 (momentary, short-term, integrated) and Tech 3342 (loudness range), the true peak of a 4x interpolator, and
// the DR the Mixer shows (PSR: true peak minus short-term loudness). Written fresh for this product from the published standards.
//
// Two halves with one hand-over. The audio side (process) filters and accumulates; every 100 ms it pushes one slot {mean square, true peak}
// into a 64-slot single-producer single-consumer ring. The reader side (poll, called from the thread that takes the meters) turns the slots
// into M / S / I / LRA / TP / DR. Nothing here allocates, locks or parses in process(); the histograms and the ring are sized in prepare()
// (outside rendering). Both halves cost nothing while the mask is 0 (nobody looks): bit 0 loudness (K-weighting), bit 1 true peak.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fna
{
    class LoudnessMeter
    {
    public:
        static constexpr uint32_t maskLoudness = 1, maskTruePeak = 2;
        static constexpr size_t ringSize = 64;
        static constexpr size_t blocksMomentary = 4, blocksShort = 30;
        static constexpr float none = -200.0f;   // "no value yet" in dB / LUFS words

        struct Readout
        {
            float momentary = none, shortTerm = none, integrated = none, range = 0.0f, truePeakDb = none, dr = none;
        };

        // Outside rendering. Resets everything.
        void prepare(const double rate)
        {
            m_rate = rate > 0 ? rate : 48000.0;
            m_blockLen = std::max<uint32_t>(1, uint32_t(std::llround(m_rate * 0.1)));
            designKWeighting();
            designTruePeak();
            m_histI.assign(bins, Bin{});
            m_histS.assign(bins, Bin{});
            m_head.store(0, std::memory_order_relaxed);
            m_tail = 0;
            clearAudio();
            clearReader();
            m_mask.store(0, std::memory_order_relaxed);   // the request stays; process() starts the audio half clean
        }
        // Any thread. Turning a half on starts it clean.
        void setMask(const uint32_t mask) { m_maskRequest.store(mask & 3u, std::memory_order_relaxed); }
        // Any thread; the reader forgets the integrated loudness, the range and the windows at its next poll.
        void reset() { m_resetRequest.store(true, std::memory_order_release); }

        // Audio thread, in place and read-only. left/right are the master output.
        void process(const float* left, const float* right, const size_t frames)
        {
            const uint32_t mask = m_maskRequest.load(std::memory_order_relaxed);
            if(mask != m_mask.load(std::memory_order_relaxed)) { clearAudio(); m_mask.store(mask, std::memory_order_relaxed); }
            if(!mask || !m_blockLen) return;
            const bool loud = (mask & maskLoudness) != 0, tp = (mask & maskTruePeak) != 0;
            for(size_t i = 0; i < frames; ++i)
            {
                if(loud)
                {
                    const double yl = kWeigh(m_ch[0], left[i]), yr = kWeigh(m_ch[1], right[i]);
                    m_sum += yl * yl + yr * yr;
                }
                if(tp) truePeakSample(left[i], right[i]);
                if(++m_count >= m_blockLen)
                {
                    const size_t h = m_head.load(std::memory_order_relaxed);
                    if(h - m_tail < ringSize)   // a slow reader loses blocks, never blocks the callback
                    {
                        m_slots[h % ringSize] = { float(m_sum / double(m_count)), m_blockPeak };
                        m_head.store(h + 1, std::memory_order_release);
                    }
                    else m_dropped.fetch_add(1, std::memory_order_relaxed);
                    m_sum = 0; m_count = 0; m_blockPeak = 0;
                }
            }
        }

        // Reader thread. Drains the ring and returns the current read-outs.
        Readout poll()
        {
            if(m_resetRequest.exchange(false, std::memory_order_acquire)) { clearReader(); m_tail = m_head.load(std::memory_order_acquire); }
            const size_t head = m_head.load(std::memory_order_acquire);
            while(m_tail != head)
            {
                const Slot s = m_slots[m_tail % ringSize];
                ++m_tail;
                consume(s);
            }
            return m_out;
        }
        uint32_t mask() const { return m_maskRequest.load(std::memory_order_relaxed); }
        uint32_t droppedBlocks() const { return m_dropped.load(std::memory_order_relaxed); }

        // Stateless helpers the tests use.
        static double loudnessOf(const double meanSquare) { return meanSquare > 0 ? -0.691 + 10.0 * std::log10(meanSquare) : -1e9; }

    private:
        struct Slot { float energy = 0, peak = 0; };
        struct Bin { uint32_t count = 0; double energy = 0; };
        struct Biquad { double z1 = 0, z2 = 0; };
        struct Channel { Biquad a, b; };
        static constexpr double binWidth = 0.05, floorLufs = -70.0, ceilLufs = 10.0;
        static constexpr size_t bins = size_t((ceilLufs - floorLufs) / binWidth);
        static constexpr size_t tpTaps = 16, tpPhases = 3;   // 4x: the sample itself plus three interpolated points

        // ---- K-weighting (BS.1770-4 stage 1 shelf and stage 2 high-pass, re-derived for the rate) -----------------------------------
        void designKWeighting()
        {
            const double pi = 3.14159265358979323846;
            {
                const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
                const double K = std::tan(pi * f0 / m_rate), Vh = std::pow(10.0, G / 20.0), Vb = std::pow(Vh, 0.4996667741545416);
                const double a0 = 1.0 + K / Q + K * K;
                m_s1 = { (Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0,
                         2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
            }
            {
                const double f0 = 38.13547087602444, Q = 0.5003270373238773;
                const double K = std::tan(pi * f0 / m_rate);
                const double a0 = 1.0 + K / Q + K * K;
                m_s2 = { 1.0, -2.0, 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
            }
        }
        struct Coef { double b0, b1, b2, a1, a2; };
        static double tdf2(const Coef& c, Biquad& s, const double x)
        {
            const double y = c.b0 * x + s.z1;
            s.z1 = c.b1 * x - c.a1 * y + s.z2;
            s.z2 = c.b2 * x - c.a2 * y;
            return y;
        }
        double kWeigh(Channel& ch, const float x) const { return tdf2(m_s2, ch.b, tdf2(m_s1, ch.a, double(x))); }

        // ---- True peak: 4x polyphase interpolation, 16 taps a phase (Kaiser, beta 6), sum of |taps| bounds the skip test ---------------
        void designTruePeak()
        {
            auto bessel0 = [](double x) { double s = 1, term = 1; for(int k = 1; k < 40; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); s += term; } return s; };
            const double pi = 3.14159265358979323846, beta = 6.0, norm = bessel0(beta);
            m_tpBound = 1.0f;
            for(size_t k = 0; k < tpPhases; ++k)
            {
                const double frac = double(k + 1) / 4.0;
                std::array<double, tpTaps> c{};
                double sum = 0, absSum = 0;
                for(size_t j = 0; j < tpTaps; ++j)
                {
                    const double x = double(j) - double(tpTaps / 2 - 1) - frac;   // tap j relative to the interpolation point
                    const double sinc = std::fabs(x) < 1e-12 ? 1.0 : std::sin(pi * x) / (pi * x);
                    const double u = x / double(tpTaps / 2);
                    c[j] = sinc * (std::fabs(u) < 1.0 ? bessel0(beta * std::sqrt(1.0 - u * u)) / norm : 0.0);
                    sum += c[j];
                }
                for(size_t j = 0; j < tpTaps; ++j) { m_tp[k][j] = float(c[j] / sum); absSum += std::fabs(c[j] / sum); }
                m_tpBound = std::max(m_tpBound, float(absSum));
            }
        }
        void truePeakSample(const float l, const float r)
        {
            m_hl[m_hp] = m_hl[m_hp + tpTaps] = l; m_hr[m_hp] = m_hr[m_hp + tpTaps] = r;
            const float* hl = &m_hl[m_hp + 1];
            const float* hr = &m_hr[m_hp + 1];
            m_hp = (m_hp + 1) % tpTaps;
            // the newest sample is at hl[tpTaps-1]; the interpolated points lie between hl[tpTaps/2-1] and hl[tpTaps/2]
            float peak = std::max(std::fabs(hl[tpTaps / 2 - 1]), std::fabs(hr[tpTaps / 2 - 1]));
            float wmax = 0;
            for(size_t j = 0; j < tpTaps; ++j) wmax = std::max(wmax, std::max(std::fabs(hl[j]), std::fabs(hr[j])));
            m_blockPeak = std::max(m_blockPeak, peak);
            // exact skip: the interpolated points cannot exceed tpBound * the largest sample in the window
            if(wmax * m_tpBound > m_blockPeak)
                for(size_t k = 0; k < tpPhases; ++k)
                {
                    float yl = 0, yr = 0;
                    for(size_t j = 0; j < tpTaps; ++j) { yl += m_tp[k][j] * hl[j]; yr += m_tp[k][j] * hr[j]; }
                    m_blockPeak = std::max(m_blockPeak, std::max(std::fabs(yl), std::fabs(yr)));
                }
        }

        void clearAudio()
        {
            m_ch = {};
            m_sum = 0; m_count = 0; m_blockPeak = 0;
            m_hl.fill(0); m_hr.fill(0); m_hp = 0;
        }

        // ---- reader side ---------------------------------------------------------------------------------------------------------
        void clearReader()
        {
            std::fill(m_histI.begin(), m_histI.end(), Bin{});
            std::fill(m_histS.begin(), m_histS.end(), Bin{});
            m_recentE.fill(0); m_recentP.fill(0); m_seen = 0; m_out = Readout{};
        }
        static size_t binOf(const double lufs) { return size_t(std::clamp((lufs - floorLufs) / binWidth, 0.0, double(bins - 1))); }
        static double binLoud(const size_t b) { return floorLufs + double(b) * binWidth; }

        void consume(const Slot s)
        {
            const size_t pos = m_seen % blocksShort;
            m_recentE[pos] = s.energy; m_recentP[pos] = s.peak;
            ++m_seen;
            const uint32_t mask = m_mask.load(std::memory_order_relaxed);
            if(mask & maskLoudness)
            {
                if(m_seen >= blocksMomentary)
                {
                    double e = 0;
                    for(size_t k = 0; k < blocksMomentary; ++k) e += m_recentE[(m_seen - 1 - k) % blocksShort];
                    e /= double(blocksMomentary);
                    const double lm = loudnessOf(e);
                    m_out.momentary = lm > -150 ? float(lm) : none;
                    if(lm >= floorLufs) add(m_histI, lm, e);   // gating blocks: 400 ms, every 100 ms (75 % overlap)
                    m_out.integrated = integrated();
                }
                if(m_seen >= blocksShort)
                {
                    double e = 0;
                    for(size_t k = 0; k < blocksShort; ++k) e += m_recentE[k];
                    e /= double(blocksShort);
                    const double ls = loudnessOf(e);
                    m_out.shortTerm = ls > -150 ? float(ls) : none;
                    if(ls >= floorLufs) add(m_histS, ls, e);
                    m_out.range = range();
                }
            }
            if(mask & maskTruePeak)
            {
                const size_t n = std::min<size_t>(m_seen, blocksShort);
                float p = 0;
                for(size_t k = 0; k < n; ++k) p = std::max(p, m_recentP[k]);
                m_out.truePeakDb = p > 0 ? 20.0f * std::log10(p) : none;
            }
            m_out.dr = (m_out.truePeakDb > none && m_out.shortTerm > none && m_seen >= blocksShort) ? m_out.truePeakDb - m_out.shortTerm : none;
        }
        static void add(std::vector<Bin>& h, const double lufs, const double energy)
        {
            Bin& b = h[binOf(lufs)];
            ++b.count; b.energy += energy;
        }
        // Mean energy and count of the bins from `from` up.
        static void tally(const std::vector<Bin>& h, const size_t from, double& energy, uint64_t& count)
        {
            energy = 0; count = 0;
            for(size_t b = from; b < h.size(); ++b) { energy += h[b].energy; count += h[b].count; }
        }
        // First bin at or above `lufs` (the bin's lower edge).
        static size_t firstBinAtLeast(const double lufs) { return size_t(std::clamp(std::ceil((lufs - floorLufs) / binWidth - 1e-9), 0.0, double(bins))); }

        float integrated() const
        {
            double e0; uint64_t n0;
            tally(m_histI, 0, e0, n0);
            if(!n0) return none;
            const double gate = loudnessOf(e0 / double(n0)) - 10.0;
            double e1; uint64_t n1;
            tally(m_histI, firstBinAtLeast(gate), e1, n1);
            return n1 ? float(loudnessOf(e1 / double(n1))) : none;
        }
        float range() const
        {
            double e0; uint64_t n0;
            tally(m_histS, 0, e0, n0);
            if(!n0) return 0.0f;
            const double gate = loudnessOf(e0 / double(n0)) - 20.0;
            const size_t from = firstBinAtLeast(gate);
            uint64_t total = 0;
            for(size_t b = from; b < bins; ++b) total += m_histS[b].count;
            if(total < 2) return 0.0f;
            auto percentile = [&](const double p)
            {
                const double target = p * double(total - 1);
                uint64_t seen = 0;
                for(size_t b = from; b < bins; ++b)
                {
                    seen += m_histS[b].count;
                    if(double(seen) > target) return binLoud(b) + binWidth * 0.5;
                }
                return binLoud(bins - 1);
            };
            return float(std::max(0.0, percentile(0.95) - percentile(0.10)));
        }

        // Audio side.
        double m_rate = 48000.0;
        uint32_t m_blockLen = 4800;
        Coef m_s1{}, m_s2{};
        std::array<Channel, 2> m_ch{};
        double m_sum = 0;
        uint32_t m_count = 0;
        float m_blockPeak = 0, m_tpBound = 1.0f;
        std::array<std::array<float, tpTaps>, tpPhases> m_tp{};
        std::array<float, 2 * tpTaps> m_hl{}, m_hr{};
        size_t m_hp = 0;
        std::atomic<uint32_t> m_maskRequest{0}, m_mask{0};
        // Hand-over.
        std::array<Slot, ringSize> m_slots{};
        std::atomic<size_t> m_head{0};
        std::atomic<uint32_t> m_dropped{0};
        std::atomic<bool> m_resetRequest{false};
        // Reader side.
        size_t m_tail = 0, m_seen = 0;
        std::array<float, blocksShort> m_recentE{}, m_recentP{};
        std::vector<Bin> m_histI, m_histS;
        Readout m_out{};
    };
}
