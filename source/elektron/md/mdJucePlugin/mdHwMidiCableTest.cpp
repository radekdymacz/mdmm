// The whole editor on HW MIDI with a machine at the other end, in real time: the processor with its session and MIDI
// ports, and our own Machinedrum or Monomachine as the machine (no ROM). The editor reads it, edits it, shows a knob
// turned on it, says when the cable is out and goes on when it is back; the machine's notes and clock stay out of the
// built-in machine, and its sound is silent meanwhile.
//   mdHwMidiCableTest <md|mm>           the cable is made inside the program, past the computer's MIDI
//   mdHwMidiCableTest <md|mm> virtual   through the computer's MIDI, on two virtual ports this program makes itself and
//                                       removes at the end (macOS, Linux with ALSA; exits 77 where there are none). It
//                                       opens no other port: nothing goes to a device that is connected.
#include "mdDeskHost.h"
#include "mdDeskSession.h"
#include "mdPluginProcessor.h"

#include "deskWire/mdWire.h"
#include "deskWire/mmWire.h"

#include "elektronData/json.h"
#include "elektronData/mdPattern.h"
#include "elektronData/mmJson.h"

#include "native/mdNative/nativeMachinedrum.h"
#include "native/mdNative/nativeMonomachine.h"

#include "dsp56kBase/threadtools.h"

#include "juce_audio_utils/juce_audio_utils.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if !JUCE_WINDOWS
#include <ctime>
#endif

#if JUCE_MAC
#include <CoreFoundation/CoreFoundation.h>
#else
namespace juce::detail
{
	bool dispatchNextMessageOnSystemQueue(bool _returnIfNoPendingMessages);	// as mdSessionNoRomTest uses it
}
#endif

namespace
{
	namespace ed = elektronData;
	using Bytes = std::vector<uint8_t>;
	using Value = ed::json::Value;
	using Clock = std::chrono::steady_clock;

	int g_failures = 0;
	bool check(const bool _ok, const std::string& _what)
	{
		std::printf("  %s %s\n", _ok ? "ok  " : "FAIL", _what.c_str());
		g_failures += !_ok;
		return _ok;
	}

	Bytes bytesOf(const juce::MidiMessage& _m) { return Bytes(_m.getRawData(), _m.getRawData() + _m.getRawDataSize()); }

	// What this thread itself has run, in ms (0 on Windows): a block that took longer waited or was not scheduled
	double threadMs()
	{
#if JUCE_WINDOWS
		return 0;
#else
		timespec t{};
		clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
		return static_cast<double>(t.tv_sec) * 1e3 + static_cast<double>(t.tv_nsec) / 1e6;
#endif
	}

	struct Block
	{
		uint64_t n = 0;
		double wall = 0, own = 0;	// ms
	};

	// The machine at the far end, on its own thread, in real time
	template<typename Machine>
	class Far : public juce::MidiInputCallback
	{
	public:
		std::function<void(const Bytes&)> out;	// its MIDI out
		std::atomic<bool> connected{true};

		Far() : m_thread([this] { run(); }) {}
		~Far() override
		{
			m_stop = true;
			m_thread.join();
		}
		void receive(const Bytes& _b)
		{
			const std::scoped_lock lock(m_mutex);
			if(connected)
				m_machine.receive(_b.data(), _b.size(), 0);
		}
		void handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage& _m) override { receive(bytesOf(_m)); }
		template<typename F> auto with(const F& _f)
		{
			const std::scoped_lock lock(m_mutex);
			return _f(m_machine);
		}
		// A message the machine sends beside its answers (a knob turned, a note)
		void say(const Bytes& _b)
		{
			const std::scoped_lock lock(m_sendMutex);
			if(connected && out)
				out(_b);
		}

	private:
		void run()
		{
			constexpr size_t block = 128;
			std::array<std::array<float, block>, Machine::g_outputs> buffers{};
			std::array<float*, Machine::g_outputs> o{};
			for(size_t i = 0; i < o.size(); ++i)
				o[i] = buffers[i].data();
			const auto start = Clock::now();
			for(uint64_t frames = 0; !m_stop; frames += block)
			{
				std::vector<Bytes> sent;
				{
					const std::scoped_lock lock(m_mutex);
					m_machine.render(nullptr, o.data(), block);
					for(auto& m : m_machine.takeOutput())
						sent.push_back(std::move(m.data));
				}
				for(const auto& b : sent)
					say(b);
				std::this_thread::sleep_until(start + std::chrono::microseconds(frames * 1000000 / Machine::g_sampleRate));
			}
		}

		Machine m_machine;
		std::mutex m_mutex, m_sendMutex;
		std::atomic<bool> m_stop{false};
		std::thread m_thread;
	};

	struct DirectSink final : pluginLib::MidiOutputSink
	{
		explicit DirectSink(std::function<void(const Bytes&)> _to) : to(std::move(_to)) {}
		juce::String getIdentifier() const override { return "cable"; }
		void start() override { running = true; }
		void stop() override { running = false; }
		bool isRunning() const override { return running; }
		void sendMessageNow(const juce::MidiMessage& _m) override { to(bytesOf(_m)); }
		std::function<void(const Bytes&)> to;
		bool running = false;
	};

	void pump(const int _ms)
	{
		const auto end = Clock::now() + std::chrono::milliseconds(_ms);
		while(Clock::now() < end)
		{
#if JUCE_MAC
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.004, false);
#else
			if(!juce::detail::dispatchNextMessageOnSystemQueue(true))
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
#endif
		}
	}
	bool pumpUntil(const std::function<bool()>& _done, const int _ms)
	{
		const auto end = Clock::now() + std::chrono::milliseconds(_ms);
		while(Clock::now() < end)
		{
			if(_done())
				return true;
			pump(20);
		}
		return _done();
	}

	// The two ports of the cable on this computer, by names nothing else has
	struct Ports
	{
		std::unique_ptr<juce::MidiInput> in;	// the editor's MIDI out arrives here
		std::unique_ptr<juce::MidiOutput> out;	// the machine's MIDI out
	};

	juce::String idOf(const juce::Array<juce::MidiDeviceInfo>& _list, const juce::String& _name)
	{
		for(const auto& d : _list)
			if(d.name == _name)
				return d.identifier;
		return {};
	}

	template<typename Machine>
	int run(const md::MachineModel _model, const bool _virtual)
	{
		constexpr bool isMd = std::is_same_v<Machine, mdNative::Machinedrum>;
		Far<Machine> far;
		mdJucePlugin::AudioPluginAudioProcessor::EphemeralConfig config;
		config.deviceHomePath = std::string{};
		mdJucePlugin::AudioPluginAudioProcessor p(_model, config);
		juce::AudioProcessor& jp = p;
		auto* session = p.getDeskHost()->session();
		if(!check(session != nullptr, "the session"))
			return 1;

		const auto name = "mdmm cable test " + juce::String::toHexString(juce::Random::getSystemRandom().nextInt());
		Ports ports;
		const auto plug = [&]
		{
			if(!_virtual)
			{
				p.getMidiPorts().setMidiOutputSink(std::make_unique<DirectSink>([&far](const Bytes& _b) { far.receive(_b); }));
				return true;
			}
			ports.in = juce::MidiInput::createNewDevice(name + " in", &far);
			auto out = juce::MidiOutput::createNewDevice(name + " out");
			if(!ports.in || !out)
				return false;
			ports.in->start();
			ports.out = std::move(out);
			pump(500);	// the computer tells of new ports a moment later
			const auto to = idOf(juce::MidiOutput::getAvailableDevices(), name + " in");
			const auto from = idOf(juce::MidiInput::getAvailableDevices(), name + " out");
			return to.isNotEmpty() && from.isNotEmpty() && p.getMidiPorts().setMidiOutput(to) && p.getMidiPorts().setMidiInput(from);
		};
		const auto unplug = [&]
		{
			far.connected = false;
			pump(100);
			if(_virtual)
			{
				p.getMidiPorts().setMidiOutput({});
				p.getMidiPorts().setMidiInput({});
				ports = {};
			}
		};
		if(!plug())
		{
			std::puts("no virtual MIDI ports on this computer");
			return 77;
		}
		if(_virtual)
			far.out = [&ports](const Bytes& _b) { if(ports.out) ports.out->sendMessageNow(juce::MidiMessage(_b.data(), static_cast<int>(_b.size()))); };
		else
			far.out = [&p](const Bytes& _b) { p.handleIncomingMidiMessage(nullptr, juce::MidiMessage(_b.data(), static_cast<int>(_b.size()))); };

		std::vector<std::string> problems;
		// the page
		Value machineDoc;
		std::map<std::string, Value> docs;
		bool lastOk = false;
		int errors = 0;
		session->attach([&](const Value& _m)
		{
			const auto* t = _m.find("type");
			if(!t || !t->isString())
				return;
			if(t->asString() == "machine")
				machineDoc = *_m.find("doc");
			else if(t->asString() == "doc" && _m.find("doc"))
				docs[_m.find("kind")->asString()] = *_m.find("doc");	// the newest of each kind
			else if(t->asString() == "result")
				lastOk = _m.find("ok")->asBool();
			else if(t->asString() == "error")
				++errors;
		});
		const auto say = [&](const std::string& _json) { lastOk = false; session->onPageMessage(*ed::json::parse(_json)); return lastOk; };
		const auto lifecycle = [&]
		{
			const auto* l = machineDoc.isObject() ? machineDoc.find("lifecycle") : nullptr;
			return l && l->isString() ? l->asString() : std::string();
		};

		// the audio, in real time
		jp.setPlayConfigDetails(0, jp.getTotalNumOutputChannels(), 44100.0, 256);
		jp.prepareToPlay(44100.0, 256);
		std::atomic<bool> stop{false};
		std::atomic<float> loudest{0};
		std::vector<Block> slow;	// the audio thread's until it ended: blocks over 1 ms
		slow.reserve(4096);
		uint64_t blocks = 0;
		std::thread audio([&]
		{
			// as a host's audio thread runs (macOS; elsewhere this does nothing)
			dsp56k::ThreadTools::setCurrentThreadRealtimeParameters(44100, 256);
			juce::AudioBuffer<float> buffer(jp.getTotalNumOutputChannels(), 256);
			const auto start = Clock::now();
			for(uint64_t n = 0; !stop; ++n)
			{
				buffer.clear();
				juce::MidiBuffer midi;
				const auto own = threadMs();
				const auto t = Clock::now();
				jp.processBlock(buffer, midi);
				const Block b{n, std::chrono::duration<double, std::milli>(Clock::now() - t).count(), threadMs() - own};
				if(b.wall > 1 && slow.size() < slow.capacity())
					slow.push_back(b);
				blocks = n + 1;
				loudest = std::max(loudest.load(), buffer.getMagnitude(0, buffer.getNumSamples()));
				std::this_thread::sleep_until(start + std::chrono::microseconds(n * 256 * 1000000 / 44100));
			}
		});

		say(R"({"op":"engine","kind":"hw"})");
		say(R"({"op":"ready"})");
		const auto known = [&] { return lifecycle() == "ready" && docs.count("pattern") && docs.count("workingKit"); };
		const bool up = pumpUntil(known, 15000);
		if(check(up, "connects and reads the machine (" + lifecycle() + ")"))
		{
			pump(1000);
			loudest = 0;
			// all but SysEx: the plug-in's own parameter layer asks the built-in machine now and then
			const auto toBuiltIn = [&]
			{
				using namespace mdJucePlugin::midiMonitor;
				const auto c = p.midiMonitorCounts();
				return c.total(Direction::InFirmware) - c.count(Direction::InFirmware, Type::SysEx);
			};
			const auto firmware0 = toBuiltIn();

			// a pattern and a kit value, from the editor
			if constexpr(isMd)
			{
				const auto before = ed::hasTrig(far.with([](Machine& _m) { return _m.pattern(0); }), 2, 7);
				check(say(R"({"op":"trig","p":0,"t":2,"s":7})"), "a step is taken");
				check(pumpUntil([&] { return ed::hasTrig(far.with([](Machine& _m) { return _m.pattern(0); }), 2, 7) != before; }, 9000), "and is in the machine");
				check(say(R"({"op":"param","k":0,"t":4,"i":17,"v":99})"), "a sound value is taken");
				check(pumpUntil([&] { return far.with([](Machine& _m) { return _m.workingKit().params[4][17]; }) == 99; }, 3000), "and is in the machine");
			}
			else
			{
				auto k = ed::mmKitFromJson(docs.at("workingKit"), problems);
				if(check(k.has_value(), "the kit"))
				{
					k->tracks[2].pages[1][3] = 99;
					check(say(R"({"op":"set","kind":"workingKit","doc":)" + ed::json::write(ed::mmKitToJson(*k)) + "}"), "a sound value is taken");
					check(pumpUntil([&] { return far.with([](Machine& _m) { return _m.workingKit().tracks[2].pages[1][3]; }) == 99; }, 3000), "and is in the machine");
				}
			}

			// a knob turned on the machine, a few at once
			for(uint8_t v = 10; v < 60; ++v)
			{
				const auto cc = isMd ? *deskWire::md::kitParam(0, 1, 5, v) : *deskWire::mm::param(0, 1, 2, 4, v);
				far.receive(cc);
				far.say(cc);
				std::this_thread::sleep_for(std::chrono::milliseconds(4));
			}
			const auto shown = [&]
			{
				const auto& d = docs.at("workingKit");
				if constexpr(isMd)
				{
					const auto& t = d.find("tracks")->asArray()[1];
					return static_cast<int>(t.find("synth")->asArray()[5].asNumber());
				}
				else
				{
					const auto k = ed::mmKitFromJson(d, problems);
					return k ? static_cast<int>(k->tracks[1].pages[2][4]) : -1;
				}
			};
			const bool turned = pumpUntil([&] { return shown() == 59; }, 3000);
			check(turned, "a knob turned on the machine shows in the editor (" + std::to_string(shown()) + " of 59)");

			// its notes, clock and start
			far.say({0xfa});
			for(int i = 0; i < 48; ++i)
			{
				far.say({0xf8});
				if(i % 6 == 0)
					far.say({0x90, 36, 110});
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
			}
			far.say({0xfc});
			pump(300);
			check(toBuiltIn() == firmware0, "its notes, knobs and clock do not reach the built-in machine");
			check(loudest == 0.0f, "which is silent");

			// the cable out and in again
			const auto errors0 = errors;
			unplug();
			check(pumpUntil([&] { return lifecycle() == "hwLost"; }, 8000), "the cable pulled out: the editor says so");
			check(!_virtual || p.getMidiPorts().getOutputId().isEmpty(), "and the ports are closed");
			far.connected = true;
			check(plug(), "put back");
			check(pumpUntil([&] { return lifecycle() == "ready"; }, 8000), "and the editor goes on");
			check(pumpUntil([&] { return shown() == 59; }, 3000), "with the kit it had");
			check(errors == errors0, "nothing else failed");
		}
		stop = true;
		audio.join();
		std::sort(slow.begin(), slow.end(), [](const Block& _a, const Block& _b) { return _a.wall > _b.wall; });
		std::printf("  (%zu of %llu audio blocks took over 1 ms of 5.8)\n", slow.size(), static_cast<unsigned long long>(blocks));
		for(size_t i = 0; i < std::min<size_t>(slow.size(), 8); ++i)
			std::printf("  (at %.2f s: %.1f ms, of which the audio thread ran %.1f)\n",
				static_cast<double>(slow[i].n) * 256 / 44100, slow[i].wall, slow[i].own);
		session->detach();
		jp.releaseResources();
		unplug();
		p.getMidiPorts().setMidiOutputSink(nullptr);
		return g_failures ? 1 : 0;
	}
}

int main(const int _argc, char** const _argv)
{
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	const juce::ScopedJuceInitialiser_GUI juceInit;
	const bool mm = _argc > 1 && std::strcmp(_argv[1], "mm") == 0;
	const bool virtualPorts = _argc > 2 && std::strcmp(_argv[2], "virtual") == 0;
	const int result = mm ? run<mdNative::Monomachine>(md::MachineModel::Monomachine, virtualPorts)
		: run<mdNative::Machinedrum>(md::MachineModel::Machinedrum, virtualPorts);
	if(result != 77)
		std::printf("mdHwMidiCableTest: %s\n", result ? "FAIL" : "PASS");
	return result;
}
