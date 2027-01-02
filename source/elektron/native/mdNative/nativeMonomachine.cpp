#include "nativeMonomachine.h"

#include "nativeState.h"
#include "nativeSongEdit.h"

#include "elektronData/mmVoices.h"

#include "nativeOriginalContent.h"

#include "elektronData/factoryGlobals.h"
#include "elektronData/mmWave.h"
#include "elektronData/mmCommands.h"
#include "elektronData/mmDump.h"
#include "elektronData/mmMachines.h"
#include "mdLib/mdautomation.h"

#include "fnaMmDproRom.h"
#include "fnaRecordings.h"
#include "fnaSession.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace mdNative
{
	namespace ed = elektronData;

	namespace
	{
		// The engine's level against the machine's outputs: set with mdEngineCompareTool, on the factory kits and patterns.
		constexpr float g_outputGain = 1.157f;
		constexpr size_t g_block = 64;
		constexpr float g_trigVelocity = 100.0f / 127.0f;	// what ASSIGN VEL gets from the sequencer's trigs
		constexpr size_t g_engineTracks = 2 * Monomachine::g_places;	// the sounds B behind the places
		constexpr size_t g_pages = 7, g_lfoPage = 4;
		constexpr uint8_t g_waveDump = 0x5d, g_waveRequest = 0x5e;
		constexpr uint8_t g_levelPage = 7, g_mutePage = 8;
		constexpr size_t g_panIndex = 6;	// of the AMP page
		constexpr uint8_t g_nrpnMultiEnv = 0x40;	// 6 values of the multi envelope
		// what the tracks' DRIVE, WIDE and SPACE are in the engine (fnaMixKindTable.h); its first two returns are the Machinedrum's
		constexpr uint16_t g_wornKind = 73, g_driveKind = 66, g_wideKind = 3, g_spaceKind = 74;
		constexpr uint32_t g_firstParam = 16;	// of an insert, behind its kind, its switch and its mix
		constexpr size_t g_wideReturn = 2, g_spaceReturn = 3;
		constexpr std::array<uint8_t, 4> g_stateId{'N', 'M', 'M', '1'};
		// the MIDI page
		constexpr uint8_t g_midiLen = 0, g_midiVel = 1, g_midiBend = 2, g_midiProgram = 3, g_midiCc = 4;
		constexpr uint8_t g_midiHold = 127;		// LEN: until a NOTE OFF
		constexpr double g_midiLenStep = 6;		// LEN of one step

		// How many values the enumerations of an LFO page have (PAGE DEST TRIG WAVE MULT); 0: a plain value.
		constexpr std::array<int, 8> g_lfoEnums{9, 8, 5, 11, 7, 0, 0, 0};

		uint8_t lfoValue(const size_t _field, const uint8_t _raw)
		{
			return g_lfoEnums[_field] ? static_cast<uint8_t>(ed::mmEnumIndex(_raw & 127, g_lfoEnums[_field])) : _raw;
		}

		fna::LockParameter lockOf(const size_t _page, const size_t _param)
		{
			using L = fna::LockParameter;
			constexpr std::array<L, 8> synthesis{L::MdGndPitch, L::MdGndDecay, L::MdGndRamp, L::MdGndRampDecay, L::MdMachineSlot4,
				L::MdMachineSlot5, L::MdMachineSlot6, L::MdMachineSlot7};
			return _page ? static_cast<L>(static_cast<unsigned>(L::MmPageLockFirst) + (_page - 1) * 8 + _param) : synthesis[_param];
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

		ed::MmSong emptySong(const uint8_t _slot)
		{
			ed::MmSong s;
			s.position = _slot;
			auto& row = s.rows[0].bytes;
			row[ed::mmSongRow::g_pattern] = ed::MmSong::g_end;
			row[ed::mmSongRow::g_tempo] = row[ed::mmSongRow::g_tempo + 1] = 0xff;
			ed::mmAddLayers(s);
			return s;
		}
	}

	uint8_t monomachineType(const uint8_t _machine)
	{
		using T = fna::MachineType;
		const auto type = [&]
		{
			switch(_machine)
			{
			case 1: return T::MdMmGndSinCandidate;
			case 2: return T::MdMmGndNoisCandidate;
			case 3: return T::MdMmSidCandidate;
			case 4: return T::MdMmSwaveSawCandidate;
			case 5: return T::MdMmSwavePulsCandidate;
			case 6: return T::MdMmDproWaveCandidate;
			case 7: return T::MdMmDproBboxCandidate;
			case 8: return T::MdMmFmStatCandidate;
			case 9: return T::MdMmFmParCandidate;
			case 10: return T::MdMmFmDynCandidate;
			case 11: return T::MdMmVo6Candidate;
			case 12: return T::MdMmFxThruCandidate;
			case 13: return T::MdMmFxReverbCandidate;
			case 14: return T::MdMmSwaveEnsCandidate;
			case 15: return T::MdMmFxChorusCandidate;
			case 16: return T::MdMmFxDynamixCandidate;
			case 17: return T::MdMmFxRingmodCandidate;
			case 18: return T::MdMmFxPhaserCandidate;
			case 19: return T::MdMmFxFlangerCandidate;
			case 32: return T::MdMmDproDdrwCandidate;
			case 33: return T::MdMmDproDensCandidate;
			case ed::g_mmRecPlay: return T::MdMmRecPlayCandidate;
			default: return T::MdMmGndGndCandidate;
			}
		}();
		return static_cast<uint8_t>(type);
	}

	// The LFOs of synth track t that have PAGE MIDI move the MIDI page of MIDI track t. They run on the engine's clock: a
	// pass of 32 frames.
	struct Monomachine::MidiLfos
	{
		std::array<std::array<fna::MmLfo, 3>, g_midiTracks> lfo;
		std::array<bool, g_midiTracks> trig{};
		uint32_t pass = 0;
	};

	Monomachine::Monomachine()
		: m_session(std::make_unique<fna::Session>())
		, m_blank(std::make_unique<fna::TrackParameters>())
		, m_build(std::make_unique<fna::TrackParameters>())
	{
		fna::loadRecordings();
		m_session->prepare(g_sampleRate, g_engineTracks);
		m_session->configureTapBuses(m_tap.size() / 2);
		// The machine has no master effects: neither our bus compressor nor the Machinedrum's EQ, which the engine starts with
		m_session->setMaster(fna::mix::masterCmpOn, 0);
		m_session->setMaster(fna::mix::masterMdEqOn, 0);
		m_session->setVelocityToLevel(false);
		*m_blank = m_session->trackParameters(0);
		m_session->addReturn(g_wideReturn, g_wideKind);
		for(const auto& [id, value] : {std::pair<uint16_t, float>{0, 24.0f}, {1, 64.0f}, {3, 64.0f}, {4, 100.0f}, {5, 100.0f}, {6, 100.0f}, {110, 120.0f}})
			m_session->setReturnParam(g_wideReturn, id, value);
		m_session->addReturn(g_spaceReturn, g_spaceKind);
		for(const auto& [id, value] : {std::pair<uint16_t, float>{0, 4.2f}, {1, 55.0f}, {2, 14.0f}, {110, 130.0f}})
			m_session->setReturnParam(g_spaceReturn, id, value);
		for(auto& t : m_tap)
			t.assign(g_block, 0.0f);
		m_midiLfos = std::make_unique<MidiLfos>();
		for(size_t t = 0; t < g_tracks; ++t)
			m_source[t] = static_cast<uint8_t>(t);
		std::fill(m_source.begin() + g_tracks, m_source.end(), g_nobody);
		m_in.reserve(1024);
		m_out.reserve(256);
		m_recorded.reserve(256);
		m_unrecorded.reserve(256);
		reset();
	}

	Monomachine::~Monomachine() = default;

	void Monomachine::reset()
	{
		m_songs.clear();
		m_globals.clear();
		monomachineStarter(m_kits, m_patterns);
		for(uint8_t i = 0; i < Song::g_slots; ++i)
			m_songs.push_back(emptySong(i));
		factoryContent();
		for(uint8_t i = 0; i < Global::g_slots; ++i)
			m_globals.push_back(ed::mmFactoryGlobal(i));
		stop();
		m_songMode = m_poly = false;
		m_song = m_songs[0];
		m_songSlot = m_global = m_track = m_midiSeq = m_midiTrack = m_bankGroup = 0;
		m_mutes = 0;
		m_soloing = false;
		m_solo = 0;
		m_pattern = 0;
		m_tempo = 125 * 24;
		m_chain = {};
		m_recording = Recording::Off;
		eraseWave(-1);
		applyTune();
		loadKit(m_patterns[0].kit);
		writePattern(m_patterns[0], {}, false);
		m_session->setTransport(false, bpm());
		settle();
	}

	// The output as it is once the machine has run a while: the engine starts with another master chain and fades to ours.
	void Monomachine::settle()
	{
		if(m_playing)
			return;
		const std::array<const float*, 2> in{};
		const std::array<float*, g_outputs> out{};
		for(size_t frames = 0; frames < static_cast<size_t>(g_sampleRate * 0.4); frames += g_block)
			renderBlock(in.data(), out.data(), g_block);
	}

	// The original's kits, patterns and songs over the starter's, when this build has them
	void Monomachine::factoryContent()
	{
		const auto& original = originalContent();
		for(const auto& dump : splitDumps(original.monomachine, original.monomachineSize))
		{
			if(dump.size() < 8)
				continue;
			switch(dump[6])
			{
			case ed::g_mmKitDump:
				if(const auto k = ed::decodeMmKitAll(dump); k && k->position < Kit::g_slots)
					m_kits[k->position] = *k;
				break;
			case ed::g_mmPatternDump:
				if(const auto p = ed::decodeMmPatternAll(dump); p && p->position < g_patterns)
					m_patterns[p->position] = *p;
				break;
			case ed::g_mmSongDump:
				if(const auto s = ed::decodeMmSongAll(dump); s && s->position < Song::g_slots)
					m_songs[s->position] = *s;
				break;
			default:
				break;
			}
		}
	}

	// ---- in and out ----

	void Monomachine::receive(const uint8_t* const _data, const size_t _size, const uint32_t _offset)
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

	std::vector<Monomachine::Message> Monomachine::takeOutput()
	{
		std::vector<Message> out;
		out.reserve(m_out.capacity());
		out.swap(m_out);
		return out;
	}

	void Monomachine::send(Bytes _m)
	{
		m_out.push_back({m_now, std::move(_m)});
	}

	void Monomachine::handle(const Timed& _t)
	{
		if(_t.size)
			onShort(_t.data[0], _t.data[1] & 0x7f, _t.data[2] & 0x7f);
		else
			onSysex(m_sysexIn[_t.index]);
	}

	void Monomachine::onShort(const uint8_t _status, const uint8_t _a, const uint8_t _b)
	{
		switch(_status)
		{
		case 0xf2:
			if(transportIn() && !m_playing)
				m_position = _a | (_b << 7);
			return;
		case 0xf8: clockTick(); return;
		case 0xfa:
			if(transportIn())
			{
				m_position = -1;	// Start ignores the song position
				start();
			}
			return;
		case 0xfb:
			if(transportIn())
				resume();
			return;
		case 0xfc:
			if(transportIn())
				pause();
			return;
		default:
			break;
		}
		if(_status >= 0xf0)
			return;
		const auto& g = global();
		const auto channel = static_cast<uint8_t>(_status & 0x0f);
		const auto kind = static_cast<uint8_t>(_status & 0xf0);
		if(ed::mmBaseChannelOn(g) && channel == g.baseChannel)
		{
			if(kind == 0xc0)
			{
				selectPattern(_a);
				return;
			}
			if(kind == 0xb0 && (_a == 99 || _a == 98))
			{
				m_nrpn[_a == 99 ? 0 : 1] = _b;
				return;
			}
			if(kind == 0xb0 && _a == 6)
			{
				onNrpn(m_nrpn[0], m_nrpn[1], _b);
				return;
			}
		}
		for(uint8_t t = 0; t < g_midiTracks; ++t)
			if(ed::mmTrackChannel(g, t) == channel)
			{
				onTrackMessage(t, kind, _a, _b);
				return;
			}
		if(channel == g.autoChannel)
			onTrackMessage(m_track, kind, _a, _b);
		else if((kind == 0x90 || kind == 0x80) && channel == g.multiTrigChannel)
			onMultiTrig(_a, kind == 0x90 ? _b : 0);
		else if((kind == 0x90 || kind == 0x80) && channel == g.multiMapChannel)
			onMultiMap(_a, kind == 0x90 ? _b : 0);
	}

	void Monomachine::onTrackMessage(const size_t _t, const uint8_t _status, const uint8_t _a, const uint8_t _b)
	{
		switch(_status)
		{
		case 0x80: note(_t, _a, 0); break;
		case 0x90: note(_t, _a, _b); break;
		case 0xe0:
			// the joystick's right and left: the kit's ASSIGN rows say what they move
			m_joystick[_t][0] = static_cast<uint8_t>(_b > 64 ? (_b - 64) * 127 / 63 : 0);
			m_joystick[_t][1] = static_cast<uint8_t>(_b < 64 ? (64 - _b) * 127 / 64 : 0);
			joystickMoved(_t);
			break;
		case 0xb0:
			if(_a == 1 || _a == 2)	// up and down
			{
				m_joystick[_t][_a + 1u] = _b & 127;
				joystickMoved(_t);
				break;
			}
			if(_a == 123)
				release(_t);
			else if(const auto c = md::automation::decodeParameterChange(md::MachineModel::Monomachine, {0xb0, _a, _b}, 0))
			{
				setParam(_t, c->page, c->index, c->value);
				if(recordsLive() && c->page < g_pages && c->index < 8)
					recordValue(_t, c->page, c->index, c->value);
			}
			break;
		default: break;
		}
	}

	void Monomachine::onNrpn(const uint8_t _track, const uint8_t _param, const uint8_t _value)
	{
		if(_track >= g_tracks && !isSecond(_track))
			return;
		auto& t = part(m_kit, _track).tracks[_track % 6];
		if(_param >= g_nrpnMidi && _param < g_nrpnMidi + t.midi.size())
		{
			const size_t i = _param - g_nrpnMidi;
			t.midi[i] = _value;
			if(isSecond(_track))
			{
				if(i == ed::MmSecondOn)
				{
					applyTrack(_track);
					playingPatternChanged();
				}
				if(i == ed::MmSecondVoices)
					playingPatternChanged();
				if(i == ed::MmSecondWide && hasVoices(_track - g_second))
				{
					applyPage(_track - g_second, 1);
					applyPage(_track, 1);
				}
				applyLevels(_track - g_second);
				applyEffects(_track - g_second);
			}
		}
		else if(_param >= g_nrpnMultiEnv && _param < g_nrpnMultiEnv + t.multiEnv.size())
		{
			t.multiEnv[_param - g_nrpnMultiEnv] = _value;
			if(isSecond(_track))
			{
				applyEffects(_track - g_second);
				kitChanged();
				return;
			}
			eachVoice(_track, [&](const size_t _to)
			{
				m_session->setMmMulti(_to, {double(t.multiEnv[0]), double(t.multiEnv[1]), double(t.multiEnv[2]), double(t.multiEnv[3])});
			});
		}
		else
			return;
		kitChanged();
	}

	// ---- notes ----

	// The last step's locks hold until the next trig. After STOP that is a note played by hand, and it has the track's own values.
	void Monomachine::ownValues(const uint64_t _at, const size_t _place)
	{
		const size_t of = _place < g_places ? m_source[_place] : g_nobody;
		auto* const values = of < g_tracks && !m_hitValues[of].empty() ? &m_hitValues[of] : nullptr;
		if(!values && (m_playing || !m_stepValues.test(_place)))
			return;
		m_stepValues.set(_place, values != nullptr);
		fna::Event e;
		e.frame = _at;
		e.type = fna::Event::Type::ResetTrackParameters;
		for(const auto track : {_place, g_places + _place})
		{
			e.track = static_cast<uint8_t>(track);
			m_session->submit(e);
		}
		if(!values)
			return;
		e.track = static_cast<uint8_t>(_place);		// a step's locks are its first sound's
		e.type = fna::Event::Type::SetParameterLock;
		for(const auto& [page, param, value] : *values)
			if(page < g_pages && param < 8)
			{
				e.parameter = lockOf(page, param);
				e.value = page >= g_lfoPage ? lfoValue(param, value) : value;
				m_session->submit(e);
			}
		values->clear();
	}

	// A note of an engine track, and of the sound B behind it.
	void Monomachine::play(const uint64_t _at, const size_t _track, const int _note, const float _velocity, const bool _on)
	{
		if(_on)
			ownValues(_at, _track);
		m_session->playNote(_at, _track, _note, _velocity, _on);
		if(!_on || secondPlays(m_kit, m_source[_track]))
			m_session->playNote(_at, g_places + _track, _note, _velocity, _on);
	}

	bool Monomachine::secondPlays(const Kit& _kit, size_t _track) const
	{
		if(!m_extras)
			return false;
		for(size_t hops = 0; hops < g_tracks && _track < g_tracks; ++hops)
		{
			if(part(_kit, g_second + _track).tracks[_track % 6].midi[ed::MmSecondOn])
				return true;
			_track = part(_kit, _track).trigPos[_track % 6];
		}
		return false;
	}

	// The voices for the pattern that plays and the one that waits, and those of each track with VOICES. False: they are the
	// ones there were.
	bool Monomachine::chooseVoices()
	{
		Voices voices;
		std::array<bool, g_tracks> own{};
		size_t free = g_tracks;
		std::array<size_t, g_tracks> order{};
		std::iota(order.begin(), order.end(), size_t{0});
		if(m_keys < g_tracks)	// the track under the keys first
			std::rotate(order.begin(), order.begin() + m_keys, order.begin() + m_keys + 1);
		for(const auto t : order)
		{
			const auto* const machine = ed::mmMachine(part(m_kit, t).machines[t % 6]);
			const auto more = std::min<size_t>(secondOf(t)[ed::MmSecondVoices], ed::g_mmMostVoices - 1);
			if(!more || free >= g_places || !machine || machine->fx)
				continue;
			own[t] = true;
			voices[t].push_back(static_cast<uint8_t>(t));
			for(size_t i = 0; i < more && free < g_places; ++i)
				voices[t].push_back(static_cast<uint8_t>(free++));
		}
		if(m_poly && !own[m_track] && has(m_track))
		{
			const int next = m_songMode ? m_cued < 0 ? -1 : m_song.rows[static_cast<size_t>(m_cued)].pattern() : m_queued;
			voices[m_track] = ed::mmChordVoices(m_kit, m_patterns[m_pattern], next < 0 || next >= static_cast<int>(g_patterns) ? nullptr : &m_patterns[static_cast<size_t>(next)], m_track, m_extras);
		}
		else if(!m_poly && m_keys != g_nobody && !own[m_keys] && keysCanChord(m_keys) && free < g_places)
		{
			voices[m_keys].push_back(m_keys);
			while(voices[m_keys].size() < ed::g_mmChordVoices && free < g_places)
				voices[m_keys].push_back(static_cast<uint8_t>(free++));
		}
		if(voices == m_voices && own == m_ownVoices)
			return false;
		std::array<uint8_t, g_places> source{};
		std::fill(source.begin() + g_tracks, source.end(), g_nobody);
		for(size_t t = 0; t < g_tracks; ++t)
			source[t] = static_cast<uint8_t>(t);
		for(size_t t = 0; t < g_tracks; ++t)
			for(const auto p : voices[t])
				source[p] = static_cast<uint8_t>(t);
		const auto at = m_session->currentFrame();
		for(size_t p = 0; p < g_places; ++p)
		{
			if(source[p] == m_source[p])
				continue;
			if(auto& v = m_voice[p]; v.note >= 0)
			{
				play(at, p, v.note, 1.0f, false);
				v.note = -1;
			}
			if(source[p] != g_nobody || p < g_tracks)
				continue;
			// a voice too many: no notes and no machine
			*m_build = *m_blank;
			m_build->machine = static_cast<fna::MachineType>(monomachineType(0));
			for(const auto to : {p, g_places + p})
			{
				m_session->clearStepTrigs(to);
				m_session->clearStepLocks(to);
				m_session->setTrackParameters(to, *m_build);
			}
		}
		const auto before = std::exchange(m_voices, std::move(voices));
		m_ownVoices = own;
		m_source = source;
		// a track that plays chords from here on: the key held on it is the first voice's, or nobody would end it. More of them
		// were waiting behind the newest: they are let go
		for(size_t t = 0; t < g_tracks; ++t)
		{
			if(before[t].empty() == m_voices[t].empty())
				continue;
			m_voice[t].note = -1;
			if(m_voices[t].empty())
				continue;
			for(int n = 127; n >= 0; --n)
			{
				if(!m_held[t].test(static_cast<size_t>(n)))
					continue;
				if(m_voice[t].note < 0)
					m_voice[t] = {n, ++m_voiceUses};
				else
					play(at, t, n, 1.0f, false);
			}
		}
		return true;
	}

	bool Monomachine::keysCanChord(const size_t _t) const
	{
		constexpr size_t port = 7;	// of the AMP page
		const auto& k = part(m_kit, _t);
		const auto t = _t % 6;
		const auto* const machine = ed::mmMachine(k.machines[t]);
		const auto target = k.trigPos[t];
		return m_extras && machine && !machine->fx && !arpOf(_t).mode && (target >= g_tracks || target == _t)
			&& (secondOf(_t)[ed::MmSecondVoices] || (!k.tracks[t].pages[1][port] && ((k.legatoAmp >> t) & 1)));
	}

	// A second key goes down on a track that plays one note: from here on it plays chords.
	void Monomachine::chordFromKeys(const size_t _t)
	{
		m_keys = static_cast<uint8_t>(_t);
		const auto before = m_voices;
		if(!chooseVoices())
			return;
		bool alone = true;
		for(size_t t = 0; t < g_tracks; ++t)
			alone &= t == _t || m_voices[t] == before[t];
		if(alone)	// a key is waiting: only what is new
		{
			for(const auto t : {_t, g_second + _t})
				applyTrack(t);
			applyEffects(_t);
			applyRouting();
			applyMutes();
			writePattern(m_patterns[m_pattern], playingPart(), false, _t);
		}
		else
			playingVoicesChanged();
	}

	// Where a voice of a track with VOICES stands between left and right, wider with WIDE.
	double Monomachine::panOffset(const size_t _place) const
	{
		const auto from = m_source[_place % g_places];
		if(from == g_nobody || !hasVoices(from))
			return 0;
		const auto& voices = m_voices[from];
		const auto k = static_cast<size_t>(std::find(voices.begin(), voices.end(), _place % g_places) - voices.begin());
		const double far = static_cast<double>(voices.size() - k / 2 * 2) / static_cast<double>(voices.size());
		return (k % 2 ? 1 : -1) * far * (14 + 34.0 * secondOf(from)[ed::MmSecondWide] / 127);
	}

	// A key of a chord: the voice that rested longest plays it, or the one that began first gives way. The track in focus
	// joins in unless the pattern plays it.
	void Monomachine::chordNote(const size_t _t, const uint8_t _note, const uint8_t _velocity)
	{
		const auto at = m_session->currentFrame();
		const auto& voices = m_voices[_t];
		const auto plays = [&](const uint8_t _t) { return m_voice[_t].note == _note; };
		auto voice = std::find_if(voices.begin(), voices.end(), plays);
		if(!_velocity)
		{
			if(voice == voices.end())
				return;
			m_voice[*voice] = {-1, ++m_voiceUses};
			play(at, *voice, _note, 1.0f, false);
			return;
		}
		if(voice == voices.end())
		{
			const auto& p = part(m_patterns[m_pattern], _t);
			const auto t = _t % 6;
			const bool sequenced = m_playing && (p.amp[t] | p.filter[t] | p.lfo[t] | p.pitch[t]);
			voice = std::min_element(voices.begin() + (sequenced && !hasVoices(_t) && voices.size() > 1 ? 1 : 0), voices.end(), [&](const uint8_t _a, const uint8_t _b)
			{
				const auto& a = m_voice[_a];
				const auto& b = m_voice[_b];
				return (a.note >= 0) != (b.note >= 0) ? a.note < 0 : a.used < b.used;
			});
		}
		// a voice taken from another key lets that one go: the engine keeps the keys of each place, and would go back to it
		if(const auto before = m_voice[*voice].note; before >= 0 && before != _note)
			play(at, *voice, before, 1.0f, false);
		if(!sounds(*voice) && sounding() >= m_mostVoices)
			giveUp();
		m_voice[*voice] = {_note, ++m_voiceUses};
		if(!hasVoices(_t))
			chordLevel();
		play(at, *voice, _note, static_cast<float>(_velocity) / 127.0f, true);
	}

	bool Monomachine::sounds(const size_t _place) const
	{
		const auto works = [&](const size_t _to) { return m_session->engine().trackWorks(_to) && !m_session->engine().trackDropping(_to); };
		return works(_place) || (hasSecond(m_source[_place]) && works(g_places + _place));
	}

	size_t Monomachine::sounding() const
	{
		size_t n = 0;
		for(size_t p = 0; p < g_places; ++p)
			n += m_source[p] != g_nobody && sounds(p);
		return n;
	}

	bool Monomachine::giveUp()
	{
		std::array<size_t, g_tracks> chord{};
		for(size_t p = 0; p < g_places; ++p)
			if(m_source[p] != g_nobody && sounds(p))
				++chord[m_source[p]];
		size_t victim = g_places;
		// a track keeps its last voice
		const auto better = [&](const size_t _a, const size_t _b)
		{
			const auto& a = m_voice[_a];
			const auto& b = m_voice[_b];
			if((a.note < 0) != (b.note < 0))
				return a.note < 0;
			const auto of = chord[m_source[_a]], other = chord[m_source[_b]];
			return a.note >= 0 && of != other ? of > other : a.used < b.used;
		};
		for(size_t p = 0; p < g_places; ++p)
			if(m_source[p] != g_nobody && chord[m_source[p]] > 1 && sounds(p) && (victim == g_places || better(p, victim)))
				victim = p;
		if(victim == g_places)
			return false;
		if(auto& v = m_voice[victim]; v.note >= 0)
		{
			play(m_session->currentFrame(), victim, v.note, 1.0f, false);
			v.note = -1;
		}
		m_session->dropTrack(victim);
		if(hasSecond(m_source[victim]))
			m_session->dropTrack(g_places + victim);
		return true;
	}

	void Monomachine::setLoad(const double _now)
	{
		if(_now < 0)
		{
			m_load = 0;
			m_mostVoices = g_places;
			return;
		}
		// two readings: one short spike is the browser's, not the voices'
		const auto told = std::clamp(_now, 0.0, 1.0);
		const auto before = std::exchange(m_load, told);
		const auto load = (told + before) / 2;
		constexpr double most = 0.85, wanted = 0.72, base = 0.07, tells = 0.5;	// base: without any voice
		constexpr uint64_t wait = 4410;		// what was given up last is still in the measure
		if(m_frame - m_gaveUp < wait)
			return;
		const auto now = sounding();
		// how many would fit at what one costs now, so that a chord does not have to overload it first
		const auto fits = load > tells && now > 3 ? static_cast<double>(now) * (most - base) / (load - base) : static_cast<double>(m_mostVoices) + 1;
		m_mostVoices = std::clamp<size_t>(static_cast<size_t>(std::lround(0.7 * static_cast<double>(m_mostVoices) + 0.3 * fits + 0.3)), 2, g_places);
		if(std::min(told, before) < most)
			return;
		m_mostVoices = std::max<size_t>(2, std::min(now, static_cast<size_t>(static_cast<double>(now) * wanted / load)));
		// a third of what can be given up at most: tracks nobody plays any more may still be in the count, and they rest by themselves
		std::array<size_t, g_tracks> chord{};
		for(size_t p = 0; p < g_places; ++p)
			if(m_source[p] != g_nobody && sounds(p))
				++chord[m_source[p]];
		size_t spare = 0;
		for(const auto n : chord)
			spare += n > 1 ? n - 1 : 0;
		m_mostVoices = std::max(m_mostVoices, now - std::min(now, (spare + 2) / 3));
		m_gaveUp = m_frame;
		for(auto n = now; n > m_mostVoices && giveUp(); --n)
			;
	}

	void Monomachine::setExtras(const bool _on)
	{
		if(_on == m_extras)
			return;
		releaseAll();
		m_extras = _on;
		m_keys = g_nobody;
		chooseVoices();
		playingVoicesChanged();
		if(m_cued >= 0)
		{
			stage(m_song.rows[static_cast<size_t>(m_cued)].pattern(), partOf(m_cued));
			stageRowMutes(m_cued);
		}
		else if(m_queued >= 0)
			stage(static_cast<uint8_t>(m_queued), {});
		if(_on)
			return;
		for(size_t p = 0; p < 2 * g_places; ++p)	// what rings on in the tracks, voices and sounds B that are gone
			if(p >= g_places || m_source[p] == g_nobody || !has(m_source[p]))
				m_session->dropTrack(p);
	}

	// One key is as loud as without POLY; the more are held, the quieter each. Letting go changes nothing until all are up.
	void Monomachine::chordLevel()
	{
		const auto held = std::min(m_held[chordTrack()].count(), m_voices[chordTrack()].size());
		const auto chord = held > 1 ? std::max(held, m_chord) : held;
		if(chord == m_chord)
			return;
		m_chord = chord;
		applyPage(chordTrack(), g_levelPage);
	}

	// The level of an engine track: the track's, a chord's voices softer, and its share by BLEND: together as loud as one alone.
	double Monomachine::levelOf(const size_t _voice) const
	{
		const auto from = m_source[_voice % g_places];
		if(from == g_nobody)
			return 0;
		double level = part(m_kit, from).levels[from % 6];
		if(hasVoices(from))
			level *= std::pow(static_cast<double>(std::min<size_t>(m_voices[from].size(), 4)), -0.175);	// the same for one note and for a chord
		else if(!m_voices[from].empty() && m_chord > 1)
			level *= std::pow(static_cast<double>(m_chord), -0.175);
		const bool second = _voice >= g_places;
		if(!hasSecond(from))
			return second ? 0 : level;
		const auto& v = secondOf(from);
		constexpr double pi = 3.14159265358979323846;
		const double moved = v[ed::MmSecondMove] ? v[ed::MmSecondMove] * std::sin(2 * pi * m_blendPhase[from]) : 0;
		const double b = std::clamp((v[ed::MmSecondBlend] + moved - 64) / (v[ed::MmSecondBlend] + moved > 64 ? 63.0 : 64.0), -1.0, 1.0) * 0.5 + 0.5;
		// a level's gain is its square
		if(!second)
			return level * std::sqrt(std::max(0.0, std::cos(b * pi / 2)));
		return std::min(127.0, level * std::sqrt(std::sin(b * pi / 2)) * part(m_kit, g_second + from).levels[from % 6] / 100.0);
	}

	void Monomachine::applyLevels(const size_t _t)
	{
		const auto& mixer = m_blank->mdMixer;
		for(const auto k : {_t, g_second + _t})
			eachVoice(k, [&](const size_t _to) { m_session->setTrackMixer(_to, mixer.volume, static_cast<float>(levelOf(_to)), mixer.pan, 0, 0); });
	}

	// BLEND's own movement: a sine, 0.03 Hz at SPEED 0, twice as fast every 16.
	void Monomachine::blendMoves(const size_t _frames)
	{
		for(size_t t = 0; t < g_tracks; ++t)
		{
			const auto& v = secondOf(t);
			if(!v[ed::MmSecondOn] || !v[ed::MmSecondMove])
				continue;
			auto& phase = m_blendPhase[t];
			phase += 0.03 * std::exp2(v[ed::MmSecondSpeed] / 16.0) * static_cast<double>(_frames) / g_sampleRate;
			phase -= std::floor(phase);
			applyLevels(t);
		}
	}

	void Monomachine::joystickMoved(const size_t _t)
	{
		for(size_t t = 0; t < g_places; ++t)
			if(m_source[t] == _t)
			{
				m_session->setMmJoystick(t, m_joystick[_t]);
				m_session->setMmJoystick(g_places + t, m_joystick[_t]);
			}
	}

	void Monomachine::note(const size_t _t, const uint8_t _note, const uint8_t _velocity)
	{
		if(m_source[_t] != _t || !has(_t))
			return;		// it is a voice of the chords, or not there
		const auto arp = arpOf(_t);
		if(_velocity && !m_poly && !playsChords(_t) && m_held[_t].any() && !m_held[_t].test(_note) && keysCanChord(_t))
			chordFromKeys(_t);
		else if(_velocity && !m_poly && _t == m_keys && m_held[_t].none() && !keysCanChord(_t))
		{
			m_keys = g_nobody;
			if(chooseVoices())
				playingVoicesChanged();
		}
		const bool chords = (m_poly && _t == m_track) || (playsChords(_t) && !arp.mode);
		const bool plays = arp.mode && !chords;
		if(m_arps[_t].count && (!plays || (_velocity && m_held[_t].none())))
			release(_t);	// it was switched off, or a new chord comes after the one that stayed
		if(m_recording == Recording::Step || recordsLive())
			recordNote(_t, _note, _velocity != 0);
		m_held[_t].set(_note, _velocity != 0);
		if(plays)
		{
			arpNote(_t, _note, _velocity, arp);
			return;
		}
		if(chords)
		{
			chordNote(_t, _note, _velocity);
			return;
		}
		play(m_session->currentFrame(), _t, _note, static_cast<float>(_velocity ? _velocity : 127) / 127.0f, _velocity != 0);
	}

	Arp::Settings Monomachine::arpOf(const size_t _t) const
	{
		const auto& a = part(m_patterns[m_pattern], _t).arp;
		const auto t = _t % 6;
		return Arp::Settings::of(a.mode[t], a.playOjmp[t], a.range[t], a.speed[t], a.trigs[t], a.length[t], a.steps[t]);
	}

	// A key while the track's arpeggiator is on. KEY plays what is held; SID needs two notes and keeps them until the next
	// chord; ADD keeps every note until the last key is let go.
	void Monomachine::arpNote(const size_t _t, const uint8_t _note, const uint8_t _velocity, const Arp::Settings& _arp)
	{
		constexpr uint8_t key = 1, sid = 2;
		auto& h = m_arps[_t];
		const auto end = h.notes.begin() + h.count;
		const auto found = std::find(h.notes.begin(), end, _note);
		if(_velocity)
		{
			if(found == end && h.count < h.notes.size())
				h.notes[h.count++] = _note;
			h.velocity = _velocity;
			if(!h.running && h.count >= (_arp.mode == sid ? 2 : 1))
			{
				h.arp.restart();
				h.running = h.first = true;
				h.left = 0;
			}
			return;
		}
		if(_arp.mode == key && found != end)
		{
			std::copy(found + 1, end, found);
			--h.count;
		}
		if(m_held[_t].none() && !(_arp.mode == sid && h.running))
			release(_t);
	}

	// The runs of the held notes, up to _frames ahead. The first note is a trig; the later ones start the envelopes that the
	// TRIG keys name.
	void Monomachine::arpAdvance(const size_t _frames)
	{
		for(size_t t = 0; t < g_tracks; ++t)
		{
			auto& h = m_arps[t];
			if(!h.running)
				continue;
			const auto arp = arpOf(t);
			if(!arp.mode)
			{
				release(t);
				continue;
			}
			for(; h.left < static_cast<double>(_frames); h.left += Arp::period(arp) * tickFrames())
			{
				const int note = h.arp.next(arp, h.notes, h.count);
				if(note < 0 || note > 127)
					continue;
				fna::Event e;
				e.frame = m_session->currentFrame() + static_cast<uint64_t>(h.left);
				e.track = static_cast<uint8_t>(t);
				e.velocity = static_cast<float>(h.velocity) / 127.0f;
				e.note = static_cast<int16_t>(note);
				e.semitones = static_cast<float>(note - 60);
				if(!h.first)
				{
					e.flags = fna::Event::partialTrig | fna::Event::noForward;
					e.ticks = arp.trigs & 7;
				}
				h.first = false;
				ownValues(e.frame, t);
				m_session->submit(e);
				if(!secondPlays(m_kit, t))
					continue;
				e.track = static_cast<uint8_t>(g_places + t);
				m_session->submit(e);
			}
			h.left -= static_cast<double>(_frames);
		}
	}

	// Every note of the track is let go; what sounds releases as at its note off.
	void Monomachine::release(const size_t _t)
	{
		m_arps[_t].count = 0;
		m_arps[_t].running = false;
		const auto at = m_session->currentFrame();
		if(playsChords(_t))
			for(const auto v : m_voices[_t])
				if(m_voice[v].note >= 0)
				{
					play(at, v, m_voice[v].note, 1.0f, false);
					m_voice[v].note = -1;
				}
		for(int n = 0; n < 128 && m_held[_t].any(); ++n)
			if(m_held[_t].test(static_cast<size_t>(n)))
			{
				m_held[_t].reset(static_cast<size_t>(n));
				play(at, _t, n, 1.0f, false);
			}
		fna::Event e;
		e.frame = at;
		e.track = static_cast<uint8_t>(_t);
		e.type = fna::Event::Type::NoteOff;
		m_session->submit(e);
		e.track = static_cast<uint8_t>(g_places + _t);
		m_session->submit(e);
		if(hasVoices(_t))
			for(const auto v : m_voices[_t])
				for(const size_t to : {size_t{v}, g_places + v})
				{
					e.track = static_cast<uint8_t>(to);
					m_session->submit(e);
				}
	}

	void Monomachine::releaseAll()
	{
		for(size_t t = 0; t < g_tracks; ++t)
			release(t);
	}

	// T7-T16 as a kit has them that never used them: no MULTI TRIG plays their start sound.
	bool Monomachine::untouched(const size_t _t) const
	{
		if(_t < 6)
			return false;
		if(!m_extras)
			return true;
		const auto& k = part(m_kit, _t);
		const auto blank = ed::mmBlankLayer(m_kit);
		const auto t = _t % 6;
		return k.machines[t] == blank.machines[t] && k.levels[t] == blank.levels[t] && k.tracks[t] == blank.tracks[t];
	}

	void Monomachine::onMultiTrig(const uint8_t _note, const uint8_t _velocity)
	{
		switch(m_kit.multiTrigMode)
		{
		case 0:		// ALL TRK, with the multi envelope
			for(size_t t = 0; t < g_tracks; ++t)
			{
				const bool joins = m_source[t] == t && !untouched(t);
				m_session->setTrackMultiTrig(t, joins);
				m_session->setTrackMultiTrig(g_places + t, joins && secondPlays(m_kit, t));
			}
			m_session->multiTrigNote(m_session->currentFrame(), _note, _velocity ? static_cast<float>(_velocity) / 127.0f : 1.0f, _velocity != 0);
			break;
		case 1:		// SPLIT KEY
			for(size_t t = 0; t < g_tracks; ++t)
				if((_note >= m_kit.splitKey) == (t >= m_kit.splitTrack) && !untouched(t))
					note(t, _note, _velocity);
			break;
		default:	// SEQ START, SEQ TRNSP
			if(!_velocity)
				break;
			m_multiTranspose = m_kit.multiTrigMode == 3 ? _note - 60 : 0;
			m_position = -1;
			start();
			break;
		}
	}

	// A key of the MULTI MAP: its range's pattern plays from the range's offset, transposed.
	void Monomachine::onMultiMap(const uint8_t _note, const uint8_t _velocity)
	{
		if(!_velocity || m_songMode)
			return;
		const auto& map = global().multiMap;
		size_t range = 0;
		while(range < Global::g_mapRanges && map[0][range] < _note)
			++range;
		if(range == Global::g_mapRanges)
			return;
		if(map[1][range] < g_patterns && map[1][range] != m_pattern)
		{
			if(m_playing)
			{
				m_session->setTransport(false, bpm());
				m_playing = false;
			}
			selectPattern(map[1][range]);
		}
		m_multiTranspose = static_cast<int8_t>(map[4][range]);
		m_position = map[2][range] < Pattern::g_steps ? map[2][range] : -1;
		if(m_position > 0)
			begin(static_cast<size_t>(m_position));
		else
		{
			m_position = -1;
			start();
		}
	}

	// ---- SysEx ----

	void Monomachine::onSysex(const Bytes& _m)
	{
		if(const auto own = ed::mmOwnKind(_m))
		{
			onOwn(*own, _m);
			return;
		}
		if(_m.size() < 8 || _m.back() != 0xf7 || _m[1] != 0x00 || _m[2] != 0x20 || _m[3] != 0x3c || _m[4] != ed::g_mmProductId)
			return;
		switch(_m[6])
		{
		case ed::g_mmGlobalDump: case ed::g_mmKitDump: case ed::g_mmPatternDump: case ed::g_mmSongDump: onDump(_m); break;
		case g_waveDump: onWave(_m); break;
		default: onCommand(_m); break;
		}
	}

	// The messages only this engine takes: whole documents, and T7-T16 (elektronData/mmLayers.h).
	void Monomachine::onOwn(const ed::MmOwn _kind, const Bytes& _m)
	{
		const auto count = _m.size() - ed::g_mmOwnData - 1;
		const auto arg = [&](const size_t _i) { return _i < count ? _m[ed::g_mmOwnData + _i] : uint8_t{0}; };
		if(_kind == ed::MmOwn::Document)
		{
			onDump(_m);
			return;
		}
		if(_kind == ed::MmOwn::Request)
		{
			const auto slot = arg(1);
			if(arg(0) == 0x53)
				send(ed::mmDocument(ed::encodeMmKitAll(m_kits[slot])));
			else if(arg(0) == 0x68)
			{
				send(ed::mmDocument(ed::encodeMmPatternAll(m_patterns[slot])));
				m_unread.sent(slot);
			}
			else if(arg(0) == 0x6a && slot < Song::g_slots)
				send(ed::mmDocument(ed::encodeMmSongAll(m_songs[slot])));
			return;
		}
		if(_kind == ed::MmOwn::PlayFrom)
		{
			stop();
			m_position = arg(0) | (arg(1) << 7);
			resume();
			return;
		}
		if(_kind == ed::MmOwn::Solo)
		{
			const auto mask = [&](const size_t _i) { return arg(_i) | (uint32_t{arg(_i + 1)} << 7) | (uint32_t{arg(_i + 2)} << 14) | (uint32_t{arg(_i + 3)} << 21); };
			setSolo(arg(0) != 0, mask(1), mask(5));
			return;
		}
		if(_kind == ed::MmOwn::Unrecorded)
		{
			for(size_t i = 0; i + 4 <= count && m_unrecorded.size() < m_unrecorded.capacity(); i += 4)
				if(ed::mmIsSynth(arg(i)))
					m_unrecorded.push_back({m_frame + g_sampleRate / 2, {static_cast<uint8_t>(ed::mmPlaceOf(arg(i))), arg(i + 1), arg(i + 2), arg(i + 3)}});
			return;
		}
		const bool second = ed::mmIsSecond(arg(0));
		if(!ed::mmIsSynth(arg(0)) && !second)
			return;
		const auto t = static_cast<size_t>(ed::mmPlaceOf(arg(0)));
		if(second)
		{
			if(_kind == ed::MmOwn::Param)
				setParam(t, arg(1), arg(2), arg(3));
			else if(_kind == ed::MmOwn::Nrpn)
				onNrpn(static_cast<uint8_t>(t), arg(1), arg(2));
			else if(_kind == ed::MmOwn::Machine)
				assignMachine(t, arg(1), arg(2));
			return;
		}
		switch(_kind)
		{
		case ed::MmOwn::Channel: onTrackMessage(t, static_cast<uint8_t>(0x80 | ((arg(1) & 7) << 4)), arg(2), arg(3)); break;
		case ed::MmOwn::Param:
			setParam(t, arg(1), arg(2), arg(3));
			if(recordsLive() && arg(1) < g_pages && arg(2) < 8)
				recordValue(t, arg(1), arg(2), arg(3));
			break;
		case ed::MmOwn::Nrpn: onNrpn(static_cast<uint8_t>(t), arg(1), arg(2)); break;
		case ed::MmOwn::Machine: assignMachine(t, arg(1), arg(2)); break;
		case ed::MmOwn::Routing: setRouting(t, arg(1), arg(2)); break;
		case ed::MmOwn::Select: selectTrack(t); break;
		case ed::MmOwn::Hit:
			m_hitValues[t].clear();
			for(size_t i = 1; i + 3 <= count; i += 3)
				m_hitValues[t].push_back({arg(i), arg(i + 1), arg(i + 2)});
			break;
		default: break;
		}
	}

	void Monomachine::assignMachine(const size_t _t, const uint8_t _machine, const uint8_t _init)
	{
		const auto* const machine = ed::mmMachine(_machine);
		if(!machine || (isSecond(_t) && machine->fx) || (machine->own && _t < 6))
			return;
		auto& k = part(m_kit, _t);
		const auto t = _t % 6;
		k.machines[t] = _machine;
		const auto pages = monomachineStart(_machine);
		if(_init == 1)
			k.tracks[t].pages = pages;
		else if(_init == 2)
			k.tracks[t].pages[0] = pages[0];
		applyKit();
		kitChanged();
	}

	void Monomachine::setRouting(const size_t _t, const uint8_t _outputs, const uint8_t _input)
	{
		auto& k = part(m_kit, _t);
		const auto t = _t % 6;
		const auto* const machine = ed::mmMachine(k.machines[t]);
		ed::mmSetKitOutputs(k, t, _outputs & 7);
		ed::mmSetKitInput(k, t, machine && machine->fx ? std::optional<uint8_t>(std::min<uint8_t>(_input, 6)) : std::nullopt);
		applyTrack(_t);
		applyTrack(g_second + _t);
		applyRouting();
		kitChanged();
	}

	// A user waveform: DPRO-DDRW and DPRO-DENS play it at its position. As loud as this engine's own waves whatever its peak is:
	// a dump may be at full scale, and the engine's memory is not.
	void Monomachine::onWave(const Bytes& _m)
	{
		const auto wave = ed::decodeMmWave(_m);
		if(!wave || wave->position >= m_waves.size())
			return;
		std::array<int32_t, ed::g_mmWaveDataSize / 3> words{};
		static_assert(words.size() == fna::mm::DproWaveMemory::frameWords);
		int32_t peak = 1;
		for(size_t i = 0; i < words.size(); ++i)
		{
			const auto* const d = wave->data.data() + i * 3;
			words[i] = ((d[0] << 16 | d[1] << 8 | d[2]) ^ 0x800000) - 0x800000;
			if(i < ed::g_mmWavePoints)
				peak = std::max(peak, std::abs(words[i]));
		}
		// the low byte is a second sample that the oscillators blend in: none
		constexpr double full = 3110.0;
		for(auto& w : words)
			w = static_cast<int32_t>(std::lround(std::clamp(w * full / peak, -32768.0, 32767.0))) * 256;
		m_session->setMmDproWave(wave->position, words.data());
		m_waves[wave->position] = _m;
	}

	void Monomachine::eraseWave(const int _wave)
	{
		for(size_t i = 0; i < m_waves.size(); ++i)
			if((_wave < 0 || static_cast<size_t>(_wave) == i) && !m_waves[i].empty())
			{
				m_waves[i].clear();
				m_session->setMmDproWave(static_cast<uint32_t>(i), nullptr);
			}
	}

	void Monomachine::sendStatus(const uint8_t _param)
	{
		int value = -1;
		switch(static_cast<ed::MmStatus>(_param))
		{
		case ed::MmStatus::Global: value = m_global; break;
		case ed::MmStatus::Kit: value = m_kitSlot; break;
		case ed::MmStatus::Pattern: value = m_pattern; break;
		case ed::MmStatus::Song: value = m_songSlot; break;
		case ed::MmStatus::SongMode: value = m_songMode ? 1 : 0; break;
		case ed::MmStatus::Poly: value = m_poly ? 1 : 0; break;
		case ed::MmStatus::MidiSeq: value = m_midiSeq; break;
		case ed::MmStatus::AudioTrack: value = ed::mmTrackAt(m_track); break;
		case ed::MmStatus::MidiTrack: value = m_midiTrack; break;
		}
		if(value >= 0)
			send({0xf0, 0x00, 0x20, 0x3c, ed::g_mmProductId, 0x00, 0x72, _param, static_cast<uint8_t>(value & 0x7f), 0xf7});
	}

	void Monomachine::onCommand(const Bytes& _m)
	{
		const auto count = _m.size() - 8;	// data bytes between the command and F7
		const auto arg = [&](const size_t _i) { return _i < count ? _m[7 + _i] : uint8_t{0}; };
		if(!count)
			return;
		const auto a = arg(0);
		switch(_m[6])
		{
		case 0x51:
			if(a < Global::g_slots)
				send(ed::encodeMmGlobal(m_globals[a]));
			break;
		case 0x53:
			send(ed::encodeMmKit(m_kits[a & 0x7f]));
			break;
		case 0x68:
			send(ed::encodeMmPattern(m_patterns[a & 0x7f]));
			m_unread.sent(a & 0x7f);
			break;
		case 0x6a:
			if(a < Song::g_slots)
				send(ed::encodeMmSong(m_songs[a]));
			break;
		case g_waveRequest:
			if(hasWave(a))
				send(m_waves[a]);	// the engine's own waves are not sent, as the machine's are not
			break;
		case 0x70:
			sendStatus(a);
			break;
		case 0x71:
			if(count < 2)
				break;
			switch(static_cast<ed::MmStatus>(a))
			{
			case ed::MmStatus::SongMode:
				if((arg(1) != 0) != m_songMode)
				{
					m_songMode = arg(1) != 0;
					m_queued = m_cued = -1;
					m_session->cancelStagedPattern();
					if(m_playing)
						songModeWhilePlaying();
					else if(m_songMode)
						m_row = 0;
					if(!m_songMode)
					{
						m_part = {};
						playingPatternChanged();
					}
				}
				break;
			case ed::MmStatus::Poly:
				if((arg(1) != 0) != m_poly)
				{
					releaseAll();
					m_poly = arg(1) != 0;
					applyKit();
				}
				break;
			case ed::MmStatus::MidiSeq: m_midiSeq = arg(1) ? 1 : 0; break;
			default: break;		// the focused tracks are for requests only
			}
			break;
		case 0x55:
			if(count >= Kit::g_nameSize)
			{
				for(size_t i = 0; i < Kit::g_nameSize; ++i)
					m_kit.name[i] = arg(i);
				ed::mmSyncLayers(m_kit);
				kitChanged();
			}
			break;
		case 0x56:
			if(a < Global::g_slots)
			{
				m_global = a;
				applyRouting();
				applyTune();
			}
			break;
		case 0x57:
			selectPattern(a & 0x7f);
			break;
		case 0x58:
			loadKit(a & 0x7f);
			linkKit();		// the pattern plays that kit from now on
			playingPatternChanged();
			restage();
			break;
		case 0x59:
			m_kitSlot = a & 0x7f;
			m_kit.position = m_kitSlot;
			ed::mmSyncLayers(m_kit);
			m_kits[m_kitSlot] = m_kit;
			linkKit();
			m_session->setCurrentKit(m_kitSlot);
			restage();
			kitChanged();
			break;
		case 0x5b:
			if(count >= 2 && a < 6)
				assignMachine(a, arg(1), arg(2));
			break;
		case 0x5c:
			if(count >= 2 && a < 6)
				setRouting(a, arg(1), arg(2));
			break;
		case 0x61:
			if(count >= 2)
				setTempo(static_cast<uint16_t>((a << 7) | arg(1)));
			break;
		case 0x6c:
			if(a < Song::g_slots && !m_playing)		// a playing song ignores LOAD SONG
			{
				m_songSlot = a;
				m_song = m_songs[a];
				m_row = 0;
				m_position = -1;
			}
			break;
		case 0x6d:
			if(a < Song::g_slots)
			{
				m_songSlot = a;
				m_song.position = a;
				m_songs[a] = m_song;
			}
			break;
		default:
			break;
		}
	}

	void Monomachine::onDump(const Bytes& _m)
	{
		const auto first = ed::mmOwnKind(_m) ? ed::mmFirstDump(_m) : _m;
		bool taken = false;
		switch(first.size() > 6 ? first[6] : 0)
		{
		case ed::g_mmGlobalDump:
			// stored; the active one is applied when it is made active (0x56)
			if(const auto g = ed::decodeMmGlobal(_m); g && g->position < Global::g_slots)
			{
				m_globals[g->position] = *g;
				taken = true;
			}
			break;
		case ed::g_mmKitDump:
			if(const auto k = ed::decodeMmKitAll(_m); k && k->position < Kit::g_slots)
			{
				m_kits[k->position] = *k;
				taken = true;
			}
			break;
		case ed::g_mmPatternDump:
			if(auto p = ed::decodeMmPatternAll(_m); p && p->position < g_patterns)
			{
				m_unread.keep(*p, m_patterns[p->position], m_frame, uint64_t{2} * g_sampleRate);
				m_patterns[p->position] = *p;
				taken = true;
				if(p->position == m_pattern)
				{
					if((p->kit & 0x7f) != m_kitSlot)
						loadKit(p->kit & 0x7f);
					playingPatternChanged();
				}
				if(p->position == m_queued)
					selectPattern(p->position);
			}
			break;
		case ed::g_mmSongDump:
			if(const auto s = ed::decodeMmSongAll(_m); s && s->position < Song::g_slots)
			{
				m_songs[s->position] = *s;
				if(s->position == m_songSlot)
					takeSong(*s);
				taken = true;
			}
			break;
		default:
			break;
		}
		++(taken ? m_dumps : m_badDumps);
	}

	// ---- the kit ----

	void Monomachine::loadKit(const uint8_t _slot)
	{
		m_kitSlot = _slot & 0x7f;
		m_keys = g_nobody;
		m_kit = m_kits[m_kitSlot];	// its layers' memory stays
		if(m_kit.name[0] == 0xff)
			m_kit = ed::mmKitAsLoaded(m_kit);
		m_kit.position = m_kitSlot;
		ed::mmSyncLayers(m_kit);
		m_session->setCurrentKit(m_kitSlot);
		applyKit();
		kitChanged();
	}

	void Monomachine::linkKit()
	{
		auto& p = m_patterns[m_pattern];
		p.kit = m_kitSlot;
		ed::mmSyncLayers(p);
	}

	// Another kit plays: the pattern that waits says again if it brings its own.
	void Monomachine::restage()
	{
		if(m_songMode && m_cued >= 0)
			cueRow(m_cued);
		else if(m_queued >= 0)
			selectPattern(static_cast<uint8_t>(m_queued));
	}

	void Monomachine::applyKit()
	{
		if(chooseVoices())
			playingVoicesChanged();
		else
			applyTracks();
	}

	void Monomachine::applyTracks()
	{
		for(size_t t = 0; t < g_tracks; ++t)
		{
			applyTrack(t);
			applyTrack(g_second + t);
			applyEffects(t);
		}
		applyRouting();
		applyMutes();
	}

	// The track's sound, on its voices too; a track that lends itself to a chord gets its own back later. A track without a
	// sound B has a silent machine there, which passes the notes on that go to another track (TRIG POS).
	void Monomachine::applyTrack(const size_t _t)
	{
		const auto& k = part(m_kit, _t);
		const auto t = _t % 6;
		const auto& v = k.tracks[t];
		const auto first = isSecond(_t) ? _t - g_second : _t;	// whose notes and outputs it has
		const auto& of = part(m_kit, first);
		const auto number = isSecond(_t) && !hasSecond(first) ? uint8_t{0} : k.machines[t];
		const auto* const machine = ed::mmMachine(number);
		auto& p = *m_build;
		p = *m_blank;
		p.machine = static_cast<fna::MachineType>(monomachineType(number));
		p.mdMixer.level = k.levels[t];
		p.mdMixer.delaySend = p.mdMixer.reverbSend = 0;
		p.mdLfo.enabled = false;
		const auto target = of.trigPos[t];
		p.triggerTarget = static_cast<int8_t>(has(target) && target != first && !(m_poly && first == m_track) ? target + (isSecond(_t) ? g_places : 0) : -1);
		const auto forwards = p.triggerTarget;

		auto& mm = p.mdGndFamily.mm;
		for(size_t i = 0; i < 8; ++i)
			mm.words[i] = static_cast<uint16_t>((v.pages[0][i] & 127) * 128);
		for(size_t i = 0; i < 24; ++i)
			mm.page[i] = v.pages[1 + i / 8][i % 8] & 127;
		for(size_t l = 0; l < 3; ++l)
		{
			std::array<uint8_t, 8> f{};
			for(size_t i = 0; i < f.size(); ++i)
				f[i] = lfoValue(i, v.pages[g_lfoPage + l][i] & 127);
			mm.lfo[l] = {f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]};
		}
		for(size_t i = 0; i < mm.multi.size(); ++i)
			mm.multi[i] = of.tracks[t].multiEnv[i] & 127;
		mm.portMode = (k.portamentoMask >> t) & 1 ? 0 : 1;
		const auto bit = [&](const uint8_t _mask) { return (_mask >> t) & 1; };
		mm.legato = static_cast<uint8_t>(bit(k.legatoAmp) | (bit(k.legatoFilter) << 1) | (bit(k.legatoLfo) << 2));
		mm.keyTrack = static_cast<uint8_t>(bit(k.lpfMask) | (bit(k.hpfMask) << 1));
		for(size_t i = 0; i < mm.assign.size(); ++i)
		{
			// MIRR: the left goes the other way of the right
			const bool mirrored = (i == 2 || i == 3) && bit(k.mirrorMask);
			const auto from = mirrored ? i - 2 : i;
			const auto add = k.assignAdd[t][from];
			mm.assign[i] = {static_cast<uint8_t>(k.assignPage[t][from] & 127), static_cast<uint8_t>(k.assignDest[t][from] & 7),
				static_cast<int8_t>(mirrored ? std::min(-add, 127) : add)};
		}
		mm.joystick = m_joystick[first];
		mm.outputs = ed::mmRoutingOutputs(of.routing[t]);
		mm.input = machine && machine->fx ? ed::mmKitInput(k, t).value_or(fna::MmMachineCandidate::noInput) : 0;
		eachVoice(_t, [&](const size_t _to)
		{
			p.mdMixer.level = static_cast<float>(levelOf(_to));
			p.triggerTarget = _to % g_places == first ? forwards : int8_t{-1};	// one voice is enough to pass the notes on
			if(hasVoices(first))
				mm.page[g_panIndex] = static_cast<uint8_t>(std::clamp(v.pages[1][g_panIndex] + panOffset(_to), 0.0, 127.0));
			m_session->setTrackParameters(_to, p);
		});
	}

	// NOISE, BREATHE, VARY and WEAR, then DRIVE, on each of the track's two sounds: BLEND stays a blend, and A and B breathe
	// and start each in their own way. WIDE and SPACE are one chorus and one plate that every track sends to, behind its level,
	// and that play on AB.
	void Monomachine::applyEffects(const size_t _t)
	{
		const auto& v = secondOf(_t);
		const auto& texture = m_extras ? part(m_kit, g_second + _t).tracks[_t % 6].multiEnv : ed::g_mmTextureStart;
		Effects wanted{v[ed::MmSecondDrive], v[ed::MmSecondWide], v[ed::MmSecondSpace]};
		std::copy(texture.begin(), texture.end(), wanted.begin() + g_texture);
		for(const auto k : {_t, g_second + _t})
			eachVoice(k, [&](const size_t _to)
			{
				auto& has = m_effects[_to];
				if(has == wanted)
					return;
				const auto insert = [&](const uint32_t _slot, const uint16_t _kind, const bool _on, const std::initializer_list<double> _params)
				{
					auto& there = m_inserts[_to][_slot];
					const auto set = [&](const uint32_t _id, const double _value) { m_session->setNodeInsert(true, _to, _slot, _id, static_cast<float>(_value)); };
					if(!_on && !there)
						return;
					if(!there)
					{
						set(0, _kind);
						set(2, 100);
						there = true;
					}
					set(1, _on ? 1 : 0);
					uint32_t id = g_firstParam;
					for(const auto p : _params)
						set(id++, p);
				};
				if(!std::equal(texture.begin(), texture.end(), has.begin() + g_texture))
				{
					const auto part = [&](const ed::MmTexture _which) { return texture[_which] / 1.27; };
					insert(0, g_wornKind, texture[ed::MmTextureNoise] || texture[ed::MmTextureBreathe] || texture[ed::MmTextureVary] || texture[ed::MmTextureWear],
						{double(std::min<uint8_t>(texture[ed::MmTextureKind], ed::g_mmTextureKinds - 1)), part(ed::MmTextureNoise), part(ed::MmTextureBreathe),
							0.02 * std::exp2(texture[ed::MmTextureRate] * 8.64 / 127), part(ed::MmTextureVary), part(ed::MmTextureWear), double(_to)});
				}
				if(has[0] != wanted[0])
				{
					const double drive = wanted[0] / 127.0;
					insert(1, g_driveKind, wanted[0] != 0, {36 * drive, 3, 250, 5, 60, -2 * drive, 0, 6 * drive});
				}
				for(const auto& [i, to] : {std::pair<size_t, size_t>{1, g_wideReturn}, {2, g_spaceReturn}})
					if(has[i] != wanted[i])
						m_session->mixerSend(false, _to, to, wanted[i], false);
				has = wanted;
			});
	}

	// One DATA page (or 7, the level) of the working kit into the engine.
	void Monomachine::applyPage(const size_t _t, const size_t _page)
	{
		if(_page >= g_pages)
		{
			applyLevels(isSecond(_t) ? _t - g_second : _t);
			return;
		}
		if(isSecond(_t) && !hasSecond(_t - g_second))
			return;		// it gets them when it is switched on
		std::array<double, 8> v{};
		const auto& k = part(m_kit, _t);
		const auto t = _t % 6;
		for(size_t i = 0; i < 8; ++i)
			v[i] = _page >= g_lfoPage ? lfoValue(i, k.tracks[t].pages[_page][i] & 127) : k.tracks[t].pages[_page][i] & 127;
		eachVoice(_t, [&](const size_t _to)
		{
			if(_page == 1 && hasVoices(m_source[_to % g_places]))
				v[g_panIndex] = std::floor(std::clamp((k.tracks[t].pages[1][g_panIndex] & 127) + panOffset(_to), 0.0, 127.0));	// the engine refuses a page with a fraction
			if(_page == 0)
				m_session->setMmKnobs(_to, v);
			else if(_page < g_lfoPage)
				m_session->setMmPage(_to, _page - 1, v);
			else
				m_session->setMmLfo(_to, _page - g_lfoPage, v);
		});
	}

	void Monomachine::setParam(const size_t _t, const uint8_t _page, const uint8_t _index, const uint8_t _value)
	{
		if(_page == g_mutePage)
		{
			if(isSecond(_t))
				return;
			const auto bit = muteBit(_t);
			m_mutes = _value ? m_mutes | bit : m_mutes & ~bit;
			applyMutes();
			return;
		}
		if(_page > g_levelPage || _index > 7)
			return;
		auto& k = part(m_kit, _t);
		auto& v = _page == g_levelPage ? k.levels[_t % 6] : k.tracks[_t % 6].pages[_page][_index];
		if(v == _value)
			return;
		v = _value;
		applyPage(_t, _page);
		kitChanged();
	}

	// The outputs: AB holds the mix. A track on CD or EF alone leaves it unless the global's routing mode mixes them in
	// (0 3xSTEREO + AB=MIX, 1 3xSTEREO, 2 6xMONO); 6xMONO gives each track its own output, T7-T12 and
	// T13-T16 those of T1-T6 again.
	void Monomachine::applyRouting()
	{
		for(size_t t = 0; t < g_places; ++t)
		{
			const size_t from = m_source[t];
			if(from == g_nobody)
				continue;
			const auto outputs = ed::mmRoutingOutputs(part(m_kit, from).routing[from % 6]);
			const bool mono = global().routingMode == 2;
			const size_t bus = mono ? from % 6 / 2 + 1 : outputs & 2 ? 2 : outputs & 4 ? 3 : 0;
			for(const auto to : {t, g_places + t})
				m_session->setTrackRoute(to, bus, !mono && ((outputs & 1) || global().routingMode == 0));
		}
	}

	void Monomachine::applyMutes()
	{
		for(size_t t = 0; t < g_places; ++t)
			for(const auto to : {t, g_places + t})
				m_session->setTrackMuteSolo(to, m_source[t] == g_nobody || silent(t, m_mutes), false);
	}

	void Monomachine::setSolo(const bool _on, const uint32_t _tracks, const uint32_t _mutes)
	{
		if(_on && !m_soloing && _tracks)
			m_mutes = _mutes;
		m_soloing = _on;
		m_solo = _on ? _tracks : 0;
		applyMutes();
		if(m_cued >= 0)
			stageRowMutes(m_cued);
	}

	void Monomachine::stageRowMutes(const int _row)
	{
		fna::TrackMask silentTracks;
		for(size_t t = 0; t < g_places; ++t)
			if(m_source[t] == g_nobody || silent(t, rowMutes(_row)))
			{
				silentTracks.set(t);
				silentTracks.set(g_places + t);
			}
		m_session->stageMutes(silentTracks, true);	// from the row's first step
	}

	void Monomachine::applyTune()
	{
		const auto tune = std::clamp<int>(global().masterTune, 4000, 4800);
		const auto cents = static_cast<float>(1200.0 * std::log2(tune / 4400.0));
		for(size_t n = 0; n < 128; ++n)
			m_session->setNoteTuning(n, cents);
	}

	// ---- patterns ----

	Monomachine::Part Monomachine::partOf(const int _row) const
	{
		namespace r = ed::mmSongRow;
		const auto& b = m_song.rows[static_cast<size_t>(_row)].bytes;
		Part p;
		p.start = std::min<size_t>(b[r::g_offset], Pattern::g_steps - 1);
		p.length = std::clamp<size_t>(b[r::g_length], 1, Pattern::g_steps - p.start);
		p.transpose = static_cast<int8_t>(b[r::g_transpose]);
		for(size_t t = 0; t < g_tracks; ++t)
		{
			const auto& row = part(m_song, t).rows[static_cast<size_t>(_row)].bytes;
			p.tracks[t] = static_cast<int8_t>(row[r::g_trackTranspose + t % 6]);
		}
		for(size_t t = 0; t < g_midiTracks; ++t)
			p.midiTracks[t] = static_cast<int8_t>(b[r::g_midiTranspose + t]);
		return p;
	}

	Monomachine::Part Monomachine::playingPart() const
	{
		return m_songMode && m_playing ? m_part : Part{};
	}

	// _part of _pattern into the pattern the engine edits. _blank: that one is empty (a staged pattern).
	void Monomachine::writePattern(const Pattern& _pattern, const Part& _part, const bool _blank, const size_t _only)
	{
		auto& s = *m_session;
		const auto start = std::min(_part.start, Pattern::g_steps - 1);
		const auto length = std::clamp<size_t>(_part.length ? _part.length : _pattern.length, 1, Pattern::g_steps - start);

		s.setTempoMultiplier(std::min<uint32_t>(_pattern.multiplier, 3));
		s.setSwingAmount(std::min<uint32_t>(_pattern.swingAmount, 30) * 16384u / 50u);
		s.setAccentAmount(0);
		s.setSlideEditAll(false);
		s.setMmPatternTranspose(_pattern.patternTranspose + _part.transpose + m_multiTranspose);
		for(size_t n = 0; n < g_engineTracks; ++n)
		{
			const size_t from = m_source[n % g_places];
			if(from == g_nobody || (_only != g_nobody && from != _only))
				continue;
			s.setPatternLength(n, length);
			if(n >= g_places && !_blank)
			{
				s.clearStepTrigs(n);
				s.clearStepLocks(n);
			}
			// with the kit that plays or the one the pattern brings
			if(!has(from))
			{
				if(!_blank)
				{
					s.clearStepTrigs(n);
					s.clearStepLocks(n);
				}
				continue;
			}
			if(n >= g_places && !secondPlays(m_kit, from) && !secondPlays(m_kits[_pattern.kit & 0x7f], from))
				continue;
			const auto& pattern = part(_pattern, from);
			const auto t = from % 6;
			if(n < g_places && !_blank)
			{
				s.clearStepTrigs(n);
				s.clearStepLocks(n);
			}
			s.setTrackSwingOwn(n, true);
			s.setMmTranspose(n, pattern.transpose.track[t] + _part.tracks[from], pattern.transpose.scale[t], pattern.transpose.key[t]);
			const auto& a = pattern.arp;
			fna::MmArp arp;
			arp.mode = from == n % g_places ? a.mode[t] : 0;
			arp.play = a.playOjmp[t] & 7;
			arp.ojmp = (a.playOjmp[t] >> 3) & 15;
			arp.range = a.range[t];
			arp.speed = a.speed[t];
			arp.trigs = a.trigs[t];
			arp.length = a.length[t];
			arp.steps = a.steps[t];
			s.setMmArp(n, arp);
			writeTrack(_pattern, n, start, length);
			if(n < g_places)
				writeLocks(_pattern, n, start, length);
		}
	}

	// The locks of one track. The rows follow the set bits of the masks, track by track.
	void Monomachine::writeLocks(const Pattern& _all, const size_t _track, const size_t _start, const size_t _length)
	{
		const auto& pattern = part(_all, m_source[_track]);
		const auto last = m_source[_track] % 6u;
		size_t row = 0;
		for(size_t t = 0; t <= last; ++t)
			for(uint8_t page = 0; page < Pattern::g_pages; ++page)
				for(uint8_t param = 0; param < 8; ++param)
				{
					if(!((pattern.lockMasks[t][page] >> param) & 1))
						continue;
					const auto index = row++;
					if(index >= Pattern::g_lockRows)
						return;
					if(t < last || page >= g_pages)
						continue;	// the MIDI page: midiStep reads it
					const auto id = lockOf(page, param);
					for(size_t n = 0; n < _length; ++n)
						if(const auto value = pattern.lockRows[index][_start + n]; value <= 127)
							m_session->setStepLock(_track, n, id, page >= g_lfoPage ? lfoValue(param, value) : value, true);
				}
	}

	// The trigs, notes and note offs of one track: a trig plays its note, or the one before it; a NOTE OFF ends the note
	// that sounds, and wins over a trig on its own step.
	void Monomachine::writeTrack(const Pattern& _all, const size_t _track, const size_t _start, const size_t _length)
	{
		using L = fna::LockParameter;
		const auto place = _track % g_places;	// a sound B plays what its track plays
		const auto source = m_source[place];
		const auto& pattern = part(_all, source);
		const auto t = source % 6u;
		auto& s = *m_session;
		const auto at = [&](const size_t _n) { return _start + _n % _length; };
		const auto lock = [&](const size_t _n, const L _id, const size_t _value) { s.setStepLock(_track, _n, _id, static_cast<float>(_value), true); };
		// a step with an envelope or with none (a trigless trig: its note and its locks); what it does not start runs on
		const auto trigs = pattern.amp[t] | pattern.filter[t] | pattern.lfo[t] | pattern.pitch[t];
		// a chord's voice k plays the chords' notes k; the arpeggiator plays a chord on the track itself
		const auto voice = source == place ? size_t{0} : static_cast<size_t>(std::find(m_voices[source].begin(), m_voices[source].end(), place) - m_voices[source].begin());
		if(hasVoices(source) && !pattern.arp.mode[t])
		{
			writeVoice(pattern, _track, t, voice, _start, _length);
			return;
		}
		const auto chordNote = [&](const size_t _step)
		{
			size_t left = pattern.arp.mode[t] || !ed::mmStepSet(pattern.chord[t], _step) ? 0 : voice;
			for(size_t i = 0; left && i < std::min<size_t>(pattern.chordNoteCount, Pattern::g_chordNoteCapacity); ++i)
				if(const auto e = ed::mmNoteEntry(pattern.chordNotes[i]); e.track == t && e.step == _step && !--left)
					return e.note;
			return Pattern::g_noNote;
		};
		for(size_t n = 0; n < _length; ++n)
		{
			const bool trig = ed::mmStepSet(trigs, at(n)) && (!voice || chordNote(at(n)) <= 127);
			s.setPatternStep(_track, n, trig);
			s.setStepVelocity(_track, n, g_trigVelocity);
			s.setStepSlide(_track, n, ed::mmStepSet(pattern.slide[t], at(n)));
			s.setStepSwing(_track, n, ed::mmStepSet(pattern.swing[t], at(n)));
			if(!trig)
				continue;
			s.setStepTrigMask(_track, n, static_cast<uint8_t>((ed::mmStepSet(pattern.amp[t], at(n)) ? 1 : 0) | (ed::mmStepSet(pattern.filter[t], at(n)) ? 2 : 0)
				| (ed::mmStepSet(pattern.lfo[t], at(n)) ? 4 : 0)));
			uint8_t note = voice ? chordNote(at(n)) : Pattern::g_noNote;
			for(size_t back = 0; back < _length && note > 127; ++back)
				note = pattern.notes[t][at(n + _length - back)];
			lock(n, L::MmNote, note > 127 ? 60 : note);
			if(ed::mmStepSet(pattern.noteOff[t], at(n)))
				lock(n, L::MmNoteLength, Pattern::g_steps + 1);
			else
				for(size_t k = 1; k <= _length; ++k)
				{
					if(ed::mmStepSet(pattern.noteOff[t], at(n + k)))
					{
						lock(n, L::MmNoteLength, k);
						break;
					}
					if(ed::mmStepSet(trigs, at(n + k)))
					{
						if(voice)
							lock(n, L::MmNoteLength, k);	// the next note ends the whole chord
						break;
					}
				}
			if(voice || !ed::mmStepSet(pattern.chord[t], at(n)))
				continue;
			size_t others = 0;
			for(size_t i = 0; i < std::min<size_t>(pattern.chordNoteCount, Pattern::g_chordNoteCapacity) && others < 5; ++i)
				if(const auto e = ed::mmNoteEntry(pattern.chordNotes[i]); e.track == t && e.step == at(n))
					lock(n, static_cast<L>(static_cast<unsigned>(L::MmChord1) + others++), e.note);
		}
	}

	// VOICES: each trig's notes go to the next voices in turn, so a note rings out while the next one starts; it is let go
	// there. A slide, and a trig without its amp envelope, stay on the voice before.
	void Monomachine::writeVoice(const Pattern& _pattern, const size_t _track, const size_t _t, const size_t _voice, const size_t _start, const size_t _length)
	{
		using L = fna::LockParameter;
		auto& s = *m_session;
		const auto count = m_voices[m_source[_track % g_places]].size();
		const auto at = [&](const size_t _n) { return _start + _n % _length; };
		const auto lock = [&](const size_t _n, const L _id, const size_t _value) { s.setStepLock(_track, _n, _id, static_cast<float>(_value), true); };
		const auto trigs = _pattern.amp[_t] | _pattern.filter[_t] | _pattern.lfo[_t] | _pattern.pitch[_t];
		const auto stays = [&](const size_t _step) { return ed::mmStepSet(_pattern.slide[_t], _step) || !ed::mmStepSet(_pattern.amp[_t], _step); };
		size_t first = 0, next = 0;
		for(size_t n = 0; n < _length; ++n)
		{
			s.setPatternStep(_track, n, false);
			s.setStepVelocity(_track, n, g_trigVelocity);
			s.setStepSlide(_track, n, ed::mmStepSet(_pattern.slide[_t], at(n)));
			s.setStepSwing(_track, n, ed::mmStepSet(_pattern.swing[_t], at(n)));
			if(!ed::mmStepSet(trigs, at(n)))
				continue;
			std::array<uint8_t, ed::g_mmMostVoices> notes{};
			size_t held = 1;
			notes[0] = Pattern::g_noNote;
			for(size_t back = 0; back < _length && notes[0] > 127; ++back)
				notes[0] = _pattern.notes[_t][at(n + _length - back)];
			if(notes[0] > 127)
				notes[0] = 60;
			if(ed::mmStepSet(_pattern.chord[_t], at(n)))
				for(size_t i = 0; i < std::min<size_t>(_pattern.chordNoteCount, Pattern::g_chordNoteCapacity) && held < std::min(count, notes.size()); ++i)
					if(const auto e = ed::mmNoteEntry(_pattern.chordNotes[i]); e.track == _t && e.step == at(n))
						notes[held++] = e.note;
			if(!stays(at(n)))
				first = next;
			next = (first + held) % count;
			const auto mine = (_voice + count - first) % count;
			if(mine >= held)
				continue;
			s.setPatternStep(_track, n, true);
			s.setStepTrigMask(_track, n, static_cast<uint8_t>((ed::mmStepSet(_pattern.amp[_t], at(n)) ? 1 : 0) | (ed::mmStepSet(_pattern.filter[_t], at(n)) ? 2 : 0)
				| (ed::mmStepSet(_pattern.lfo[_t], at(n)) ? 4 : 0)));
			lock(n, L::MmNote, notes[mine]);
			if(ed::mmStepSet(_pattern.noteOff[_t], at(n)))
			{
				lock(n, L::MmNoteLength, Pattern::g_steps + 1);
				continue;
			}
			for(size_t k = 1; k <= _length; ++k)
			{
				const bool trig = ed::mmStepSet(trigs, at(n + k));
				if(!trig && !ed::mmStepSet(_pattern.noteOff[_t], at(n + k)))
					continue;
				if(!trig || !stays(at(n + k)))
					lock(n, L::MmNoteLength, k);
				break;
			}
		}
	}

	void Monomachine::playingVoicesChanged()
	{
		applyTracks();
		writePattern(m_patterns[m_pattern], playingPart(), false);
	}

	// The pattern that plays was edited: it plays on with the new steps.
	void Monomachine::playingPatternChanged()
	{
		if(chooseVoices())
			applyTracks();
		writePattern(m_patterns[m_pattern], playingPart(), false);
		if(m_playing)
			for(const auto& r : m_recorded)
				writeRecorded(r.track);
	}

	void Monomachine::selectPattern(const uint8_t _slot)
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
			m_multiTranspose = 0;
			if((m_patterns[_slot].kit & 0x7f) != m_kitSlot)
				loadKit(m_patterns[_slot].kit & 0x7f);
			playingPatternChanged();
			return;
		}
		if(_slot == m_pattern && m_queued < 0)
			return;
		m_queued = _slot;
		stage(_slot, {});
	}

	// A pattern behind the one that plays, with its kit.
	void Monomachine::stage(const uint8_t _slot, const Part& _part)
	{
		if(chooseVoices())
			playingVoicesChanged();
		const auto& p = m_patterns[_slot];
		const auto kit = static_cast<uint8_t>(p.kit & 0x7f);
		m_session->stagePattern(false);
		writePattern(p, _part, true);
		m_session->queuePattern(kit != m_kitSlot ? kit : -1);
	}

	void Monomachine::pickPatterns(const uint8_t _bank, const uint8_t* const _trigs, const size_t _count)
	{
		if(!_count)
			return;
		m_chain = {};
		const auto slot = [&](const size_t _i) { return static_cast<uint8_t>(m_bankGroup * 64 + (_bank & 3) * 16 + (_trigs[_i] & 15)); };
		if(_count > 1)
		{
			m_chain.length = std::min(_count, m_chain.patterns.size());
			for(size_t i = 0; i < m_chain.length; ++i)
				m_chain.patterns[i] = slot(i);
			m_chain.next = 1;
		}
		selectPattern(slot(0));
	}

	void Monomachine::selectTrack(const size_t _track)
	{
		if(_track >= g_tracks || _track == m_track)
			return;
		if(m_poly)
			releaseAll();
		m_track = static_cast<uint8_t>(_track);
		if(m_poly)
			applyKit();
	}

	// ---- the song ----

	// The row after m_row's last pass, through its loops and jumps; -1: the song ends.
	int Monomachine::nextRow()
	{
		int row = m_row + 1;
		for(size_t guard = 0; guard < 2 * Song::g_rows; ++guard)
		{
			if(row < 0 || static_cast<size_t>(row) >= Song::g_rows)
				return -1;
			const auto& r = m_song.rows[static_cast<size_t>(row)];
			if(r.pattern() < g_patterns)
				return row;
			const int target = r.bytes[ed::mmSongRow::g_target];
			if(r.pattern() != Song::g_loop || target == row)
				return -1;		// END, or a HALT
			if(target > row)
			{
				row = target;
				continue;
			}
			const auto repeats = r.bytes[ed::mmSongRow::g_repeats];
			auto& left = m_loops[static_cast<size_t>(row)];
			if(repeats == 0)
			{
				row = target;
				continue;
			}
			if(left < 0)
				left = repeats;
			if(left > 0)
			{
				--left;
				row = target;
			}
			else
			{
				left = -1;
				++row;
			}
		}
		return -1;
	}

	void Monomachine::cueRow(const int _row)
	{
		m_cued = _row;
		if(_row < 0)
		{
			m_session->stopAtPatternEnd(true);
			return;
		}
		stage(m_song.rows[static_cast<size_t>(_row)].pattern(), partOf(_row));
		stageRowMutes(_row);
	}

	// The next row behind the one that plays (in SONG mode the first one behind the pattern that plays); none: the song ends.
	void Monomachine::cueNext()
	{
		m_loopsBefore = m_loops;
		const int next = nextRow();
		m_ending = next < 0;
		cueRow(next);
		m_staged = next >= 0;
	}

	void Monomachine::uncue()
	{
		m_cued = -1;
		m_staged = m_ending = false;
		m_session->cancelStagedPattern();
		m_session->stopAtPatternEnd(false);
	}

	// Song mode on or off while it plays: the song begins when the pattern ends; off, the pattern plays on.
	void Monomachine::songModeWhilePlaying()
	{
		uncue();
		if(!m_songMode)
			return;
		clearLoops();
		m_row = -1;
		cueNext();
	}

	// The song that is loaded was edited: at once, also while it plays, where the rows to come follow the new song.
	void Monomachine::takeSong(const Song& _song)
	{
		if(!m_songMode || !(m_playing || m_paused))
		{
			m_song = _song;
			return;
		}
		// up to its END; what lies behind it is not played
		const auto rows = [](const Song& _s)
		{
			size_t n = 0;
			while(n < Song::g_rows && _s.rows[n].pattern() != Song::g_end)
				++n;
			return n;
		};
		const auto alike = [](const Song& _a, const size_t _i, const Song& _b, const size_t _j, const bool _target)
		{
			bool all = true;
			for(size_t t = 0; t < g_tracks; t += 6)
			{
				auto row = part(_a, t).rows[_i];
				if(!_target && row.pattern() == Song::g_loop)	// a row put in moves the targets of the loops
					row.bytes[ed::mmSongRow::g_target] = part(_b, t).rows[_j].bytes[ed::mmSongRow::g_target];
				all = all && row == part(_b, t).rows[_j];
			}
			return all;
		};
		const auto same = [&](const Song& _old, const size_t _a, const size_t _b) { return alike(_old, _a, m_song, _b, true); };
		const SongEdit edit(rows(m_song), rows(_song), [&](const size_t _a, const size_t _b) { return alike(m_song, _a, _song, _b, false); });
		const auto old = m_song;
		m_song = _song;
		edit.move(m_loops);
		edit.move(m_loopsBefore);
		if(m_row >= 0)
		{
			const int row = m_row;
			m_row = edit.place(row);
			if(m_row == row && static_cast<size_t>(row) < rows(m_song))
				m_rowRepeats += m_song.rows[static_cast<size_t>(row)].bytes[ed::mmSongRow::g_repeats] - old.rows[static_cast<size_t>(row)].bytes[ed::mmSongRow::g_repeats];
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
	void Monomachine::startRow(const int _row)
	{
		m_row = _row;
		m_cued = -1;
		m_session->cancelStagedPattern();
		m_pattern = m_song.rows[static_cast<size_t>(_row)].pattern();
		if((m_patterns[m_pattern].kit & 0x7f) != m_kitSlot)
			loadKit(m_patterns[m_pattern].kit & 0x7f);
		if(chooseVoices())
			applyTracks();
		writePattern(m_patterns[m_pattern], partOf(_row), false);
		rowBegins();
	}

	uint32_t Monomachine::rowMutes(const int _row) const
	{
		const auto& r = m_song.rows[static_cast<size_t>(_row)];
		uint32_t mutes = (r.bytes[ed::mmSongRow::g_mutes] & 0x3fu) | ((r.bytes[ed::mmSongRow::g_midiMutes] & 0x3fu) << 6);
		for(size_t t = 6; t < g_tracks; ++t)
			if((part(m_song, t).rows[static_cast<size_t>(_row)].bytes[ed::mmSongRow::g_mutes] >> (t % 6)) & 1)
				mutes |= muteBit(t);
		return mutes;
	}

	void Monomachine::rowBegins()
	{
		const auto& r = m_song.rows[static_cast<size_t>(m_row)];
		m_rowRepeats = r.bytes[ed::mmSongRow::g_repeats];
		m_part = partOf(m_row);
		m_mutes = rowMutes(m_row);
		applyMutes();
		if(r.tempo() != Song::g_keepTempo)
			setTempo(ClockFollower::clamped(r.tempo() * 24.0));
	}

	// The staged pattern began to play.
	void Monomachine::switched()
	{
		m_rowPasses = m_session->patternPasses();
		if(m_songMode && m_cued >= 0)
		{
			if(m_row < 0)
				m_songSteps = -1;
			m_row = m_cued;
			m_cued = -1;
			m_pattern = m_song.rows[static_cast<size_t>(m_row)].pattern();
			rowBegins();
		}
		else if(m_queued >= 0)
		{
			m_pattern = static_cast<uint8_t>(m_queued);
			m_queued = -1;
		}
		if(chooseVoices())
			playingVoicesChanged();
		m_clock.restart();	// another speed counts other clocks
	}

	void Monomachine::afterBlock()
	{
		if(!m_playing)
			return;
		m_stepValues.set();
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
		if(const auto steps = m_session->sequencer().stepCounter(); steps != m_steps)
		{
			m_steps = steps;
			++m_songSteps;
			midiStep(playingStep());
			recordStep(steps - 1);
		}
		recordPassed();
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
			selectPattern(m_chain.patterns[m_chain.next]);
			m_chain.next = (m_chain.next + 1) % m_chain.length;
			m_staged = m_session->sequencer().patternQueued();
		}
	}

	// ---- the MIDI tracks ----

	void Monomachine::midiRelease(const size_t _t)
	{
		auto& v = m_midi[_t];
		for(size_t i = 0; i < v.count; ++i)
			send({static_cast<uint8_t>(0x80 | v.channel), v.notes[i], 0});
		v.count = 0;
	}

	void Monomachine::midiStop(const size_t _t)
	{
		midiRelease(_t);
		m_midi[_t].arpCount = 0;
	}

	Arp::Settings Monomachine::midiArpOf(const size_t _t) const
	{
		const auto& a = m_patterns[m_pattern].midiArp;
		return Arp::Settings::of(a.mode[_t], a.playOjmp[_t], a.range[_t], a.speed[_t], 0, a.length[_t], a.steps[_t]);
	}

	// A note of the track after the transposes, -1 out of range.
	int Monomachine::midiNote(const size_t _t, const int _note) const
	{
		const auto& p = m_patterns[m_pattern];
		return fna::mmTransposedNote(_note, p.patternTranspose + p.midiTranspose.track[_t] + m_part.transpose + m_part.midiTracks[_t] + m_multiTranspose,
			p.midiTranspose.scale[_t], p.midiTranspose.key[_t]);
	}

	void Monomachine::midiAdvance(const size_t _frames)
	{
		const auto frames = static_cast<double>(_frames);
		for(size_t t = 0; t < g_midiTracks; ++t)
		{
			auto& v = m_midi[t];
			if((v.count || v.arpCount) && v.left >= 0 && (v.left -= frames) <= 0)
				midiStop(t);
			midiArp(t, frames);
		}
	}

	void Monomachine::midiArp(const size_t _t, const double _frames)
	{
		auto& v = m_midi[_t];
		if(!v.arpCount)
			return;
		const auto arp = midiArpOf(_t);
		if(!arp.mode)
		{
			midiStop(_t);
			return;
		}
		for(v.arpLeft -= _frames; v.arpLeft <= 0; v.arpLeft += Arp::period(arp) * tickFrames())
		{
			const int base = v.arp.next(arp, v.arpNotes, v.arpCount);
			if(base < 0)
				continue;
			midiRelease(_t);
			if(const int note = midiNote(_t, base); note >= 0)
			{
				v.notes[v.count++] = static_cast<uint8_t>(note);
				send({static_cast<uint8_t>(0x90 | v.channel), static_cast<uint8_t>(note), v.velocity});
			}
		}
	}

	void Monomachine::midiLfos()
	{
		auto& l = *m_midiLfos;
		if(!m_playing)
		{
			m_midiPasses = m_frame / 32;
			return;
		}
		const auto tempo = fna::mmcpu::clampTempo(fna::mmcpu::tempoWord(bpm()));
		for(; m_midiPasses < m_frame / 32; ++m_midiPasses, ++l.pass)
		{
			for(size_t t = 0; t < g_midiTracks; ++t)
			{
				for(auto& o : l.lfo[t])
				{
					if((l.pass & 1) == 0)
						o.evenPass(tempo);
					if((l.pass & 7) == 0)
						o.clock(tempo, fna::mmcpu::tickBlocks, l.trig[t]);
				}
				if((l.pass & 7) == 0)
					l.trig[t] = false;
				if((l.pass & 15) == 0)
					midiValues(t);		// every 512 frames
			}
		}
	}

	// Sends what changed of the bend and the four CCs: the page of the last trig, moved by the LFOs.
	void Monomachine::midiValues(const size_t _t)
	{
		auto& v = m_midi[_t];
		if(v.channel > 15 || ((heardMutes(m_mutes) >> (6 + _t)) & 1) || v.sent[0] == 0xff)
			return;			// no trig yet
		const auto page = moved(_t, v.page);
		if(v.sent[0] != page[g_midiBend])
			send({static_cast<uint8_t>(0xe0 | v.channel), 0, page[g_midiBend]});
		v.sent[0] = page[g_midiBend];
		for(size_t c = 0; c < 4; ++c)
		{
			const auto value = page[g_midiCc + c];
			if(v.sent[2 + c] == value)
				continue;
			v.sent[2 + c] = value;
			const auto cc = global().midiSeqCcs[_t][c];
			if(cc <= 127)
				send({static_cast<uint8_t>(0xb0 | v.channel), cc, value});
			else
				send({static_cast<uint8_t>(0xd0 | v.channel), value});	// AFT
		}
	}

	// A MIDI page with what the LFOs add to it now.
	std::array<uint8_t, 8> Monomachine::moved(const size_t _t, std::array<uint8_t, 8> _page)
	{
		for(size_t i = 0; i < 3; ++i)
		{
			auto& o = m_midiLfos->lfo[_t][i];
			const auto& knobs = m_kit.tracks[_t].pages[g_lfoPage + i];
			std::array<uint8_t, 8> f{};
			for(size_t k = 0; k < f.size(); ++k)
				f[k] = lfoValue(k, knobs[k] & 127);
			o.p = {f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]};
			if(o.p.page != fna::mmlfo::Midi || !o.p.depth)
				continue;
			auto& to = _page[o.p.dest & 7];
			to = static_cast<uint8_t>(std::clamp(to + (o.amount() >> 16), 0, 127));
		}
		return _page;
	}

	void Monomachine::midiStep(const size_t _step)
	{
		const auto& p = m_patterns[m_pattern];
		const auto params = ed::mmLockParams(p);
		for(uint8_t t = 0; t < g_midiTracks; ++t)
		{
			if(ed::mmStepSet(p.midiNoteOff[t], _step))
				midiStop(t);
			const auto channel = global().midiSeqChannels[t];
			if(!ed::mmStepSet(p.midiTrig[t], _step) || ((heardMutes(m_mutes) >> (6 + t)) & 1) || channel > 15)
				continue;
			midiStop(t);
			auto& v = m_midi[t];
			v.page = m_kit.tracks[t].midi;
			bool program = false;	// a program change goes only where it is locked
			for(size_t row = 0; row < std::min(params.size(), Pattern::g_lockRows); ++row)
				if(params[row].track == t && params[row].page == g_pages && p.lockRows[row][_step] <= 127)
				{
					v.page[params[row].param] = p.lockRows[row][_step];
					program |= params[row].param == g_midiProgram;
				}
			m_midiLfos->trig[t] = true;
			v.channel = channel;
			if(v.sent[0] == 0xff)
				v.sent[0] = 0xfe;	// the first trig: everything is sent
			const auto page = moved(t, v.page);
			if(program && v.sent[1] != page[g_midiProgram])
			{
				send({static_cast<uint8_t>(0xc0 | channel), page[g_midiProgram]});
				v.sent[1] = page[g_midiProgram];
			}
			midiValues(t);
			if(!ed::mmStepSet(p.midiNote[t], _step))
				continue;
			v.velocity = std::max<uint8_t>(page[g_midiVel], 1);
			const auto arp = midiArpOf(t);
			for(size_t i = 0; i < std::min<size_t>(p.midiNoteCount, Pattern::g_midiNoteCapacity) && v.count < v.notes.size() && v.arpCount < v.arpNotes.size(); ++i)
			{
				const auto e = ed::mmNoteEntry(p.midiNotes[i]);
				if(e.track != t || e.step != _step)
					continue;
				if(arp.mode)
				{
					v.arpNotes[v.arpCount++] = e.note;
					continue;
				}
				const int note = midiNote(t, e.note);
				if(note < 0)
					continue;
				v.notes[v.count++] = static_cast<uint8_t>(note);
				send({static_cast<uint8_t>(0x90 | channel), static_cast<uint8_t>(note), v.velocity});
			}
			const double stepFrames = tickFrames() * fna::Sequencer::ticksPerStep(std::min<uint32_t>(p.multiplier, 3));
			v.left = page[g_midiLen] == g_midiHold ? -1 : std::max(1.0, page[g_midiLen] / g_midiLenStep * stepFrames);
			v.arp.restart();
			v.arpLeft = 0;
			midiArp(t, 0);		// its first note now
		}
	}

	// ---- transport ----

	void Monomachine::setTempo(const uint16_t _tempo)
	{
		m_tempo = std::clamp(_tempo, ClockFollower::g_minTempo, ClockFollower::g_maxTempo);
		m_session->setTransport(m_playing, bpm());
	}

	void Monomachine::start()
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
	void Monomachine::begin(const size_t _step)
	{
		if(m_playing)
			m_session->setTransport(false, bpm());
		m_armed = false;
		m_ending = false;
		m_staged = false;
		m_session->stopAtPatternEnd(false);
		if(!m_songMode)
		{
			m_part = {};
			playingPatternChanged();
		}
		else if(m_position < 0)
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
			m_songSteps = -1;
		}
		m_playing = true;
		m_paused = false;
		if(_step)
			m_session->setTransportAt(bpm(), static_cast<double>(_step));
		else
			m_session->setTransport(true, bpm());
		for(auto& v : m_midi)
			v.sent.fill(0xff);
		m_steps = ~uint64_t{0};
		m_recorded.clear();
		m_kitLoads = m_session->engine().kitLoadCount();
		m_rowPasses = m_session->patternPasses();
		m_clock.restart();
		m_position = -1;
		m_clockOut = 0;
		if(global().transportOut)
			send({0xfa});
	}

	void Monomachine::pause()
	{
		if(m_recording == Recording::Live)
			m_recording = Recording::Off;
		m_armed = false;
		if(!m_playing)
			return;
		m_session->setTransport(false, bpm());
		m_playing = false;
		m_paused = true;
		for(size_t t = 0; t < g_midiTracks; ++t)
			midiStop(t);	// its arpeggio as well
		releaseAll();	// a sound that holds until its note ends would hold until the next PLAY
		if(global().transportOut)
			send({0xfc});
	}

	void Monomachine::resume()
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
			if(global().transportOut)
				send({0xfb});
			return;
		}
		if(!m_songMode)
		{
			begin(static_cast<size_t>(m_position) % std::max<size_t>(1, m_patterns[m_pattern].length));
			return;
		}
		// the steps of the rows, each row's times its plays
		int left = m_position;
		clearLoops();
		m_row = -1;
		int row = nextRow(), last = row, plays = 0;
		for(size_t guard = 0; row >= 0 && guard < 4096; ++guard)
		{
			const int steps = static_cast<int>(partOf(row).length);
			const int whole = steps * (m_song.rows[static_cast<size_t>(row)].bytes[ed::mmSongRow::g_repeats] + 1);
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
		if(!follows())	// on its own clock the machine starts the row
			left = plays = 0;
		m_songSteps = m_position - 1;
		startRow(row);
		begin(static_cast<size_t>(left));
		m_rowRepeats -= plays;
	}

	void Monomachine::play()
	{
		const bool live = recordsLive();
		if(m_recording != Recording::Grid)
			m_recording = Recording::Off;
		if(live)
			return;		// it plays on
		if(m_playing)
			pause();
		else if(m_paused && m_songMode && m_row >= 0 && m_position < 0)
		{
			if(static_cast<size_t>(m_row) < Song::g_rows && m_song.rows[static_cast<size_t>(m_row)].pattern() < g_patterns)
			{
				startRow(m_row);
				m_position = 0;		// keeps the row
				begin(0);
			}
			else
				start();	// no pattern on that row (SONG was chosen in the pause): from the song's first one, if it has any
		}
		else if(m_paused && m_position < 0)
			resume();
		else
			start();
	}

	void Monomachine::stop()
	{
		if(m_playing && global().transportOut)
			send({0xfc});
		if(!m_playing && !m_paused)
			m_chain = {};
		if(m_recording == Recording::Live)
			m_recording = Recording::Off;
		m_playing = m_paused = m_armed = false;
		m_staged = m_ending = false;
		m_position = -1;
		// the chain's next pattern was behind the one that played: PLAY goes on with it
		if(m_queued >= 0 && m_chain.length)
			m_chain.next = (m_chain.next + m_chain.length - 1) % m_chain.length;
		m_queued = m_cued = -1;
		m_multiTranspose = 0;
		m_part = {};
		m_session->cancelStagedPattern();
		m_session->setTransport(false, bpm());
		for(size_t t = 0; t < g_midiTracks; ++t)
			midiStop(t);
		releaseAll();
	}

	void Monomachine::stopKey()
	{
		const bool again = !m_playing && !m_paused;
		stop();
		if(!again)
			return;
		for(size_t p = 0; p < 2 * g_places; ++p)
		{
			const size_t from = m_source[p % g_places];
			if(from == g_nobody)
				continue;
			const auto* const machine = ed::mmMachine(part(m_kit, p < g_places ? from : g_second + from).machines[from % 6]);
			if(!machine || !machine->fx)	// an effect plays what comes in, and that ends
				m_session->dropTrack(p);
		}
	}

	void Monomachine::clockTick()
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
			* fna::Sequencer::ticksPerStep(std::min<uint32_t>(m_patterns[m_pattern].multiplier, 3));
		if(const auto tempo = m_clock.hold(position, m_tempo); tempo != m_tempo)
			setTempo(tempo);
	}

	// ---- audio ----

	uint32_t Monomachine::latency() const
	{
		return m_session->songPosition().latencyHostFrames;
	}

	uint32_t Monomachine::trigDelay(const int _ahead) const
	{
		// measured on this engine: a trig is raised 9 frames after its tick, the control takes it every 16, and it is heard 56 later
		constexpr uint64_t raised = 9, grid = 16, voice = 56;
		const uint64_t at = m_session->currentFrame() + static_cast<int64_t>(_ahead);
		return static_cast<uint32_t>((at + raised) / grid * grid + voice - at) + m_session->liveLatencyHostFrames();
	}

	int Monomachine::stepAge() const
	{
		const auto p = m_session->songPosition();
		if(!p.valid || p.bpm <= 0)
			return 0;
		const double steps = p.quarters * 4.0, past = steps - std::floor(steps);
		return static_cast<int>(std::lround((past > 0.5 ? past - 1.0 : past) * g_sampleRate * 15.0 / p.bpm));
	}

	void Monomachine::render(const float* const* _in, float* const* _out, const size_t _frames)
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

	void Monomachine::renderBlock(const float* const* _in, float* const* _out, const size_t _frames)
	{
		arpAdvance(_frames);
		blendMoves(_frames);
		std::array<float, g_block> left{}, right{};
		std::array<fna::Session::TapPair, 3> taps;
		for(size_t i = 0; i < taps.size(); ++i)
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
				_out[c][i] = g_outputGain * ((main ? main[i] : 0.0f) + m_tap[c][i]);
		}
		if(m_playing && global().clockOut)
		{
			const double tick = static_cast<double>(ClockFollower::g_tickNumerator) / m_tempo;
			while(m_clockOut < static_cast<double>(_frames))
			{
				m_out.push_back({m_now + static_cast<uint32_t>(m_clockOut), {0xf8}});
				m_clockOut += tick;
			}
			m_clockOut -= static_cast<double>(_frames);
		}
		m_frame += _frames;
		midiAdvance(_frames);
		midiLfos();
		afterBlock();
	}

	// The sequencer's position is the step it starts next.
	size_t Monomachine::playingStep() const
	{
		const auto& q = m_session->sequencer();
		const auto length = m_part.length ? m_part.length : std::max<size_t>(1, m_patterns[m_pattern].length);
		const auto next = q.playheadStep(0);
		return m_part.start + (q.stepCounter() == 0 && next == 0 ? 0 : (next + length - 1) % length);
	}

	std::array<float, Monomachine::g_tracks> Monomachine::takeTrackPeaks()
	{
		std::array<float, g_engineTracks> voices{};
		std::array<float, g_tracks> peaks{};
		m_session->takeTrackPeaks(voices.data(), voices.size());
		for(size_t v = 0; v < voices.size(); ++v)
			if(const auto from = m_source[v % g_places]; from != g_nobody)
				peaks[from] = std::max(peaks[from], voices[v] * g_outputGain * fna::mix::mixToWord);
		return peaks;
	}

	Monomachine::Status Monomachine::status() const
	{
		Status s;
		s.playing = m_playing;
		s.songMode = m_songMode;
		s.mutes = m_mutes;
		s.kit = m_kitSlot;
		s.pattern = m_pattern;
		s.songRow = std::max(m_row, 0);
		s.songSteps = std::max(m_songSteps, 0);
		s.tempo = m_tempo;
		s.bankGroup = m_bankGroup;
		s.recording = static_cast<uint8_t>(m_recording);
		s.stepCursor = m_stepCursor;
		s.dumps = m_dumps;
		s.badDumps = m_badDumps;
		if(m_playing || m_paused)
			s.step = static_cast<int>(playingStep());
		return s;
	}

	// ---- the state ----

	// A document as the machine has it, in the chunk _kind, and with T7-T16 in a chunk of their own (the small letter) after it
	// when something is on them: a version from before them passes over that one and plays T1-T6.
	void Monomachine::getState(Bytes& _state) const
	{
		for(size_t i = 0; i < stateParts(); ++i)
			getStatePart(i, _state);
	}

	size_t Monomachine::stateParts() const { return 1 + m_globals.size() + m_songs.size() + m_kits.size() + m_patterns.size() + m_waves.size() + 1; }

	void Monomachine::getStatePart(size_t _part, Bytes& _state) const
	{
		const auto keep = [&_state](const char _kind, const auto& _doc, const auto _six, const auto _all)
		{
			chunk(_state, _kind, _six(_doc));
			if(ed::mmUsesLayers(_doc))
				chunk(_state, static_cast<char>(_kind - 'A' + 'a'), _all(_doc));
		};
		const auto in = [&_part](const auto& _list)
		{
			if(_part < _list.size())
				return true;
			_part -= _list.size();
			return false;
		};
		if(!_part--)
			_state.insert(_state.end(), g_stateId.begin(), g_stateId.end());
		else if(in(m_globals))
			chunk(_state, 'D', ed::encodeMmGlobal(m_globals[_part]));
		else if(in(m_songs))
		{
			if(const auto& s = m_songs[_part]; s != emptySong(s.position))
				keep('D', s, ed::encodeMmSong, ed::encodeMmSongAll);
		}
		else if(in(m_kits))
		{
			if(const auto& k = m_kits[_part]; k != blankMonoKit(k.position))
				keep('D', k, ed::encodeMmKit, ed::encodeMmKitAll);
		}
		else if(in(m_patterns))
		{
			if(const auto& p = m_patterns[_part]; p != blankMonoPattern(p.position))
				keep('D', p, ed::encodeMmPattern, ed::encodeMmPatternAll);
		}
		else if(in(m_waves))
		{
			if(const auto& w = m_waves[_part]; !w.empty())
				chunk(_state, 'W', w);
		}
		else
		{
			keep('K', m_kit, ed::encodeMmKit, ed::encodeMmKitAll);
			keep('G', m_song, ed::encodeMmSong, ed::encodeMmSongAll);
			chunk(_state, 'S', {m_global, m_pattern, m_kitSlot, m_songSlot, static_cast<uint8_t>(m_songMode ? 1 : 0), m_track, static_cast<uint8_t>(m_mutes & 0xff),
				static_cast<uint8_t>((m_mutes >> 8) & 0xff), static_cast<uint8_t>(m_tempo & 0xff), static_cast<uint8_t>(m_tempo >> 8), static_cast<uint8_t>(m_poly ? 1 : 0),
				m_midiSeq, m_bankGroup, static_cast<uint8_t>(m_mutes >> 16)});
			if(m_solo)
				chunk(_state, 'O', {static_cast<uint8_t>(m_solo & 0xff), static_cast<uint8_t>((m_solo >> 8) & 0xff), static_cast<uint8_t>((m_solo >> 16) & 0xff)});
		}
	}

	bool Monomachine::stateWhole(const uint8_t* const _data, const size_t _size)
	{
		const auto parts = readState(g_stateId, _data, _size);
		return parts && stateEnds(*parts, 13) && std::all_of(parts->begin(), parts->end(), [](const StatePart& _p)
		{
			switch(stateDumpWhole(_p) ? _p.kind : 0)
			{
			case 0: return false;
			case 'D': return ed::decodeMmKitAll(_p.data) || ed::decodeMmPatternAll(_p.data) || ed::decodeMmSongAll(_p.data) || ed::decodeMmGlobal(_p.data);
			case 'W': return ed::decodeMmWave(_p.data).has_value();
			// with the further tracks or second sounds: a message of our own around the dumps
			case 'd': return ed::decodeMmKitAll(_p.data) || ed::decodeMmPatternAll(_p.data) || ed::decodeMmSongAll(_p.data);
			case 'K': case 'k': return ed::decodeMmKitAll(_p.data).has_value();
			case 'G': case 'g': return ed::decodeMmSongAll(_p.data).has_value();
			default: return true;
			}
		});
	}

	bool Monomachine::setState(const uint8_t* const _data, const size_t _size)
	{
		const auto read = readState(g_stateId, _data, _size);
		if(!read)
			return false;	// the block is whole before anything changes
		const auto& parts = *read;

		stop();
		for(uint8_t i = 0; i < g_patterns; ++i)
		{
			m_patterns[i] = blankMonoPattern(i);
			m_kits[i] = blankMonoKit(i);
		}
		for(uint8_t i = 0; i < Song::g_slots; ++i)
			m_songs[i] = emptySong(i);
		m_song = m_songs[0];
		m_chain = {};
		m_solo = 0;
		eraseWave(-1);
		std::optional<Kit> working;
		Bytes selection;
		for(const auto& p : parts)
		{
			switch(p.kind)
			{
			case 'D': case 'd':
				if(p.data.size() >= 8)
					onDump(p.data);
				break;
			case 'K': case 'k':
				if(auto k = ed::decodeMmKitAll(p.data))	// one that is damaged leaves the six tracks read before it
					working = std::move(k);
				break;
			case 'G': case 'g':
				if(const auto s = ed::decodeMmSongAll(p.data))
					m_song = *s;
				break;
			case 'S': selection = p.data; break;
			case 'W': onWave(p.data); break;
			case 'O':
				if(p.data.size() >= 3)
					m_solo = p.data[0] | (uint32_t{p.data[1]} << 8) | (uint32_t{p.data[2]} << 16);
				break;
			default: break;		// a later version's
			}
		}
		m_dumps = m_badDumps = 0;
		if(selection.size() >= 13)
		{
			m_global = selection[0] % Global::g_slots;
			m_pattern = selection[1] & 0x7f;
			m_kitSlot = selection[2] & 0x7f;
			m_songSlot = selection[3] % Song::g_slots;
			m_songMode = selection[4] != 0;
			m_track = selection[5] % g_tracks;
			m_mutes = selection[6] | (uint32_t{selection[7]} << 8);
			if(selection.size() > 13)
				m_mutes |= uint32_t{selection[13]} << 16;	// T7-T16
			m_tempo = std::clamp(static_cast<uint16_t>(selection[8] | (selection[9] << 8)), ClockFollower::g_minTempo, ClockFollower::g_maxTempo);
			m_poly = selection[10] != 0;
			m_midiSeq = selection[11] & 1;
			m_bankGroup = selection[12] & 1;
		}
		m_soloing = m_solo != 0;
		m_row = 0;
		loadKit(m_kitSlot);
		if(working)
		{
			m_kit = *working;
			m_kit.position = m_kitSlot;
			ed::mmSyncLayers(m_kit);
			applyKit();
			kitChanged();
		}
		applyTune();
		playingPatternChanged();
		setTempo(m_tempo);
		settle();
		return true;
	}
}
