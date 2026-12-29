#pragma once

// Why the kit that plays is called edited, for the editor's log: when it stops being its stored slot, one line with the
// fields that differ, the page's last commands and how much MIDI from outside reached the machine since the kit was
// clean. So a kit nobody edited says what changed it. Pure (mdKitTraceTest).

#include "elektronData/json.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace mdJucePlugin
{
	class KitTrace
	{
	public:
		using Value = elektronData::json::Value;

		static constexpr size_t g_fields = 8;
		static constexpr size_t g_commands = 4;

		// Where two documents differ: "tracks[0].pages[2][1]: working 64, stored 60", at most _max of them.
		static void differences(const Value& _working, const Value& _stored, const std::string& _path, std::vector<std::string>& _out,
			const size_t _max = g_fields)
		{
			if(_out.size() >= _max || _working == _stored)
				return;
			const auto at = [&](const std::string& _key) { return _path.empty() ? _key : _path + "." + _key; };
			if(_working.isObject() && _stored.isObject())
			{
				for(const auto& [key, value] : _working.asObject())
				{
					const auto* other = _stored.find(key.c_str());
					differences(value, other ? *other : Value(), at(key), _out, _max);
				}
				for(const auto& [key, value] : _stored.asObject())
					if(!_working.find(key.c_str()))
						differences(Value(), value, at(key), _out, _max);
				return;
			}
			if(_working.isArray() && _stored.isArray() && _working.asArray().size() == _stored.asArray().size())
			{
				for(size_t i = 0; i < _working.asArray().size(); ++i)
					differences(_working.asArray()[i], _stored.asArray()[i], _path + "[" + std::to_string(i) + "]", _out, _max);
				return;
			}
			_out.push_back(_path + ": working " + cut(_working, 40) + ", stored " + cut(_stored, 40));
		}

		// A command of the page (a run of the same op is one, its last values and its count).
		void command(const Value& _message, const double _nowMs)
		{
			const auto* op = _message.find("op");
			if(!op || !op->isString())
				return;
			if(m_commands.empty() || m_commands.back().op != op->asString())
				m_commands.push_back({op->asString(), {}, 0, 0});
			if(m_commands.size() > g_commands)
				m_commands.pop_front();
			auto& c = m_commands.back();
			c.text = cut(_message, 160);
			c.atMs = _nowMs;
			++c.count;
		}

		// The machine document's kit.working and kit.current, at each look. True: the kit has just become edited (say it).
		bool look(const std::string& _working, const int _kit, const uint64_t _midiIn)
		{
			if(_working == "clean" || _kit != m_kit)
			{
				m_said = false;
				m_midiIn = _midiIn;
			}
			m_kit = _kit;
			if(_working != "edited" || m_said)
				return false;
			m_said = true;
			return true;
		}

		std::string line(const Value& _working, const Value& _stored, const double _nowMs, const uint64_t _midiIn) const
		{
			std::vector<std::string> fields;
			differences(_working, _stored, {}, fields);
			std::string s = "kit " + std::to_string(m_kit + 1) + " is edited: ";
			for(size_t i = 0; i < fields.size(); ++i)
				s += (i ? "; " : "") + fields[i];
			if(fields.size() >= g_fields)
				s += "; ...";
			s += " | MIDI in since it was saved: " + std::to_string(_midiIn - std::min(_midiIn, m_midiIn)) + " | last commands: ";
			if(m_commands.empty())
				s += "none";
			for(size_t i = 0; i < m_commands.size(); ++i)
			{
				const auto& c = m_commands[i];
				s += (i ? "; " : "") + c.text + (c.count > 1 ? " x" + std::to_string(c.count) : std::string()) + " "
					+ std::to_string(static_cast<int64_t>(_nowMs - c.atMs)) + " ms ago";
			}
			return s;
		}

	private:
		struct Command
		{
			std::string op, text;
			double atMs;
			int count;
		};

		static std::string cut(const Value& _v, const size_t _max)
		{
			auto s = elektronData::json::write(_v);
			if(s.size() > _max)
				s = s.substr(0, _max) + "...";
			return s;
		}

		std::deque<Command> m_commands;
		int m_kit = -1;
		bool m_said = false;
		uint64_t m_midiIn = 0;
	};
}
