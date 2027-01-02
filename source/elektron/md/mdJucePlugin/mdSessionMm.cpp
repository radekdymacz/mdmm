#include "mdDeskSession.h"
#include "mdOriginalSounds.h"
#include "mdFactoryReset.h"
#include "mdSessions.h"

#include "mdController.h"
#include "mdDeskHost.h"
#include "mdPluginProcessor.h"
#include "mmStudioLink.h"

#include "mmDesk/mmDesk.h"
#include "mmDesk/mmDeskWirePort.h"

#include "deskWire/mmWire.h"

#include "mdLib/mdautomation.h"

#include "elektronData/mmJson.h"
#include "elektronData/mmKit.h"
#include "elektronData/mmLayers.h"
#include "elektronData/mmValidate.h"

#include <deque>
#include <optional>

namespace mdJucePlugin
{
	namespace
	{
		double nowMs() { return sessionNowMs(); }

		// How often the emulator engine asks the device whether the firmware runs (B-036: as the Machinedrum's, the
		// probe takes the plug-in's device lock, which the audio thread holds for a whole block) and for the working kit.
		constexpr double g_probeMs = 96;
		constexpr double g_memoryMs = 32;
	}

	// A Monomachine engine also plays the on-screen keyboard's MULTI TRIG / MULTI MAP keys and the joystick (channel
	// messages); the keyboard's notes are the desk's noteOn (the port's sendNote).
	class MmEngine : public Engine<mmDesk::Desk>
	{
	public:
		virtual bool sendMidi(uint8_t _status, uint8_t _data1, uint8_t _data2) = 0;
		virtual bool sendOwn(const std::vector<uint8_t>&) { return false; }	// a message only our own engine takes
	};

	// The emulated MM OS 1.32B (MmStudioLink): SysEx into the device, kit values through the parameter
	// layer, NRPN, panel keys timed in machine time, and the device's facts: telemetry, the working
	// kit from memory, the probe and, while it starts, its own LCD. What the device says is queued and
	// handed to the desk in step().
	class MmEmuEngine final : public MmEngine
	{
	public:
		explicit MmEmuEngine(DeskSession& _session)
			: m_link(_session.processor(), dynamic_cast<Controller&>(_session.processor().getController()))
		{
			m_link.onSysex = [this](const std::vector<uint8_t>& _m) { m_in.push_back(_m); };
		}

		mmDesk::DevicePort device() override
		{
			mmDesk::DevicePort p;
			p.sendSysex = [this](const std::vector<uint8_t>& _m) { m_link.sendSysex(_m); };
			p.sendParam = [this](const uint8_t _t, const uint8_t _p, const uint8_t _i, const uint8_t _v) { m_link.setParam(_t, _p, _i, _v); };
			p.paramsHeld = [this] { return m_link.paramsHeld(); };
			p.sendNrpn = [this](const uint8_t _t, const uint8_t _p, const uint8_t _v) { m_link.sendNrpn(_t, _p, _v); };
			if(directPatternEdits())
				p.editPattern = [this](const uint8_t _p, const std::vector<elektronData::PatternEdit>& _e)
				{
					return m_link.editPattern(_p, _e);
				};
			p.pressKeys = [this](const std::vector<mmDesk::Key>& _k) { return m_link.pressKeys(_k); };
			p.pressBankTrigs = [this](const uint8_t _b, const std::vector<uint8_t>& _t) { return m_link.pressBankTrigs(_b, _t); };
			p.sendNote = [this](const uint8_t _ch, const uint8_t _n, const uint8_t _v)
			{
				m_link.sendMidi(static_cast<uint8_t>((_v ? 0x90 : 0x80) | (_ch & 0x0f)), _n & 0x7f, _v & 0x7f);
			};
			p.sendMidi = [this](const std::vector<uint8_t>& _m) { m_link.sendShort(_m); };
			p.baseChannel = [this](const uint8_t _ch) { m_channel = _ch; };
			p.nowMs = [] { return nowMs(); };
			return p;
		}

		deskCore::LifeFacts::Probe probe() override { return m_link.probe(); }
		int baseChannel() const override { return m_channel; }
		bool sendMidi(const uint8_t _s, const uint8_t _d1, const uint8_t _d2) override { return m_link.sendMidi(_s, _d1, _d2); }
		bool sendOwn(const std::vector<uint8_t>& _m) override { m_link.sendSysex(_m); return true; }

		void step(mmDesk::Desk& _desk, const uint64_t _tick, const uint64_t _span) override
		{
			while(!m_in.empty())
			{
				const auto m = std::move(m_in.front());
				m_in.pop_front();
				_desk.onDeviceSysex(m);
			}
			_desk.onTelemetry(m_link.readTelemetry());
			if(due(_tick, g_probeMs, _span))
				_desk.setProbe(m_link.probe());
			m_lcd.step(_desk, _tick, _span, [this](std::vector<uint8_t>& _bits) { return m_link.readLcd(_bits); });
			std::vector<uint8_t> region;
			if(due(_tick, g_memoryMs, _span) && m_link.readWorkingKit(region))
				_desk.onWorkingKit(region);
			// The working kit from memory follows host automation by itself.
			m_link.drainParameterChanges([](uint8_t, uint8_t, uint8_t, uint8_t) {});
		}

	private:
		MmStudioLink m_link;
		std::deque<std::vector<uint8_t>> m_in;
		LcdFeed m_lcd;
		uint8_t m_channel = 0;	// the machine's base channel (the adapter's fact, baseChannel)
	};

	// A real Monomachine on the plug-in's MIDI in and out at DIN speed (deskWire): SysEx, CCs and NRPN
	// out on the machine's base channel (a fact the adapter gives), PLAY/STOP as MIDI Start/Stop. The
	// plug-in's MIDI is the wire's while this engine lives. No panel, so dumps need the machine parked
	// on SYSEX RECV by the user (the capabilities say so).
	class MmWireEngine final : public MmEngine
	{
	public:
		explicit MmWireEngine(DeskSession& _session) : m_wire(_session.processor()) {}

		mmDesk::DevicePort device() override
		{
			return mmDesk::wirePort(m_wire.wire(), m_channel, [] { return nowMs(); });
		}

		deskCore::LifeFacts::Probe probe() override { return deskCore::LifeFacts::Probe::Running; }
		bool wireBusy() override { return !m_wire.wire().idle(nowMs()); }
		int baseChannel() const override { return m_channel; }
		bool sendMidi(const uint8_t _s, const uint8_t _d1, const uint8_t _d2) override
		{
			m_wire.wire().send(deskWire::channelMessage(_s, _d1, _d2));
			return true;
		}

		void step(mmDesk::Desk& _desk, uint64_t, uint64_t) override
		{
			m_wire.wire().pump(nowMs(), [this, &_desk](const std::vector<uint8_t>& _m) { _desk.onWire(m_channel, _m); });
		}

	private:
		PluginWire m_wire;
		uint8_t m_channel = 0;
	};

	// The Monomachine Editor's session: the engine map, the learnable parameters, its page, the page's
	// MIDI and the app modulators kept with the project.
	class MmSession final : public SessionOf<mmDesk::Desk, MmEngine>
	{
	public:
		explicit MmSession(AudioPluginAudioProcessor& _processor)
			: SessionOf<mmDesk::Desk, MmEngine>(_processor, engines(), learnModel(), page(), deskCore::setupToJson({}, mmDesk::g_mmSetupSpec))
		{
			(void)followMachine();
		}

	private:
		static std::vector<Record> engines()
		{
			return {
				{mmDesk::emulatorProfile(), [](DeskSession& _s) { return std::make_unique<MmEmuEngine>(_s); }, romAvailability},
				{mmDesk::nativeProfile(), [](DeskSession& _s) { return std::make_unique<MmEmuEngine>(_s); }, {}, OriginalSounds::menuLabel()},
				{mmDesk::wireProfile(), [](DeskSession& _s) { return std::make_unique<MmWireEngine>(_s); }, midiOutAvailability}};
		}

		static PageSpec page()
		{
			return {"mmStudio.html", "gearmulator-mmStudio.log", "GEARMULATOR_MMSTUDIO_SELFTEST", {"1", "mmcpu", "p4", "p6", "p7", "journey", "demo"}, 1440};
		}

		// A synth track's DATA page values and level: the parameters that have a plug-in parameter.
		static MidiLearnCommands::Model learnModel()
		{
			MidiLearnCommands::Model m;
			m.pages = true;
			m.tracks = 6;
			m.limits = mmDesk::g_mmSetupSpec.learn;
			m.span = 6;		// the Monomachine's CCs: six channels from the base channel, one a track
			m.globals = mmDesk::Desk::learnGlobals();	// B-169: the tempo, the master tune, the multi envelope, the pattern's swing
			m.refusal = "learn: a synth track's DATA page value or level (MIDI page values are NRPN, not learnable)";
			constexpr uint8_t dataPages = 7, levelPage = 7;
			for(uint8_t pg = 0; pg < dataPages; ++pg)
				for(uint8_t i = 0; i < 8; ++i)
					if(const std::string name = MmStudioLink::parameterName(pg, i); !name.empty())
						m.params.push_back({{-1, pg, i}, name});
			m.params.push_back({{-1, levelPage, 0}, MmStudioLink::parameterName(levelPage, 0)});
			return m;
		}

		// {"op":"midi","b":[status, data1, data2]}: the page's keyboard and joystick, to the engine. The
		// table checked b is three integers 0..0xef; which is the status and which are data is here.
		void onMidi(const Value& _message) override
		{
			const auto& b = _message.find("b")->asArray();
			const auto v = [&](const size_t _i) { return static_cast<int>(b[_i].asNumber()); };
			auto& engine = currentEngine();
			const auto status = static_cast<uint8_t>(v(0)), d1 = static_cast<uint8_t>(v(1)), d2 = static_cast<uint8_t>(v(2));
			const auto* const t = _message.find("t");
			const bool ok = v(0) >= 0x80 && v(1) < 0x80 && v(2) < 0x80 && (t
				? engine.sendOwn(elektronData::mmChannelFor(static_cast<uint8_t>(t->asNumber()), status, d1, d2))
				: engine.sendMidi(status, d1, d2));
			if(!ok)
				reply(_message, false, "midi: a channel message, [status 0x80-0xef, data, data]");
		}

		// What the Monomachine's firmware drives with CC _cc on the channel _offset from its base channel (mdLib's pure map):
		// a DATA page value or the level of the track the channel belongs to
		std::optional<deskCore::LearnRef> firmwareCc(const int _offset, const int _cc) const override
		{
			namespace a = ::md::automation;
			if(_offset < 0 || _offset > 15 || _cc < 0 || _cc > 127)
				return std::nullopt;
			const auto c = a::decodeParameterChange(::md::MachineModel::Monomachine,
				{static_cast<uint8_t>(0xb0 | _offset), static_cast<uint8_t>(_cc), 0}, 0);
			if(!c)
				return std::nullopt;
			if(c->page == a::monomachine::Level)
				return deskCore::LearnRef{c->track, 7, 0};
			if(c->page < a::monomachine::Level)
				return deskCore::LearnRef{c->track, c->page, c->index};
			return std::nullopt;
		}

		const char* missingText() const override { return "No MM OS 1.32B ROM is running yet. After adding it, reopen the plug-in."; }

		// I-070 (AUTO RECEIVE): the processor captures the host's Monomachine dumps while the switch is on and the engine is
		// the emulator (HW MIDI: the host's MIDI in is the real machine's own MIDI out); what it captured goes to the SysEx
		// work, which sends it the way IMPORT SYSEX does (SYSEX RECV).
		// Reset machine… > Factory reset (doc/release/0.9.1/mm-factory-reset.md): from a second Monomachine started from
		// the user's own ROM (mdFactoryReset.h); over a cable the dumps go to the real machine on its SYSEX RECV.
		void machineReset(const Value& _message) override
		{
			const auto* how = _message.find("how");
			if(ownPlays() && how && how->isString() && how->asString() == "factory")
			{
				processor().getDeskHost()->setNativeContent({});
				reply(_message, true, "The machine starts again with its own kits and patterns.");
				return;
			}
			m_factory.request(desk(), syx(), _message, [this](const Value& _m, const bool _ok, const std::string& _n) { reply(_m, _ok, _n); },
				[this](const Value& _m) { toPage(_m); });
		}

		bool modelBusy() const override { return m_factory.preparing(); }

		void activeSync(const mmDesk::Desk::Documents& _docs, LinkSession::Facts& _f) const override
		{
			const auto st = desk().status();
			const auto* g = st.find("global");
			const auto it = _docs.globals.find(static_cast<uint8_t>(g && g->isNumber() && g->asNumber() >= 0 ? g->asNumber() : 255));
			if(it == _docs.globals.end())
				return;
			_f.slot = it->first;
			_f.sync = mmDesk::MmModel::syncIn(it->second);
		}

		void stepModel() override
		{
			(void)followMachine();
			m_factory.step(desk(), syx(), sessionNowMs(), [this](const Value& _m) { toPage(_m); });
			auto& p = processor();
			p.setHostDumpCapture(desk().autoReceive() && !record().profile.wire);
			std::vector<uint8_t> dump;
			while(p.takeHostDump(dump))
			{
				log("auto receive: a dump from MIDI in, " + std::to_string(dump.size()) + " bytes, id " + std::to_string(dump.size() > 6 ? dump[6] : 0));
				syx().fromHost(std::move(dump));
				dump = {};
			}
			if(const auto passed = p.hostDumpsPassed(); passed != m_hostPassedSeen)
			{
				log("auto receive: " + std::to_string(passed - m_hostPassedSeen) + " dump(s) went to the machine raw (the inbox was full or busy)");
				m_hostPassedSeen = passed;
			}
			stepHostTransport();
		}

		// B-210: the host's Stop (its transport, synthLib::MidiClock) or a MIDI Stop from the host's MIDI in reached the
		// firmware as MIDI Stop, a pause on the Monomachine: the desk makes it a real stop (the panel's STOP), so LOAD SONG
		// works after it. A transport Stop the host has already played past is moot (its STOP would stop the new play).
		void stepHostTransport()
		{
			auto& p = processor();
			const auto& plugin = p.getPlugin();
			const auto stops = plugin.hostTransportStops(), midiStops = p.hostMidiStops();
			const bool plays = plugin.hostTransportPlaying();
			if(!m_stopsSeen)
			{
				m_stopsSeen = stops;
				m_midiStopsSeen = midiStops;
				m_hostPlays = plays;
				return;
			}
			const bool transportStop = stops != *m_stopsSeen && !plays, midiStop = midiStops != m_midiStopsSeen;
			m_stopsSeen = stops;
			m_midiStopsSeen = midiStops;
			if(plays && !m_hostPlays)
				desk().onHostPlay();
			m_hostPlays = plays;
			if(transportStop || midiStop)
			{
				log(std::string("host stop: ") + (midiStop ? "MIDI Stop from the host's MIDI in" : "the host's transport")
					+ ": the panel's STOP where the machine takes MIDI transport");
				desk().onHostStop();
			}
		}

		uint32_t m_hostPassedSeen = 0;
		std::optional<uint32_t> m_stopsSeen;	// B-210
		uint32_t m_midiStopsSeen = 0;
		bool m_hostPlays = false;
		FactoryReset<mmDesk::Desk> m_factory{md::MachineModel::Monomachine, "Monomachine", "MM OS 1.32B"};
	};

	std::unique_ptr<DeskSession> makeMmSession(AudioPluginAudioProcessor& _processor)
	{
		return std::make_unique<MmSession>(_processor);
	}
}
