#include "webDesk.h"

#include "deskHost/deskHost.h"
#include "deskWire/mdWire.h"
#include "deskWire/mmWire.h"
#include "mdDesk/mdDesk.h"
#include "mdDesk/mdDeskSetup.h"
#include "mdJucePlugin/mdSyxWork.h"
#include "mmDesk/mmDesk.h"
#include "nativeMachinedrum.h"
#include "nativeSounds.h"
#include "nativeStarterSets.h"
#include "nativeWaves.h"

#include "deskCore/deskSetup.h"
#include "elektronData/mdSamples.h"
#include "elektronData/mmLayers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <utility>

namespace mdmmWeb
{
	namespace
	{
		namespace ed = elektronData;
		using Value = ed::json::Value;
		using Probe = deskCore::LifeFacts::Probe;

		constexpr double g_deskTickMs = 32;
		constexpr double g_loadMs = 1000;
		constexpr double g_levelMs = 100;
		constexpr double g_mixMs = 40;

		Value message(const char* _type)
		{
			Value m = Value::object();
			m.set("type", _type);
			return m;
		}

		double decibels(const float _linear)
		{
			return _linear > 0 ? std::max(-96.0, std::round(200.0 * std::log10(static_cast<double>(_linear))) / 10.0) : -96.0;
		}

		double rounded(const double _v, const double _steps) { return std::round(_v * _steps) / _steps; }

		std::string textOf(const Value& _message, const char* _key)
		{
			const auto* v = _message.find(_key);
			return v && v->isString() ? v->asString() : std::string();
		}

		bool flagOf(const Value& _message, const char* _key)
		{
			const auto* v = _message.find(_key);
			return v && v->isBool() && v->asBool();
		}

		int numberOf(const Value& _message, const char* _key)
		{
			const auto* v = _message.find(_key);
			return v && v->isNumber() ? static_cast<int>(v->asNumber()) : 0;
		}

		// the engine's words without the offer to load a ROM
		template<typename P> P noRom(P _profile)
		{
			_profile.about = _profile.about.substr(0, _profile.about.find(" With a ROM"));
			return _profile;
		}

		struct Chain
		{
			bool active;
			int next;
			std::vector<uint8_t> patterns;
			explicit Chain(const Facts& _f)
				: active(_f.chainLength > 0), next(_f.chainLength > 0 ? _f.chainNext : -1)
				, patterns(_f.chain, _f.chain + std::clamp(_f.chainLength, 0, 16)) {}
		};

		template<typename DeskT> class HostOf : public DeskHost
		{
		public:
			using Syx = mdJucePlugin::SyxWork<DeskT>;
			static constexpr bool g_mono = std::is_same_v<DeskT, mmDesk::Desk>;

			void fromPage(const std::string& _batch) override
			{
				const auto batch = ed::json::parse(_batch);
				if(!batch || !batch->isArray())
					return;
				for(const auto& m : batch->asArray())
					onPage(m);
			}

			void fromMachine(const uint8_t* _packet, const size_t _size) override
			{
				if(!_size)
					return;
				if(_packet[0] == toDesk::Midi)
				{
					// its own SysEx, and the Machinedrum's answers to a sample dump
					const auto* m = _packet + 1;
					const size_t n = _size - 1;
					if(n >= 9 && m[0] == 0xf0 && (m[4] == (g_mono ? 0x03 : 0x02) || (g_mono && ed::mmOwnKind(Bytes(m, m + n)))))
						m_desk->onDeviceSysex(Bytes(m, m + n));
					else if(!g_mono && n >= 6 && m[0] == 0xf0 && m[1] == 0x7e)
						m_desk->onDeviceSysex(Bytes(m, m + n));
					return;
				}
				if(_packet[0] == toDesk::Started)
				{
					// what it held before is not known any more: the desk reads it again
					m_desk->setProbe(Probe::Loading);
					m_running = false;
					return;
				}
				Reader r(_packet + 1, _size - 1);
				if(_packet[0] == toDesk::Facts)
				{
					m_facts = r.get<Facts>();
					for(size_t c = 0; c < 6; ++c)
					{
						m_peak[c] = std::max(m_peak[c], m_facts.peak[c]);
						m_mixPeak[c] = std::max(m_mixPeak[c], m_facts.peak[c]);
						m_mixEnergy[c] += m_facts.energy[c];
					}
					for(size_t t = 0; t < m_trackPeak.size(); ++t)
						m_trackPeak[t] = std::max(m_trackPeak[t], m_facts.trackPeak[t]);
					m_mixFrames += m_facts.meterFrames;
					m_heard = true;
				}
				else if(_packet[0] == toDesk::WorkingKit)
				{
					const auto n = r.left();
					const auto* p = r.bytes(n);
					m_kit.assign(p, p + n);
				}
				else
					onPacket(_packet[0], r);
			}

			void loadSetup(const std::string& _json) override
			{
				if(const auto setup = ed::json::parse(_json))
					m_desk->loadSetup(*setup);
			}

			void setLoad(const double _load, const double _worst) override
			{
				m_load = _load;
				m_worst = _worst;
			}

			void openFile(const std::string& _use, const int _slot, const std::string& _name, const Bytes& _data) override
			{
				if(_use == "syx")
					toPage(m_syx.open(*m_desk, _data, _name));
				else if(_use == "wave" && g_mono)
					toPage(m_syx.waves().openFile(_data, _name, _slot));
				else
					openSample(_slot, _name, _data);
			}

			void step(const double _nowMs) override
			{
				m_now = _nowMs;
				if(m_heard)
				{
					if(!std::exchange(m_running, true))
						m_desk->setProbe(Probe::Running);
					telemetry();
				}
				// A working kit from before the page's latest edit waits for the machine to have that edit: the desk gives an
				// edit a second to show in memory, and a page that is further behind than that saw its old value come back.
				if(!m_kit.empty() && !m_edited && m_facts.mark == m_mark)
					onKit(std::exchange(m_kit, {}));
				if(m_desk->pageSeen() && due(m_tickAt, g_deskTickMs))
					m_desk->tick();
				if(m_syx.due() && m_desk->lifecycle() == deskCore::Lifecycle::Ready)
				{
					m_syx.step(*m_desk, _nowMs, false, [this](const Value& _m) { toPage(_m); });
					m_desk->flush();
				}
				if(!m_desk->pageSeen())
					return;
				if(due(m_loadAt, g_loadMs))
					publishLoad();
				if(due(m_levelAt, g_levelMs))
					publishLevel();
				if(m_mixMeters && due(m_mixAt, g_mixMs))
					publishMix();
			}

			std::vector<Bytes> take() override
			{
				if(std::exchange(m_edited, false))
					send(Writer(toMachine::Mark).put(++m_mark));
				if(!m_toPage.asArray().empty())
				{
					const auto text = ed::json::write(m_toPage);
					m_toPage = Value::array();
					m_out.push_back(Writer(g_page).bytes(text.data(), text.size()).take());
				}
				return std::exchange(m_out, {});
			}

		protected:
			virtual void telemetry() = 0;
			virtual void onKit(const Bytes& _region) = 0;
			virtual void onPacket(uint8_t _kind, Reader& _r) { (void)_kind; (void)_r; }
			virtual void openSample(int _slot, const std::string& _name, const Bytes& _data) { (void)_slot; (void)_name; (void)_data; }
			virtual void exportSamples(const Value& _message) { (void)_message; }

			// the desk's edges that are the same for both
			template<typename Port> Port port(typename DeskT::DevicePort _device)
			{
				Port p;
				_device.nowMs = [this] { return m_now; };
				_device.sendSysex = [this](const Bytes& _m) { toMachineMidi(_m); };
				_device.sendMidi = [this](const Bytes& _m) { toMachineMidi(_m); };
				_device.baseChannel = [this](const uint8_t _ch) { m_channel = _ch; };
				_device.sendNote = [this](const uint8_t _ch, const uint8_t _n, const uint8_t _v)
				{
					toMachineMidi({static_cast<uint8_t>((_v ? 0x90 : 0x80) | (_ch & 15)), static_cast<uint8_t>(_n & 127), static_cast<uint8_t>(_v & 127)});
				};
				p.device = std::move(_device);
				p.toPage = [this](const Value& _m) { toPage(_m); };
				p.saveSetup = [this](const Value& _setup)
				{
					Value m = Value::object();
					m.set("do", "setup");
					m.set("setup", _setup);
					toScript(m);
				};
				p.ready = [this]
				{
					// MIDI Learn is the plug-in's parameter layer: not here yet
					Value l = message("learn"), d = Value::object();
					d.set("enabled", false);
					d.set("mappings", Value::array());
					d.set("learning", Value());
					l.set("doc", d);
					toPage(l);
					publishMemory();
				};
				return p;
			}

			void start(std::unique_ptr<DeskT> _desk, const std::string& _engine, const std::string& _label)
			{
				m_desk = std::move(_desk);
				m_desk->setSysexTap([this](const Bytes& _m) { m_syx.onMachineSysex(_m); });
				m_desk->setEngines({{_engine, _label, true, {}}});
				m_desk->setProbe(Probe::Loading);
			}

			void toMachineMidi(const Bytes& _m)
			{
				if(_m.empty())
					return;
				send(Writer(toMachine::Midi).bytes(_m.data(), _m.size()));
				// a dump on its way holds the edits by itself (deskCore::fromImage); a value of T7-T16 is a message of our own
				const auto own = ed::mmOwnKind(_m);
				m_edited |= _m[0] != 0xf0 || (own && *own != ed::MmOwn::Document && *own != ed::MmOwn::Request && *own != ed::MmOwn::Solo);
			}
			void toMachineMidi(const std::optional<Bytes>& _m)
			{
				if(_m)
					toMachineMidi(*_m);
			}
			bool send(Writer _w)
			{
				auto packet = _w.take();
				packet.insert(packet.begin(), g_machine);
				m_out.push_back(std::move(packet));
				return true;
			}
			// a key of the machine: while a count-in runs it waits in the machine for its end (webWire.h, Later)
			bool sendKey(Writer _w)
			{
				if(m_facts.frames >= m_countUntil)
					return send(std::move(_w));
				const auto packet = _w.take();
				return send(Writer(toMachine::Later).bytes(packet.data(), packet.size()));
			}
			virtual void stopMachine() = 0;
			void toPage(const Value& _m) { m_toPage.push(_m); }
			void toScript(const Value& _m)
			{
				const auto text = ed::json::write(_m);
				m_out.push_back(Writer(g_script).bytes(text.data(), text.size()).take());
			}
			void saveFile(const std::string& _name, const Bytes& _data) { m_out.push_back(Writer(g_file).text(_name).bytes(_data.data(), _data.size()).take()); }
			void reply(const Value& _message, const bool _ok, const std::string& _note)
			{
				toPage(deskCore::resultMessage(_message, _ok ? std::vector<std::string>{} : std::vector<std::string>{_note}, _note));
			}

			std::unique_ptr<DeskT> m_desk;
			Facts m_facts;
			uint8_t m_channel = 0;		// the machine's base channel
			double m_countUntil = 0;	// machine frames: a count-in is over by then
			double m_now = 0;

		private:
			using Action = deskHost::Action;

			bool due(double& _at, const double _periodMs) const
			{
				if(m_now - _at < _periodMs)
					return false;
				_at = m_now;
				return true;
			}

			void onPage(const Value& _message)
			{
				const auto op = deskCore::opOf(_message);
				if(op == "ready")
					m_mixMeters = false;
				if(m_desk->onPageMessage(_message))
					return;
				const auto* row = deskHost::commands().find(op);
				if(!row)
				{
					reply(_message, false, "unknown command " + op);
					return;
				}
				if(const auto errors = deskHost::Table::check(*row, _message); !errors.empty())
				{
					reply(_message, false, errors.front());
					return;
				}
				if(m_syx.handle(*m_desk, _message, [this](const Value& _m, const bool _ok, const std::string& _n) { reply(_m, _ok, _n); },
					[this](const Value& _m) { toPage(_m); }))
					return;
				act(row->handler.action, _message);
			}

			void act(const Action _action, const Value& _message)
			{
				switch(_action)
				{
				case Action::Engine:
					reply(_message, textOf(_message, "kind") == "own", textOf(_message, "kind") == "own" ? "" : "Editing a real machine over MIDI needs the desktop editor.");
					break;
				case Action::RecheckFirmware:
				case Action::RevealRomFolder:
				case Action::ChooseRom:
				case Action::RomInfo:
				case Action::RemoveRom:
				case Action::UseRom:
				case Action::DropRom:
					reply(_message, false, "The browser version plays our own engine. A ROM runs in the desktop editor.");
					break;
				case Action::PlusDrive:
				case Action::PlusDriveFile:
				case Action::PanelScreen:
				case Action::PanelKey:
					reply(_message, false, "The +Drive is the ROM machine's: it needs the desktop editor.");
					break;
				case Action::Midi: channelMessage(_message); break;
				case Action::ChooseSyx: choose(_message, "syx", 0, ".syx,.mid"); break;
				case Action::ChooseSample: choose(_message, "sample", numberOf(_message, "slot"), ".wav,.aif,.aiff"); break;
				case Action::ChooseWave: choose(_message, "wave", numberOf(_message, "wave"), ".syx,.wav,.aif,.aiff"); break;
				case Action::SyxExport:
					reply(_message, true, "");
					exportSyx(_message);
					break;
				case Action::SampleExport:
					reply(_message, true, "");
					exportSamples(_message);
					break;
				case Action::MachineReset:	// empty is SyxWork's; this is "factory": our machine's own start
				case Action::MemoryFactory:
					send(Writer(toMachine::SetState));
					reply(_message, true, "The machine starts again with its own kits and patterns.");
					break;
				case Action::MemoryKeep:
				{
					m_keep = flagOf(_message, "on");
					Value m = Value::object();
					m.set("do", "keep");
					m.set("on", m_keep);
					toScript(m);
					reply(_message, true, "");
					publishMemory();
					break;
				}
				case Action::Extras:
				{
					const bool on = flagOf(_message, "on");
					m_desk->setExtras(on);
					send(Writer(toMachine::Extras).put<uint8_t>(on));
					Value m = Value::object();
					m.set("do", "extras");
					m.set("on", on);
					toScript(m);
					reply(_message, true, "");
					break;
				}
				case Action::Click:
				{
					if(_message.find("on"))
						send(Writer(toMachine::Click).put<uint8_t>(flagOf(_message, "on")).put(static_cast<uint8_t>(std::max(1, numberOf(_message, "ticks")))));
					if(_message.find("count"))
					{
						const auto beats = numberOf(_message, "count");
						const auto* bpm = _message.find("bpm");
						const auto frames = static_cast<uint32_t>(44100.0 * 60.0 / (bpm ? bpm->asNumber() : 120.0) + 0.5);
						send(Writer(toMachine::CountIn).put(static_cast<uint8_t>(beats)).put<uint8_t>(!_message.find("heard") || flagOf(_message, "heard")).put(frames));
						// half a second more: a packet that waits for a count-in that is over goes in at once
						m_countUntil = beats ? m_facts.frames + static_cast<double>(frames) * beats + 22050 : 0;
						if(!beats)
							stopMachine();	// what waited went in: nothing starts
					}
					reply(_message, true, "");
					break;
				}
				case Action::OutputGain:
				{
					m_gainDb = _message.find("db")->asNumber();
					Value m = Value::object();
					m.set("do", "gain");
					m.set("db", m_gainDb);
					toScript(m);
					reply(_message, true, "");
					break;
				}
				case Action::MixMeters:
					m_mixMeters = flagOf(_message, "on");
					m_mixPeak = m_mixEnergy = {};
					m_mixFrames = 0;
					reply(_message, true, "");
					break;
				case Action::KnobTurn: reply(_message, true, ""); break;
				case Action::LearnStart:
				case Action::LearnAdd:
				case Action::LearnCancel:
				case Action::LearnRemove:
				case Action::LearnInvert:
					reply(_message, false, "MIDI Learn needs the desktop editor for now.");
					break;
				default: reply(_message, false, "Not in the browser version."); break;
				}
			}

			void channelMessage(const Value& _message)
			{
				const auto& b = _message.find("b")->asArray();
				const auto v = [&](const size_t _i) { return static_cast<int>(b[_i].asNumber()); };
				if(!g_mono)
					reply(_message, false, "midi: this editor's page has no keyboard");
				else if(v(0) < 0x80 || v(1) > 0x7f || v(2) > 0x7f)
					reply(_message, false, "midi: a channel message, [status 0x80-0xef, data, data]");
				else if(const auto* const t = _message.find("t"))
					toMachineMidi(elektronData::mmChannelFor(static_cast<uint8_t>(t->asNumber()), static_cast<uint8_t>(v(0)),
						static_cast<uint8_t>(v(1)), static_cast<uint8_t>(v(2))));
				else
					toMachineMidi({static_cast<uint8_t>(v(0)), static_cast<uint8_t>(v(1)), static_cast<uint8_t>(v(2))});
			}

			void choose(const Value& _message, const char* _use, const int _slot, const char* _accept)
			{
				Value m = Value::object();
				m.set("do", "choose");
				m.set("use", _use);
				m.set("slot", _slot);
				m.set("accept", _accept);
				toScript(m);
				reply(_message, true, "");
			}

			void exportSyx(const Value& _message)
			{
				const auto r = Syx::exportRequest(_message);
				auto name = textOf(_message, "name");
				if(name.empty())
					name = g_mono ? "Monomachine" : "Machinedrum";
				if(name.size() < 4 || name.substr(name.size() - 4) != ".syx")
					name += ".syx";
				const auto write = [this, name, r, all = r.all](const Bytes& _bytes, const std::string& _words)
				{
					if(!_bytes.empty())
						saveFile(name, _bytes);
					Value m = message("syxExport");
					m.set("ok", !_bytes.empty());
					m.set("running", false);
					m.set("text", _bytes.empty() ? std::string("Nothing to write: the editor holds none of what was chosen.")
						: "Saved " + name + " (" + std::to_string(_bytes.size()) + " bytes): " + (all ? "every document the editor holds (" + _words + ")." : _words + "."));
					if(const auto left = Syx::exportLeftOut(*m_desk, r); !_bytes.empty() && !left.empty())
					{
						m.set("leftOut", left);
						m.set("text", m.find("text")->asString() + " " + left);
					}
					toPage(m);
				};
				if(!r.waves)
					write(Syx::exportBytes(*m_desk, r), Syx::exportWords(*m_desk, r));
				else if(!m_syx.exportStart(*m_desk, r, write))
				{
					Value m = message("syxExport");
					m.set("ok", false);
					m.set("text", "An import or export is running: try again when it is done.");
					toPage(m);
				}
			}

			void publishMemory()
			{
				Value m = message("machineMemory");
				m.set("keep", m_keep);
				m.set("available", true);
				m.set("saved", true);
				m.set("note", "");
				toPage(m);
			}

			void publishLoad()
			{
				const bool known = m_load >= 0;
				Value m = message("cpuLoad");
				m.set("state", known ? "running" : "waiting");
				m.set("load", known ? Value(rounded(m_load, 1000)) : Value());
				m.set("worst", known ? Value(rounded(m_worst, 1000)) : Value());
				m.set("realtime", known ? Value(1.0) : Value());
				m.set("sampleRate", 44100.0);
				m.set("blockSize", 128);
				m.set("plugin", false);
				m.set("speedUps", "unknown");
				m.set("leversOff", Value::array());
				m.set("exactEssi", false);
				Value saved = Value::object();
				saved.set("legacyEmulation", false);
				saved.set("leversOff", Value::array());
				m.set("saved", saved);
				m.set("translated", false);
				m.set("arch", "WebAssembly");
				toPage(m);
			}

			void publishLevel()
			{
				Value m = message("outputLevel");
				m.set("peakL", rounded(m_peak[0], 10000));
				m.set("peakR", rounded(m_peak[1], 10000));
				m.set("clip", *std::max_element(m_peak.begin(), m_peak.end()) > 1.0f);
				m.set("gainDb", m_gainDb <= -60 ? Value() : Value(m_gainDb));
				toPage(m);
				m_peak = {};
			}

			void publishMix()
			{
				auto pairs = Value::array();
				for(size_t p = 0; p < 6; p += 2)
				{
					auto o = Value::object(), peak = Value::array(), rms = Value::array();
					for(size_t c = p; c < p + 2; ++c)
					{
						peak.push(decibels(m_mixPeak[c]));
						rms.push(decibels(m_mixFrames ? std::sqrt(m_mixEnergy[c] / static_cast<float>(m_mixFrames)) : 0.0f));
					}
					o.set("on", true);
					o.set("clip", std::max(m_mixPeak[p], m_mixPeak[p + 1]) > 1.0f);
					o.set("peak", std::move(peak));
					o.set("rms", std::move(rms));
					pairs.push(std::move(o));
				}
				Value m = message("mixLevels");
				m.set("pairs", std::move(pairs));
				auto tracks = Value::array();
				for(const auto p : m_trackPeak)
					tracks.push(decibels(p));
				m.set("tracks", std::move(tracks));
				toPage(m);
				m_mixPeak = m_mixEnergy = {};
				m_trackPeak = {};
				m_mixFrames = 0;
			}

			Syx m_syx;
			Bytes m_kit;			// the machine's latest working kit, not shown to the desk yet
			bool m_edited = false;	// an edit went out after the last Mark
			uint32_t m_mark = 0;
			Value m_toPage = Value::array();
			std::vector<Bytes> m_out;
			bool m_heard = false;		// the machine has published its facts
			bool m_running = false;
			bool m_keep = true;
			bool m_mixMeters = false;
			double m_gainDb = 0, m_load = -1, m_worst = -1;
			double m_tickAt = -1000, m_loadAt = 0, m_levelAt = 0, m_mixAt = 0;
			std::array<float, 6> m_peak{}, m_mixPeak{}, m_mixEnergy{};
			std::array<float, 16> m_trackPeak{};
			uint64_t m_mixFrames = 0;
		};

		class MdHost final : public HostOf<mdDesk::Desk>
		{
		public:
			MdHost()
			{
				mdDesk::DevicePort d;
				d.sendKitParam = [this](const uint8_t _t, const uint8_t _i, const uint8_t _v) { toMachineMidi(deskWire::md::kitParam(m_channel, _t, _i, _v)); };
				d.sendHeldParam = d.sendKitParam;
				d.sendMute = [this](const uint8_t _t, const bool _on) { toMachineMidi(deskWire::md::mute(m_channel, _t, _on)); };
				d.pressKey = [this](const std::string& _key) { return known(_key) && sendKey(Writer(toMachine::Key).bytes(_key.data(), _key.size())); };
				d.turnKnob = [this](const uint8_t _e, const int _s)
				{
					return _e < 8 && _s && send(Writer(toMachine::Knob).put(_e).put(static_cast<int8_t>(std::clamp(_s, -127, 127))));
				};
				d.audition = [this](const ed::AuditionClip& _clip) -> uint64_t
				{
					Writer w(toMachine::Audition);
					w.put(_clip.pcm ? _clip.rate : 0);
					w.put(_clip.loop ? _clip.loop->first : uint32_t{0}).put(_clip.loop ? _clip.loop->second : uint32_t{0});
					if(_clip.pcm)
						w.bytes(_clip.pcm->data(), _clip.pcm->size() * sizeof(int16_t));
					m_auditionPlays = _clip.pcm != nullptr;
					send(std::move(w));
					return ++m_audition;	// the machine's mixer counts the same requests
				};
				d.auditionStatus = [this]
				{
					if(m_facts.auditionId < m_audition)
						return ed::AuditionStatus{m_audition, m_auditionPlays, 0};	// on its way
					return ed::AuditionStatus{m_facts.auditionId, m_facts.auditionPlaying != 0, m_facts.auditionPosition};
				};
				d.samplePlayed = [](const ed::MdSampleSlot& _slot, const std::array<uint8_t, 8>& _values)
				{
					return mdNative::Machinedrum::samplePlayed(*_slot.pcm, _slot.rate, _slot.ram ? -1 : _slot.slot, _values, _slot.loop);
				};
				const auto profile = noRom(mdDesk::nativeProfile());
				auto desk = std::make_unique<mdDesk::Desk>(port<mdDesk::Desk::Port>(std::move(d)), profile);
				desk->loadSetup(mdDesk::deskSetupToJson({}));
				start(std::move(desk), profile.id, profile.label);
			}

		private:
			void stopMachine() override { send(Writer(toMachine::Key).bytes("stop", 4)); }
			// the keys our own machine has (NativeDevice::keyCommand)
			static bool known(const std::string& _key)
			{
				const auto starts = [&](const char* _with) { return _key.rfind(_with, 0) == 0; };
				const auto held = starts("hold:") ? _key.substr(5) : starts("release:") ? _key.substr(8) : std::string();
				return _key == "play" || _key == "stop" || starts("trig") || _key == "recordPlay" || _key == "record" || _key == "page"
					|| _key == "bankGroup" || starts("chain:") || held == "exit" || held.rfind("trig", 0) == 0 || held.rfind("knob", 0) == 0;
			}

			void telemetry() override
			{
				mdDesk::Telemetry t;
				t.valid = true;
				t.step = m_facts.step;
				t.pattern = m_facts.pattern;
				t.playing = m_facts.playing;
				t.recording = m_facts.recording;
				t.knobPage = m_facts.knobPage;
				t.bootAnimation = 0;
				t.mutes = m_facts.mutes;
				t.songRow = m_facts.songRow;
				t.songRepeats = m_facts.songRepeats;
				t.bankGroup = 0;	// its BANK GROUP key counts for the chain after it only
				t.chainKnown = true;
				const Chain c(m_facts);
				t.chain.active = c.active;
				t.chain.next = c.next;
				t.chain.patterns = c.patterns;
				m_desk->onTelemetry(t);
				// a desk without a bank (a reset forgot it) gets the current one again
				if(m_bank && m_desk->pageSeen() && (m_bankNew || !m_desk->hasSamples()))
				{
					m_bankNew = false;
					m_desk->onSampleBank(*m_bank);
				}
			}

			void onPacket(const uint8_t _kind, Reader& _r) override
			{
				if(_kind == toDesk::Samples)
				{
					ed::MdSampleBank bank;
					bank.signature = _r.get<uint64_t>();
					bank.ramReadable = _r.get<bool>();
					bank.ramReason = _r.text();
					for(auto* slots : {&bank.rom, &bank.ram})
					{
						slots->resize(std::min<uint32_t>(_r.get<uint32_t>(), 64));
						for(auto& s : *slots)
						{
							s.ram = slots == &bank.ram;
							s.slot = _r.get<uint8_t>();
							const bool same = _r.get<bool>();
							s.empty = _r.get<bool>();
							s.length = _r.get<uint32_t>();
							s.rate = _r.get<uint32_t>();
							s.name = _r.text();
							const auto from = _r.get<uint32_t>(), to = _r.get<uint32_t>();
							if(from != ~uint32_t{0})
								s.loop = {from, to};
							if(same)
							{
								const auto* const had = m_bank ? slots == &bank.rom ? &m_bank->rom : &m_bank->ram : nullptr;
								const auto at = static_cast<size_t>(&s - slots->data());
								if(!had || at >= had->size())
									return;
								s.peaks = (*had)[at].peaks;
								s.pcm = (*had)[at].pcm;
								continue;
							}
							const auto peaks = _r.get<uint32_t>();
							if(const auto* p = reinterpret_cast<const int8_t*>(_r.bytes(peaks)))
								s.peaks.assign(p, p + peaks);
							const auto n = _r.get<uint32_t>();
							if(const auto* p = _r.bytes(size_t{n} * 2); p && n)
							{
								auto pcm = std::make_shared<std::vector<int16_t>>(n);
								std::memcpy(pcm->data(), p, size_t{n} * 2);
								if(s.peaks.empty())
									s.peaks = ed::mdPeaks(n, ed::g_mdSampleBins, [&](const uint32_t _i) { return static_cast<float>((*pcm)[_i]) / 32768.0f; });
								s.pcm = std::move(pcm);
							}
						}
					}
					if(_r.ok())
					{
						m_bank = std::move(bank);
						m_bankNew = true;
					}
				}
			}

			void onKit(const Bytes& _region) override { m_desk->onWorkingKitMemory(_region); }

			void openSample(const int _slot, const std::string& _name, const Bytes& _data) override
			{
				if(_slot >= 0 && _slot < 48)
					m_desk->loadSample(static_cast<uint8_t>(_slot), _name, _data);
			}

			Bytes sample(const bool _ram, const size_t _slot) const override
			{
				if(!m_bank)
					return {};
				const auto& list = _ram ? m_bank->ram : m_bank->rom;
				if(_slot >= list.size() || !list[_slot].pcm)
					return {};
				return Writer(0).put(list[_slot].rate).bytes(list[_slot].pcm->data(), list[_slot].pcm->size() * sizeof(int16_t)).take();
			}

			void exportSamples(const Value& _message) override
			{
				const auto format = textOf(_message, "format") == "syx" ? "syx" : "wav";
				std::string why;
				const auto files = m_desk->exportSamples(textOf(_message, "bank"), numberOf(_message, "slot"), flagOf(_message, "all"), format, why);
				size_t bytes = 0;
				for(const auto& f : files)
				{
					saveFile(f.name, f.data);
					bytes += f.data.size();
				}
				Value m = message("sampleExport");
				m.set("ok", !files.empty());
				m.set("count", files.size());
				m.set("bytes", bytes);
				m.set("text", files.empty() ? why : files.size() == 1 ? "Saved " + files.front().name + "." : "Saved " + std::to_string(files.size()) + " files.");
				toPage(m);
			}

			uint64_t m_audition = 0;
			bool m_auditionPlays = false;
			std::optional<ed::MdSampleBank> m_bank;
			bool m_bankNew = false;
		};

		class MmHost final : public HostOf<mmDesk::Desk>
		{
		public:
			MmHost()
			{
				mmDesk::DevicePort d;
				d.sendParam = [this](const uint8_t _t, const uint8_t _p, const uint8_t _i, const uint8_t _v) { toMachineMidi(deskWire::mm::param(m_channel, _t, _p, _i, _v)); };
				d.sendNrpn = [this](const uint8_t _t, const uint8_t _p, const uint8_t _v)
				{
					for(const auto& m : deskWire::mm::nrpn(m_channel, _t, _p, _v))
						toMachineMidi(m);
				};
				d.pressKeys = [this](const std::vector<mmDesk::Key>& _keys) { return press(_keys); };
				d.pressBankTrigs = [this](const uint8_t _bank, const std::vector<uint8_t>& _trigs)
				{
					return !_trigs.empty() && _trigs.size() <= 16 && send(Writer(toMachine::BankTrigs).put(_bank).bytes(_trigs.data(), _trigs.size()));
				};
				const auto profile = noRom(mmDesk::nativeProfile());
				start(std::make_unique<mmDesk::Desk>(port<mmDesk::Desk::Port>(std::move(d)), profile), profile.id, profile.label);
			}

		private:
			// The desk's key sequences as our own machine's keys (MmStudioLink::pressNativeKeys). Not a key it has: false.
			bool press(const std::vector<mmDesk::Key>& _keys)
			{
				using K = mmDesk::Key;
				using N = MonoKey;
				const auto one = [this](const N _key) { return send(Writer(toMachine::MonoKeys).put(_key)); };
				if(mmDesk::RecvSession::isEnterMacro(_keys))
					return one(N::OpenRecv);
				if(mmDesk::WaveRecv::isReceiveMacro(_keys))
					return one(N::OpenWaves);
				if(const auto wave = mmDesk::WaveRecv::eraseMacroWave(_keys))
					return send(Writer(toMachine::EraseWave).put(static_cast<uint8_t>(*wave + 1)));
				if(std::find(_keys.begin(), _keys.end(), K::Transpose) != _keys.end())
					return true;	// it plays the transposes from the dump
				constexpr std::array<std::pair<K, N>, 11> plain{{{K::Play, N::Play}, {K::Stop, N::Stop}, {K::BankGroup, N::BankGroup}, {K::Record, N::Record},
					{K::LiveRecord, N::RecordLive}, {K::StepRecord, N::RecordSteps}, {K::ExitDown, N::ExitDown}, {K::ExitUp, N::ExitUp}, {K::Left, N::StepLeft},
					{K::Right, N::StepRight}, {K::Enter, N::StepClear}}};
				const auto offset = [](const N _first, const K _key, const K _from)
				{
					return static_cast<N>(static_cast<int>(_first) + static_cast<int>(_key) - static_cast<int>(_from));
				};
				Writer w(toMachine::MonoKeys);
				bool mutes = false;		// the MUTE window is open
				for(const auto k : _keys)
				{
					const auto key = std::find_if(plain.begin(), plain.end(), [&](const auto& _p) { return _p.first == k; });
					if(k == K::MuteWindow)
						mutes = true;
					else if(k == K::Exit && std::exchange(mutes, false))
						continue;
					else if(k == K::Exit)
						w.put(N::CloseRecv);
					else if(key != plain.end())
						w.put(key->second);
					else if(k >= K::Track1 && k <= K::Track6)
						w.put(offset(N::Track1, k, K::Track1));
					else if(mutes && k >= K::Trig9 && k <= K::Trig14)
						w.put(offset(N::MidiMute1, k, K::Trig9));
					else
						return false;
				}
				return sendKey(std::move(w));
			}
			void stopMachine() override { send(Writer(toMachine::MonoKeys).put(MonoKey::Stop)); }

			void telemetry() override
			{
				mmDesk::Telemetry t;
				t.valid = true;
				t.machineMs = m_facts.frames * 1000.0 / 44100.0;
				t.blocks = static_cast<uint64_t>(m_facts.frames / 64) + 1;
				t.step = m_facts.step;
				t.pattern = m_facts.pattern;
				t.running = m_facts.playing;
				t.screen = m_facts.menuOpen ? mmDesk::Screen::GlobalEdit : mmDesk::Screen::Main;
				t.recvCount = m_facts.dumps;
				t.recvErrors = m_facts.badDumps;
				t.recvActive = m_facts.recvActive;
				t.tempo = m_facts.tempo;
				t.mutes = m_facts.mutes;
				t.recording = m_facts.recording;
				t.stepCursor = m_facts.stepCursor;
				t.bankGroup = m_facts.bankGroup;
				t.songRow = m_facts.songRow;
				t.songSteps = m_facts.songSteps;
				t.chainKnown = true;
				const Chain c(m_facts);
				t.chain.active = c.active;
				t.chain.next = c.next;
				t.chain.patterns = c.patterns;
				m_desk->onTelemetry(t);
			}

			void onKit(const Bytes& _region) override { m_desk->onWorkingKit(_region); }
		};
	}

	std::unique_ptr<DeskHost> DeskHost::create(const bool _mono)
	{
		mdNative::provideStarterSets();
		mdNative::provideSounds();
		mdNative::provideWaves();
		if(_mono)
			return std::make_unique<MmHost>();
		return std::make_unique<MdHost>();
	}
}
