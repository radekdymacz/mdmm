#include "webMachine.h"

#include "nativeMachinedrum.h"
#include "nativeMonomachine.h"

#include "elektronData/mdAudition.h"
#include "elektronData/mdClick.h"
#include "elektronData/mdWorkingKit.h"
#include "elektronData/mmLayers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

namespace mdmmWeb
{
	namespace
	{
		template<typename M> class MachineOf : public Machine
		{
		public:
			void receive(const uint8_t* _packet, const size_t _size) override
			{
				if(!_size)
					return;
				const auto* data = _packet + 1;
				const size_t size = _size - 1;
				switch(_packet[0])
				{
				case toMachine::Midi:
					if(size)
						m_machine.receive(data, size, 0);
					break;
				case toMachine::Audition:
				{
					Reader r(data, size);
					elektronData::AuditionClip clip;
					clip.rate = r.get<uint32_t>();
					if(const auto from = r.get<uint32_t>(), to = r.get<uint32_t>(); from < to)
						clip.loop = {from, to};
					if(const size_t n = r.left() / 2; clip.rate && n)
					{
						auto pcm = std::make_shared<std::vector<int16_t>>(n);
						std::memcpy(pcm->data(), r.bytes(n * 2), n * 2);
						clip.pcm = std::move(pcm);
					}
					m_audition.play(std::move(clip));
					break;
				}
				case toMachine::SetState:
					if(!size)
						m_machine.reset();
					else
						m_machine.setState(data, size);		// one that is damaged changes nothing
					if(m_statePart)
						beginState();	// asked for before: of the new content
					m_kitVersion = 0;
					m_out.push_back({toDesk::Started});
					break;
				case toMachine::Click:
					if(size == 2)
						m_click.set(data[0] != 0, data[1]);
					break;
				case toMachine::CountIn:
				{
					Reader r(data, size);
					const int beats = r.get<uint8_t>();
					const bool heard = r.get<uint8_t>() != 0;
					m_click.countIn(beats, r.get<uint32_t>(), heard);
					m_click.aim([this](const uint32_t _ahead) { return m_machine.trigDelay(static_cast<int>(_ahead)); });
					if(!m_click.waiting())
						release();
					break;
				}
				case toMachine::Later:
					if(m_click.waiting())
						m_later.emplace_back(data, data + size);
					else
						receive(data, size);
					break;
				case toMachine::Mark: m_facts.mark = Reader(data, size).get<uint32_t>(); break;
				case toMachine::GetState: beginState(); break;
				default:
					press(_packet[0], data, size);
					break;
				}
			}

			void render(const float* const* _in, float* const* _out, const size_t _frames) override
			{
				size_t done = 0;
				if(m_click.waiting() && m_click.startsIn() < _frames)
				{
					// up to the very frame the start is due, then what waited for it: keys and MIDI alike
					done = static_cast<size_t>(m_click.startsIn());
					if(done)
						m_machine.render(_in, _out, done);
					m_click.started();
					release();
				}
				std::array<const float*, 2> in{};
				std::array<float*, g_outputs> out{};
				for(size_t c = 0; _in && c < in.size(); ++c)
					in[c] = _in[c] ? _in[c] + done : nullptr;
				for(size_t c = 0; c < g_outputs; ++c)
					out[c] = _out[c] ? _out[c] + done : nullptr;
				m_machine.render(_in ? in.data() : nullptr, out.data(), _frames - done);
				m_audition.mix(_out[0], _out[1], _frames, M::g_sampleRate, 0.3f);	// as loud as a track with VOL and LEV at 127 plays it
				for(size_t c = 0; c < g_outputs; ++c)
				{
					float peak = m_facts.peak[c], energy = m_facts.energy[c], gain = m_gainNow;
					const float step = (m_gain - m_gainNow) / static_cast<float>(_frames);
					for(size_t i = 0; i < _frames; ++i)
					{
						const float s = _out[c][i] *= gain += step;
						peak = std::max(peak, std::fabs(s));
						energy += s * s;
					}
					m_facts.peak[c] = peak;
					m_facts.energy[c] = energy;
				}
				m_gainNow = m_gain;
				const auto s = m_machine.status();
				m_click.mix(_out[0], _out[1], _frames, s.playing ? s.step : -1, M::g_sampleRate, stepSound(_frames));
				m_facts.meterFrames += static_cast<uint32_t>(_frames);
				m_facts.frames += static_cast<double>(_frames);
			}

			void setGain(const float _gain) override { m_gain = _gain; }

			std::vector<Bytes> take(const bool _facts) override
			{
				if(m_machine.hasOutput())
					for(auto& m : m_machine.takeOutput())
					{
						m.data.insert(m.data.begin(), toDesk::Midi);
						m_out.push_back(std::move(m.data));
					}
				// a beat that plays gives the state a little of each round's time; asked again meanwhile, it starts over
				if(m_statePart)
				{
					const auto parts = m_machine.stateParts();
					for(size_t n = m_machine.status().playing ? g_statePartsPlaying : parts; n && *m_statePart < parts; --n)
						m_machine.getStatePart((*m_statePart)++, m_state);
					if(*m_statePart >= parts)
					{
						m_out.push_back(std::move(m_state));
						m_state = {};
						m_statePart.reset();
					}
				}
				if(_facts)
				{
					fill();
					const auto peaks = m_machine.takeTrackPeaks();
					static_assert(peaks.size() == std::size(decltype(m_facts.trackPeak){}));
					std::copy(peaks.begin(), peaks.end(), m_facts.trackPeak);
					const auto& chain = m_machine.chain();
					m_facts.chainLength = static_cast<int32_t>(std::min<size_t>(16, chain.length));
					m_facts.chainNext = static_cast<int32_t>(chain.next);
					std::copy(chain.patterns.begin(), chain.patterns.end(), m_facts.chain);
					const auto a = m_audition.status();
					m_facts.auditionId = static_cast<uint32_t>(a.id);
					m_facts.auditionPlaying = a.playing;
					m_facts.auditionPosition = a.position;
					m_out.push_back(Writer(toDesk::Facts).put(m_facts).take());
					std::fill(std::begin(m_facts.peak), std::end(m_facts.peak), 0.0f);
					std::fill(std::begin(m_facts.energy), std::end(m_facts.energy), 0.0f);
					m_facts.meterFrames = 0;
					if(m_machine.workingKitVersion() != m_kitVersion || m_facts.kit != m_kit)
					{
						m_kitVersion = m_machine.workingKitVersion();
						m_kit = m_facts.kit;
						Writer w(toDesk::WorkingKit);
						writeKit(w);
						m_out.push_back(w.take());
					}
				}
				return std::move(m_out);
			}

		protected:
			virtual void press(uint8_t _kind, const uint8_t* _data, size_t _size) = 0;
			virtual void fill() = 0;
			virtual void writeKit(Writer& _w) = 0;

			M m_machine;
			Facts m_facts;
			std::vector<Bytes> m_out;

		private:
			static constexpr size_t g_statePartsPlaying = 8;	// a round is about every 9 ms: the whole state in half a second

			void beginState()
			{
				m_state.assign(1, toDesk::State);
				m_state.reserve(512 * 1024);
				m_statePart = 0;
			}

			Bytes m_state;
			std::optional<size_t> m_statePart;

			// what waited for the count-in
			void release()
			{
				const auto later = std::move(m_later);
				m_later.clear();
				for(const auto& p : later)
					receive(p.data(), p.size());
			}

			// Where the step that plays is heard, in frames from the start of the block of _frames just rendered.
			size_t stepSound(const size_t _frames) const
			{
				const int ago = m_machine.stepAge();
				const int at = static_cast<int>(_frames) - ago + static_cast<int>(m_machine.trigDelay(-ago));
				return static_cast<size_t>(std::max(0, at));
			}

			elektronData::AuditionMixer m_audition;
			elektronData::Click m_click;
			std::vector<Bytes> m_later;
			uint32_t m_kitVersion = 0;
			int m_kit = -1;
			float m_gain = 1, m_gainNow = 1;
		};

		class Machinedrum final : public MachineOf<mdNative::Machinedrum>
		{
			void press(const uint8_t _kind, const uint8_t* _data, const size_t _size) override
			{
				if(_kind == toMachine::Key)
				{
					const std::string_view key(reinterpret_cast<const char*>(_data), _size);
					m_machine.pressKey(key);
				}
				else if(_kind == toMachine::Knob && _size == 2)
					m_machine.turnKnob(_data[0], static_cast<int8_t>(_data[1]));
			}

			void fill() override
			{
				const auto s = m_machine.status();
				m_facts.step = s.step;
				m_facts.pattern = s.pattern;
				m_facts.kit = s.kit;
				m_facts.songRow = s.songRow;
				m_facts.songRepeats = s.songRepeats;
				m_facts.mutes = s.mutes;
				m_facts.playing = s.playing;
				m_facts.songMode = s.songMode;
				m_facts.recording = s.recording;
				m_facts.knobPage = s.knobPage;
				m_machine.readRam();
				if(const auto bank = m_machine.samples(); bank && bank != m_samples)
				{
					const auto before = std::exchange(m_samples, bank);
					Writer w(toDesk::Samples);
					w.put(bank->signature).put(bank->ramReadable).text(bank->ramReason);
					for(const auto* slots : {&bank->rom, &bank->ram})
					{
						w.put(static_cast<uint32_t>(slots->size()));
						for(const auto& slot : *slots)
						{
							// samples the desk has already don't go again
							const auto& was = !before ? nullptr : slots == &bank->rom ? &before->rom : &before->ram;
							const auto at = static_cast<size_t>(&slot - slots->data());
							const bool same = was && at < was->size() && slot.pcm && (*was)[at].pcm == slot.pcm;
							w.put(slot.slot).put(same).put(slot.empty).put(slot.length).put(slot.rate).text(slot.name);
							w.put(slot.loop ? slot.loop->first : ~uint32_t{0}).put(slot.loop ? slot.loop->second : 0);
							if(same)
								continue;
							w.put(static_cast<uint32_t>(slot.peaks.size())).bytes(slot.peaks.data(), slot.peaks.size());
							const uint32_t n = slot.pcm ? static_cast<uint32_t>(slot.pcm->size()) : 0;
							w.put(n).bytes(n ? slot.pcm->data() : nullptr, n * sizeof(int16_t));
						}
					}
					m_out.push_back(w.take());
				}
			}

			// [0] the kit's slot, [2..] the kit as the machine's memory holds it (NativeDevice's MachinedrumDevice)
			void writeKit(Writer& _w) override
			{
				const auto image = elektronData::mdWorkingKitImage(m_machine.workingKit());
				_w.put(static_cast<uint8_t>(m_facts.kit)).put(uint8_t{0}).bytes(image.data(), image.size());
			}

			std::shared_ptr<const elektronData::MdSampleBank> m_samples;
		};

		class Monomachine final : public MachineOf<mdNative::Monomachine>
		{
			void setLoad(const double _load) override { m_machine.setLoad(_load); }

			void press(const uint8_t _kind, const uint8_t* _data, const size_t _size) override
			{
				if(_kind == toMachine::BankTrigs && _size > 1)
					m_machine.pickPatterns(_data[0], _data + 1, _size - 1);
				else if(_kind == toMachine::EraseWave && _size == 1)
				{
					m_recv = false;
					m_waves = true;
					m_machine.eraseWave(_data[0] - 1);
				}
				else if(_kind == toMachine::Extras && _size == 1)
					m_machine.setExtras(_data[0] != 0);
				else if(_kind == toMachine::MonoKeys)
					for(size_t i = 0; i < _size; ++i)
						key(static_cast<MonoKey>(_data[i]));
			}

			void key(const MonoKey _key)
			{
				constexpr int tracks = 6;	// the panel's keys; T7-T16 are reached with SysEx of our own
				switch(_key)
				{
				case MonoKey::Play: m_machine.play(); return;
				case MonoKey::Stop: m_machine.stopKey(); return;
				case MonoKey::BankGroup: m_machine.toggleBankGroup(); return;
				case MonoKey::Record: m_machine.pressRecord(); return;
				case MonoKey::RecordLive: m_machine.recordLive(); return;
				case MonoKey::RecordSteps: m_machine.recordSteps(); return;
				case MonoKey::ExitDown:
				case MonoKey::ExitUp: m_machine.holdExit(_key == MonoKey::ExitDown); return;
				case MonoKey::StepLeft:
				case MonoKey::StepRight: m_machine.moveStep(_key == MonoKey::StepRight ? 1 : -1); return;
				case MonoKey::StepClear: m_machine.clearStep(); return;
				case MonoKey::OpenRecv:
				case MonoKey::OpenWaves:
				case MonoKey::CloseRecv:
					m_recv = _key == MonoKey::OpenRecv;
					m_waves = _key == MonoKey::OpenWaves;
					return;
				default: break;
				}
				const int k = static_cast<int>(_key);
				if(const int t = k - static_cast<int>(MonoKey::Track1); t >= 0 && t < tracks)
					m_machine.selectTrack(static_cast<size_t>(t));
				else if(const int m = k - static_cast<int>(MonoKey::MidiMute1); m >= 0 && m < tracks)
					m_machine.toggleMidiMute(static_cast<size_t>(m));
			}

			void fill() override
			{
				const auto s = m_machine.status();
				m_facts.step = s.step;
				m_facts.pattern = s.pattern;
				m_facts.kit = s.kit;
				m_facts.songRow = s.songRow;
				m_facts.songSteps = s.songSteps;
				m_facts.mutes = s.mutes;
				m_facts.tempo = s.tempo;
				m_facts.bankGroup = s.bankGroup;
				m_facts.playing = s.playing;
				m_facts.songMode = s.songMode;
				m_facts.recording = s.recording;
				m_facts.stepCursor = s.stepCursor;
				m_facts.dumps = s.dumps;
				m_facts.badDumps = s.badDumps;
				m_facts.recvActive = m_recv;
				m_facts.menuOpen = m_recv || m_waves;
			}

			// [0] the kit's slot, [5..] the raw kit and its layers (md::MmTelemetry)
			void writeKit(Writer& _w) override
			{
				const auto image = elektronData::mmKitRawAll(m_machine.workingKit());
				_w.put(static_cast<uint8_t>(m_facts.kit)).put(uint32_t{0}).bytes(image.data(), image.size());
			}

			bool m_recv = false, m_waves = false;
		};
	}

	std::unique_ptr<Machine> Machine::create(const bool _mono)
	{
		if(_mono)
			return std::make_unique<Monomachine>();
		return std::make_unique<Machinedrum>();
	}

	bool Machine::stateWhole(const bool _mono, const uint8_t* const _data, const size_t _size)
	{
		return _mono ? mdNative::Monomachine::stateWhole(_data, _size) : mdNative::Machinedrum::stateWhole(_data, _size);
	}
}
