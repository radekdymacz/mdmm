#include "nativeMachinedrum.h"

#include "nativeState.h"
#include "nativeSongEdit.h"

#include "nativeMachines.h"
#include "nativeOriginalContent.h"

#include "elektronData/factoryGlobals.h"
#include "elektronData/mdCommands.h"
#include "elektronData/mdMachines.h"
#include "elektronData/mdMachineStart.h"
#include "mdLib/mdautomation.h"

#include "fnaOriginalSamples.h"
#include "fnaSession.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mdNative
{
	namespace ed = elektronData;
	static_assert(ClockFollower::g_tickNumerator == fna::Sequencer::tickNumerator);

	namespace
	{
		// The engine's full scale is the machine's: on the ROM's own kits both have the same level at 1 (mdEngineCompareTool,
		// 2026-12-29). It was 5 until then, set from one GND-SIN note (PROBES-manual-gaps.md, P9) with other master effects.
		constexpr float g_outputGain = 1.0f;
		constexpr size_t g_block = 64;
		constexpr uint8_t g_level = 24;
		constexpr std::array<uint8_t, 4> g_stateId{'N', 'M', 'D', '1'};

		fna::LockParameter lockOf(const uint32_t _model, const uint8_t _param, bool& _known)
		{
			using L = fna::LockParameter;
			constexpr std::array<L, 8> knobs{L::MdGndPitch, L::MdGndDecay, L::MdGndRamp, L::MdGndRampDecay, L::MdMachineSlot4, L::MdMachineSlot5,
				L::MdMachineSlot6, L::MdMachineSlot7};
			constexpr std::array<L, 16> rest{L::MdAmplitudeModDepth, L::MdAmplitudeModRate, L::EqFrequency, L::EqGain, L::MdFilterFrequency,
				L::MdFilterWidth, L::MdFilterResonance, L::MdRateReduction, L::MdDrive, L::MdVolume, L::MdPan, L::MdDelaySend, L::MdReverbSend,
				L::MdLfoSpeed, L::MdLfoDepth, L::MdLfoMix};
			_known = true;
			const auto role = mapMachine(_model).role;
			if(role == MachineMap::Role::Midi || role == MachineMap::Role::Control)
				return static_cast<L>(static_cast<unsigned>(L::MdControlLockFirst) + _param);
			if(_param >= 8)
				return rest[_param - 8];
			const int knob = knobOfParam(_model, _param);
			_known = knob >= 0;
			return knobs[static_cast<size_t>(std::max(knob, 0))];
		}

		void put32(std::vector<uint8_t>& _out, const uint32_t _v)
		{
			for(int i = 0; i < 4; ++i)
				_out.push_back(static_cast<uint8_t>(_v >> (8 * i)));
		}

		uint32_t get32(const uint8_t* _d)
		{
			return _d[0] | (uint32_t{_d[1]} << 8) | (uint32_t{_d[2]} << 16) | (uint32_t{_d[3]} << 24);
		}

		void chunk(std::vector<uint8_t>& _out, const char _kind, const std::vector<uint8_t>& _data)
		{
			_out.push_back(static_cast<uint8_t>(_kind));
			put32(_out, static_cast<uint32_t>(_data.size()));
			_out.insert(_out.end(), _data.begin(), _data.end());
		}
	}

	Machinedrum::Machinedrum()
		: m_session(std::make_unique<fna::Session>())
		, m_blank(std::make_unique<fna::TrackParameters>())
		, m_build(std::make_unique<fna::TrackParameters>())
	{
		m_session->prepare(g_sampleRate, g_tracks);
		m_session->configureTapBuses(g_outputs);
		// The machine's own master chain: its EQ and its Dynamix. The engine starts with a bus compressor of ours instead.
		m_session->setMaster(fna::mix::masterCmpOn, 0);
		m_session->setMaster(fna::mix::masterDynOn, 1);
		auto& samples = m_session->mdSample();
		samples.reserveRecorders();
		samples.setProvisionOnSelect(true);
		*m_blank = m_session->trackParameters(0);
		for(auto& t : m_tap)
			t.assign(g_block, 0.0f);
		m_in.reserve(1024);
		m_out.reserve(256);
		m_recorded.reserve(256);
		reset();
	}

	Machinedrum::~Machinedrum() = default;

	void Machinedrum::reset()
	{
		m_kits.clear();
		m_patterns.clear();
		m_songs.clear();
		m_globals.clear();
		starterContent(m_kits, m_patterns);
		for(uint8_t i = 0; i < Song::g_slots; ++i)
		{
			Song s;
			s.position = i;
			m_songs.push_back(s);
		}
		factoryContent();
		for(uint8_t i = 0; i < Global::g_slots; ++i)
			m_globals.push_back(ed::mdFactoryGlobal(i));
		m_pcm = factorySamples();
		stop();
		m_songMode = false;
		m_song = m_songs[0];
		m_songSlot = 0;
		m_global = 0;
		m_track = m_knobPage = 0;
		m_mutes = 0;
		m_soloing = false;
		m_solo = 0;
		m_pattern = 0;
		m_queued = -1;
		m_chain = {};
		m_tempo = m_globals[0].tempo;
		loadKit(m_patterns[0].kit);
		writePattern(m_patterns[0], 0, m_patterns[0].length, false);
		applyRouting();
		applyMutes();
		applySamples();
		settle();
	}

	// The kit's effects as they are once the machine has run a while. The panel's smoothing and the Dynamix take some 100 ms to
	// get there, and a pattern may start with the first block.
	void Machinedrum::settle()
	{
		if(m_playing)
			return;
		const std::array<const float*, 2> in{};
		const std::array<float*, g_outputs> out{};
		for(size_t frames = 0; frames < static_cast<size_t>(g_sampleRate * 0.4); frames += g_block)
			renderBlock(in.data(), out.data(), g_block);
	}

	// The original's kits, patterns and songs over the starter's, when this build has them
	void Machinedrum::factoryContent()
	{
		const auto& original = originalContent();
		for(const auto& dump : splitDumps(original.machinedrum, original.machinedrumSize))
		{
			switch(ed::mdDumpCommand(dump))
			{
			case ed::g_mdKitDump:
				if(const auto k = ed::decodeMdKit(dump); k && k->position < Kit::g_slots)
					m_kits[k->position] = *k;
				break;
			case ed::g_mdPatternDump:
				if(const auto p = ed::decodeMdPattern(dump); p && p->position < g_patterns)
					m_patterns[p->position] = *p;
				break;
			case ed::g_mdSongDump:
				if(const auto s = ed::decodeMdSong(dump); s && s->position < Song::g_slots)
					m_songs[s->position] = *s;
				break;
			default:
				break;
			}
		}
	}

	// ---- in and out ----

	void Machinedrum::receive(const uint8_t* const _data, const size_t _size, const uint32_t _offset)
	{
		if(!_size)
			return;
		Timed t;
		t.offset = _offset;
		if(_data[0] == 0xf0)
		{
			t.index = m_sysexIn.size();
			m_sysexIn.emplace_back(_data, _data + _size);
		}
		else
		{
			t.size = static_cast<uint8_t>(std::min<size_t>(_size, 3));
			std::copy_n(_data, t.size, t.data.begin());
		}
		m_in.push_back(t);
	}

	std::vector<Machinedrum::Message> Machinedrum::takeOutput()
	{
		std::vector<Message> out;
		out.reserve(m_out.capacity());
		out.swap(m_out);
		return out;
	}

	void Machinedrum::send(Bytes _m)
	{
		m_out.push_back({m_now, std::move(_m)});
	}

	void Machinedrum::handle(const Timed& _t)
	{
		if(_t.size)
			onShort(_t.data[0], _t.data[1], _t.data[2]);
		else
			onSysex(m_sysexIn[_t.index]);
	}

	void Machinedrum::onShort(const uint8_t _status, const uint8_t _a, const uint8_t _b)
	{
		const auto& g = global();
		switch(_status)
		{
		case 0xf2:
			if(controlIn())
				songPosition(static_cast<uint16_t>((_a & 0x7f) | ((_b & 0x7f) << 7)));
			return;
		case 0xf8: clockTick(); return;
		case 0xfa:
			if(controlIn())
			{
				if(!m_songMode)
					m_position = -1;	// pattern mode: Start wins over a song position
				start();
			}
			return;
		case 0xfb:
			if(controlIn())
				resume();
			return;
		case 0xfc:
			if(controlIn())
				pause();
			return;
		default:
			break;
		}
		const auto channel = static_cast<uint8_t>(_status & 0x0f);
		switch(_status & 0xf0)
		{
		case 0x80:
			if(channel == g.baseChannel)
				onNote(_a & 0x7f, 0);
			break;
		case 0x90:
			if(channel == g.baseChannel)
				onNote(_a & 0x7f, _b & 0x7f);
			break;
		case 0xb0:
			onControl(channel, _a & 0x7f, _b & 0x7f);
			break;
		case 0xc0:
			if(g.programChange & ed::mdGlobalBits::g_programChangeIn)
			{
				const int from = (g.programChange >> 2) & 0x1f;
				if(from ? channel == from - 1 : channel >= g.baseChannel && channel < g.baseChannel + 4)
					selectPattern(_a & 0x7f);
			}
			break;
		default:
			break;
		}
	}

	void Machinedrum::onControl(const uint8_t _channel, const uint8_t _cc, const uint8_t _value)
	{
		namespace a = md::automation;
		const auto c = a::decodeParameterChange(md::MachineModel::Machinedrum, {static_cast<uint8_t>(0xb0 | _channel), _cc, _value}, global().baseChannel);
		if(!c)
			return;
		if(c->page == a::machinedrum::Mute)
		{
			const auto bit = static_cast<uint16_t>(1u << c->track);
			m_mutes = static_cast<uint16_t>(c->value ? m_mutes | bit : m_mutes & ~bit);
			applyMutes();
		}
		else
			setParam(c->track, c->page == a::machinedrum::Level ? g_level : static_cast<uint8_t>(c->page * 8 + c->index), c->value);
	}

	void Machinedrum::onNote(const uint8_t _note, const uint8_t _velocity)
	{
		const auto target = global().keymap[_note];
		if(target < g_tracks)
		{
			if(_velocity)
				trig(target, _velocity);
		}
		else if(target < Global::g_keymapStart)
		{
			const auto slot = static_cast<uint8_t>(target - Global::g_keymapFirstPattern);
			if(!_velocity)
			{
				if(global().trigMode == 0)
					stop();
				return;
			}
			selectPattern(slot);
			if(global().trigMode < 2 && !m_playing)
				start();
		}
		else if(target == Global::g_keymapStart && _velocity)
			start();
		else if(target == Global::g_keymapStop && _velocity)
			stop();
	}

	void Machinedrum::onSysex(const Bytes& _m)
	{
		if(_m.size() < 6 || _m.back() != 0xf7)
			return;
		if(_m[1] == 0x7e)
		{
			onSampleDump(_m);
			return;
		}
		if(const auto solo = ed::mdOwnSoloFrom(_m))
		{
			setSolo(*solo);
			return;
		}
		if(auto hit = ed::mdOwnHitFrom(_m))
		{
			m_hitValues[hit->track] = std::move(hit->values);
			return;
		}
		if(_m.size() < 8 || _m[1] != 0x00 || _m[2] != 0x20 || _m[3] != 0x3c || _m[4] != 0x02)
			return;
		if(ed::mdDumpCommand(_m))
			onDump(_m);
		else
			onCommand(_m);
	}

	void Machinedrum::sendStatus(const uint8_t _param)
	{
		const auto s = status();
		int value = -1;
		switch(static_cast<ed::MdStatus>(_param))
		{
		case ed::MdStatus::GlobalSlot: value = m_global; break;
		case ed::MdStatus::Kit: value = m_kitSlot; break;
		case ed::MdStatus::Pattern: value = s.pattern; break;
		case ed::MdStatus::Song: value = m_songSlot; break;
		case ed::MdStatus::SequencerMode: value = m_songMode ? 1 : 0; break;
		case ed::MdStatus::LockMode: value = global().extendedMode ? 1 : 0; break;
		case ed::MdStatus::Track: value = m_track; break;
		}
		if(value >= 0)
			send({0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x72, _param, static_cast<uint8_t>(value & 0x7f), 0xf7});
	}

	void Machinedrum::onCommand(const Bytes& _m)
	{
		const auto count = _m.size() - 8;	// data bytes between the command and F7
		const auto arg = [&](const size_t _i) { return _i < count ? _m[7 + _i] : uint8_t{0}; };
		const auto need = [&](const size_t _n) { return count >= _n; };
		const auto track = static_cast<size_t>(arg(0) & 0x0f);
		switch(_m[6])
		{
		case 0x51:
			if(need(1) && arg(0) < Global::g_slots)
				send(ed::encodeMdGlobal(m_globals[arg(0)]));
			break;
		case 0x53:
			if(need(1) && arg(0) < Kit::g_slots)
				send(ed::encodeMdKit(m_kits[arg(0)]));
			break;
		case 0x68:
			if(need(1))
			{
				send(ed::encodeMdPattern(m_patterns[arg(0) & 0x7f]));
				m_unread.sent(arg(0) & 0x7f);
			}
			break;
		case 0x6a:
			if(need(1) && arg(0) < Song::g_slots)
				send(ed::encodeMdSong(m_songs[arg(0)]));
			break;
		case 0x70:
			if(need(1))
				sendStatus(arg(0));
			break;
		case 0x71:
			if(!need(2))
				break;
			switch(static_cast<ed::MdStatus>(arg(0)))
			{
			case ed::MdStatus::SequencerMode:
				if((arg(1) != 0) != m_songMode)
				{
					m_songMode = arg(1) != 0;
					m_queued = m_cued = -1;
					m_chain = {};
					m_session->cancelStagedPattern();
					if(m_playing)
						songModeWhilePlaying();
					else if(m_songMode)
						m_row = 0;
					if(!m_songMode)
					{
						m_shownStart = m_shownLength = 0;
						playingPatternChanged();
					}
				}
				break;
			case ed::MdStatus::LockMode: m_globals[m_global].extendedMode = arg(1) ? 1 : 0; break;
			case ed::MdStatus::Track: m_track = arg(1) & 0x0f; break;
			default: break;
			}
			break;
		case 0x55:
			if(need(16))
			{
				for(size_t i = 0; i < Kit::g_nameSize; ++i)
					m_kit.name[i] = arg(i);
				kitChanged();
			}
			break;
		case 0x56:
			if(need(1) && arg(0) < Global::g_slots)
			{
				m_global = arg(0);
				setTempo(global().tempo);
				applyRouting();
			}
			break;
		case 0x57:
			if(need(1))
				selectPattern(arg(0) & 0x7f);
			break;
		case 0x58:
			if(need(1) && arg(0) < Kit::g_slots)
			{
				loadKit(arg(0));
				linkKit();
				playingPatternChanged();	// a lock means the new machines' parameters
				restage();
			}
			break;
		case 0x59:
			if(need(1) && arg(0) < Kit::g_slots)
			{
				m_kitSlot = arg(0);
				m_kit.position = m_kitSlot;
				m_lent.erase(m_kitSlot);
				m_kits[m_kitSlot] = m_kit;
				m_session->setCurrentKit(m_kitSlot);
				linkKit();
				restage();
				kitChanged();
			}
			break;
		case 0x5b:
			if(need(3))
			{
				const auto model = static_cast<uint32_t>(arg(1) | (arg(2) ? ed::g_mdUwFlag : 0u));
				m_kit.models[track] = model;
				const auto start = ed::mdMachineStart(model);
				std::copy_n(start.begin(), std::min<size_t>(arg(3) + 1u, 3) * 8, m_kit.params[track].begin());
				applyTrack(track);
				playingPatternChanged();	// a lock means the new machine's parameter
				kitChanged();
			}
			break;
		case 0x5c:
			if(need(2))
			{
				m_globals[m_global].routing[track] = std::min<uint8_t>(arg(1), Global::g_mainOutput);
				applyRouting();
			}
			break;
		case 0x5d: case 0x5e: case 0x5f: case 0x60:
			if(need(2) && arg(0) < 8)
			{
				constexpr std::array<uint8_t, 4> fx{Kit::RhythmEcho, Kit::GateBox, Kit::Eq, Kit::Dynamix};
				m_kit.masterFx[fx[_m[6] - 0x5d]][arg(0)] = arg(1);
				applyMasterFx();
				kitChanged();
			}
			break;
		case 0x61:
			if(need(2))
			{
				setTempo(static_cast<uint16_t>((arg(0) << 7) | arg(1)));
				m_globals[m_global].tempo = m_tempo;
			}
			break;
		case 0x62:
			if(need(2))
			{
				const auto t = static_cast<size_t>((arg(0) >> 3) & 0x0f);
				auto& l = m_kit.lfos[t];
				switch(arg(0) & 7)
				{
				case 0: l.track = arg(1); break;
				case 1: l.param = arg(1); break;
				case 2: l.shape1 = arg(1); break;
				case 3: l.shape2 = arg(1); break;
				case 4: l.update = arg(1); break;
				default: return;
				}
				applyTrack(t);
				kitChanged();
			}
			break;
		case 0x64:
			m_globals[m_global].keymap = ed::mdFactoryGlobal(0).keymap;
			break;
		case 0x65: case 0x66:
			if(need(2))
			{
				auto& groups = _m[6] == 0x65 ? m_kit.trigGroups : m_kit.muteGroups;
				groups[track] = arg(1) < g_tracks ? arg(1) : Kit::g_noGroup;
				applyTrack(track);
				kitChanged();
			}
			break;
		case 0x6c:
			if(need(1) && arg(0) < Song::g_slots && !m_playing)	// a playing song ignores LOAD SONG
			{
				m_songSlot = arg(0);
				m_song = m_songs[m_songSlot];
				m_row = 0;
				m_position = -1;
			}
			break;
		case 0x6d:
			if(need(1) && arg(0) < Song::g_slots)
			{
				m_songSlot = arg(0);
				m_song.position = m_songSlot;
				m_songs[m_songSlot] = m_song;
			}
			break;
		case 0x73:
			if(need(5) && arg(0) < ed::g_mdRomSlots)
			{
				std::string name;
				for(size_t i = 1; i <= 4; ++i)
					name.push_back(static_cast<char>(arg(i)));
				while(!name.empty() && (name.back() == ' ' || name.back() == 0))
					name.pop_back();
				m_pcm[arg(0)].name = name;
				if(!m_transfer.active)
					applySamples();
			}
			break;
		default:
			break;
		}
	}

	void Machinedrum::onDump(const Bytes& _m)
	{
		switch(ed::mdDumpCommand(_m))
		{
		case ed::g_mdGlobalDump:
			// stored at once; the active one is applied when it is made active (0x56)
			if(const auto g = ed::decodeMdGlobal(_m); g && g->position < Global::g_slots)
				m_globals[g->position] = *g;
			break;
		case ed::g_mdKitDump:
			if(const auto k = ed::decodeMdKit(_m); k && k->position < Kit::g_slots)
			{
				m_lent.erase(k->position);
				m_kits[k->position] = *k;
			}
			break;
		case ed::g_mdPatternDump:
			if(auto p = ed::decodeMdPattern(_m); p && p->position < g_patterns)
			{
				m_unread.keep(*p, m_patterns[p->position], m_frame, uint64_t{2} * g_sampleRate);
				m_patterns[p->position] = *p;
				// steps for a pattern that was left meanwhile: it gets its kit again
				const auto kit = static_cast<uint8_t>(p->kit % Kit::g_slots);
				if(const auto lent = m_lent.find(kit); lent != m_lent.end() && m_kits[kit] == lent->second.before
					&& std::any_of(p->trigs.begin(), p->trigs.end(), [](const auto _t) { return _t != 0; }))
				{
					m_kits[kit] = lent->second.copy;
					send(ed::encodeMdKit(m_kits[kit]));
				}
				if(p->position == m_pattern)
				{
					// as the machine: the pattern that plays brings the kit it links
					if(global().extendedMode && p->kit % Kit::g_slots != m_kitSlot)
						loadKit(p->kit);
					playingPatternChanged();
				}
				if(p->position == m_queued)
					cuePattern(p->position);
			}
			break;
		case ed::g_mdSongDump:
			if(const auto s = ed::decodeMdSong(_m); s && s->position < Song::g_slots)
			{
				m_songs[s->position] = *s;
				if(s->position == m_songSlot)
					takeSong(*s);
			}
			break;
		default:
			break;
		}
	}

	// ---- samples (MIDI Sample Dump Standard) ----

	void Machinedrum::onSampleDump(const Bytes& _m)
	{
		const auto reply = [&](const uint8_t _what, const uint8_t _packet) { send({0xf0, 0x7e, _m[2], _what, _packet, 0xf7}); };
		const auto get21 = [&](const size_t _i) { return static_cast<uint32_t>(_m[_i] | (_m[_i + 1] << 7) | (_m[_i + 2] << 14)); };
		if(_m[3] == 0x01 && _m.size() == 21)
		{
			const auto slot = static_cast<uint32_t>(_m[4] | (_m[5] << 7));
			const auto period = get21(7);
			if(slot >= ed::g_mdRomSlots || _m[6] < 8 || _m[6] > 28 || !period)
			{
				reply(0x7d, 0);
				return;
			}
			m_transfer.active = true;
			m_transfer.slot = static_cast<uint8_t>(slot);
			m_transfer.bits = _m[6];
			m_transfer.rate = static_cast<uint32_t>(std::lround(1e9 / period));
			m_transfer.length = get21(10);
			const auto loop = get21(13), end = std::min(get21(16) + 1, m_transfer.length);	// the last one that plays
			m_transfer.loop = _m[19] != 0x7f && loop < end ? static_cast<int32_t>(loop) : -1;
			m_transfer.loopEnd = static_cast<int32_t>(end);
			m_transfer.packet = 0;
			m_transfer.samples.clear();
			m_transfer.samples.reserve(m_transfer.length);
			reply(0x7f, 0);
		}
		else if(_m[3] == 0x02 && _m.size() == 127)
		{
			if(!m_transfer.active)
			{
				reply(0x7d, _m[4]);
				return;
			}
			uint8_t sum = 0;
			for(size_t i = 1; i < 125; ++i)
				sum ^= _m[i];
			if((sum & 0x7f) != _m[125])
			{
				reply(0x7e, _m[4]);
				return;
			}
			// Several packets are on their way at once: one sent again is not taken twice, one past a gap waits for the
			// sender to send the missing one again.
			if(_m[4] != m_transfer.packet)
			{
				if(((m_transfer.packet - _m[4]) & 0x7f) <= 64)
					reply(0x7f, _m[4]);
				return;
			}
			m_transfer.packet = (m_transfer.packet + 1) & 0x7f;
			const size_t bytes = (m_transfer.bits + 6u) / 7u;
			for(size_t i = 5; i + bytes <= 125 && m_transfer.samples.size() < m_transfer.length; i += bytes)
			{
				uint32_t w = 0;		// left-justified, unsigned
				for(size_t b = 0; b < bytes; ++b)
					w = (w << 7) | _m[i + b];
				w <<= 32 - 7 * bytes;
				m_transfer.samples.push_back(static_cast<int16_t>(static_cast<int32_t>(w >> 16) - 0x8000));
			}
			reply(0x7f, _m[4]);
			if(m_transfer.samples.size() >= m_transfer.length)
			{
				m_transfer.active = false;
				auto& s = m_pcm[m_transfer.slot];
				s.rate = m_transfer.rate;
				s.loop = m_transfer.loop;
				s.loopEnd = m_transfer.loop < 0 ? 0 : m_transfer.loopEnd;
				s.pcm = m_transfer.samples.empty() ? nullptr : std::make_shared<const std::vector<int16_t>>(std::move(m_transfer.samples));
				m_transfer.samples = {};
				applySamples();
			}
		}
		else if(_m[3] == 0x7d)
			m_transfer = {};
	}

	const Machinedrum::Samples& Machinedrum::factorySamples()
	{
		static const Samples samples = []
		{
			Samples all;
			const auto& slots = fna::originalSamples().romSlots;
			for(size_t i = 0; i < all.size() && i < slots.size(); ++i)
				if(const auto& s = slots[i]; s.pcm && s.frames)
					all[i] = {std::make_shared<const std::vector<int16_t>>(s.pcm, s.pcm + s.frames), s.rate, s.name, s.loop, s.loopEnd};
			return all;
		}();
		return samples;
	}

	void Machinedrum::applySamples()
	{
		auto& system = m_session->mdSample();
		auto bank = std::make_shared<ed::MdSampleBank>();
		const auto* const before = m_samples.get();
		for(uint8_t i = 0; i < ed::g_mdRomSlots; ++i)
		{
			const auto& s = m_pcm[i];
			const auto* const old = before && i < before->rom.size() ? &before->rom[i] : nullptr;
			ed::MdSampleSlot slot;
			slot.slot = i;
			slot.name = s.name;
			if(s.pcm)
			{
				slot.empty = false;
				slot.length = static_cast<uint32_t>(s.pcm->size());
				slot.rate = s.rate;
				slot.pcm = s.pcm;
				if(s.loop >= 0)
					slot.loop = std::pair(static_cast<uint32_t>(s.loop), static_cast<uint32_t>(s.loopEnd));
				const auto& pcm = *s.pcm;
				if(old && old->pcm == s.pcm && old->loop == slot.loop)
					slot.peaks = old->peaks;
				else
				{
					slot.peaks = ed::mdPeaks(slot.length, ed::g_mdSampleBins, [&](const uint32_t _i) { return static_cast<float>(pcm[_i]) / 32768.0f; });
					std::vector<float> f(pcm.size());
					std::transform(pcm.begin(), pcm.end(), f.begin(), [](const int16_t _v) { return static_cast<float>(_v) / 32768.0f; });
					system.bank().loadPcm(system.tables(), i + 1u, f.data(), s.loop < 0 ? f.size() : static_cast<size_t>(s.loopEnd), s.rate, s.loop);
				}
			}
			else if(old && old->pcm)
				system.bank().clearSlot(i + 1u);
			bank->rom.push_back(std::move(slot));
		}
		for(uint8_t i = 0; i < ed::g_mdRamSlots; ++i)
		{
			ed::MdSampleSlot slot;
			slot.ram = true;
			slot.slot = i;
			bank->ram.push_back(before && i < before->ram.size() ? before->ram[i] : slot);
		}
		bank->ramReadable = m_showsRam;
		if(!m_showsRam)
			bank->ramReason = "The RAM recordings of this engine are not shown yet.";
		bank->signature = (before ? before->signature : 0) + 1;
		m_samples = std::move(bank);
	}

	void Machinedrum::readRam()
	{
		static_assert(std::tuple_size_v<decltype(m_takes)> == ed::g_mdRamSlots);
		if(!m_samples)
			return;
		std::shared_ptr<ed::MdSampleBank> next;
		const auto change = [&]
		{
			if(!next)
				next = std::make_shared<ed::MdSampleBank>(*m_samples);
			return next.get();
		};
		if(!m_showsRam)
		{
			m_showsRam = true;
			change()->ramReadable = true;
			next->ramReason.clear();
		}
		auto& system = m_session->mdSample();
		const auto& tables = system.tables();
		for(uint8_t i = 0; i < m_takes.size(); ++i)
		{
			auto& t = m_takes[i];
			const auto* const r = system.bank().ram(i + 1u);
			const int64_t length = r && r->used && tables.expand ? r->length : 0;
			const auto read = [&](const int64_t _to, const size_t _most)
			{
				for(const auto end = std::min(static_cast<size_t>(std::max<int64_t>(0, _to)), t.pcm.size() + _most); t.pcm.size() < end;)
				{
					const auto at = t.pcm.size();
					const auto word = r->words[1 + at / 2];
					t.pcm.push_back(static_cast<int16_t>(std::clamp(tables.expand[(at & 1 ? word : word >> 12) & 0xfff] >> 8, -32768, 32767)));
				}
			};
			const auto show = [&]
			{
				auto& slot = change()->ram[i];
				slot = {};
				slot.ram = true;
				slot.slot = i;
				if(!t.pcm.empty())
				{
					slot.empty = false;
					slot.length = static_cast<uint32_t>(t.pcm.size());
					slot.rate = static_cast<uint32_t>(std::lround(t.rate * 44100.0 / fna::mdSampleImport::nativeRateScale));
					slot.pcm = std::make_shared<const std::vector<int16_t>>(std::move(t.pcm));
				}
				t.pcm = {};
				t.shown = true;
			};
			const auto take = system.takes(i + 1u);
			if(take != t.take || length < t.length)
			{
				// a loop that is recorded again and again never rests: the take before, with its end, which is still in the buffer
				if(const auto had = static_cast<int64_t>(t.pcm.size()); !t.shown && had && take == t.take + 1 && length < had && system.takeBefore(i + 1u) - had < 16384)
				{
					read(std::min(system.takeBefore(i + 1u), static_cast<int64_t>(r->words.size() - 4) * 2), 16384);
					show();
				}
				t.take = take;
				t.length = 0;
				t.rest = 0;
				t.pcm.clear();
				t.shown = false;
			}
			t.rest = length == t.length ? static_cast<uint8_t>(std::min<int>(t.rest + 1, g_ramRest)) : uint8_t{0};
			t.length = length;
			if(t.shown)
			{
				if(!t.rest)
					t.shown = false;		// longer than what was shown: read again
				continue;
			}
			if(length)
				t.rate = r->rate;
			read(length, m_playing ? 16384 : static_cast<size_t>(length));
			if(t.rest >= g_ramRest && static_cast<int64_t>(t.pcm.size()) >= length)
				show();
		}
		if(next)
		{
			++next->signature;
			m_samples = std::move(next);
		}
	}

	std::vector<int16_t> Machinedrum::samplePlayed(const std::vector<int16_t>& _pcm, const uint32_t _rate, const int _slot, const std::array<uint8_t, 8>& _values,
		const std::optional<std::pair<uint32_t, uint32_t>>& _loop)
	{
		using Player = fna::MdSamplePlayer;
		const auto system = std::make_unique<fna::MdSampleSystem>();
		const auto tables = system->tables();
		std::vector<float> f(_pcm.size());
		std::transform(_pcm.begin(), _pcm.end(), f.begin(), [](const int16_t _v) { return static_cast<float>(_v) / 32768.0f; });
		const uint32_t source = _slot < 0 ? 25 : static_cast<uint32_t>(_slot) + 1;
		std::vector<int16_t> out;
		fna::MdSampleSource src;
		const bool loops = _loop && _loop->first < _loop->second && _loop->second <= f.size();
		if(system->bank().loadPcm(tables, source, f.data(), loops ? _loop->second : f.size(), _rate, loops ? static_cast<int64_t>(_loop->first) : -1) != fna::MdSampleStatus::Ok || !system->bank().source(source, src))
			return out;
		std::array<double, 8> knobs{};
		std::copy(_values.begin(), _values.end(), knobs.begin());
		Player player;
		Player::Raw raw;
		if(!Player::fromKnobs(fna::MdSampleSystem::variantOf(source), knobs, tables, raw))
			return out;
		player.prepare();
		player.setRaw(raw);
		player.init(static_cast<int32_t>(source) - 1);
		player.trigger(src);
		Player::WordBlock block{};
		constexpr float level = 2.55f / 256.0f;	// the player is 8 dB below the sample; a track's level makes up for it
		size_t heard = 0;
		while(out.size() < 440960)
		{
			player.render(tables, src, block);
			for(const auto w : block)
			{
				out.push_back(static_cast<int16_t>(std::clamp(static_cast<int>(static_cast<float>(w) * level), -32768, 32767)));
				if(std::abs(static_cast<int>(out.back())) > 8)
					heard = out.size();
			}
			if(player.state().stopped && out.size() > heard + 4410)
				break;
		}
		if(!player.state().stopped)	// a loop or retrigs without an end: ten seconds, without a click
			for(size_t i = 0; i < 2205 && i < out.size(); ++i)
				out[out.size() - 1 - i] = static_cast<int16_t>(out[out.size() - 1 - i] * static_cast<int>(i) / 2205);
		out.resize(heard);
		return out;
	}

	// ---- the kit ----

	void Machinedrum::loadKit(const uint8_t _slot)
	{
		if(m_lent.count(m_kitSlot) && !untouched(m_kitSlot))
			m_lent.erase(m_kitSlot);	// used: it is the pattern's own from now on
		m_kitSlot = static_cast<uint8_t>(_slot % Kit::g_slots);
		m_kit = m_kits[m_kitSlot];
		m_turned.fill(0);
		m_kit.position = m_kitSlot;
		m_session->setCurrentKit(m_kitSlot);
		applyKit();
		kitChanged();
	}

	// LOAD KIT and SAVE KIT: in EXTENDED the pattern plays that kit from now on, in CLASSIC a pattern recalls none.
	void Machinedrum::linkKit()
	{
		if(global().extendedMode)
			m_patterns[m_pattern].kit = m_kitSlot;
	}

	// Another kit plays: the pattern that waits says again if it brings its own.
	void Machinedrum::restage()
	{
		if(m_songMode && m_cued >= 0)
			cueRow(m_cued);
		else if(m_queued >= 0)
			cuePattern(static_cast<uint8_t>(m_queued));
	}

	void Machinedrum::applyKit()
	{
		for(size_t t = 0; t < g_tracks; ++t)
			applyTrack(t);
		applyMasterFx();
	}

	void Machinedrum::applyTrack(const size_t _t)
	{
		using Role = MachineMap::Role;
		using ControlRole = fna::Engine::ControlRole;
		const auto& v = m_kit.params[_t];
		const auto machine = mapMachine(m_kit.models[_t]);
		auto& p = *m_build;
		p = *m_blank;
		p.machine = static_cast<fna::MachineType>(machine.type);
		p.mdTrack.amplitudeModDepth = v[8];
		p.mdTrack.amplitudeModRate = v[9];
		p.eqFrequency = v[10];
		p.eqGain = v[11];
		p.mdTrack.filterFrequency = v[12];
		p.mdTrack.filterWidth = v[13];
		p.mdTrack.filterResonance = v[14];
		p.mdTrack.rateReduction = v[15];
		p.mdTrack.drive = v[16];
		p.mdMixer.volume = v[17];
		p.mdMixer.pan = v[18];
		p.mdMixer.delaySend = v[19];
		p.mdMixer.reverbSend = v[20];
		p.mdMixer.level = m_kit.levels[_t];

		const auto& l = m_kit.lfos[_t];
		const auto dest = static_cast<uint8_t>(l.track < g_tracks ? l.track : _t);
		const int destParam = l.param < 8 ? knobOfParam(m_kit.models[dest], l.param) : l.param < 24 ? l.param : -1;
		p.mdLfo.enabled = destParam >= 0;
		p.mdLfo.destTrack = dest;
		p.mdLfo.destParam = static_cast<uint8_t>(std::max(destParam, 0));
		p.mdLfo.shape1 = std::min<uint8_t>(l.shape1, 5);
		p.mdLfo.shape2 = std::min<uint8_t>(l.shape2, 5);
		p.mdLfo.mode = std::min<uint8_t>(l.update, 2);
		p.mdLfo.speed = v[21];
		p.mdLfo.depth = v[22];
		p.mdLfo.mix = v[23];
		p.triggerTarget = static_cast<int8_t>(m_kit.trigGroups[_t] < g_tracks ? m_kit.trigGroups[_t] : -1);
		p.chokeTarget = static_cast<int8_t>(m_kit.muteGroups[_t] < g_tracks ? m_kit.muteGroups[_t] : -1);
		p.muted = (silent(m_mutes) >> _t) & 1;

		m_session->setTrackParameters(_t, p);
		const auto role = machine.role == Role::Midi ? ControlRole::Midi : machine.role == Role::Control ? static_cast<ControlRole>(machine.source) : ControlRole::None;
		m_session->setControlMachine(_t, role, machine.role == Role::Midi ? machine.source : 0);
		if(role != ControlRole::None)
		{
			for(uint8_t i = 0; i < Kit::g_paramsPerTrack; ++i)
				m_session->setControlParam(_t, i, v[i]);
			return;
		}
		applyParam(_t, 0);
		if(machine.role == Role::Player)
			m_session->setMdSampleSource(_t, machine.source);
		else if(machine.role == Role::Recorder)
			m_session->setMdRecordBuffer(_t, machine.source, 0);
	}

	// One value of the working kit into the engine (with the values that share its setter).
	void Machinedrum::applyParam(const size_t _t, const uint8_t _param)
	{
		const auto& v = m_kit.params[_t];
		const auto machine = mapMachine(m_kit.models[_t]);
		if(_param < 8)
		{
			std::array<double, 8> knobs{};
			if(machine.type == static_cast<uint8_t>(fna::MachineType::MdPiSdCandidate))
				knobs[7] = 64;		// not a parameter of the machine (knobOfParam)
			for(uint8_t i = 0; i < 8; ++i)
				if(const int k = knobOfParam(m_kit.models[_t], i); k >= 0)
					knobs[static_cast<size_t>(k)] = v[i];
			using T = fna::MachineType;
			const auto type = static_cast<T>(machine.type);
			if(machine.role == MachineMap::Role::Recorder)
				m_session->setMdRecorderKnobs(_t, knobs);
			else if(type == T::MdGndSinCandidate || type == T::MdGndNsCandidate || type == T::MdGndImCandidate)
				m_session->setGndRawKnobs(_t, {knobs[0], knobs[1], knobs[2], knobs[3]});
			else if(type != T::MdGndEmptyCandidate)
				m_session->setMachineKnobs(_t, knobs);
		}
		else if(_param < 17)
			m_session->setTrackChain(_t, {float(v[8]), float(v[9]), float(v[10]), float(v[11]), float(v[12]), float(v[13]), float(v[14]), float(v[15]), float(v[16])});
		else if(_param < 21 || _param == g_level)
			m_session->setTrackMixer(_t, v[17], m_kit.levels[_t], v[18], v[19], v[20]);
		else
		{
			*m_build = m_session->trackParameters(_t);
			m_build->mdLfo.speed = v[21];
			m_build->mdLfo.depth = v[22];
			m_build->mdLfo.mix = v[23];
			m_session->setTrackParameters(_t, *m_build);
		}
	}

	void Machinedrum::setParam(const size_t _track, const uint8_t _param, const uint8_t _value)
	{
		auto& v = _param == g_level ? m_kit.levels[_track] : m_kit.params[_track][_param];
		if(v == _value)
			return;
		v = _value;
		const auto role = mapMachine(m_kit.models[_track]).role;
		if(_param != g_level && (role == MachineMap::Role::Midi || role == MachineMap::Role::Control))
			m_session->editControlParam(_track, _param, _value);
		else
			applyParam(_track, _param);
		kitChanged();
	}

	void Machinedrum::applyMasterFx()
	{
		fna::LiveReturnsMap::Knobs knobs{};
		constexpr std::array<size_t, 4> order{Kit::RhythmEcho, Kit::GateBox, Kit::Eq, Kit::Dynamix};
		for(size_t s = 0; s < order.size(); ++s)
			for(size_t i = 0; i < 8; ++i)
				knobs[s * 8 + i] = std::min<uint8_t>(m_kit.masterFx[order[s]][i], 127);
		m_session->setLiveReturnsKnobs(knobs);
	}

	void Machinedrum::applyRouting()
	{
		for(size_t t = 0; t < g_tracks; ++t)
		{
			const auto out = global().routing[t];
			m_session->setTrackRoute(t, out < Global::g_mainOutput ? out + 1u : 0u);
		}
	}

	void Machinedrum::applyMutes()
	{
		for(size_t t = 0; t < g_tracks; ++t)
			m_session->setTrackMuteSolo(t, (silent(m_mutes) >> t) & 1, false);
	}

	// The tracks not heard with _mutes: while a solo holds, every other one. A RAM recorder keeps its own mute, which is its
	// capture and freeze.
	uint16_t Machinedrum::silent(const uint16_t _mutes) const
	{
		if(!m_soloing)
			return _mutes;
		uint16_t s = 0;
		for(size_t t = 0; t < g_tracks; ++t)
			s = static_cast<uint16_t>(s | ((ed::mdMachineFacts(m_kit.models[t]).recorder ? _mutes >> t & 1 : ~m_solo >> t & 1) << t));
		return s;
	}

	void Machinedrum::setSolo(const ed::MdOwnSolo& _solo)
	{
		if(_solo.on && !m_soloing && _solo.tracks)
			m_mutes = _solo.mutes;
		m_soloing = _solo.on;
		m_solo = _solo.on ? _solo.tracks : uint16_t{0};
		applyMutes();
		if(m_cued >= 0)
			m_session->stageMutes(fna::TrackMask(silent(m_song.rows[static_cast<size_t>(m_cued)].mutes)), true);
	}

	// ---- patterns ----

	// Steps _start to _end of _pattern into the pattern the engine edits. _blank: that one is empty (a staged pattern).
	void Machinedrum::writePattern(const Pattern& _pattern, const size_t _start, const size_t _end, const bool _blank)
	{
		auto& s = *m_session;
		const size_t held = _pattern.extended ? 64 : 32;
		const auto start = std::min(_start, held - 1);
		const auto length = std::clamp<size_t>(_end > start ? _end - start : 1, 1, held - start);
		const auto bit = [&](const uint64_t _word, const size_t _step) { return ((_word >> (start + _step)) & 1) != 0; };

		s.setTempoMultiplier(std::min<uint32_t>(_pattern.tempoMultiplier, 3));
		s.setSwingAmount(_pattern.swingAmount & 0x3fff);
		s.setAccentAmount(std::min<uint32_t>(_pattern.accentAmount, 127));
		s.setAccentEditAll(_pattern.accentEditAll != 0);
		s.setSlideEditAll(_pattern.slideEditAll != 0);
		for(size_t n = 0; n < length; ++n)
		{
			s.setPatternAccent(n, bit(_pattern.accentPattern, n));
			s.setPatternSlide(n, bit(_pattern.slidePattern, n));
			s.setPatternSwing(n, bit(_pattern.swingPattern, n));
		}
		size_t row = 0;
		for(size_t t = 0; t < g_tracks; ++t)
		{
			if(!_blank)
			{
				s.clearStepTrigs(t);
				s.clearStepLocks(t);
			}
			s.setPatternLength(t, length);
			s.setTrackSwingOwn(t, _pattern.swingEditAll == 0);
			for(size_t n = 0; n < length; ++n)
			{
				s.setPatternStep(t, n, bit(_pattern.trigs[t], n));
				s.setStepAccent(t, n, bit(_pattern.trackAccent[t], n));
				s.setStepSlide(t, n, bit(_pattern.trackSlide[t], n));
				s.setStepSwing(t, n, bit(_pattern.trackSwing[t], n));
			}
			for(uint8_t p = 0; p < 32; ++p)
			{
				if(!((_pattern.lockMasks[t] >> p) & 1))
					continue;
				const auto index = row++;
				if(index >= Pattern::g_lockRows || p >= Kit::g_paramsPerTrack)
					continue;
				bool known = false;
				const auto id = lockOf(m_kit.models[t], p, known);
				if(!known)
					continue;
				for(size_t n = 0; n < length; ++n)
					if(const auto value = _pattern.lockRows[index][start + n]; value <= 127)
						s.setStepLock(t, n, id, value, true);
			}
		}
	}

	// The pattern that plays was edited (or the kit's machines changed): it plays on with the new steps.
	// The pattern that plays, written into the engine again. A trig played ahead of its step sounded already.
	void Machinedrum::playingPatternChanged()
	{
		const auto& p = m_patterns[m_pattern];
		const bool row = m_songMode && m_playing && m_shownLength;
		writePattern(p, row ? m_shownStart : 0, row ? m_shownStart + m_shownLength : p.length, false);
		for(const auto& r : m_recorded)
			if(m_playing && r.place.pattern == m_pattern && r.place.step >= m_shownStart)
				m_session->setPatternStep(r.track, r.place.step - m_shownStart, false);
	}

	// One step of a track as the pattern has it, into the pattern that plays.
	void Machinedrum::writeStep(const size_t _track, const size_t _step)
	{
		const auto& p = m_patterns[m_pattern];
		const auto length = playedSteps();
		if(_step < m_shownStart || _step - m_shownStart >= length)
			return;
		const auto n = _step - m_shownStart;
		m_session->setPatternStep(_track, n, ed::hasTrig(p, _track, _step));
		for(uint8_t i = 0; i < Kit::g_paramsPerTrack; ++i)
		{
			bool known = false;
			const auto id = lockOf(m_kit.models[_track], i, known);
			const auto value = ed::lockValue(p, _track, i, _step);
			if(known)
				m_session->setStepLock(_track, n, id, value.value_or(0), value.has_value());
		}
	}

	// A pattern chosen by a message or a key: a chain ends.
	void Machinedrum::selectPattern(const uint8_t _slot)
	{
		m_chain = {};
		carryKit(_slot);
		cuePattern(_slot);
		returnKits();
	}

	// A new beat: an empty pattern whose kit has no machine on any track would be silent whatever is put in it. It gets the
	// kit that plays, as a copy in its own slot. (The machine has factory kits in every slot; ours start empty after the first.)
	void Machinedrum::carryKit(const uint8_t _slot)
	{
		const auto& p = m_patterns[_slot];
		const auto kit = static_cast<uint8_t>(p.kit % Kit::g_slots);
		const auto none = [](const auto& _values) { return std::all_of(_values.begin(), _values.end(), [](const auto _v) { return !_v; }); };
		if(m_songMode || !global().extendedMode || kit == m_kitSlot || !none(p.trigs) || !none(m_kits[kit].models) || none(m_kit.models))
			return;
		auto copy = m_kit;
		copy.position = kit;
		m_lent.insert_or_assign(kit, Lent{m_kits[kit], copy});
		m_kits[kit] = copy;
	}

	// A lent kit nobody has used: the slot holds the copy, no pattern with steps plays it, and no value of it was set.
	bool Machinedrum::untouched(const uint8_t _kit) const
	{
		const auto lent = m_lent.find(_kit);
		return lent != m_lent.end() && m_kits[_kit] == lent->second.copy && (_kit != m_kitSlot || m_kit == lent->second.copy)
			&& std::none_of(m_patterns.begin(), m_patterns.end(), [&](const Pattern& _p)
			{
				return _p.kit % Kit::g_slots == _kit && std::any_of(_p.trigs.begin(), _p.trigs.end(), [](const auto _t) { return _t != 0; });
			});
	}

	// The lent kits of patterns that are left go back, when nothing was done with them. The desk hears what the slot holds.
	void Machinedrum::returnKits()
	{
		const auto plays = [&](const uint8_t _kit)
		{
			const auto of = [&](const int _pattern) { return _pattern >= 0 && m_patterns[static_cast<size_t>(_pattern)].kit % Kit::g_slots == _kit; };
			return _kit == m_kitSlot || of(m_pattern) || of(m_queued)
				|| std::any_of(m_chain.patterns.begin(), m_chain.patterns.begin() + static_cast<std::ptrdiff_t>(m_chain.length), of);
		};
		for(const auto& [kit, lent] : m_lent)
		{
			if(plays(kit) || !untouched(kit))
				continue;
			m_kits[kit] = lent.before;
			send(ed::encodeMdKit(lent.before));
		}
	}

	void Machinedrum::cuePattern(const uint8_t _slot)
	{
		if(m_songMode)
			return;
		if(!m_playing)
		{
			m_queued = -1;
			m_session->cancelStagedPattern();
			m_pattern = _slot;
			m_position = -1;
			m_paused = false;
			if(global().extendedMode && m_patterns[_slot].kit % Kit::g_slots != m_kitSlot)
				loadKit(m_patterns[_slot].kit);
			playingPatternChanged();
			return;
		}
		if(_slot == m_pattern && m_queued < 0)
			return;
		m_queued = _slot;
		stage(_slot, 0, m_patterns[_slot].length);
	}

	// A pattern behind the one that plays. Its locks are written for the kit it will play with.
	void Machinedrum::stage(const uint8_t _slot, const size_t _start, const size_t _end)
	{
		const auto& p = m_patterns[_slot];
		const auto kit = static_cast<uint8_t>(p.kit % Kit::g_slots);
		const bool other = global().extendedMode && kit != m_kitSlot;
		m_session->stagePattern(false);
		const auto models = m_kit.models;
		if(other)
			m_kit.models = m_kits[kit].models;
		writePattern(p, _start, _end, true);
		m_kit.models = models;
		m_session->queuePattern(other ? kit : -1);
	}

	// ---- the song ----

	// The row after m_row's last pass, through its loops and jumps; -1: the song ends.
	int Machinedrum::nextRow()
	{
		int row = m_row + 1;
		for(size_t guard = 0; guard < 2 * Song::g_maxRows; ++guard)
		{
			if(row < 0 || static_cast<size_t>(row) >= m_song.rows.size())
				return -1;
			const auto& r = m_song.rows[static_cast<size_t>(row)];
			switch(ed::songRowKind(r, static_cast<size_t>(row)))
			{
			case ed::MdSongRowKind::Pattern:
				return row;
			case ed::MdSongRowKind::Jump:
				row = r.target;
				break;
			case ed::MdSongRowKind::Loop:
			{
				auto& left = m_loops[static_cast<size_t>(row)];
				if(r.repeats == 0)
				{
					row = r.target;
					break;
				}
				if(left < 0)
					left = r.repeats;
				if(left > 0)
				{
					--left;
					row = r.target;
				}
				else
				{
					left = -1;
					++row;
				}
				break;
			}
			default:
				return -1;
			}
		}
		return -1;
	}

	void Machinedrum::cueRow(const int _row)
	{
		m_cued = _row;
		if(_row < 0)
		{
			m_session->stopAtPatternEnd(true);
			return;
		}
		const auto& r = m_song.rows[static_cast<size_t>(_row)];
		stage(r.pattern & 0x7f, r.start, r.end);
		m_session->stageMutes(fna::TrackMask(silent(r.mutes)), true);	// from the row's first step
	}

	// The next row behind the one that plays (in SONG mode the first one behind the pattern that plays); none: the song ends.
	void Machinedrum::cueNext()
	{
		m_loopsBefore = m_loops;
		const int next = nextRow();
		m_ending = next < 0;
		cueRow(next);
		m_staged = next >= 0;
	}

	void Machinedrum::uncue()
	{
		m_cued = -1;
		m_staged = m_ending = false;
		m_session->cancelStagedPattern();
		m_session->stopAtPatternEnd(false);
	}

	// Song mode on or off while it plays: the song begins when the pattern ends; off, the pattern plays on.
	void Machinedrum::songModeWhilePlaying()
	{
		uncue();
		if(!m_songMode)
			return;
		clearLoops();
		m_row = -1;
		cueNext();
	}

	// The song that is loaded was edited: at once, also while it plays, where the rows to come follow the new song.
	void Machinedrum::takeSong(const Song& _song)
	{
		if(!m_songMode || !(m_playing || m_paused))
		{
			m_song = _song;
			return;
		}
		const auto same = [this](const Song& _old, const size_t _a, const size_t _b) { return _old.rows[_a] == m_song.rows[_b]; };
		const auto rows = [](const Song& _s) { return _s.rows.size(); };
		const SongEdit edit(rows(m_song), rows(_song), [&](const size_t _a, const size_t _b)
		{
			auto a = m_song.rows[_a];
			a.target = _song.rows[_b].target;	// a row put in moves the targets of the loops
			return a == _song.rows[_b];
		});
		const auto old = m_song;
		m_song = _song;
		edit.move(m_loops);
		edit.move(m_loopsBefore);
		if(m_row >= 0)
		{
			const int row = m_row;
			m_row = edit.place(row);
			if(m_row == row && static_cast<size_t>(row) < rows(m_song))
				m_rowRepeats += m_song.rows[static_cast<size_t>(row)].repeats - old.rows[static_cast<size_t>(row)].repeats;
		}
		if(m_cued < 0 && !m_ending)
			return;
		// the row that waits: the same one still comes next, or it is chosen again
		m_loops = m_loopsBefore;
		const int next = nextRow();
		const bool due = m_row < 0 || static_cast<int>(m_session->patternPasses() - m_rowPasses) >= m_rowRepeats;
		if(due && (next < 0 ? m_ending : m_cued >= 0 && same(old, static_cast<size_t>(m_cued), static_cast<size_t>(next))))
		{
			m_cued = next;
			return;
		}
		m_loops = m_loopsBefore;
		uncue();
		if(due)
			cueNext();
	}

	// Stopped: the song stands at _row.
	void Machinedrum::startRow(const int _row)
	{
		m_row = _row;
		m_cued = -1;
		m_session->cancelStagedPattern();
		const auto& r = m_song.rows[static_cast<size_t>(_row)];
		m_pattern = r.pattern & 0x7f;
		if(global().extendedMode && m_patterns[m_pattern].kit % Kit::g_slots != m_kitSlot)
			loadKit(m_patterns[m_pattern].kit);
		writePattern(m_patterns[m_pattern], r.start, r.end, false);
		rowBegins();
	}

	void Machinedrum::rowBegins()
	{
		const auto& r = m_song.rows[static_cast<size_t>(m_row)];
		m_rowRepeats = r.repeats;
		m_shownStart = r.start;
		m_shownLength = static_cast<size_t>(std::max(1, r.end - r.start));
		m_mutes = r.mutes;
		applyMutes();
		if(r.tempo != ed::MdSongRow::g_noTempo)
		{
			setTempo(r.tempo);
			m_globals[m_global].tempo = m_tempo;	// it plays on with it, and the GLOBAL's dump says so
		}
	}

	// The staged pattern began to play.
	void Machinedrum::switched()
	{
		m_rowPasses = m_session->patternPasses();
		if(m_songMode && m_cued >= 0)
		{
			m_row = m_cued;
			m_cued = -1;
			m_pattern = m_song.rows[static_cast<size_t>(m_row)].pattern & 0x7f;
			rowBegins();
		}
		else if(m_queued >= 0)
		{
			m_pattern = static_cast<uint8_t>(m_queued);
			m_queued = -1;
			returnKits();
		}
		m_clock.restart();	// another tempo multiplier counts other ticks
	}

	void Machinedrum::afterBlock()
	{
		if(!m_playing)
			return;
		m_stepValues = ~uint32_t{0};
		const auto loads = m_session->engine().kitLoadCount();
		if(loads != m_kitLoads)
		{
			// one tick before the pattern: its kit
			m_kitLoads = loads;
			const int kit = m_session->engine().lastKitLoad();
			if(kit >= 0 && kit != m_kitSlot)
				loadKit(static_cast<uint8_t>(kit));
		}
		if(m_staged && !m_session->sequencer().patternQueued())
		{
			m_staged = false;
			switched();
		}
		m_staged = m_session->sequencer().patternQueued();
		recordBlock();
		if(m_session->takeChainEnded())
		{
			stop();
			return;
		}
		if(m_songMode && m_cued < 0 && !m_ending && static_cast<int>(m_session->patternPasses() - m_rowPasses) >= m_rowRepeats)
		{
			cueNext();
		}
		else if(!m_songMode && m_queued < 0 && m_chain.length)
		{
			cuePattern(m_chain.patterns[m_chain.next]);
			m_chain.next = (m_chain.next + 1) % m_chain.length;
			m_staged = m_session->sequencer().patternQueued();
		}
	}

	// ---- transport ----

	bool Machinedrum::follows() const { return (global().syncFlags & ed::mdGlobalBits::g_tempoInExternal) != 0; }
	bool Machinedrum::controlIn() const { return !(global().syncFlags & ed::mdGlobalBits::g_ctrlInOff); }

	void Machinedrum::setTempo(const uint16_t _tempo)
	{
		m_tempo = std::clamp(_tempo, ClockFollower::g_minTempo, ClockFollower::g_maxTempo);
		if(m_playing)
			m_session->setTransport(true, bpm());
		else
			m_session->setTransport(false, bpm());
	}

	void Machinedrum::start()
	{
		m_paused = false;
		if(m_position >= 0)
		{
			resume();
			return;
		}
		m_armed = follows();
		if(!m_armed)
			begin(0);
	}

	// Plays from step _step of the pattern (the song: from its first row, or m_row when a position chose it).
	void Machinedrum::begin(const size_t _step)
	{
		if(m_playing)
			m_session->setTransport(false, bpm());
		m_armed = false;
		m_ending = false;
		m_staged = false;
		m_session->stopAtPatternEnd(false);
		if(!m_songMode)
			m_shownStart = m_shownLength = 0;
		if(m_songMode)
		{
			if(m_position < 0)
			{
				clearLoops();
				m_row = -1;
				const int first = nextRow();
				if(first < 0)
				{
					m_row = 0;
					m_playing = false;
					return;
				}
				startRow(first);
			}
		}
		else
			writePattern(m_patterns[m_pattern], 0, m_patterns[m_pattern].length, false);
		m_playing = true;
		m_paused = false;
		m_recorded.clear();
		if(_step)
			m_session->setTransportAt(bpm(), static_cast<double>(_step));
		else
			m_session->setTransport(true, bpm());
		m_steps = m_session->sequencer().stepCounter();
		m_kitLoads = m_session->engine().kitLoadCount();
		m_rowPasses = m_session->patternPasses();
		m_clock.restart();
		m_position = -1;
		m_clockOut = 0;
		if(global().syncFlags & ed::mdGlobalBits::g_ctrlOut)
			send({0xfa});
	}

	void Machinedrum::pause()
	{
		m_armed = m_recording = false;
		if(!m_playing)
			return;
		m_session->setTransport(false, bpm());
		m_playing = false;
		m_paused = true;
		if(global().syncFlags & ed::mdGlobalBits::g_ctrlOut)
			send({0xfc});
	}

	void Machinedrum::resume()
	{
		if(m_playing)
			return;
		if(m_position < 0)
		{
			if(!m_paused)
			{
				start();
				return;
			}
			m_playing = true;
			m_paused = false;
			m_clock.restart();
			m_session->continueTransport(bpm());
			if(global().syncFlags & ed::mdGlobalBits::g_ctrlOut)
				send({0xfb});
			return;
		}
		if(!m_songMode)
		{
			const auto length = std::max<size_t>(1, m_patterns[m_pattern].length);
			const auto step = static_cast<size_t>(m_position) % length;
			begin(step);
			return;
		}
		// the steps of the rows, each row's times its plays
		int left = m_position;
		clearLoops();
		m_row = -1;
		int row = nextRow(), last = row, plays = 0;
		for(size_t guard = 0; row >= 0 && guard < 4096; ++guard)
		{
			const auto& r = m_song.rows[static_cast<size_t>(row)];
			const int steps = std::max(1, r.end - r.start);
			const int whole = steps * (r.repeats + 1);
			if(left < whole)
			{
				plays = left / steps;
				left %= steps;
				break;
			}
			left -= whole;
			last = row;
			m_row = row;
			row = nextRow();
		}
		if(last < 0)
		{
			m_position = -1;
			return;
		}
		if(row < 0)		// at or past the end: the last row
		{
			row = last;
			left = 0;
		}
		startRow(row);
		begin(static_cast<size_t>(left));
		m_rowRepeats -= plays;
	}

	void Machinedrum::songPosition(const uint16_t _sixteenths)
	{
		if(!m_playing)
			m_position = _sixteenths;
	}

	void Machinedrum::play()
	{
		if(m_playing && m_recording)
			m_recording = false;
		else if(m_playing)
			pause();
		else if(m_paused && (!m_songMode || m_row < 0) && m_position < 0)
			resume();
		else if(m_paused && m_songMode && m_position < 0)
		{
			const auto row = static_cast<size_t>(m_row);
			if(row < m_song.rows.size() && ed::songRowKind(m_song.rows[row], row) == ed::MdSongRowKind::Pattern)
			{
				startRow(m_row);
				m_position = 0;		// keeps the row
				begin(0);
			}
			else
				start();	// no pattern on that row (SONG was chosen in the pause): from the song's first one, if it has any
		}
		else
			start();
	}

	void Machinedrum::stop()
	{
		const bool was = m_playing || m_paused;
		if(m_playing && (global().syncFlags & ed::mdGlobalBits::g_ctrlOut))
			send({0xfc});
		m_playing = m_paused = m_armed = m_recording = false;
		m_staged = m_ending = false;
		m_position = -1;
		// the chain's next pattern was behind the one that played: PLAY goes on with it
		if(m_queued >= 0 && m_chain.length)
			m_chain.next = (m_chain.next + m_chain.length - 1) % m_chain.length;
		m_queued = m_cued = -1;
		m_shownStart = m_shownLength = 0;
		m_session->cancelStagedPattern();
		m_session->setTransport(false, bpm());
		if(!was)
			m_session->allNotesOff();
	}

	void Machinedrum::trig(const size_t _track, const uint8_t _velocity)
	{
		if(_track >= g_tracks || !_velocity)
			return;
		// a plain trig, not a held note: the machine ignores note offs, and every trig sounds
		fna::Event e;
		e.frame = m_session->currentFrame();
		e.track = static_cast<uint8_t>(_track);
		// the last step's locks hold until the next trig: after STOP that is this one, and it has the track's own values
		auto& values = m_hitValues[_track];
		if(!values.empty() || (!m_playing && ((m_stepValues >> _track) & 1)))
		{
			m_stepValues &= ~(uint32_t{1} << _track);
			e.type = fna::Event::Type::ResetTrackParameters;
			m_session->submit(e);
			e.type = fna::Event::Type::SetParameterLock;
			for(const auto& [param, value] : values)
			{
				bool known = false;
				e.parameter = param < Kit::g_paramsPerTrack ? lockOf(m_kit.models[_track], param, known) : fna::LockParameter{};
				e.value = value;
				if(known)
					m_session->submit(e);
				m_stepValues |= uint32_t{1} << _track;
			}
			values.clear();
			e.type = fna::Event::Type::Trigger;
			e.parameter = {};
			e.value = {};
		}
		e.velocity = static_cast<float>(_velocity) / 127.0f;
		m_session->submit(e);
		if(m_recording && m_playing)
			recordTrig(_track);
	}

	void Machinedrum::clockTick()
	{
		if(!follows())
			return;
		const auto measured = m_clock.clock(m_frame, m_tempo);
		if(!m_playing)
			m_tempo = measured;
		if(m_armed)
			begin(0);
		if(!m_playing)
			return;
		const double position = m_session->songPosition().quarters * 4.0
			* fna::Sequencer::ticksPerStep(std::min<uint32_t>(m_patterns[m_pattern].tempoMultiplier, 3));
		if(const auto tempo = m_clock.hold(position, m_tempo); tempo != m_tempo)
			setTempo(tempo);
	}

	// ---- audio ----

	uint32_t Machinedrum::latency() const
	{
		return m_session->songPosition().latencyHostFrames;
	}

	uint32_t Machinedrum::trigDelay(const int _ahead) const
	{
		// measured on this engine: a trig is raised 9 frames after its tick, and the voice is heard 102 after the block that takes it
		constexpr uint64_t raised = 9, voice = 102;
		const uint64_t at = m_session->currentFrame() + static_cast<int64_t>(_ahead);
		return static_cast<uint32_t>(m_session->engine().trigStartFrame(at + raised) + voice - at) + m_session->liveLatencyHostFrames();
	}

	int Machinedrum::stepAge() const
	{
		const auto p = m_session->songPosition();
		if(!p.valid || p.bpm <= 0)
			return 0;
		const double steps = p.quarters * 4.0, past = steps - std::floor(steps);
		return static_cast<int>(std::lround((past > 0.5 ? past - 1.0 : past) * g_sampleRate * 15.0 / p.bpm));
	}

	void Machinedrum::render(const float* const* _in, float* const* _out, const size_t _frames)
	{
		size_t done = 0, next = 0;
		// in the order they came: a message is never before one that came earlier
		uint32_t due = 0;
		while(done < _frames || next < m_in.size())
		{
			m_now = static_cast<uint32_t>(done);
			while(next < m_in.size())
			{
				due = std::max(due, m_in[next].offset);
				if(due > done && done < _frames)
					break;
				handle(m_in[next++]);
			}
			if(done >= _frames)
				break;
			auto n = std::min(g_block, _frames - done);
			if(next < m_in.size())
				n = std::min<size_t>(n, due - done);
			std::array<const float*, 2> in{_in && _in[0] ? _in[0] + done : nullptr, _in && _in[1] ? _in[1] + done : nullptr};
			std::array<float*, g_outputs> out{};
			for(size_t i = 0; i < g_outputs; ++i)
				out[i] = _out[i] ? _out[i] + done : nullptr;
			renderBlock(in.data(), out.data(), n);
			done += n;
		}
		m_in.clear();
		m_sysexIn.clear();
	}

	void Machinedrum::renderBlock(const float* const* _in, float* const* _out, const size_t _frames)
	{
		std::array<float, g_block> left{}, right{};
		std::array<fna::Session::TapPair, g_outputs> taps;
		for(size_t i = 0; i < g_outputs; ++i)
			taps[i] = {m_tap[i * 2].data(), m_tap[i * 2 + 1].data()};
		if(!m_session->render(left.data(), right.data(), _frames, _in[0], _in[1], taps.data(), taps.size()))
		{
			left.fill(0);
			right.fill(0);
			for(auto& t : m_tap)
				std::fill(t.begin(), t.end(), 0.0f);
		}
		for(size_t c = 0; c < g_outputs; ++c)
		{
			if(!_out[c])
				continue;
			const auto* const main = c == 0 ? left.data() : c == 1 ? right.data() : nullptr;
			for(size_t i = 0; i < _frames; ++i)
				_out[c][i] = g_outputGain * ((main ? main[i] : 0.0f) + taps[c].left[i] + taps[c].right[i]);
		}
		if(m_playing && (global().syncFlags & ed::mdGlobalBits::g_tempoOut))
		{
			const double tick = static_cast<double>(fna::Sequencer::tickNumerator) / m_tempo;
			while(m_clockOut < static_cast<double>(_frames))
			{
				m_out.push_back({m_now + static_cast<uint32_t>(m_clockOut), {0xf8}});
				m_clockOut += tick;
			}
			m_clockOut -= static_cast<double>(_frames);
		}
		std::array<fna::Session::HostMidi, 32> midi;
		const auto before = m_frame;
		m_frame += _frames;
		for(size_t count = m_session->takeMidiOut(midi.data(), midi.size()); count; count = m_session->takeMidiOut(midi.data(), midi.size()))
			for(size_t i = 0; i < count; ++i)
			{
				const auto& m = midi[i];
				Bytes b{m.status, m.data1, m.data2};
				b.resize(std::clamp<size_t>(m.size, 1, 3));
				const auto at = m.hostFrame > before ? std::min<uint64_t>(m.hostFrame - before, _frames - 1) : 0;
				m_out.push_back({m_now + static_cast<uint32_t>(at), std::move(b)});
			}
		afterBlock();
	}

	std::array<float, Machinedrum::g_tracks> Machinedrum::takeTrackPeaks()
	{
		std::array<float, g_tracks> peaks{};
		m_session->takeTrackPeaks(peaks.data(), peaks.size());
		for(auto& p : peaks)
			p *= g_outputGain * fna::mix::mixToWord;
		return peaks;
	}

	Machinedrum::Status Machinedrum::status() const
	{
		Status s;
		s.playing = m_playing;
		s.songMode = m_songMode;
		s.mutes = m_mutes;
		s.kit = m_kitSlot;
		s.pattern = m_pattern;
		s.songRow = std::max(m_row, 0);
		s.recording = m_recording;
		s.knobPage = m_knobPage;
		const auto& q = m_session->sequencer();
		const auto& p = m_patterns[m_pattern];
		size_t length = std::max<size_t>(1, p.length);
		if(m_songMode && m_playing && m_row >= 0 && m_shownLength)
		{
			length = m_shownLength;
			s.songRepeats = std::max(0, m_rowRepeats - static_cast<int>(m_session->patternPasses() - m_rowPasses));
		}
		if(m_playing || m_paused)
		{
			// the sequencer's position is the step it starts next
			const auto next = q.playheadStep(0);
			const auto step = q.stepCounter() == 0 && next == 0 ? 0 : (next + length - 1) % length;
			s.step = static_cast<int>(step + m_shownStart);
			if(step + 2 >= length && q.switchesAtEnd())
			{
				if(m_songMode && m_cued >= 0)
					s.pattern = m_song.rows[static_cast<size_t>(m_cued)].pattern & 0x7f;
				else if(m_queued >= 0)
					s.pattern = m_queued;
			}
		}
		return s;
	}

	// ---- the state ----

	void Machinedrum::getState(Bytes& _state) const
	{
		for(size_t i = 0; i < stateParts(); ++i)
			getStatePart(i, _state);
	}

	size_t Machinedrum::stateParts() const { return 1 + m_globals.size() + m_songs.size() + m_kits.size() + m_patterns.size() + m_pcm.size() + 1; }

	void Machinedrum::getStatePart(size_t _part, Bytes& _state) const
	{
		const auto in = [&_part](const auto& _list)
		{
			if(_part < _list.size())
				return true;
			_part -= _list.size();
			return false;
		};
		if(!_part--)
		{
			_state.insert(_state.end(), g_stateId.begin(), g_stateId.end());
			return;
		}
		if(in(m_globals))
		{
			chunk(_state, 'D', ed::encodeMdGlobal(m_globals[_part]));
			return;
		}
		if(in(m_songs))
		{
			const auto& s = m_songs[_part];
			if(Song blank; s.rows != blank.rows || s.name != blank.name)
				chunk(_state, 'D', ed::encodeMdSong(s));
			return;
		}
		if(in(m_kits))
		{
			const auto kit = static_cast<uint8_t>(_part);
			chunk(_state, 'D', ed::encodeMdKit(untouched(kit) ? m_lent.at(kit).before : m_kits[_part]));
			return;
		}
		if(in(m_patterns))
		{
			if(const auto& p = m_patterns[_part]; p != blankPattern(p.position))
				chunk(_state, 'D', ed::encodeMdPattern(p));
			return;
		}
		if(in(m_pcm))
		{
			const auto& s = m_pcm[_part];
			if(!s.pcm)
				return;
			if(s == factorySamples()[_part])
			{
				chunk(_state, 'R', {static_cast<uint8_t>(_part)});	// by its number: the samples would make every project some MB larger
				return;
			}
			Bytes b{static_cast<uint8_t>(_part), static_cast<uint8_t>(s.name.size())};
			b.insert(b.end(), s.name.begin(), s.name.end());
			put32(b, s.rate);
			b.reserve(b.size() + s.pcm->size() * 2);
			for(const auto v : *s.pcm)
			{
				b.push_back(static_cast<uint8_t>(v & 0xff));
				b.push_back(static_cast<uint8_t>((v >> 8) & 0xff));
			}
			chunk(_state, 'P', b);
			if(s.loop >= 0)
			{
				Bytes l{static_cast<uint8_t>(_part)};
				put32(l, static_cast<uint32_t>(s.loop));
				put32(l, static_cast<uint32_t>(s.loopEnd));
				chunk(_state, 'Q', l);	// after its sample; a version before this leaves it out
			}
			return;
		}
		chunk(_state, 'K', ed::encodeMdKit(m_kit));
		chunk(_state, 'G', ed::encodeMdSong(m_song));
		chunk(_state, 'S', {m_global, m_pattern, m_kitSlot, m_songSlot, static_cast<uint8_t>(m_songMode ? 1 : 0), m_track, static_cast<uint8_t>(m_mutes & 0xff),
			static_cast<uint8_t>(m_mutes >> 8), static_cast<uint8_t>(m_tempo & 0xff), static_cast<uint8_t>(m_tempo >> 8)});
		if(m_solo)
			chunk(_state, 'O', {static_cast<uint8_t>(m_solo & 0xff), static_cast<uint8_t>(m_solo >> 8)});
		if(untouched(m_kitSlot))
			chunk(_state, 'L', {m_kitSlot});	// the kit that plays is lent
	}

	bool Machinedrum::stateWhole(const uint8_t* const _data, const size_t _size)
	{
		const auto parts = readState(g_stateId, _data, _size);
		return parts && stateEnds(*parts, 10) && std::all_of(parts->begin(), parts->end(), [](const StatePart& _p)
		{
			switch(stateDumpWhole(_p) ? _p.kind : 0)
			{
			case 0: return false;
			case 'D': return ed::decodeMdKit(_p.data) || ed::decodeMdPattern(_p.data) || ed::decodeMdSong(_p.data) || ed::decodeMdGlobal(_p.data);
			case 'K': return ed::decodeMdKit(_p.data).has_value();
			case 'G': return ed::decodeMdSong(_p.data).has_value();
			default: return true;
			}
		});
	}

	bool Machinedrum::setState(const uint8_t* const _data, const size_t _size)
	{
		const auto read = readState(g_stateId, _data, _size);
		if(!read)
			return false;	// the block is whole before anything changes
		const auto& parts = *read;

		stop();
		m_chain = {};
		m_lent.clear();
		m_solo = 0;
		for(uint8_t i = 0; i < g_patterns; ++i)
			m_patterns[i] = blankPattern(i);
		for(uint8_t i = 0; i < Song::g_slots; ++i)
		{
			m_songs[i] = Song{};
			m_songs[i].position = i;
		}
		m_pcm = {};
		Kit working = m_kits[0];
		Bytes selection;
		bool hasKit = false, isLent = false;
		for(const auto& p : parts)
		{
			switch(p.kind)
			{
			case 'D':
				onDump(p.data);
				break;
			case 'P':
				if(p.data.size() >= 6 && p.data[0] < m_pcm.size() && p.data.size() >= 6u + p.data[1])
				{
					auto& s = m_pcm[p.data[0]];
					const auto at = size_t{2} + p.data[1];
					s.name.assign(p.data.begin() + 2, p.data.begin() + static_cast<std::ptrdiff_t>(at));
					s.rate = get32(p.data.data() + at);
					std::vector<int16_t> pcm((p.data.size() - at - 4) / 2);
					for(size_t i = 0; i < pcm.size(); ++i)
						pcm[i] = static_cast<int16_t>(p.data[at + 4 + i * 2] | (p.data[at + 5 + i * 2] << 8));
					s.rate = std::clamp<uint32_t>(s.rate, 1000, 192000);
					if(!pcm.empty())
						s.pcm = std::make_shared<const std::vector<int16_t>>(std::move(pcm));
				}
				break;
			case 'Q':
				if(p.data.size() == 9 && p.data[0] < m_pcm.size())
				{
					auto& s = m_pcm[p.data[0]];
					const auto from = get32(p.data.data() + 1), to = get32(p.data.data() + 5);
					if(s.pcm && from < to && to <= s.pcm->size())
					{
						s.loop = static_cast<int32_t>(from);
						s.loopEnd = static_cast<int32_t>(to);
					}
				}
				break;
			case 'R':
				for(const auto slot : p.data)
					if(slot < m_pcm.size())
						m_pcm[slot] = factorySamples()[slot];
				break;
			case 'K':
				if(const auto k = ed::decodeMdKit(p.data))
				{
					working = *k;
					hasKit = true;
				}
				break;
			case 'G':
				if(const auto s = ed::decodeMdSong(p.data))
					m_song = *s;
				break;
			case 'S':
				selection = p.data;
				break;
			case 'O':
				if(p.data.size() >= 2)
					m_solo = static_cast<uint16_t>(p.data[0] | (p.data[1] << 8));
				break;
			case 'L':
				isLent = true;
				break;
			default:
				break;	// a later version's
			}
		}
		if(selection.size() >= 10)
		{
			m_global = selection[0] % Global::g_slots;
			m_pattern = selection[1] & 0x7f;
			m_kitSlot = selection[2] % Kit::g_slots;
			m_songSlot = selection[3] % Song::g_slots;
			m_songMode = selection[4] != 0;
			m_track = selection[5] & 0x0f;
			m_mutes = static_cast<uint16_t>(selection[6] | (selection[7] << 8));
			m_tempo = std::clamp(static_cast<uint16_t>(selection[8] | (selection[9] << 8)), ClockFollower::g_minTempo, ClockFollower::g_maxTempo);
		}
		m_soloing = m_solo != 0;
		m_row = 0;
		loadKit(m_kitSlot);
		if(hasKit)
		{
			m_kit = working;
			m_kit.position = m_kitSlot;
			if(isLent)
			{
				m_lent.insert_or_assign(m_kitSlot, Lent{m_kits[m_kitSlot], m_kit});
				m_kits[m_kitSlot] = m_kit;
			}
			applyKit();
			kitChanged();
		}
		writePattern(m_patterns[m_pattern], 0, m_patterns[m_pattern].length, false);
		setTempo(m_tempo);
		applyRouting();
		applyMutes();
		applySamples();
		settle();
		return true;
	}
}
