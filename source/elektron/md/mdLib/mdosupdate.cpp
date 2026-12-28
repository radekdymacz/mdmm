#include "mdosupdate.h"

#include <algorithm>

// The packet format follows elektron-firmware-tool (MIT License, Copyright (c) 2026 Marcel Bierling; its text is in
// elektron-firmware-tool.LICENSE), by way of joelanders/gearmulator-md-mm.

namespace md::osUpdate
{
	namespace
	{
		constexpr uint8_t g_deviceMd = 0x02;
		constexpr uint8_t g_deviceMm = 0x03;
		constexpr uint8_t g_packet = 0x7e;
		constexpr uint8_t g_lengthMark = 0x7f;

		// offsets into a message, after its f0
		constexpr size_t g_kindAt = 5;
		constexpr size_t g_checksumAt = 6;
		constexpr size_t g_addressAt = 8;
		constexpr size_t g_payloadAt = 14;
		constexpr size_t g_lengthAt = 6;
		constexpr size_t g_lengthMarkSize = 12;

		bool isElektron(const uint8_t* _body, const size_t _size)
		{
			return _size > g_kindAt && _body[0] == 0x00 && _body[1] == 0x20 && _body[2] == 0x3c
				&& (_body[3] == g_deviceMd || _body[3] == g_deviceMm);
		}

		bool nibbles(uint32_t& _value, const uint8_t* _p, const size_t _count)
		{
			_value = 0;
			for(size_t i = 0; i < _count; ++i)
			{
				if(_p[i] > 0x0f)
					return false;
				_value = _value << 4 | _p[i];
			}
			return true;
		}

		// 16 bits in three bytes of 2, 7 and 7 bits
		bool decodePacket(std::vector<uint8_t>& _os, const uint8_t* _body, const size_t _size, std::string& _error)
		{
			uint32_t checksum = 0, address = 0;
			if(_size <= g_payloadAt || (_size - g_payloadAt) % 3 != 0
				|| !nibbles(checksum, _body + g_checksumAt, 2) || !nibbles(address, _body + g_addressAt, 6))
			{
				_error = "a packet is damaged";
				return false;
			}
			if(address != g_osFlashBegin + _os.size())
			{
				_error = "a packet is missing or out of order";
				return false;
			}
			if(_os.size() + (_size - g_payloadAt) / 3 * 2 > g_osFlashEnd - g_osFlashBegin)
			{
				_error = "it is larger than the machine's space for an OS";
				return false;
			}
			const auto* a = _body + g_addressAt;
			uint32_t sum = a[1] + (a[2] << 4) + a[3] + ((a[4] & 0x0c) << 4);
			for(size_t i = g_payloadAt; i < _size; i += 3)
			{
				if(_body[i] > 0x03 || _body[i + 1] > 0x7f || _body[i + 2] > 0x7f)
				{
					_error = "a packet is damaged";
					return false;
				}
				const auto word = static_cast<uint16_t>(_body[i] << 14 | _body[i + 1] << 7 | _body[i + 2]);
				_os.push_back(static_cast<uint8_t>(word >> 8));
				_os.push_back(static_cast<uint8_t>(word));
				sum += (word >> 8) + (word & 0xff);
			}
			if((sum & 0xff) != checksum)
			{
				_error = "a packet's checksum is wrong";
				return false;
			}
			return true;
		}
	}

	bool isUpdate(const std::vector<uint8_t>& _sysex)
	{
		const auto begin = std::find(_sysex.begin(), _sysex.end(), uint8_t{0xf0});
		if(begin == _sysex.end())
			return false;
		const auto at = static_cast<size_t>(begin - _sysex.begin()) + 1;
		return isElektron(_sysex.data() + at, _sysex.size() - at) && _sysex[at + g_kindAt] == g_packet;
	}

	bool decode(Update& _update, const std::vector<uint8_t>& _sysex, std::string& _error)
	{
		std::vector<uint8_t> os;
		uint8_t device = 0;
		uint32_t length = 0;
		bool ended = false;

		for(auto it = _sysex.begin();;)
		{
			it = std::find(it, _sysex.end(), uint8_t{0xf0});
			if(it == _sysex.end())
				break;
			const auto end = std::find(it, _sysex.end(), uint8_t{0xf7});
			if(end == _sysex.end())
			{
				_error = "the file is cut short";
				return false;
			}
			const auto* body = &*it + 1;
			const auto size = static_cast<size_t>(end - it) - 1;
			it = end + 1;
			if(!isElektron(body, size) || (body[g_kindAt] != g_packet && body[g_kindAt] != g_lengthMark))
				continue;
			if(ended || (device && device != body[3]))
			{
				_error = "it holds more than one update";
				return false;
			}
			device = body[3];
			if(body[g_kindAt] == g_packet)
			{
				if(size == g_checksumAt)
					continue;	// an empty one ends the packets
				if(!decodePacket(os, body, size, _error))
					return false;
			}
			else if(size < g_lengthMarkSize || !nibbles(length, body + g_lengthAt, 6))
			{
				_error = "its length mark is damaged";
				return false;
			}
			else
				ended = true;
		}

		if(os.empty())
		{
			_error = "it is not an OS update";
			return false;
		}
		// an OS of an odd length has one byte of padding
		if(!ended || length > os.size() || os.size() - length > 1)
		{
			_error = "the file is cut short";
			return false;
		}
		os.resize(length);
		_update.model = device == g_deviceMm ? MachineModel::Monomachine : MachineModel::Machinedrum;
		_update.os = std::move(os);
		return true;
	}

	Firmware identify(const Update& _update)
	{
		for(const auto& os : g_customOs)
		{
			if(os.model == _update.model && os.size == _update.os.size()
				&& os.fingerprint == fnv1a(_update.os.data(), _update.os.size()))
				return os.firmware;
		}
		return Firmware::Unknown;
	}

	bool install(std::vector<uint8_t>& _image, const std::vector<uint8_t>& _official, const Update& _update, std::string& _error)
	{
		const auto firmware = identify(_update);
		if(firmware == Firmware::Unknown)
		{
			_error = "this OS version is not one the editor knows";
			return false;
		}
		const auto have = identifyFirmware(_official);
		if(!isOfficial(have) || modelOf(have) != _update.model)
		{
			_error = "it needs the official image";
			return false;
		}
		auto image = _official;
		std::fill(image.begin() + g_osFlashBegin, image.begin() + g_osFlashEnd, uint8_t{0xff});
		std::copy(_update.os.begin(), _update.os.end(), image.begin() + g_osFlashBegin);
		if(identifyFirmware(image) != firmware)
		{
			_error = "the installed image is not the one expected";
			return false;
		}
		_image = std::move(image);
		return true;
	}
}
