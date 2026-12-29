#include "mmDeskMachine.h"

#include "mmDeskMachineParts.h"

#include "elektronData/mmDump.h"
#include "elektronData/mmJson.h"
#include "elektronData/mmPattern.h"

#include <algorithm>

// em's OS plays its own length and speed of each track, not the pattern's, and keeps them with the trig conditions beside
// the pattern (elektronData/mmTracks.h). Here that data follows the editor's work on a pattern:
//   a new length or speed goes to every track, the rest stays as it was;
//   a copy brings the source's, a clear and an imported pattern of OS 1.32B get plain ones, undo and redo what was there;
//   the pattern that plays is read, and its document says the length and speed that play (asPlayed).
// Everything is read first, then written on SYSEX RECV, then read again.
namespace mmDesk
{
	using namespace parts;
	using deskCore::Source;

	namespace
	{
		constexpr double g_replyMs = 1500;	// a request without its three replies is asked again
		constexpr double g_againMs = 5000;	// the pattern that plays: TRACK SETUP on the machine may have changed it
		constexpr int g_maxAsks = 6;
		constexpr int g_maxSends = 3;
		constexpr size_t g_maxSteps = 256;	// more than an import of every pattern

		// The same pattern but for its kit link, which a dump may change on its way (dumpKeepsKit)
		bool sameNotes(const ed::MmPattern& _a, ed::MmPattern _b)
		{
			_b.kit = _a.kit;
			return _a == _b;
		}

		// and but for the length and speed, which follow the tracks once they are read (asPlayed)
		bool sameSteps(const ed::MmPattern& _a, ed::MmPattern _b)
		{
			_b.length = _a.length;
			_b.multiplier = _a.multiplier;
			return sameNotes(_a, _b);
		}

		template<typename PerTrack>
		PerTrack perTrack(const ed::MmTracks& _t, const size_t _at)
		{
			PerTrack p{};
			std::copy_n(_t.data.begin() + static_cast<std::ptrdiff_t>(_at), p.size(), p.begin());
			return p;
		}
	}

	void MmMachine::TracksState::startOver()
	{
		auto keep = clip && clip->data ? clip : nullptr;	// the core keeps its clipboard too
		*this = {};
		clip = std::move(keep);
	}

	MmMachine::Tracks MmMachine::TracksWanted::onto(Tracks _t) const
	{
		if(all && all->data)
			_t.data = all->data->data;
		if(lengths)
			std::copy(lengths->begin(), lengths->end(), _t.data.begin() + Tracks::g_length);
		if(speeds)
			std::copy(speeds->begin(), speeds->end(), _t.data.begin() + Tracks::g_speed);
		return _t;
	}

	TracksIntent MmMachine::tracksIntent(const std::string& _op, const Value& _command)
	{
		using What = TracksIntent::What;
		if(_op == "patPaste")
			return {What::Paste, 0};
		if(_op == "patClear")
			return {What::Clear, 0};
		if(_op == "patCopyTo")
			return {What::CopyFrom, static_cast<uint8_t>(_command.find("from")->asNumber())};
		return {};
	}

	// The data of a pattern as it is now, with what the editor still has on its way there. It is read before anything is
	// written, so a later edit of that slot does not reach the copy.
	std::shared_ptr<MmMachine::TracksSource> MmMachine::tracksOf(const uint8_t _slot)
	{
		auto s = std::make_shared<TracksSource>();
		s->slot = _slot;
		const auto w = m_tracks.wanted.find(_slot);
		m_tracks.reads.emplace_back(s, w == m_tracks.wanted.end() ? TracksWanted{} : w->second.want);
		return s;
	}

	void MmMachine::copied(const Value& _command)
	{
		if(m_tel.ownTracks && deskCore::opOf(_command) == "patCopy")
			m_tracks.clip = tracksOf(static_cast<uint8_t>(_command.find("p")->asNumber()));
	}

	// A paste, copy or clear of a pattern whose steps are the same already: its conditions, lengths and speeds may differ.
	// No document changed, so there is no undo step.
	void MmMachine::unchanged(const Value& _command, const Documents& _view)
	{
		const auto op = deskCore::opOf(_command);
		const auto intent = tracksIntent(op, _command);
		if(intent.what == TracksIntent::What::Edit)
			return;
		const auto p = _view.patterns.find(static_cast<uint8_t>(_command.find(op == "patCopyTo" ? "to" : "p")->asNumber()));
		if(p != _view.patterns.end())
			wantTracks(p->second, p->second, intent);
	}

	bool MmMachine::wantTracks(const ed::MmPattern& _before, const ed::MmPattern& _after, const TracksIntent& _intent)
	{
		if(!m_tel.ownTracks)
			return false;
		const auto slot = _after.position;
		const bool length = _before.length != _after.length, speed = _before.multiplier != _after.multiplier;
		TracksWanted want;
		const auto known = [](const Tracks& _t) { auto s = std::make_shared<TracksSource>(); s->data = _t; return s; };
		using What = TracksIntent::What;
		if(_intent.what == What::CopyFrom)
			want.all = tracksOf(_intent.from);
		else if(_intent.what == What::Paste && m_tracks.clip)
			want.all = m_tracks.clip;
		else if(_intent.what != What::Edit)
			want.all = known(Tracks::plain(_after.length, _after.multiplier));
		else
		{
			// An undo or a redo is an edit back to what a step holds
			const Tracks* back = nullptr;
			bool all = false;
			for(auto it = m_tracks.steps.rbegin(); it != m_tracks.steps.rend() && !back; ++it)
			{
				if(it->before.position != slot)
					continue;
				// where the steps stayed the same only the lengths tell the two ends apart
				const auto same = it->all && !sameSteps(it->before, it->after) ? sameSteps : sameNotes;
				const bool undo = same(it->before, _after) && (!it->all || same(it->after, _before));
				const bool redo = !undo && same(it->after, _after) && (!it->all || same(it->before, _before));
				if(!(undo || redo) || !(it->all || length || speed))
					continue;
				back = undo ? &it->from : &it->to;
				all = it->all;
			}
			if(all)
				want.all = known(*back);
			else
			{
				Tracks t = back ? *back : Tracks{};
				if(!back)
				{
					t.setLength(_after.length);
					t.setSpeed(_after.multiplier);
				}
				if(length)
					want.lengths = perTrack<PerTrack>(t, Tracks::g_length);
				if(speed)
					want.speeds = perTrack<PerTrack>(t, Tracks::g_speed);
			}
		}
		if(!want.any())
			return false;
		const bool plays = m_playing && static_cast<int>(slot) == m_curPattern && (want.all || want.speeds);
		auto& e = m_tracks.wanted[slot];
		if(want.all)
			e.want = std::move(want);
		else
		{
			if(want.lengths)
				e.want.lengths = want.lengths;
			if(want.speeds)
				e.want.speeds = want.speeds;
		}
		if(!e.before || e.recorded)
			e.before = _before;
		e.after = _after;
		e.recorded = e.imported = false;
		e.phase = TracksEdit::Phase::Read;
		e.sends = 0;
		m_tracks.asks.erase(slot);
		return plays;
	}

	// IMPORT SYSEX and AUTO RECEIVE: a pattern of OS 1.32B says one length and speed and no conditions; the tracks' own
	// message (from this OS) goes the way the editor's does, checked.
	bool MmMachine::importTracks(const Bytes& _m)
	{
		if(!m_tel.ownTracks || _m.size() < 10 || _m[0] != 0xf0)
			return false;
		std::optional<Tracks> data;
		std::optional<ed::MmPattern> pattern;
		if(_m[6] == ed::g_mmPatternDump)
		{
			if((pattern = ed::decodeMmPattern(_m)))
			{
				data = Tracks::plain(pattern->length, pattern->multiplier);
				data->position = pattern->position;
			}
		}
		else if(_m[6] == ed::g_mmTracksDump)
			data = ed::decodeMmTracks(_m);
		if(!data)
			return false;
		auto& e = m_tracks.wanted[data->position];
		const bool own = !pattern;
		if(pattern)
			e.after = pattern;
		if(own || !e.imported || !e.want.all)
		{
			e.want = {};
			e.want.all = std::make_shared<TracksSource>();
			e.want.all->data = data;
		}
		e.imported = own;	// this OS's message stands, whichever of the two comes first
		e.before.reset();	// the pattern the page shows (pumpTracks)
		e.recorded = false;
		e.phase = TracksEdit::Phase::Read;
		e.sends = 0;
		m_tracks.asks.erase(data->position);
		return own;
	}

	bool MmMachine::askTracks(const uint8_t _slot)
	{
		if(m_tracks.asks[_slot] >= g_maxAsks)
			return false;
		++m_tracks.asks[_slot];
		m_tracks.asked = _slot;
		m_tracks.askedMs = clock();
		m_tracks.reader.clear();
		m_port.sendSysex(ed::mmTracksRequest(_slot));
		return true;
	}

	void MmMachine::pumpTracks(const Documents& _view)
	{
		if(!m_tel.ownTracks)
			return;
		using Phase = TracksEdit::Phase;
		for(auto& [slot, e] : m_tracks.wanted)
			if(!e.before && !e.recorded)
			{
				if(const auto p = _view.patterns.find(slot); p != _view.patterns.end())
					e.before = p->second;
				else
					e.recorded = true;	// nothing the page could undo to
			}
		for(auto it = m_tracks.moved.begin(); it != m_tracks.moved.end();)
		{
			const auto p = _view.patterns.find(*it);
			if(m_pushes.busy({Kind::Pattern, *it}) || m_tracks.wanted.count(*it))
			{
				++it;
				continue;
			}
			if(p != _view.patterns.end())
				if(auto played = asPlayed(p->second); !(played == p->second))
					observe(played, Source::Dump);
			it = m_tracks.moved.erase(it);
		}
		if(!ready() || m_recv.queued() > 0 || m_recv.taking() || waveDumpComing(now()))
			return;
		if(m_tracks.asked >= 0 && clock() - m_tracks.askedMs < g_replyMs)
			return;
		m_tracks.asked = -1;

		if(!m_tracks.reads.empty())
		{
			auto& [source, over] = m_tracks.reads.front();
			if(over.all)	// all of it was still on its way: known, or read by an earlier entry
			{
				source->data = over.onto(*over.all->data);
				m_tracks.reads.erase(m_tracks.reads.begin());
			}
			else if(!askTracks(source->slot))
			{
				const auto p = _view.patterns.find(source->slot);
				source->data = p == _view.patterns.end() ? Tracks::plain(16, 0) : Tracks::plain(p->second.length, p->second.multiplier);
				m_tracks.asks.erase(source->slot);
				m_tracks.reads.erase(m_tracks.reads.begin());
				fail({Kind::Pattern, source->slot}, "The machine did not say the track lengths, speeds and trig conditions of "
					+ ed::mmPatternName(source->slot) + ": the copy gets one length and speed and no conditions.");
			}
			return;
		}
		bool send = false;
		for(auto& [slot, e] : m_tracks.wanted)
		{
			if(m_pushes.busy({Kind::Pattern, slot}))	// after the pattern's own dump
				continue;
			if(e.phase == Phase::Send)
				send = true;
			else
			{
				if(!askTracks(slot))
					tracksFailed(slot);
				return;
			}
		}
		if(send)	// together, in one visit to SYSEX RECV
		{
			for(auto& [slot, e] : m_tracks.wanted)
				if(e.phase == Phase::Send && !m_pushes.busy({Kind::Pattern, slot}))
				{
					e.phase = Phase::Check;
					++e.sends;
					m_recv.want(ed::encodeMmTracks(*e.result));
				}
			return;
		}
		if(m_curPattern < 0 || m_curPattern >= 128 || m_pushes.anyBusy())
			return;
		const bool other = m_tracks.shown != m_curPattern;
		if(!other && (clock() - m_tracks.shownMs < g_againMs || !m_loads.idle()))
			return;
		m_tracks.shown = m_curPattern;
		m_tracks.shownMs = clock();
		m_tracks.asks.erase(static_cast<uint8_t>(m_curPattern));	// asked for as long as it plays
		askTracks(static_cast<uint8_t>(m_curPattern));
	}

	void MmMachine::onTracks(const Bytes& _m)
	{
		const auto have = m_tracks.reader.take(_m);
		if(!have || static_cast<int>(have->position) != m_tracks.asked)
			return;
		m_tracks.asked = -1;
		m_tracks.asks.erase(have->position);
		if(const auto k = m_tracks.known.find(have->position); k == m_tracks.known.end() || !(k->second == *have))
		{
			m_tracks.known[have->position] = *have;
			m_tracks.moved.insert(have->position);
		}
		if(!m_tracks.reads.empty())
		{
			auto& [source, over] = m_tracks.reads.front();
			if(source->slot == have->position && !over.all)
			{
				source->data = over.onto(*have);
				m_tracks.reads.erase(m_tracks.reads.begin());
			}
			return;
		}
		tracksRead(*have);
	}

	void MmMachine::tracksRead(const Tracks& _have)
	{
		using Phase = TracksEdit::Phase;
		const auto it = m_tracks.wanted.find(_have.position);
		if(it == m_tracks.wanted.end() || it->second.phase == Phase::Send)
			return;
		auto& e = it->second;
		// a newer edit on top of one the machine may not have yet: it starts from that one's result
		const auto from = e.result ? *e.result : _have;
		const auto want = e.want.onto(_have);
		if(!e.recorded && e.before && e.after)
		{
			if(!(want == from) && !(*e.before == *e.after))
				m_tracks.steps.push_back({*e.before, *e.after, from, want, static_cast<bool>(e.want.all)});
			if(m_tracks.steps.size() > g_maxSteps)
				m_tracks.steps.erase(m_tracks.steps.begin());
		}
		e.recorded = true;
		e.result = want;
		if(want == _have)
		{
			m_tracks.moved.insert(_have.position);
			m_tracks.wanted.erase(it);
			return;
		}
		if(e.sends >= g_maxSends)
			tracksFailed(_have.position);
		else
			e.phase = Phase::Send;
	}

	void MmMachine::tracksFailed(const uint8_t _slot)
	{
		m_tracks.wanted.erase(_slot);
		m_tracks.asks.erase(_slot);
		m_tracks.moved.insert(_slot);
		m_tracks.asked = -1;
		fail({Kind::Pattern, _slot}, "The machine did not take the new length or speed of " + ed::mmPatternName(_slot)
			+ " for its tracks: it plays them as before. Set them in TRACK SETUP on the machine.");
	}

	// The pattern's document with the length and the speed its tracks play: the longest track's length (the grid shows
	// every step that plays), the speed when all have one that OS 1.32B has. tracksDocument says where they differ.
	ed::MmPattern MmMachine::asPlayed(ed::MmPattern _p) const
	{
		const auto known = m_tracks.known.find(_p.position);
		if(!m_tel.ownTracks || known == m_tracks.known.end() || m_tracks.wanted.count(_p.position))
			return _p;
		const auto lengths = perTrack<PerTrack>(known->second, Tracks::g_length), speeds = perTrack<PerTrack>(known->second, Tracks::g_speed);
		const auto longest = *std::max_element(lengths.begin(), lengths.end());
		if(longest >= 2 && longest <= 64)
			_p.length = longest;
		if(const auto m = Tracks::multiplierOf(speeds[0]); m && std::all_of(speeds.begin(), speeds.end(), [&](const uint8_t _s) { return _s == speeds[0]; }))
			_p.multiplier = *m;
		return _p;
	}

	MmMachine::Value MmMachine::tracksDocument() const
	{
		const auto known = m_curPattern < 0 ? m_tracks.known.end() : m_tracks.known.find(static_cast<uint8_t>(m_curPattern));
		if(!m_tel.ownTracks || known == m_tracks.known.end() || m_tracks.wanted.count(known->first))
			return Value();
		Value lengths = Value::array(), speeds = Value::array();
		for(size_t t = 0; t < Tracks::g_tracks; ++t)
		{
			lengths.push(static_cast<int>(known->second.data[Tracks::g_length + t]));
			speeds.push(Tracks::speedName(known->second.data[Tracks::g_speed + t]));
		}
		Value v = Value::object();
		v.set("lengths", std::move(lengths));
		v.set("speeds", std::move(speeds));
		return v;
	}
}
