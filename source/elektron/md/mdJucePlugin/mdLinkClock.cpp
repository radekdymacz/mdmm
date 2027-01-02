#include <ableton/Link.hpp>
#include <ableton/link/HostTimeFilter.hpp>

#include "mdLinkClock.h"

namespace mdJucePlugin
{
	using std::chrono::microseconds;

	struct LinkClock::Peer
	{
		ableton::Link link{120.0};
		ableton::link::HostTimeFilter<ableton::Link::Clock> hostTime;

		// a start asked for from the page: far enough ahead that the audio thread sees it before its time comes
		microseconds soon(const double _latency) const
		{
			return link.clock().micros() + microseconds(static_cast<int64_t>((_latency + 0.03) * 1e6));
		}

		// Link keeps the later of two starts and stops by its microsecond clock, and of two in the same microsecond the
		// first: a start right after a stop was lost for good. So each waits until it is later than the one before (2 us
		// more, for the rounding between the session's time and ours).
		void commitTransport(const ableton::Link::SessionState& _s)
		{
			while(link.clock().micros() <= m_lastTransport + microseconds(2))
				;
			link.commitAppSessionState(_s);
			m_lastTransport = link.clock().micros();
		}
		microseconds m_lastTransport{};
	};

	LinkClock::LinkClock() : m_peer(std::make_unique<Peer>()) {}
	LinkClock::~LinkClock() { m_peer->link.enable(false); }

	void LinkClock::enable(const bool _on, const double _bpm)
	{
		if(_on == enabled())
			return;
		auto& link = m_peer->link;
		m_setTempo.until = {};
		m_setPlaying.until = {};
		if(_on)
		{
			// before it is on: the session's own tempo wins over it when there is a session
			auto s = link.captureAppSessionState();
			s.setTempo(std::clamp(_bpm, g_minBpm, g_maxBpm), link.clock().micros());
			s.setIsPlaying(false, link.clock().micros());
			m_peer->commitTransport(s);
		}
		link.enable(_on);
		m_enabled.store(_on, std::memory_order_release);
	}

	void LinkClock::setStartStopSync(const bool _on) { m_peer->link.enableStartStopSync(_on); }
	bool LinkClock::startStopSync() const { return m_peer->link.isStartStopSyncEnabled(); }

	void LinkClock::setTempo(const double _bpm)
	{
		auto& link = m_peer->link;
		auto s = link.captureAppSessionState();
		s.setTempo(std::clamp(_bpm, g_minBpm, g_maxBpm), link.clock().micros());
		link.commitAppSessionState(s);
		m_setTempo = std::clamp(_bpm, g_minBpm, g_maxBpm);
	}

	void LinkClock::play()
	{
		auto& link = m_peer->link;
		auto s = link.captureAppSessionState();
		if(m_setTempo.stands())
			s.setTempo(m_setTempo.value, link.clock().micros());
		s.setIsPlayingAndRequestBeatAtTime(true, m_peer->soon(m_latency.load(std::memory_order_relaxed)), 0.0, g_quantum);
		m_peer->commitTransport(s);
		m_setPlaying = true;
	}

	void LinkClock::stop()
	{
		auto& link = m_peer->link;
		auto s = link.captureAppSessionState();
		s.setIsPlaying(false, link.clock().micros());
		m_peer->commitTransport(s);
		m_setPlaying = false;
	}

	void LinkClock::restart() { m_restart.fetch_add(1, std::memory_order_acq_rel); }

	size_t LinkClock::peers() const { return m_peer->link.numPeers(); }
	double LinkClock::tempo() const { return m_setTempo.stands() ? m_setTempo.value : m_peer->link.captureAppSessionState().tempo(); }
	bool LinkClock::playing() const { return m_setPlaying.stands() ? m_setPlaying.value : m_peer->link.captureAppSessionState().isPlaying(); }

	double LinkClock::beat() const { return m_peer->link.captureAppSessionState().beatAtTime(m_peer->link.clock().micros(), g_quantum); }

	std::optional<LinkFollower::Transport> LinkClock::process(const size_t _frames, const double _sampleRate,
		const uint64_t _hostTimeNs, const int _latencyFrames)
	{
		if(!enabled() || !(_sampleRate > 0))
		{
			if(m_wasOn)
			{
				m_wasOn = false;
				m_follower.reset();
				m_waiting.store(false, std::memory_order_relaxed);
				m_running.store(false, std::memory_order_relaxed);
				m_wasEverOn = true;
			}
			// Off again: a stopped transport. Without one the processor takes its host for playing, at the last tempo it
			// had (synthLib::MidiClock), and the machine would get this session's clocks for ever.
			if(m_wasEverOn)
				return LinkFollower::Transport{false, 0.0, 0.0};
			return {};
		}
		if(!m_wasOn || m_samples > 1e12 || _sampleRate != m_rate)
		{
			m_wasOn = true;
			m_rate = _sampleRate;
			m_samples = 0;
			m_peer->hostTime.reset();
		}
		auto at = _hostTimeNs ? microseconds(static_cast<int64_t>(_hostTimeNs / 1000)) : m_peer->hostTime.sampleTimeToHostTime(m_samples);
		m_samples += static_cast<double>(_frames);
		at += microseconds(static_cast<int64_t>((m_latency.load(std::memory_order_relaxed) + _latencyFrames / _sampleRate) * 1e6));

		const auto s = m_peer->link.captureAudioSessionState();
		LinkFollower::Block b;
		b.ready = m_ready.load(std::memory_order_acquire);
		b.playing = s.isPlaying();
		b.quantum = g_quantum;
		b.tempo = s.tempo();
		b.beat = s.beatAtTime(at, g_quantum);
		b.startBeat = s.beatAtTime(s.timeForIsPlaying(), g_quantum);
		b.seconds = static_cast<double>(_frames) / _sampleRate;
		b.restart = m_restart.load(std::memory_order_acquire);
		const auto t = m_follower.process(b);
		m_waiting.store(m_follower.waiting(), std::memory_order_relaxed);
		m_running.store(m_follower.playing(), std::memory_order_relaxed);
		return t;
	}
}
