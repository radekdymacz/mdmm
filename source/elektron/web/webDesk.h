#pragma once

#include "webWire.h"

#include <memory>
#include <string>

namespace mdmmWeb
{
	// The page's half: the editors' own desk (mdDesk, mmDesk) with our machine behind packets. What mdJucePlugin's session
	// (mdDeskSession.h, mdSessionMd.cpp, mdSessionMm.cpp) is in the plug-in, for one engine and a browser's page.
	class DeskHost
	{
	public:
		// What it has to say: the first byte is the kind.
		static constexpr uint8_t g_page = 'J';		// a JSON array of messages for the page (gm.recv)
		static constexpr uint8_t g_script = 'H';	// a JSON object for the page's script (mdmmWeb.js): a file to choose, the setup to keep
		static constexpr uint8_t g_machine = 'D';	// a packet for the machine
		static constexpr uint8_t g_file = 'F';		// u32 size and name, then the bytes: a file to save

		virtual ~DeskHost() = default;
		static std::unique_ptr<DeskHost> create(bool _mono);

		virtual void fromPage(const std::string& _batch) = 0;
		virtual void fromMachine(const uint8_t* _packet, size_t _size) = 0;
		// A file the user chose: _use "syx", "sample" (_slot: the ROM slot), "wave" (_slot: the position).
		virtual void openFile(const std::string& _use, int _slot, const std::string& _name, const Bytes& _data) = 0;
		// What a sample slot holds now: rate (4 bytes), 16-bit samples; empty: nothing, or no slots here.
		virtual Bytes sample(bool _ram, size_t _slot) const { (void)_ram; (void)_slot; return {}; }
		virtual void loadSetup(const std::string& _json) = 0;
		// Every 8 ms or so.
		virtual void step(double _nowMs) = 0;
		// _load: the audio thread's time over real time, below 0 not known
		virtual void setLoad(double _load, double _worst) = 0;
		virtual std::vector<Bytes> take() = 0;
	};
}
