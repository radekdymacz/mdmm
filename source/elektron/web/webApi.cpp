// The module's C interface (page/mdmmWeb.js and page/mdmmWorklet.js call it). One object an instance of the module: the
// worklet makes the machine, the page the desk. Packets come in at in(size), and go out through next(), packet and size.
#include "webDesk.h"
#include "webMachine.h"
#include "webOriginal.h"

#include "fnaOriginalSamples.h"

#include <emscripten.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>

namespace
{
	std::unique_ptr<mdmmWeb::Machine> g_machine;
	std::unique_ptr<mdmmWeb::DeskHost> g_desk;
	std::vector<uint8_t> g_in;
	std::deque<mdmmWeb::Bytes> g_out;
	mdmmWeb::Bytes g_packet;
	constexpr size_t g_maxFrames = 128;
	std::array<float, g_maxFrames * 2> g_input{};
	std::array<float, g_maxFrames * 6> g_output{};

	void queue(std::vector<mdmmWeb::Bytes> _packets)
	{
		for(auto& p : _packets)
			g_out.push_back(std::move(p));
	}
	std::string inText(const size_t _from, const size_t _size) { return {reinterpret_cast<const char*>(g_in.data()) + _from, _size}; }
}

extern "C"
{
	EMSCRIPTEN_KEEPALIVE uint8_t* mdmm_in(const size_t _size) { g_in.resize(_size + 1); return g_in.data(); }
	// The next packet's size, 0 when there is none; its bytes at mdmm_packet until the next call.
	EMSCRIPTEN_KEEPALIVE size_t mdmm_next()
	{
		if(g_out.empty())
			return 0;
		g_packet = std::move(g_out.front());
		g_out.pop_front();
		return g_packet.size();
	}
	EMSCRIPTEN_KEEPALIVE const uint8_t* mdmm_packet() { return g_packet.data(); }

	// The originals' data (webOriginal.h), before the machine or the desk starts (the desk takes its sound sets from it). What is wrong with it, or an empty text.
	EMSCRIPTEN_KEEPALIVE const char* mdmm_original(const size_t _size)
	{
		static std::string error;
		error = mdmmWeb::loadOriginal(g_in.data(), _size);
		return error.c_str();
	}
	// A sample of the Machinedrum's ROM slots as the factory left them, at mdmm_packet: rate (4 bytes), name (8), 16-bit samples. Its size, or 0.
	EMSCRIPTEN_KEEPALIVE size_t mdmm_rom(const size_t _slot)
	{
		const auto& slots = fna::originalSamples().romSlots;
		if(_slot >= slots.size() || !slots[_slot].pcm || !slots[_slot].frames)
			return 0;
		const auto& s = slots[_slot];
		g_packet.assign(12 + s.frames * 2, 0);
		std::memcpy(g_packet.data(), &s.rate, 4);
		std::memcpy(g_packet.data() + 4, s.name, std::min<size_t>(std::strlen(s.name), 8));
		std::memcpy(g_packet.data() + 12, s.pcm, s.frames * 2);
		return g_packet.size();
	}
	EMSCRIPTEN_KEEPALIVE void mdmm_machine_start(const int _mono) { g_machine = mdmmWeb::Machine::create(_mono != 0); }
	EMSCRIPTEN_KEEPALIVE void mdmm_machine_receive(const size_t _size) { g_machine->receive(g_in.data(), _size); }
	// Whether the input is a project's state of that machine, whole.
	EMSCRIPTEN_KEEPALIVE int mdmm_state_whole(const int _mono, const size_t _size) { return mdmmWeb::Machine::stateWhole(_mono != 0, g_in.data(), _size); }
	EMSCRIPTEN_KEEPALIVE void mdmm_machine_gain(const float _gain) { g_machine->setGain(_gain); }
	EMSCRIPTEN_KEEPALIVE void mdmm_machine_load(const double _load) { g_machine->setLoad(_load); }		// the share of its time the audio thread works
	EMSCRIPTEN_KEEPALIVE float* mdmm_machine_input() { return g_input.data(); }		// left, then right, g_maxFrames each
	EMSCRIPTEN_KEEPALIVE const float* mdmm_machine_output() { return g_output.data(); }	// A to F, g_maxFrames each
	EMSCRIPTEN_KEEPALIVE void mdmm_machine_render(const int _hasInput, const size_t _frames)
	{
		const size_t frames = std::min(_frames, g_maxFrames);
		const float* const in[2]{_hasInput ? g_input.data() : nullptr, _hasInput ? g_input.data() + g_maxFrames : nullptr};
		float* out[6];
		for(size_t c = 0; c < 6; ++c)
			out[c] = g_output.data() + c * g_maxFrames;
		g_machine->render(in, out, frames);
	}
	EMSCRIPTEN_KEEPALIVE void mdmm_machine_take(const int _facts) { queue(g_machine->take(_facts != 0)); }

	EMSCRIPTEN_KEEPALIVE void mdmm_desk_start(const int _mono) { g_desk = mdmmWeb::DeskHost::create(_mono != 0); }
	EMSCRIPTEN_KEEPALIVE void mdmm_desk_page(const size_t _size) { g_desk->fromPage(inText(0, _size)); }
	EMSCRIPTEN_KEEPALIVE void mdmm_desk_machine(const size_t _size) { g_desk->fromMachine(g_in.data(), _size); }
	EMSCRIPTEN_KEEPALIVE void mdmm_desk_setup(const size_t _size) { g_desk->loadSetup(inText(0, _size)); }
	// The input: _use bytes of what the file is for, _name bytes of its name, then the file.
	EMSCRIPTEN_KEEPALIVE void mdmm_desk_file(const size_t _use, const size_t _name, const size_t _size, const int _slot)
	{
		const auto* data = g_in.data() + _use + _name;
		g_desk->openFile(inText(0, _use), _slot, inText(_use, _name), mdmmWeb::Bytes(data, data + _size));
	}
	EMSCRIPTEN_KEEPALIVE void mdmm_desk_load(const double _load, const double _worst) { g_desk->setLoad(_load, _worst); }
	// What sample slot _slot holds now, at mdmm_packet: a zero byte, rate (4 bytes), 16-bit samples. Its size, or 0.
	EMSCRIPTEN_KEEPALIVE size_t mdmm_desk_sample(const int _ram, const size_t _slot)
	{
		g_packet = g_desk->sample(_ram != 0, _slot);
		return g_packet.size();
	}
	EMSCRIPTEN_KEEPALIVE void mdmm_desk_step(const double _nowMs)
	{
		g_desk->step(_nowMs);
		queue(g_desk->take());
	}
}
