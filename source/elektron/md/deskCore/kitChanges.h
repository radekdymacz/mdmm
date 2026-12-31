#pragma once

// What a question about unsaved kit edits says was changed, in the person's words: "Changed since it was saved: track 1
// was SW-ENS, now SID-6581; the sound of track 3." Pure; each machine lists its kit's changes.

#include <string>
#include <vector>

namespace deskCore
{
	class KitChanges
	{
	public:
		static constexpr size_t g_shown = 3;

		void add(std::string _what) { m_what.push_back(std::move(_what)); }

		// A track: another machine says both names, anything else what kind of value it is.
		void track(const size_t _t, const std::string& _machine, const std::string& _stored, const bool _sound, const bool _level)
		{
			named("track " + std::to_string(_t + 1), _machine, _stored, _sound, _level);
		}
		void named(const std::string& _name, const std::string& _machine, const std::string& _stored, const bool _sound, const bool _level)
		{
			if(_machine != _stored)
				add(_name + " was " + _stored + ", now " + _machine);
			else if(_sound)
				add("the sound of " + _name);
			else if(_level)
				add("the level of " + _name);
		}

		// "" when nothing is listed; else a sentence with a space in front.
		std::string sentence() const
		{
			if(m_what.empty())
				return {};
			std::string s = " Changed since it was saved: ";
			for(size_t i = 0; i < m_what.size() && i < g_shown; ++i)
				s += (i ? "; " : "") + m_what[i];
			if(m_what.size() > g_shown)
				s += "; and " + std::to_string(m_what.size() - g_shown) + " more";
			return s + ".";
		}

	private:
		std::vector<std::string> m_what;
	};
}
