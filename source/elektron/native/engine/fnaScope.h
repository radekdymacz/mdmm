#pragma once
// The scope (docs/PERFORMANCE.md "Scope ring"): the master output, post limiter, exactly what the host receives, copied on the audio thread into a
// preallocated lock-free ring, and turned into the Master tab's spectrum (Mid / Side) and goniometer points on ANOTHER thread (the worklet's message turn on
// the web, the bridge thread on the desktop). The page draws the same numbers on every host.
//
//  ScopeRing      wait-free single producer (the render), any consumer thread. The producer never waits on, retries for or notices the reader: it writes
//                 relaxed atomics and publishes a counter. A reader that is overtaken while it copies throws the copy away and tries again (bounded).
//  ScopeAnalyzer  consumer side only. Allocates in prepare() (never on the audio thread), then analyze() is allocation-free: Blackman window, one complex FFT
//                 for Mid and Side together (z = mid + i side), dB per bin like the Web Audio analyser the page used before (|X| / N, smoothed), plus the last
//                 gonPoints frames as mid / side for the goniometer.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fna
{
	class ScopeRing
	{
	public:
		static constexpr size_t capacity = size_t(1) << 15;   // 32768 frames: 0.68 s at 48 kHz, far more than the analyser reads
		static_assert((capacity & (capacity - 1)) == 0, "a power of two");

		// Producer (audio thread). Allocation-free, lock-free, wait-free. A block longer than the ring keeps its newest `capacity` frames.
		void push(const float* _l, const float* _r, size_t _n)
		{
			if(_n > capacity) { _l += _n - capacity; _r += _n - capacity; _n = capacity; }
			const uint64_t w = m_written.load(std::memory_order_relaxed);
			for(size_t i = 0; i < _n; ++i)
			{
				const size_t at = size_t(w + i) & (capacity - 1);
				m_l[at].store(_l[i], std::memory_order_relaxed);
				m_r[at].store(_r[i], std::memory_order_relaxed);
			}
			m_written.store(w + _n, std::memory_order_release);
		}
		[[nodiscard]] uint64_t written() const { return m_written.load(std::memory_order_acquire); }

		// Consumer: the newest _n frames, oldest first, into _l / _r (zeros in front while fewer have been written). False when the producer overtook the
		// copy on every try (the outputs are then still the newest consistent attempt, never garbage-free: callers just draw the previous frame).
		bool latest(float* _l, float* _r, size_t _n) const
		{
			_n = std::min(_n, capacity / 2);   // a request this long can be overtaken only by a stalled reader
			for(int attempt = 0; attempt < 3; ++attempt)
			{
				const uint64_t w0 = written();
				const size_t have = size_t(std::min<uint64_t>(w0, _n));
				const size_t pad = _n - have;
				std::fill_n(_l, pad, 0.0f); std::fill_n(_r, pad, 0.0f);
				const uint64_t start = w0 - have;
				for(size_t i = 0; i < have; ++i)
				{
					const size_t at = size_t(start + i) & (capacity - 1);
					_l[pad + i] = m_l[at].load(std::memory_order_relaxed);
					_r[pad + i] = m_r[at].load(std::memory_order_relaxed);
				}
				std::atomic_thread_fence(std::memory_order_acquire);
				if(m_written.load(std::memory_order_relaxed) - start <= capacity) return true;   // nothing we copied was overwritten
			}
			return false;
		}

	private:
		std::array<std::atomic<float>, capacity> m_l{}, m_r{};
		std::atomic<uint64_t> m_written{0};
	};

	class ScopeAnalyzer
	{
	public:
		static constexpr size_t fftSize = 8192, bins = fftSize / 2 + 1, gonPoints = 2048;
		// One flat result: [0, bins) Mid dB, [bins, 2 bins) Side dB (dBFS of a sine's single-sided amplitude / 2, like an analyser node; -200 = nothing),
		// then gonPoints Mid samples and gonPoints Side samples ((L+R)/2 and (L-R)/2, linear), oldest first.
		static constexpr size_t midOffset = 0, sideOffset = bins, tmOffset = 2 * bins, tsOffset = 2 * bins + gonPoints, wordCount = 2 * bins + 2 * gonPoints;

		// Outside rendering: all allocation happens here.
		void prepare()
		{
			if(!m_out.empty()) return;
			m_out.assign(wordCount, 0.0f);
			m_re.assign(fftSize, 0.0f); m_im.assign(fftSize, 0.0f);
			m_l.assign(fftSize, 0.0f); m_r.assign(fftSize, 0.0f);
			m_window.resize(fftSize); m_cos.resize(fftSize / 2); m_sin.resize(fftSize / 2); m_rev.resize(fftSize);
			m_smoothM.assign(bins, 0.0f); m_smoothS.assign(bins, 0.0f);
			const double pi = 3.14159265358979323846, a = 0.16;
			for(size_t n = 0; n < fftSize; ++n)
				m_window[n] = float(0.5 * (1 - a) - 0.5 * std::cos(2 * pi * double(n) / double(fftSize)) + 0.5 * a * std::cos(4 * pi * double(n) / double(fftSize)));   // Blackman
			for(size_t k = 0; k < fftSize / 2; ++k) { m_cos[k] = float(std::cos(2 * pi * double(k) / double(fftSize))); m_sin[k] = float(-std::sin(2 * pi * double(k) / double(fftSize))); }
			size_t bitsCount = 0; while((size_t(1) << bitsCount) < fftSize) ++bitsCount;
			for(size_t i = 0; i < fftSize; ++i) { size_t r = 0; for(size_t b = 0; b < bitsCount; ++b) if(i & (size_t(1) << b)) r |= size_t(1) << (bitsCount - 1 - b); m_rev[i] = uint16_t(r); }
		}
		[[nodiscard]] bool prepared() const { return !m_out.empty(); }

		// Reads the newest frames of _ring and fills result(). Returns false before prepare(). Allocation-free; one consumer thread.
		bool analyze(const ScopeRing& _ring)
		{
			if(m_out.empty()) return false;
			_ring.latest(m_l.data(), m_r.data(), fftSize);
			// goniometer points: the newest gonPoints frames
			for(size_t i = 0; i < gonPoints; ++i)
			{
				const float l = m_l[fftSize - gonPoints + i], r = m_r[fftSize - gonPoints + i];
				m_out[tmOffset + i] = 0.5f * (l + r); m_out[tsOffset + i] = 0.5f * (l - r);
			}
			// z = (mid + i side) * window, bit-reversed into the work arrays
			for(size_t i = 0; i < fftSize; ++i)
			{
				const float l = m_l[i], r = m_r[i], w = m_window[i];
				m_re[m_rev[i]] = 0.5f * (l + r) * w; m_im[m_rev[i]] = 0.5f * (l - r) * w;
			}
			for(size_t half = 1; half < fftSize; half <<= 1)
			{
				const size_t stride = fftSize / (2 * half);
				for(size_t base = 0; base < fftSize; base += 2 * half)
					for(size_t k = 0; k < half; ++k)
					{
						const float wr = m_cos[k * stride], wi = m_sin[k * stride];
						const size_t a = base + k, b = a + half;
						const float tr = m_re[b] * wr - m_im[b] * wi, ti = m_re[b] * wi + m_im[b] * wr;
						m_re[b] = m_re[a] - tr; m_im[b] = m_im[a] - ti;
						m_re[a] += tr; m_im[a] += ti;
					}
			}
			// split the two real spectra out of the one complex one: M = (Z[k] + conj Z[N-k]) / 2, S = (Z[k] - conj Z[N-k]) / 2i
			const float scale = 1.0f / float(fftSize), keep = smoothing, take = 1.0f - smoothing;
			for(size_t k = 0; k < bins; ++k)
			{
				const size_t j = (fftSize - k) & (fftSize - 1);
				const float zr = m_re[k], zi = m_im[k], cr = m_re[j], ci = -m_im[j];
				const float mr = 0.5f * (zr + cr), mi = 0.5f * (zi + ci);
				const float dr = zr - cr, di = zi - ci;
				const float sr = 0.5f * di, si = -0.5f * dr;
				const float magM = std::sqrt(mr * mr + mi * mi) * scale, magS = std::sqrt(sr * sr + si * si) * scale;
				m_smoothM[k] = keep * m_smoothM[k] + take * magM; m_smoothS[k] = keep * m_smoothS[k] + take * magS;
				m_out[midOffset + k] = db(m_smoothM[k]); m_out[sideOffset + k] = db(m_smoothS[k]);
			}
			return true;
		}
		[[nodiscard]] const float* result() const { return m_out.data(); }
		[[nodiscard]] size_t size() const { return m_out.size(); }
		// Each analysis folds into the previous like the analyser node's smoothingTimeConstant (0.8 at 60 reads a second, about 0.7 at 30).
		static constexpr float smoothing = 0.7f;

	private:
		static float db(const float _magnitude) { return _magnitude > 1e-10f ? 20.0f * std::log10(_magnitude) : -200.0f; }
		std::vector<float> m_out, m_re, m_im, m_l, m_r, m_window, m_cos, m_sin, m_smoothM, m_smoothS;
		std::vector<uint16_t> m_rev;
	};
}
