#pragma once
// Engine meters, MeterBank v2 (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 8): peak and true RMS per track, master L/R and input L/R, from the audio
// thread to the UI. One writer (the thread that renders) accumulates into a private frame; a published frame is handed over whole.
// The handoff is a single flag: the writer publishes only while the reader has taken the last frame, the reader copies only a
// published frame. The two never touch the same buffer, and nothing is lost between polls because the writer keeps accumulating
// (peak = running max, sum of squares and frame count = running sums) until the next publication. No locks, no waiting, no allocation.
// Decay and the falling peak segment are drawn by the UI, not computed here. Values are linear, 1.0 = full scale.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "fnaTrackMask.h"

namespace fna
{
	class MeterBank
	{
	public:
		static constexpr size_t trackCount = maxTrackCount;
		// Snapshot layout (words): [0, 64) track peak, [64, 128) track RMS, then master peak L R, master RMS L R, input peak L R, input RMS L R, then (M10) the master Comp's gain reduction in dB (>= 0, running max), (M11) the output image's correlation r (-1..1, latest value) and the level of the side the Stereo slot removed (linear RMS, running max), (M12) the De-esser's gain reduction in dB (>= 0, running max), (M13) the limiter's counted clamp events since the stream started (latest total), then (M14, filled by the loudness reader, not the bank) momentary / short-term / integrated loudness in LUFS, loudness range in LU, true peak over the last 3 s in dBTP and DR in dB (-200 = no value yet).
		static constexpr size_t masterPeak = 2 * trackCount, masterRms = masterPeak + 2, inputPeak = masterRms + 2, inputRms = inputPeak + 2, compGr = inputRms + 2, correlation = compGr + 1, removedSide = correlation + 1, deEsserGr = removedSide + 1, limiterClips = deEsserGr + 1;
		static constexpr size_t loudMomentary = limiterClips + 1, loudShort = loudMomentary + 1, loudIntegrated = loudShort + 1, loudRange = loudIntegrated + 1, truePeak = loudRange + 1, dynamicRange = truePeak + 1;
		// G2: the peak of the Main sum where the master chain starts (in front of Volume), L and R, running max.
		static constexpr size_t mainInPeak = dynamicRange + 1;
		// G4: the peak (L and R together, running max) at the output of each master stage in the engine's order: 0 Volume, 1 Foundation, 2 Tone,
		// 3 Resonance, 4 THD, 5 the recovered EQ + Comp (LiveMaster), 6 Stereo, 7 De-esser, 8 Output gain + analog, 9 Limiter, 10 Output Trim; the
		// limiter's gain reduction in dB (running max); then four insert probes (in peak, out peak, gain reduction in dB), set by Session::setMeterProbe.
		static constexpr size_t stageCount = 11, probeCount = 4;
		static constexpr size_t stageOut = mainInPeak + 2, limiterGr = stageOut + stageCount, probe = limiterGr + 1;
		// Snapshot v3 (2026-10-28): the post-fader peak and RMS of every mixer bus (A..P) and FX return (0..15), measured by the graph per block
		// (MixGraph::busPeak / busSumSquares of node b and returnNode(r)); the Session asserts these capacities against Engine::defaultBusCapacity and MixGraph::maxReturns.
		static constexpr size_t busCount = 16, returnCount = 16, nodeCount = busCount + returnCount;
		static constexpr size_t busPeak = probe + 3 * probeCount, busRms = busPeak + busCount, returnPeak = busRms + busCount, returnRms = returnPeak + returnCount;
		static constexpr size_t wordCount = returnRms + returnCount;

		// Writer: raise slot _index to _value when it is higher (running max since the last publication).
		void raise(size_t _index, float _value)
		{
			if(_index >= wordCount) return;
			if(_value > m_work[_index]) m_work[_index] = _value;
		}
		// Writer: the latest value of slot _index (a signed level such as the correlation, where a running max would bias).
		void put(size_t _index, float _value)
		{
			if(_index < wordCount) m_work[_index] = _value;
		}
		// Writer: one block of a track node, post-fader. The RMS word is sqrt(sum of squares / frames) over everything accumulated.
		void accumulateTrack(size_t _track, float _peak, float _sumSquares)
		{
			if(_track >= trackCount) return;
			if(_peak > m_work[_track]) m_work[_track] = _peak;
			m_trackSquares[_track] += _sumSquares;
		}
		// Writer: one block of a mixer node (bus b = node b, return r = node busCount + r), post-fader, like accumulateTrack.
		void accumulateNode(size_t _node, float _peak, float _sumSquares)
		{
			if(_node >= nodeCount) return;
			const size_t slot = _node < busCount ? busPeak + _node : returnPeak + (_node - busCount);
			if(_peak > m_work[slot]) m_work[slot] = _peak;
			m_nodeSquares[_node] += _sumSquares;
		}
		// Writer: frames covered by the accumulateTrack calls since the last publication (all tracks share the block clock).
		void addFrames(uint32_t _frames) { m_frames += _frames; }
		// Writer, once per render call: hand the accumulated frame over when the reader has taken the previous one.
		void publish()
		{
			if(m_full.load(std::memory_order_acquire)) return;
			const float scale = m_frames ? 1.0f / float(m_frames) : 0.0f;
			for(size_t i = 0; i < wordCount; ++i) m_published[i] = m_work[i];
			for(size_t track = 0; track < trackCount; ++track)
				m_published[trackCount + track] = std::sqrt(std::max(0.0f, m_trackSquares[track]) * scale);
			nodeRms(m_published.data(), scale);
			m_work.fill(0.0f);
			m_trackSquares.fill(0.0f);
			m_nodeSquares.fill(0.0f);
			m_frames = 0;
			m_full.store(true, std::memory_order_release);
		}
		// Snapshot writer (docs/UI.md (UI core: one value, one queue, one frame) 3.3), on the thread that renders: hand the accumulated frame straight to _out (wordCount floats) and
		// start the next one. The snapshot is the only consumer in that mode, so there is no flag; publish() / take() stay for the older single-reader path.
		void drain(float* _out)
		{
			const float scale = m_frames ? 1.0f / float(m_frames) : 0.0f;
			for(size_t i = 0; i < wordCount; ++i) _out[i] = m_work[i];
			for(size_t track = 0; track < trackCount; ++track)
				_out[trackCount + track] = std::sqrt(std::max(0.0f, m_trackSquares[track]) * scale);
			nodeRms(_out, scale);
			m_work.fill(0.0f);
			m_trackSquares.fill(0.0f);
			m_nodeSquares.fill(0.0f);
			m_frames = 0;
		}
		// Reader: copy the published frame into _out (wordCount floats). Zeros while nothing new was published since the last take.
		void take(float* _out)
		{
			if(m_full.load(std::memory_order_acquire))
			{
				for(size_t i = 0; i < wordCount; ++i) _out[i] = m_published[i];
				m_full.store(false, std::memory_order_release);
			}
			else for(size_t i = 0; i < wordCount; ++i) _out[i] = 0.0f;
		}

	private:
		void nodeRms(float* _out, const float _scale) const
		{
			for(size_t b = 0; b < busCount; ++b) _out[busRms + b] = std::sqrt(std::max(0.0f, m_nodeSquares[b]) * _scale);
			for(size_t r = 0; r < returnCount; ++r) _out[returnRms + r] = std::sqrt(std::max(0.0f, m_nodeSquares[busCount + r]) * _scale);
		}
		// Writer side.
		std::array<float, wordCount> m_work{};
		std::array<float, trackCount> m_trackSquares{};
		std::array<float, nodeCount> m_nodeSquares{};
		uint32_t m_frames = 0;
		// Handed over.
		std::array<float, wordCount> m_published{};
		std::atomic<bool> m_full{false};
	};
}
