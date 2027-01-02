#pragma once

#include "mdLinkFollower.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace mdJucePlugin
{
	// The standalone editor's Ableton Link peer (Link 4, source/3rdparty/link): the session's tempo, beat and transport as
	// the transport of each audio block, and the editor's own tempo, play and stop as the session's. Link's headers (and
	// asio's) stay in mdLinkClock.cpp. The session is changed on the message thread only; the audio thread reads it.
	// No socket is opened before the first enable(true).
	class LinkClock
	{
	public:
		static constexpr double g_quantum = 4.0;	// beats: a bar, 16 steps at 1X
		static constexpr double g_minBpm = 30.0, g_maxBpm = 300.0;	// the machines' tempo range

		LinkClock();
		~LinkClock();
		LinkClock(const LinkClock&) = delete;
		LinkClock& operator=(const LinkClock&) = delete;

		// ---- message thread ----

		// On: joins the session on the network (whose tempo wins) or starts one at _bpm. The transport starts stopped.
		void enable(bool _on, double _bpm = 120.0);
		// Start and stop shared with the peers that share theirs; off: this editor's alone.
		void setStartStopSync(bool _on);
		void setTempo(double _bpm);
		void play();		// at the next bar of the session; at once when alone
		void stop();
		void restart();		// the session plays on; the machine starts again at its next bar
		// The machine follows its clock input (its global's TEMPO IN): only then it gets the session's transport.
		void setMachineReady(bool _ready) { m_ready.store(_ready, std::memory_order_release); }
		// The time from a block's start in the driver to its sound, beyond what the driver's own time stamp says.
		void setOutputLatency(double _seconds) { m_latency.store(_seconds, std::memory_order_relaxed); }

		// ---- any thread ----

		bool enabled() const { return m_enabled.load(std::memory_order_acquire); }
		bool startStopSync() const;
		size_t peers() const;
		double tempo() const;		// the session's (message thread)
		bool playing() const;		// the session's transport (message thread)
		double beat() const;		// the session's beat now, from one of its bars (not on the audio thread of an app)
		bool waiting() const { return m_waiting.load(std::memory_order_relaxed); }	// for the bar
		bool running() const { return m_running.load(std::memory_order_relaxed); }	// the machine was given its Start

		// ---- audio thread ----

		// The transport for the next _frames frames; nothing while Link is off. _hostTimeNs: the driver's time stamp of the
		// block (0: none, the clock is read and smoothed here). _latencyFrames: the processor's own latency. Off again after it was
		// on: a stopped transport.
		std::optional<LinkFollower::Transport> process(size_t _frames, double _sampleRate, uint64_t _hostTimeNs, int _latencyFrames);

	private:
		struct Peer;
		const std::unique_ptr<Peer> m_peer;
		// Link takes a change over on a thread of its own, and one still queued there puts its older tempo and transport over
		// a newer one for a moment: read then, a tempo just set looked lost, and PLAY wrote the old one back for good. So
		// what was set last stands for this long (message thread).
		template<typename T> struct Set
		{
			static constexpr std::chrono::milliseconds g_stands{100};
			T value{};
			std::chrono::steady_clock::time_point until{};
			void operator=(const T& _v) { value = _v; until = std::chrono::steady_clock::now() + g_stands; }
			bool stands() const { return std::chrono::steady_clock::now() < until; }
		};
		Set<double> m_setTempo;
		Set<bool> m_setPlaying;

		std::atomic<bool> m_enabled{false}, m_ready{false}, m_waiting{false}, m_running{false};
		std::atomic<double> m_latency{0.0};
		std::atomic<uint32_t> m_restart{0};
		LinkFollower m_follower;
		double m_rate = 0;			// the sample rate the time filter learned its line at
		double m_samples = 0;		// the frames since the time filter was reset
		bool m_wasEverOn = false;
		bool m_wasOn = false;
	};
}
