// The +Drive in the plug-in, on the firmware: a new drive is formatted and taken over without a restart to see, and not
// before STOP; its slots are listed, named, saved, copied and loaded, as the firmware's own lists then say; its Snapshot
// screen opens from the +Drive panel's key; the drive is in the project's state and in a file, and is the same when
// either is loaded; removed, the state is one without a drive. Needs the MD OS 1.63 ROM:
//   GEARMULATOR_MD_FIRMWARE_BIN=<ROM> mdPlusDriveSessionFirmwareTest
// Exits 77 without it. The config is isolated (EphemeralConfig), the device home a temp folder.

#include "mdPluginProcessor.h"
#include "mdDeskHost.h"
#include "mdDeskSession.h"

#include "mdLib/mddeskdevice.h"
#include "mdLib/mdplusdrive.h"
#include "mdLib/mdplusdriveslots.h"

#include "elektronData/json.h"

#include "juce_audio_utils/juce_audio_utils.h"
#include "synthLib/romLoader.h"

#include <atomic>
#if JUCE_MAC
#include <CoreFoundation/CoreFoundation.h>
#endif
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <thread>

#if !JUCE_MAC
namespace juce::detail
{
	// JUCE's own step of the message loop (runDispatchLoopUntil needs JUCE_MODAL_LOOPS_PERMITTED)
	bool dispatchNextMessageOnSystemQueue(bool _returnIfNoPendingMessages);
}
#endif

namespace
{
	using Value = elektronData::json::Value;
	int g_failures = 0;

	void check(const bool _ok, const std::string& _what)
	{
		std::printf("  %s: %s\n", _ok ? "ok" : "FAIL", _what.c_str());
		if(!_ok)
			++g_failures;
	}

	void pump(const int _ms)
	{
		const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(_ms);
		while(std::chrono::steady_clock::now() < end)
		{
#if JUCE_MAC
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.008, false);
#else
			if(!juce::detail::dispatchNextMessageOnSystemQueue(true))
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
#endif
		}
	}

	// A plug-in with its page attached and its audio running
	class Rig
	{
	public:
		explicit Rig(const juce::File& _home)
		{
			mdJucePlugin::AudioPluginAudioProcessor::EphemeralConfig config;
			config.deviceHomePath = _home.getFullPathName().toStdString() + "/";
			processor = std::make_unique<mdJucePlugin::AudioPluginAudioProcessor>(md::MachineModel::Machinedrum, config);
			juce::AudioProcessor& ap = *processor;
			ap.prepareToPlay(44100.0, 128);
			m_audio = std::thread([this]
			{
				juce::AudioBuffer<float> buf(processor->getTotalNumOutputChannels(), 128);
				juce::MidiBuffer midi;
				auto due = std::chrono::steady_clock::now();
				while(m_run)
				{
					midi.clear();
					buf.clear();
					static_cast<juce::AudioProcessor&>(*processor).processBlock(buf, midi);
					due += std::chrono::microseconds(2902);
					if(const auto now = std::chrono::steady_clock::now(); due > now)
						std::this_thread::sleep_until(due);
					else
						due = now;
				}
			});
			session().attach([this](const Value& _m)
			{
				const auto* type = _m.find("type");
				if(!type || !type->isString())
					return;
				if(type->asString() == "lcd")
					lcd = _m.find("bits")->asString();
				else if(type->asString() == "reset")
					++resets;
				else if(type->asString() == "machine")
				{
					if(const auto* l = _m.find("doc")->find("lifecycle"))
					{
						lifecycle = l->asString();
						if(lifecycle != "ready")
							++restartsSeen;
					}
				}
				else if(type->asString() == "plusDrive")
				{
					drive = _m;
					if(!_m.find("text")->asString().empty())
						said = _m.find("text")->asString();
				}
				else if(type->asString() == "result" && !_m.find("ok")->asBool())
					refused = _m.find("errors") && !_m.find("errors")->asArray().empty() ? _m.find("errors")->asArray().front().asString()
						: std::string("refused");
			});
			send(R"({"op":"ready"})");
		}

		~Rig()
		{
			m_run = false;
			m_audio.join();
			juce::AudioProcessor& ap = *processor;
			ap.releaseResources();
		}

		mdJucePlugin::DeskSession& session() const { return *processor->getDeskHost()->session(); }
		void send(const std::string& _json) const { session().onPageMessage(*elektronData::json::parse(_json)); }
		uint64_t epoch() const { return processor->machineFacts().hardwareEpoch; }

		bool wait(const int _seconds, const std::function<bool()>& _done) const
		{
			const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(_seconds);
			while(std::chrono::steady_clock::now() < end)
			{
				pump(20);
				if(_done())
					return true;
			}
			return false;
		}

		bool ready(const int _seconds = 240) const { return wait(_seconds, [this] { return lifecycle == "ready"; }); }

		// A change of the drive that starts a machine: until the outcome is said
		bool changed(const int _seconds = 240)
		{
			return wait(_seconds, [this] { return !said.empty(); });
		}
		std::string slotName(const char* const _list, const int _slot) const
		{
			if(const auto* const slots = drive.find(_list))
				for(const auto& s : slots->asArray())
					if(static_cast<int>(s.find("slot")->asNumber()) == _slot)
						return s.find("name")->asString();
			return {};
		}
		// The firmware's own list of the snapshots, in its RAM
		std::string firmwareName(const uint32_t _slot) const
		{
			return processor->getPlugin().withDeviceLocked([_slot](synthLib::Device* const _d)
			{
				auto& uc = dynamic_cast<md::Device&>(*_d).getHardware().getUC();
				std::string name;
				for(uint32_t i = 0; i < md::plusDriveSlots::g_nameLength; ++i)
					if(const auto c = uc.read8(md::plusDriveSlots::g_snapshotCache + _slot * 16 + i))
						name.push_back(static_cast<char>(c));
					else
						break;
				return name;
			});
		}
		std::vector<uint8_t> memory() const
		{
			return processor->getPlugin().withDeviceLocked([](synthLib::Device* const _d)
			{
				return dynamic_cast<md::Device&>(*_d).getHardware().copyPatchRam();
			});
		}
		bool playing() const
		{
			return processor->getPlugin().withDeviceLocked([](synthLib::Device* const _d)
			{
				return dynamic_cast<md::DeskDevice&>(*_d).sequencerTelemetryPtr()->playing.load() == 1;
			});
		}

		std::vector<uint8_t> driveBytes() const
		{
			return processor->getPlugin().withDeviceLocked([](synthLib::Device* const _d)
			{
				return dynamic_cast<md::Device&>(*_d).getHardware().copyPlusDriveData();
			});
		}

		std::unique_ptr<mdJucePlugin::AudioPluginAudioProcessor> processor;
		std::string lcd, lifecycle, said, refused;
		Value drive;
		int resets = 0;
		int restartsSeen = 0;

	private:
		std::atomic<bool> m_run{true};
		std::thread m_audio;
	};
}

int main()
{
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	const auto* rom = std::getenv("GEARMULATOR_MD_FIRMWARE_BIN");
	if(!rom || !*rom)
	{
		std::puts("mdPlusDriveSessionFirmwareTest: SKIP (GEARMULATOR_MD_FIRMWARE_BIN not set)");
		return 77;
	}
	const auto home = juce::File::getSpecialLocation(juce::File::tempDirectory).getNonexistentChildFile("mdPlusDriveSessionFirmwareTest", "");
	home.createDirectory();
	setenv("GEARMULATOR_DATA_ROOT", home.getChildFile("data").getFullPathName().toRawUTF8(), 1);
	{
		juce::ScopedJuceInitialiser_GUI juce;
		synthLib::RomLoader::addSearchPath(juce::File(rom).getParentDirectory().getFullPathName().toStdString());
		const auto file = home.getChildFile("drive.mdpd");
		std::string note;
		juce::MemoryBlock without, with;
		std::vector<uint8_t> formatted;
		{
			Rig r(home);
			check(r.ready(), "the machine starts: " + r.lifecycle);
			r.processor->getStateInformation(without);
			const auto before = r.epoch();
			check(!r.processor->exportPlusDrive(file, note) && !file.exists(), "no drive, nothing to save: " + note);
			// asked for while the pattern plays: the music goes on, the drive comes with STOP
			r.send(R"({"op":"play"})");
			check(r.wait(10, [&] { return r.playing(); }), "the pattern plays");
			const auto memory = r.memory();
			const auto seen = r.restartsSeen, resetsSeen = r.resets;
			check(r.processor->createPlusDrive(note), "a new drive: " + note);
			check(!r.processor->createPlusDrive(note), "a second one is refused: " + note);
			check(r.wait(240, [&] { return r.drive.find("stopFirst")->asBool(); }) && r.playing() && r.epoch() == before,
				"it is ready, and the pattern plays on");
			r.send(R"({"op":"stop"})");
			check(r.changed() && r.processor->machineFacts().plusDrive && r.epoch() == before + 1, "STOP, and it takes over: " + r.said);
			(void)r.wait(3, [] { return false; });
			check(r.restartsSeen == seen && r.resets == resetsSeen && r.lifecycle == "ready", "no restart to see: "
				+ std::to_string(r.restartsSeen - seen) + ", resets " + std::to_string(r.resets - resetsSeen));
			auto now = r.memory();
			// the first four bytes change at every start; the machine's entry says it works on a snapshot now
			const auto same = [](const std::vector<uint8_t>& _a, const std::vector<uint8_t>& _b)
			{
				size_t differ = 0;
				for(size_t i = 4; i < _a.size(); ++i)
					differ += _a[i] != _b[i] && (i < 0x7ffe0 || i >= 0x7fff0);
				return differ;
			};
			check(same(memory, now) == 0, "the machine's memory is as it was: " + std::to_string(same(memory, now)) + " bytes differ");
			check(r.processor->machineFacts().plusDriveSectors > 0 && r.drive.find("snapshots") != nullptr, "the drive holds the format, its lists are there");

			// the editor's own changes, and what the firmware's list says after them
			const auto slot = [&](const std::string& _args)
			{
				r.refused.clear();
				r.send(R"({"op":"plusDriveSlot",)" + _args + "}");
				(void)r.wait(1, [] { return false; });
			};
			slot(R"("do":"save","list":"snapshots","slot":4,"name":"TEST ONE")");
			check(r.refused.empty() && r.slotName("snapshots", 4) == "TEST ONE" && r.firmwareName(4) == "TEST ONE", "saved: the firmware lists it as "
				+ r.firmwareName(4) + " " + r.refused);
			slot(R"("do":"rename","list":"snapshots","slot":4,"name":"RENAMED")");
			check(r.slotName("snapshots", 4) == "RENAMED" && r.firmwareName(4) == "RENAMED", "renamed: " + r.firmwareName(4));
			slot(R"("do":"copy","list":"snapshots","slot":4,"to":9)");
			slot(R"("do":"lock","list":"snapshots","slot":9)");
			slot(R"("do":"clear","list":"snapshots","slot":9)");
			check(!r.refused.empty() && r.firmwareName(9) == "RENAMED", "a locked copy is not cleared: " + r.refused);
			slot(R"("do":"unlock","list":"snapshots","slot":9)");
			slot(R"("do":"clear","list":"snapshots","slot":9)");
			check(r.refused.empty() && r.slotName("snapshots", 9).empty(), "unlocked, it is " + r.refused);
			const auto saved = r.memory();
			r.send(R"({"op":"tempo","bpm":87})");
			(void)r.wait(2, [] { return false; });
			r.said.clear();
			const auto docs = r.resets;
			slot(R"("do":"load","list":"snapshots","slot":4)");
			check(r.changed() && r.resets == docs + 1, "loaded: " + r.said);
			now = r.memory();
			check(same(saved, now) == 0, "the memory is the snapshot's: " + std::to_string(same(saved, now)) + " bytes differ");
			check(r.ready() && r.drive.find("snapshot")->asNumber() == 4, "and the machine works on it");

			r.send(R"({"op":"panelScreen","on":true})");
			check(r.wait(5, [&] { return !r.lcd.empty(); }), "the panel shows the machine's screen");
			const auto main = r.lcd;
			r.send(R"({"op":"panelKey","key":"snapshots"})");
			check(r.wait(8, [&] { return r.lcd != main; }), "Snapshots opens a screen");
			const auto resets = r.resets;
			r.send(R"({"op":"panelKey","key":"exit"})");
			(void)r.wait(3, [] { return false; });
			r.send(R"({"op":"panelScreen","on":false})");
			check(r.resets == resets, "left without ENTER, the documents stay");

			formatted = r.driveBytes();
			check(r.processor->exportPlusDrive(file, note), note);
			r.processor->getStateInformation(with);
		}
		{
			Rig r(home);
			check(r.ready(), "a second plug-in starts");
			check(!r.processor->machineFacts().plusDrive, "it has no drive of the first");
			r.processor->setStateInformation(with.getData(), static_cast<int>(with.getSize()));
			check(r.wait(120, [&] { return r.processor->machineFacts().plusDrive; }) && r.driveBytes() == formatted, "the project brings its drive, byte for byte");
			check(r.wait(10, [&] { return r.lifecycle != "ready"; }) && r.ready(), "and the machine is ready");
			check(r.processor->removePlusDrive(note) && r.changed() && !r.processor->machineFacts().plusDrive, "removed: " + r.said);
			juce::MemoryBlock removed;
			r.processor->getStateInformation(removed);
			check(removed.getSize() < with.getSize() && removed.getSize() <= without.getSize() + 65536, "the project is one without a drive: "
				+ std::to_string(removed.getSize()) + " bytes, " + std::to_string(with.getSize()) + " with it");
			check(r.ready(), "and the machine is ready");
			check(!r.processor->importPlusDrive(juce::File(rom), note) && !r.processor->machineFacts().plusDrive, "another file is refused: " + note);
			r.said.clear();
			check(r.processor->importPlusDrive(file, note) && r.changed() && r.driveBytes() == formatted, "the file brings the drive back: " + r.said + note);
		}
	}
	home.deleteRecursively();
	std::printf("mdPlusDriveSessionFirmwareTest: %s\n", g_failures ? "FAILED" : "passed");
	return g_failures ? 1 : 0;
}
