#include "mdNativeDevice.h"

#include "mdKeyTrack.h"

#include "nativeMachinedrum.h"
#include "nativeMonomachine.h"

#include "elektronData/mdWorkingKit.h"
#include "elektronData/mmLayers.h"
#include "mdLib/mdautomation.h"

#include <algorithm>
#include <array>
#include <cstdlib>

namespace mdJucePlugin
{
	namespace
	{
		constexpr auto relaxed = std::memory_order_relaxed;

		// other numbers than md::Device's: the facts tell a device from the next one by them
		uint64_t nextId()
		{
			static std::atomic<uint64_t> next{0};
			return (uint64_t{1} << 63) | ++next;
		}

		// A working-kit region: its sequence is odd while it is written.
		template<typename Telemetry, typename Write>
		void writeWorkingKit(Telemetry& _t, const Write& _write)
		{
			const auto sequence = _t.workingKitSequence.load(relaxed);
			_t.workingKitSequence.store(sequence + 1, relaxed);
			std::atomic_thread_fence(std::memory_order_release);
			_write(_t.workingKit);
			_t.workingKitSequence.store(sequence + 2, std::memory_order_release);
		}

		// What both machines have in common: MIDI in and out, the audio, the content.
		template<typename Machine>
		class DeviceOf : public NativeDevice
		{
		public:
			DeviceOf()
			{
				m_latency = m_machine.latency();
				m_machine.getState(m_fresh);
				m_heldMidi.reserve(256);
			}

			uint8_t baseChannel() const override { return m_machine.global().baseChannel; }
			std::array<float, g_tracks> takeTrackPeaks() override { return m_machine.takeTrackPeaks(); }

			std::vector<uint8_t> content() const override
			{
				std::vector<uint8_t> state;
				m_machine.getState(state);
				if(state == m_fresh)
					state.clear();
				return state;
			}

			void setContent(const std::vector<uint8_t>& _content) override
			{
				if(_content.empty() || !m_machine.setState(_content.data(), _content.size()))
					m_machine.reset();
				++m_epoch;
				publish();
			}

			bool applyCommand(const synthLib::DeviceCommand& _command) override
			{
				if(md::DeskDevice::applyClick(m_click, _command, getSamplerate()))
				{
					if(_command.kind == static_cast<uint32_t>(md::DeskDevice::CommandKind::CountIn))
					{
						// the machine starts so much earlier that its first step sounds on the beat
						m_click.aim([this](const uint32_t _ahead) { return m_machine.trigDelay(static_cast<int>(_ahead)); });
						m_laterCount = 0;
					}
					return true;
				}
				if(_command.kind != g_keyCommand)
					return false;
				const bool plays = (_command.a >= Trig1 && _command.a < PanelKey) || _command.a == Knob;
				if(!m_click.waiting() || plays)
					return key(_command);
				if(m_laterCount == m_later.size())
					return false;
				m_later[m_laterCount++] = _command;
				return true;
			}

			bool key(const synthLib::DeviceCommand& _command)
			{
				if(_command.a == Play)
					m_machine.play();
				else if(_command.a == Stop)
					stopKey();
				else
					press(_command);
				return true;
			}

		protected:
			virtual void press(const synthLib::DeviceCommand& _command) = 0;
			virtual void stopKey() { m_machine.stop(); }
			// A message of a MIDI keyboard or the host, not of the editor: true when the machine took it another way.
			virtual bool takeKeys(const synthLib::SMidiEvent&, uint32_t) { return false; }
			// After every block (and a new content): what the editor reads without the device lock.
			virtual void publish() = 0;

			bool sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>&) override
			{
				// the block in which a count-in ends is made in two parts: what comes for it waits to know its part
				if(m_click.waiting())
					m_heldMidi.push_back(_ev);
				else
					take(_ev, _ev.offset);
				return true;
			}

			void take(const synthLib::SMidiEvent& _ev, const uint32_t _offset)
			{
				if(!_ev.sysex.empty())
					m_machine.receive(_ev.sysex.data(), _ev.sysex.size(), _offset);
				else if(_ev.a >= 0x80 && (_ev.source == synthLib::MidiEventSource::Editor || !takeKeys(_ev, _offset)))
				{
					const std::array<uint8_t, 3> m{_ev.a, _ev.b, _ev.c};
					const auto status = _ev.a & 0xf0;
					const size_t size = _ev.a >= 0xf4 ? 1 : _ev.a == 0xf2 ? 3 : _ev.a > 0xf0 || status == 0xc0 || status == 0xd0 ? 2 : 3;
					m_machine.receive(m.data(), size, _offset);
				}
			}

			void processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, const size_t _samples) override
			{
				static_assert(Machine::g_outputs == 6);
				const float* const in[2]{_inputs[0], _inputs[1]};
				float* out[6]{};
				for(size_t i = 0; i < 6; ++i)
					out[i] = _outputs[i];
				// a count-in ends in this block: up to the very frame the start is due, then what waited for it
				m_split = 0;
				if(m_click.waiting() && m_click.startsIn() < _samples)
				{
					m_split = static_cast<uint32_t>(m_click.startsIn());
					if(m_split)
					{
						takeHeld(0, m_split);
						m_machine.render(in, out, m_split);
						if(m_machine.hasOutput())
							m_early = m_machine.takeOutput();
					}
					m_click.started();
					for(size_t i = 0; i < m_laterCount; ++i)
						key(m_later[i]);
					m_laterCount = 0;
				}
				takeHeld(m_split, ~uint32_t{0});
				m_heldMidi.clear();
				const float* const restIn[2]{in[0] ? in[0] + m_split : nullptr, in[1] ? in[1] + m_split : nullptr};
				float* restOut[6]{};
				for(size_t i = 0; i < 6; ++i)
					restOut[i] = out[i] ? out[i] + m_split : nullptr;
				m_machine.render(restIn, restOut, _samples - m_split);
				m_audition.mix(out[0], out[1], _samples, getSamplerate());
				const auto s = m_machine.status();
				m_click.mix(out[0], out[1], _samples, s.playing ? s.step : -1, getSamplerate(), stepSound(_samples));
				m_frames.fetch_add(_samples, relaxed);
				publish();
			}

			void readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut) override
			{
				for(const auto& m : m_early)
					give(m, 0, _midiOut);
				m_early.clear();
				if(!m_machine.hasOutput())
					return;
				for(const auto& m : m_machine.takeOutput())
					give(m, m_split, _midiOut);
			}

			static void give(const typename Machine::Message& _m, const uint32_t _after, std::vector<synthLib::SMidiEvent>& _midiOut)
			{
				if(_m.data.empty())
					return;
				synthLib::SMidiEvent e(synthLib::MidiEventSource::Device);
				e.offset = _m.offset + _after;
				if(_m.data[0] == 0xf0)
					e.sysex.assign(_m.data.begin(), _m.data.end());
				else
				{
					e.a = _m.data[0];
					e.b = _m.data.size() > 1 ? _m.data[1] : 0;
					e.c = _m.data.size() > 2 ? _m.data[2] : 0;
				}
				_midiOut.push_back(std::move(e));
			}

			// The held messages of one part of the block, their offsets counted from its start.
			void takeHeld(const uint32_t _from, const uint32_t _to)
			{
				for(const auto& e : m_heldMidi)
					if(e.offset >= _from && e.offset < _to)
						take(e, e.offset - _from);
			}

			// Where the step that plays is heard, in frames from the start of the block just made.
			size_t stepSound(const size_t _samples) const
			{
				const int ago = m_machine.stepAge();
				return static_cast<size_t>(std::max(0, static_cast<int>(_samples) - ago + static_cast<int>(m_machine.trigDelay(-ago))));
			}

			Machine m_machine;

		private:
			std::vector<uint8_t> m_fresh;
			std::vector<synthLib::SMidiEvent> m_heldMidi;
			std::vector<typename Machine::Message> m_early;
			uint32_t m_split = 0;
		};

		class MachinedrumDevice final : public DeviceOf<mdNative::Machinedrum>
		{
		public:
			MachinedrumDevice() { publish(); }

			std::shared_ptr<const Telemetry> telemetry() const override { return m_telemetry; }
			std::shared_ptr<Samples> samples() const override { return m_samples; }
			uint8_t kitSlot() const override { return m_machine.workingKit().position; }

			uint8_t parameter(const uint8_t _page, const uint8_t _track, const uint8_t _index) const override
			{
				namespace a = md::automation::machinedrum;
				const auto& kit = m_machine.workingKit();
				const size_t t = _track & 0x0f, i = _page * size_t{8} + _index;
				if(_page == a::Level)
					return kit.levels[t];
				if(_page == a::Mute)
					return (m_machine.status().mutes >> t) & 1;
				return i < kit.params[t].size() ? kit.params[t][i] : uint8_t{0};
			}

		private:
			void press(const synthLib::DeviceCommand& _command) override
			{
				if(_command.a >= Trig1 && _command.a < Trig1 + 16)
					m_machine.trig(_command.a - Trig1);
				else if(_command.a == PanelKey)
					m_machine.pressKey({reinterpret_cast<const char*>(_command.data.data()), std::min<size_t>(_command.size, _command.data.size())});
				else if(_command.a == Knob)
					m_machine.turnKnob(static_cast<uint8_t>(_command.b), static_cast<int8_t>(_command.data[0]));
			}

			void publish() override
			{
				const auto s = m_machine.status();
				auto& t = *m_telemetry;
				t.step.store(s.step, relaxed);
				t.pattern.store(s.pattern, relaxed);
				t.playing.store(s.playing ? 1 : 0, relaxed);
				t.recording.store(s.recording ? 1 : 0, relaxed);
				t.gridEdit.store(0, relaxed);
				t.knobPage.store(s.knobPage, relaxed);
				const auto& chain = m_machine.chain();
				for(size_t i = 0; i < chain.length; ++i)
					t.chain[i].store(chain.patterns[i], relaxed);
				t.chainLength.store(static_cast<int>(chain.length), relaxed);
				t.chainNext.store(static_cast<int>(chain.next), relaxed);
				t.chainActive.store(chain.length ? 1 : 0, relaxed);
				t.bootAnimation.store(0, relaxed);
				t.mutes.store(s.mutes, relaxed);
				t.songRow.store(s.songRow, relaxed);
				t.songRepeats.store(s.songRepeats, relaxed);
				t.blocks.fetch_add(1, relaxed);
				m_samples->tryPublish(m_machine.samples());

				if(m_machine.workingKitVersion() == m_kitVersion && s.kit == m_kit)
					return;
				const auto image = elektronData::mdWorkingKitImage(m_machine.workingKit());
				if(image.size() + 2 != Telemetry::g_workingKitSize)
					return;
				m_kitVersion = m_machine.workingKitVersion();
				m_kit = s.kit;
				writeWorkingKit(t, [&](auto& _region)
				{
					_region[0].store(static_cast<uint8_t>(s.kit), relaxed);
					_region[1].store(0, relaxed);
					for(size_t i = 0; i < image.size(); ++i)
						_region[i + 2].store(image[i], relaxed);
				});
			}

			std::shared_ptr<Telemetry> m_telemetry = std::make_shared<Telemetry>();
			std::shared_ptr<Samples> m_samples = std::make_shared<Samples>();
			uint32_t m_kitVersion = 0;
			int m_kit = -1;
		};

		class MonomachineDevice final : public DeviceOf<mdNative::Monomachine>
		{
		public:
			MonomachineDevice()
			{
				m_telemetry->workingKitSize.store(md::MmTelemetry::g_ownWorkingKitSize, relaxed);
				publish();
			}

			std::shared_ptr<const md::MmTelemetry> mmTelemetry() const override { return m_telemetry; }
			uint8_t kitSlot() const override { return m_machine.kitSlot(); }

			uint8_t parameter(const uint8_t _page, const uint8_t _track, const uint8_t _index) const override
			{
				namespace a = md::automation::monomachine;
				const auto& kit = m_machine.workingKit();
				if(_track >= g_keyTracks)
					return 0;
				if(_page == a::Level)
					return kit.levels[_track];
				if(_page == a::Mute)
					return (m_machine.status().mutes >> _track) & 1;
				const auto& pages = kit.tracks[_track].pages;
				return _page < pages.size() && _index < pages[_page].size() ? pages[_page][_index] : uint8_t{0};
			}

			void setLoad(const double _share) override { m_machine.setLoad(_share); }
			void setExtras(const bool _on) override { m_machine.setExtras(_on); }
			void setKeysTrack(const int _track) override { m_keys.select(_track); }

			void releaseKeys() override
			{
				Keys to{m_machine, 0};
				m_keys.release(to);
			}

		private:
			// where KeyTrack's messages go
			struct Keys
			{
				mdNative::Monomachine& machine;
				uint32_t offset;

				void byChannel(const uint8_t _status, const uint8_t _a, const uint8_t _b) const
				{
					const std::array<uint8_t, 3> m{_status, _a, _b};
					const auto kind = _status & 0xf0;
					machine.receive(m.data(), kind == 0xc0 || kind == 0xd0 ? 2 : 3, offset);
				}
				void byTrack(const int _track, const uint8_t _status, const uint8_t _a, const uint8_t _b) const
				{
					const auto m = elektronData::mmChannelFor(static_cast<uint8_t>(elektronData::mmTrackAt(_track)), _status, _a, _b);
					machine.receive(m.data(), m.size(), offset);
				}
			};

			bool takeKeys(const synthLib::SMidiEvent& _ev, const uint32_t _offset) override
			{
				if(_ev.a >= 0xf0)
					return false;	// the clock and the transport
				Keys to{m_machine, _offset};
				m_keys.take(to, _ev.a, _ev.b, _ev.c);
				return true;
			}

			void stopKey() override { m_machine.stopKey(); }

			void press(const synthLib::DeviceCommand& _command) override
			{
				constexpr auto tracks = static_cast<uint32_t>(g_keyTracks);
				const auto key = _command.a;
				if(key == OpenRecv || key == CloseRecv || key == OpenWaves || key == EraseWave)
				{
					m_recv = key == OpenRecv;
					m_wavesOpen = key == OpenWaves || key == EraseWave;
				}
				if(key == EraseWave)
					m_machine.eraseWave(static_cast<int>(_command.b) - 1);
				else if(key == BankGroup)
					m_machine.toggleBankGroup();
				else if(key == BankTrigs)
					m_machine.pickPatterns(static_cast<uint8_t>(_command.b), _command.data.data(), std::min<size_t>(_command.size, _command.data.size()));
				else if(key == Record)
					m_machine.pressRecord();
				else if(key == RecordLive)
					m_machine.recordLive();
				else if(key == RecordSteps)
					m_machine.recordSteps();
				else if(key == ExitDown || key == ExitUp)
					m_machine.holdExit(key == ExitDown);
				else if(key == StepLeft || key == StepRight)
					m_machine.moveStep(key == StepRight ? 1 : -1);
				else if(key == StepClear)
					m_machine.clearStep();
				else if(key >= Track1 && key < Track1 + tracks)
					m_machine.selectTrack(key - Track1);
				else if(key >= MidiMute1 && key < MidiMute1 + tracks)
					m_machine.toggleMidiMute(key - MidiMute1);
			}

			void publish() override
			{
				using T = md::MmTelemetry;
				const auto s = m_machine.status();
				auto& t = *m_telemetry;
				t.step.store(s.step, relaxed);
				t.pattern.store(s.pattern, relaxed);
				t.running.store(s.playing ? 1 : 0, relaxed);
				t.screen.store(m_recv || m_wavesOpen ? T::g_screenGlobalEdit : T::g_screenMain, relaxed);
				t.recvActive.store(m_recv ? 1 : 0, relaxed);
				t.recvCount.store(s.dumps, relaxed);
				t.recvErrors.store(s.badDumps, relaxed);
				t.tempo.store(s.tempo, relaxed);
				t.mutes.store(s.mutes, relaxed);
				t.recording.store(s.recording, relaxed);
				t.stepCursor.store(s.stepCursor, relaxed);
				t.bankGroup.store(s.bankGroup, relaxed);
				t.songRow.store(s.songRow, relaxed);
				t.songSteps.store(s.songSteps, relaxed);
				const auto& chain = m_machine.chain();
				for(size_t i = 0; i < chain.length; ++i)
					t.chain[i].store(chain.patterns[i], relaxed);
				t.chainLength.store(static_cast<int>(chain.length), relaxed);
				t.chainNext.store(static_cast<int>(chain.next), relaxed);
				t.chainActive.store(chain.length ? 1 : 0, relaxed);
				t.blocks.fetch_add(1, std::memory_order_release);

				if(m_machine.workingKitVersion() == m_kitVersion && s.kit == m_kit)
					return;
				const auto image = elektronData::mmKitRawAll(m_machine.workingKit());
				if(image.size() + g_kitOffset != T::g_ownWorkingKitSize)
					return;
				m_kitVersion = m_machine.workingKitVersion();
				m_kit = s.kit;
				writeWorkingKit(t, [&](auto& _region)
				{
					_region[0].store(static_cast<uint8_t>(s.kit), relaxed);
					for(size_t i = 0; i < image.size(); ++i)
						_region[i + g_kitOffset].store(image[i], relaxed);
				});
			}

			// The plug-in's parameters and the panel's keys are those of T1-T6; the editor reaches T7-T16 with SysEx of our own
			static constexpr size_t g_keyTracks = 6;
			static constexpr size_t g_kitOffset = 5;	// md::MmTelemetry: [0] the kit number, [5..] the kit and its layers

			std::shared_ptr<md::MmTelemetry> m_telemetry = std::make_shared<md::MmTelemetry>();
			KeyTrack m_keys;
			bool m_recv = false, m_wavesOpen = false;
			uint32_t m_kitVersion = 0;
			int m_kit = -1;
		};
	}

	NativeDevice::NativeDevice() : Device(synthLib::DeviceCreateParams{}), m_id(nextId()) {}

	std::unique_ptr<NativeDevice> NativeDevice::create(const md::MachineModel _model)
	{
		if(_model == md::MachineModel::Monomachine)
			return std::make_unique<MonomachineDevice>();
		return std::make_unique<MachinedrumDevice>();
	}

	synthLib::DeviceCommand NativeDevice::keyCommand(const uint32_t _key)
	{
		synthLib::DeviceCommand c;
		c.kind = g_keyCommand;
		c.a = _key;
		return c;
	}

	bool NativeDevice::keyCommand(const std::string& _key, synthLib::DeviceCommand& _command)
	{
		_command.kind = g_keyCommand;
		if(_key == "play")
			_command.a = Play;
		else if(_key == "stop")
			_command.a = Stop;
		else if(_key.rfind("trig", 0) == 0)
		{
			const int n = std::atoi(_key.c_str() + 4);
			if(n < 1 || n > 16)
				return false;
			_command.a = Trig1 + static_cast<uint32_t>(n - 1);
		}
		else
		{
			// those that need a menu or FUNCTION have nothing to act on here
			const auto starts = [&](const char* const _with) { return _key.rfind(_with, 0) == 0; };
			const auto held = starts("hold:") ? _key.substr(5) : starts("release:") ? _key.substr(8) : std::string();
			const bool known = _key == "recordPlay" || _key == "record" || _key == "page" || _key == "bankGroup" || starts("chain:")
				|| held == "exit" || held.rfind("trig", 0) == 0 || held.rfind("knob", 0) == 0;
			if(!known || _key.size() > _command.data.size())
				return false;
			_command.a = PanelKey;
			_command.size = static_cast<uint32_t>(_key.size());
			std::copy(_key.begin(), _key.end(), _command.data.begin());
		}
		return true;
	}

	synthLib::DeviceCommand NativeDevice::knobCommand(const uint8_t _encoder, const int _steps)
	{
		auto c = keyCommand(Knob);
		c.b = _encoder;
		c.size = 1;
		c.data[0] = static_cast<uint8_t>(static_cast<int8_t>(std::clamp(_steps, -127, 127)));
		return c;
	}

	NativeDevice::Samples::Bank NativeDevice::Samples::read(uint32_t& _sequence)
	{
		decltype(m_old) old;	// freed here, after the lock
		const std::lock_guard lock(m_mutex);
		old.swap(m_old);
		_sequence = m_sequence;
		return m_bank;
	}

	void NativeDevice::Samples::tryPublish(const Bank& _bank)
	{
		const std::unique_lock lock(m_mutex, std::try_to_lock);
		if(!lock || m_bank == _bank)
			return;
		for(auto& old : m_old)
		{
			if(old)
				continue;
			old = std::move(m_bank);
			break;
		}
		m_bank = _bank;
		++m_sequence;
	}
}
