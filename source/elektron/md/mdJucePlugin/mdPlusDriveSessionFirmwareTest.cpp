// The +Drive in the plug-in, on the firmware: a new drive is formatted and the machine starts again by itself; its
// Snapshot screen opens from the +Drive panel's key; the drive is in the project's state and in a file, and is the same
// when either is loaded; removed, the state is one without a drive. Needs the MD OS 1.63 ROM:
//   GEARMULATOR_MD_FIRMWARE_BIN=<ROM> mdPlusDriveSessionFirmwareTest
// Exits 77 without it. The config is isolated (EphemeralConfig), the device home a temp folder.

#include "mdPluginProcessor.h"
#include "mdDeskHost.h"
#include "mdDeskSession.h"

#include "mdLib/mddeskdevice.h"
#include "mdLib/mdplusdrive.h"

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
					if(const auto* l = _m.find("doc")->find("lifecycle"))
						lifecycle = l->asString();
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

		std::vector<uint8_t> drive() const
		{
			return processor->getPlugin().withDeviceLocked([](synthLib::Device* const _d)
			{
				return dynamic_cast<md::Device&>(*_d).getHardware().copyPlusDriveData();
			});
		}

		std::unique_ptr<mdJucePlugin::AudioPluginAudioProcessor> processor;
		std::string lcd, lifecycle;
		int resets = 0;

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
			check(r.processor->createPlusDrive(note), "a new drive: " + note);
			check(!r.processor->createPlusDrive(note), "a second one is refused: " + note);
			check(r.wait(120, [&] { return r.epoch() >= before + 2; }), "the firmware formats it and the machine starts again by itself");
			check(r.wait(10, [&] { return r.lifecycle != "ready"; }) && r.ready(), "and it is ready: " + r.lifecycle);
			check(r.processor->machineFacts().plusDriveSectors > 0, "the drive holds the format");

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

			formatted = r.drive();
			check(r.processor->exportPlusDrive(file, note), note);
			r.processor->getStateInformation(with);
		}
		{
			Rig r(home);
			check(r.ready(), "a second plug-in starts");
			check(!r.processor->machineFacts().plusDrive, "it has no drive of the first");
			r.processor->setStateInformation(with.getData(), static_cast<int>(with.getSize()));
			check(r.wait(120, [&] { return r.processor->machineFacts().plusDrive; }) && r.drive() == formatted, "the project brings its drive, byte for byte");
			check(r.wait(10, [&] { return r.lifecycle != "ready"; }) && r.ready(), "and the machine is ready");
			check(r.processor->removePlusDrive(note) && !r.processor->machineFacts().plusDrive, "removed: " + note);
			juce::MemoryBlock removed;
			r.processor->getStateInformation(removed);
			check(removed.getSize() < with.getSize() && removed.getSize() <= without.getSize() + 65536, "the project is one without a drive: "
				+ std::to_string(removed.getSize()) + " bytes, " + std::to_string(with.getSize()) + " with it");
			check(r.wait(10, [&] { return r.lifecycle != "ready"; }) && r.ready(), "and the machine is ready");
			check(!r.processor->importPlusDrive(juce::File(rom), note) && !r.processor->machineFacts().plusDrive, "another file is refused: " + note);
			check(r.processor->importPlusDrive(file, note) && r.drive() == formatted, "the file brings the drive back: " + note);
		}
	}
	home.deleteRecursively();
	std::printf("mdPlusDriveSessionFirmwareTest: %s\n", g_failures ? "FAILED" : "passed");
	return g_failures ? 1 : 0;
}
