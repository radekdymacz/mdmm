// Live recording and pattern chains of the native Machinedrum, as measured on OS 1.63 (doc/modern-ux/P3-RESULT.md).

#include "nativeMachinedrum.h"

#include "fnaSession.h"

#include <algorithm>
#include <cmath>

namespace mdNative
{
	namespace ed = elektronData;

	namespace
	{
		// The digits _text starts with, taken off it; -1: none.
		int takeNumber(std::string_view& _text)
		{
			int n = -1;
			for(; !_text.empty() && _text[0] >= '0' && _text[0] <= '9' && n < 1000; _text.remove_prefix(1))
				n = std::max(n, 0) * 10 + (_text[0] - '0');
			return n;
		}

		// "trig1".."trig16": 0-15; -1: another key
		int trigKey(std::string_view _key)
		{
			if(_key.substr(0, 4) != "trig")
				return -1;
			_key.remove_prefix(4);
			const int n = takeNumber(_key);
			return _key.empty() && n >= 1 && n <= static_cast<int>(Machinedrum::g_tracks) ? n - 1 : -1;
		}
	}

	void Machinedrum::record()
	{
		m_turned.fill(0);
		if(!m_playing)
			start();
		m_recording = m_playing || m_armed;
	}

	bool Machinedrum::pressKey(const std::string_view _key)
	{
		const auto after = [&](const std::string_view _prefix) { return _key.substr(0, _prefix.size()) == _prefix; };
		if(_key == "play")
			play();
		else if(_key == "stop")
			stop();
		else if(_key == "recordPlay")
			record();
		else if(_key == "record")
			m_recording = false;	// GRID recording is the editor's: its steps come as pattern dumps
		else if(_key == "page")
			m_knobPage = static_cast<uint8_t>((m_knobPage + 1) % 3);
		else if(_key == "bankGroup")
			m_otherBanks = !m_otherBanks;
		else if(after("hold:"))
			return holdKey(_key.substr(5), true);
		else if(after("release:"))
			return holdKey(_key.substr(8), false);
		else if(after("chain:"))
			return pressChain(_key.substr(6));
		else if(const int n = trigKey(_key); n >= 0)
			trig(static_cast<size_t>(n));
		else
			return false;
		return true;
	}

	bool Machinedrum::holdKey(const std::string_view _key, const bool _down)
	{
		const auto set = [&](auto& _mask, const int _bit)
		{
			using Mask = std::decay_t<decltype(_mask)>;
			const auto bit = static_cast<Mask>(1u << _bit);
			_mask = static_cast<Mask>(_down ? _mask | bit : _mask & ~bit);
		};
		if(_key == "exit")
			m_exitHeld = _down;
		else if(_key.size() == 5 && _key.substr(0, 4) == "knob" && _key[4] >= 'A' && _key[4] <= 'H')
			set(m_knobsHeld, _key[4] - 'A');
		else if(const int n = trigKey(_key); n >= 0)
		{
			set(m_trigsHeld, n);
			if(_down && !m_exitHeld)
				trig(static_cast<size_t>(n));
		}
		else
			return false;
		return true;
	}

	// "<bank>:<trig>,<trig>..."
	bool Machinedrum::pressChain(std::string_view _keys)
	{
		std::array<int, 17> n{};
		size_t count = 0;
		while(count < n.size())
		{
			n[count++] = takeNumber(_keys);
			if(_keys.empty())
				break;
			_keys.remove_prefix(1);
		}
		if(count < 2 || !_keys.empty() || std::any_of(n.begin(), n.end(), [](const int _n) { return _n < 0 || _n > 15; }))
			return false;
		std::array<uint8_t, 16> trigs{};
		std::transform(n.begin() + 1, n.end(), trigs.begin(), [](const int _n) { return static_cast<uint8_t>(_n); });
		pickPatterns(static_cast<uint8_t>((n[0] & 3) + (m_otherBanks ? 4 : 0)), trigs.data(), count - 1);
		m_otherBanks = false;
		return true;
	}

	void Machinedrum::turnKnob(const uint8_t _encoder, const int _steps)
	{
		if(_encoder >= 8 || !_steps)
			return;
		const auto param = static_cast<uint8_t>(m_knobPage * 8 + _encoder);
		setParam(m_track, param, static_cast<uint8_t>(std::clamp(m_kit.params[m_track][param] + _steps, 0, 127)));
		if(m_recording)
			m_turned[m_track] |= 1u << param;
	}

	void Machinedrum::pickPatterns(const uint8_t _bank, const uint8_t* const _trigs, const size_t _count)
	{
		if(!_count)
			return;
		Chain chain;
		chain.length = _count > 1 ? std::min(_count, chain.patterns.size()) : 0;
		const auto slot = [&](const size_t _i) { return static_cast<uint8_t>((_bank & 7) * 16 + (_trigs[_i] & 15)); };
		for(size_t i = 0; i < chain.length; ++i)
			chain.patterns[i] = slot(i);
		chain.next = chain.length ? 1 : 0;
		selectPattern(slot(0));
		for(size_t i = 1; i < chain.length; ++i)
			carryKit(chain.patterns[i]);
		m_chain = chain;
		returnKits();
	}

	// The steps of the pattern (the song: of its row) that play.
	size_t Machinedrum::playedSteps() const
	{
		if(m_songMode && m_playing && m_shownLength)
			return m_shownLength;
		return std::max<size_t>(1, m_patterns[m_pattern].length);
	}

	// Where step _at of the sequencer's count is: one that began, or the one that comes next.
	Machinedrum::Place Machinedrum::placeOf(const uint64_t _at) const
	{
		const auto& q = m_session->sequencer();
		const auto count = q.stepCounter();
		const auto next = q.playheadStep(0);
		Place p;
		p.at = _at;
		p.pattern = m_pattern;
		if(_at >= count && next == 0 && q.switchesAtEnd())
		{
			if(m_songMode && m_cued >= 0)
			{
				const auto& r = m_song.rows[static_cast<size_t>(m_cued)];
				p.pattern = r.pattern & 0x7f;
				p.step = r.start;
			}
			else if(m_queued >= 0)
				p.pattern = static_cast<uint8_t>(m_queued);
			return p;
		}
		const auto length = playedSteps();
		const auto back = _at < count ? static_cast<size_t>((count - _at) % length) : 0;
		p.step = static_cast<uint8_t>(m_shownStart + (next + length - back) % length);
		return p;
	}

	// A track played now: a trig on the nearest step.
	void Machinedrum::recordTrig(const size_t _track)
	{
		const auto count = m_session->sequencer().stepCounter();
		const auto nearest = static_cast<uint64_t>(std::floor(m_session->songPosition().quarters * 4.0 + 0.5));
		const auto place = placeOf(std::clamp<uint64_t>(nearest, count ? count - 1 : 0, count));
		auto& p = m_patterns[place.pattern];
		p = ed::withTrig(p, _track, place.step, true);
		recordLocks(_track, place);
		m_unread.recorded(place.pattern, _track, place.step, m_frame);
		if(place.at < count)
			writeStep(_track, place.step);
		else if(m_recorded.size() < m_recorded.capacity())
			m_recorded.push_back({place, static_cast<uint8_t>(_track)});	// in the engine now, it would sound twice
	}

	void Machinedrum::recordLocks(const size_t _track, const Place& _place)
	{
		auto& p = m_patterns[_place.pattern];
		for(uint8_t i = 0; i < Kit::g_paramsPerTrack; ++i)
			if((m_turned[_track] >> i) & 1)
				if(const auto locked = ed::withLock(p, _track, i, _place.step, m_kit.params[_track][i]))
					p = *locked;	// none: all 64 lock rows are in use
		m_turned[_track] = 0;
	}

	void Machinedrum::recordBlock()
	{
		const auto count = m_session->sequencer().stepCounter();
		for(; m_steps < count; ++m_steps)
			if(m_recording)
				stepBegan(placeOf(m_steps));
		const auto passed = std::remove_if(m_recorded.begin(), m_recorded.end(), [&](const Recorded& _r)
		{
			if(_r.place.at >= count)
				return false;
			if(_r.place.pattern == m_pattern)
				writeStep(_r.track, _r.place.step);
			return true;
		});
		m_recorded.erase(passed, m_recorded.end());
	}

	void Machinedrum::stepBegan(const Place& _place)
	{
		auto& p = m_patterns[_place.pattern];
		for(size_t t = 0; t < g_tracks; ++t)
		{
			bool changed = false;
			if(m_turned[t] && ed::hasTrig(p, t, _place.step))
			{
				recordLocks(t, _place);
				changed = true;
			}
			if(m_exitHeld && ((m_trigsHeld >> t) & 1) && ed::hasTrig(p, t, _place.step))
			{
				p = ed::withTrig(p, t, _place.step, false);
				changed = true;
			}
			for(uint8_t k = 0; m_exitHeld && t == m_track && k < 8; ++k)
			{
				const auto param = static_cast<size_t>(m_knobPage * 8 + k);
				if(!((m_knobsHeld >> k) & 1) || !ed::lockValue(p, t, param, _place.step))
					continue;
				p = ed::withoutLock(p, t, param, _place.step);
				changed = true;
			}
			if(!changed)
				continue;
			m_unread.recorded(_place.pattern, t, _place.step, m_frame);
			writeStep(t, _place.step);
		}
	}
}
