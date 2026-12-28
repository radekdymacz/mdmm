// The editor's pattern edits (elektronData/patternEdits.h) into the running firmware through md::DeskDevice, as the
// plug-in sends them, for each machine whose ROM is supplied (GEARMULATOR_MD_FIRMWARE_BIN, GEARMULATOR_MM_FIRMWARE_BIN).
// The machine's own dump is the judge: after each round of random changes, stopped and playing, the pattern it sends
// is the pattern the editor shows.
#include "mdPatternChanges.h"

#include "mdLib/mddeskdevice.h"
#include "mdLib/mdpanel.h"
#include "mdLib/mdromloader.h"
#include "elektronData/mmDump.h"
#include "baseLib/filesystem.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>

namespace
{
	using namespace mdPatternChanges;

	void require(const bool _ok, const std::string& _what)
	{
		if(!_ok)
			throw std::runtime_error(_what);
	}

	class Machine
	{
	public:
		Machine(const md::MachineModel _model, const char* _romPath) : m_model(_model)
		{
			std::vector<uint8_t> rom;
			require(baseLib::filesystem::readFile(rom, _romPath), "could not read the ROM");
			require(md::RomLoader::isRomForModel(rom, _model), "ROM fingerprint mismatch");
			synthLib::DeviceCreateParams params;
			params.romData = std::move(rom);
			params.romName = _romPath;
			params.customData = md::deviceCustomData(_model);
			// No homePath: no user storage is loaded or written.
			m_device = std::make_unique<md::DeskDevice>(params);
			for(size_t i = 0; i < m_out.size(); ++i)
			{
				m_out[i].resize(g_block);
				m_outputs[i] = m_out[i].data();
			}
			m_silence.resize(g_block, 0.0f);
			for(auto& input : m_inputs)
				input = m_silence.data();
			uint32_t waited = 0;
			for(; !m_device->getHardware().isFirmwareMidiReady(); waited += g_block)
			{
				require(waited < 40 * md::g_samplerate, "firmware did not become ready");
				block();
			}
			// The panel ignores keys while the boot screens show.
			seconds(15.0);
		}

		void seconds(const double _seconds)
		{
			for(double left = _seconds * md::g_samplerate; left > 0; left -= g_block)
				block();
		}

		void play()
		{
			const auto p = md::panelPacket(m_model, md::PanelControl::Play);
			require(p && m_device->getHardware().trySendPanelEvent(p->row, p->mask), "PLAY pressed");
			seconds(0.05);
			require(m_device->getHardware().trySendPanelEvent(p->row, 0), "PLAY released");
			seconds(0.5);
		}

		// The machine's answer to a request, by its command byte.
		std::vector<uint8_t> ask(const std::vector<uint8_t>& _request, const uint8_t _command)
		{
			m_reply.clear();
			m_wanted = _command;
			send(_request);
			for(int i = 0; i < 400 && m_reply.empty(); ++i)
				seconds(0.01);
			require(!m_reply.empty(), "the machine answers a pattern request");
			return m_reply;
		}

		void edit(const uint8_t _pattern, const std::vector<PatternEdit>& _edits)
		{
			for(const auto& c : md::DeskDevice::patternEditCommands(_pattern, _edits))
				require(m_device->applyCommand(c), "the device takes the edits");
		}

	private:
		static constexpr uint32_t g_block = 64;

		void send(const std::vector<uint8_t>& _message)
		{
			synthLib::SMidiEvent ev(synthLib::MidiEventSource::Editor);
			ev.sysex.assign(_message.begin(), _message.end());
			m_midiIn.push_back(ev);
		}

		void block()
		{
			m_midiOut.clear();
			m_device->process(m_inputs, m_outputs, g_block, m_midiIn, m_midiOut);
			m_midiIn.clear();
			for(const auto& e : m_midiOut)
				if(e.sysex.size() > 9 && e.sysex[6] == m_wanted)
					m_reply.assign(e.sysex.begin(), e.sysex.end());
		}

		const md::MachineModel m_model;
		std::unique_ptr<md::DeskDevice> m_device;
		std::array<std::vector<float>, 12> m_out;
		synthLib::TAudioOutputs m_outputs{};
		synthLib::TAudioInputs m_inputs{};
		std::vector<float> m_silence;
		std::vector<synthLib::SMidiEvent> m_midiIn, m_midiOut;
		std::vector<uint8_t> m_reply;
		uint8_t m_wanted = 0;
	};

	template<typename Pattern, typename Read>
	void rounds(Machine& _machine, const Read& _read, const char* _what, const uint32_t _seed)
	{
		Rng rng(_seed);
		auto held = _read();
		size_t edits = 0, skipped = 0;
		for(int round = 0; round < 40; ++round)
		{
			auto shown = held;
			for(int n = 1 + pick(rng, 8); n; --n)
				shown = change(rng, shown);
			const auto plan = patternEdits(held, shown);
			if(!plan)
			{
				++skipped;	// a dump's business
				continue;
			}
			_machine.edit(shown.position, *plan);
			edits += plan->size();
			_machine.seconds(0.1);
			held = _read();
			require(samePattern(held, shown), std::string(_what) + ", round " + std::to_string(round) + ": the machine's dump is the pattern shown");
		}
		require(edits > 40 && skipped < 5, "edits were made");
		std::printf("  %s: %zu edits, every dump as shown\n", _what, edits);
	}

	template<typename Pattern, typename Read>
	void both(Machine& _machine, const Read& _read)
	{
		rounds<Pattern>(_machine, _read, "stopped", 1);
		_machine.play();
		rounds<Pattern>(_machine, _read, "playing", 2);
	}
}

int main()
{
	try
	{
		const char* md = std::getenv("GEARMULATOR_MD_FIRMWARE_BIN");
		const char* mm = std::getenv("GEARMULATOR_MM_FIRMWARE_BIN");
		if(!md && !mm)
		{
			std::puts("mdPatternEditsFirmwareTest: SKIP (no firmware supplied)");
			return 77;
		}
		if(md)
		{
			std::puts("Machinedrum:");
			Machine machine(md::MachineModel::Machinedrum, md);
			both<MdPattern>(machine, [&]
			{
				const auto p = decodeMdPattern(machine.ask(mdPatternRequest(0), 0x67));
				require(p.has_value(), "the pattern decodes");
				return *p;
			});
		}
		if(mm)
		{
			std::puts("Monomachine:");
			Machine machine(md::MachineModel::Monomachine, mm);
			both<MmPattern>(machine, [&]
			{
				// The Monomachine sends its MIDI tracks' own controllers while it plays, also into the middle of a dump, which
				// ends the dump (measured: 3 of 3600 answers, each beside a CC of the machine): asked once more.
				auto dump = machine.ask(mmPatternRequest(0), 0x67);
				if(isDumpCutShort(dump))
				{
					std::printf("  an answer cut short (%zu bytes): asked again\n", dump.size());
					dump = machine.ask(mmPatternRequest(0), 0x67);
				}
				const auto p = decodeMmPattern(dump);
				require(p.has_value(), "the pattern decodes");
				return *p;
			});
		}
		std::puts("mdPatternEditsFirmwareTest: PASS");
		return 0;
	}
	catch(const std::exception& e)
	{
		std::printf("mdPatternEditsFirmwareTest: FAIL: %s\n", e.what());
		return 1;
	}
}
