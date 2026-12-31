#include "mdSoundsFile.h"

#include <algorithm>

namespace mdJucePlugin::soundsFile
{
	namespace json = elektronData::json;

	namespace
	{
		constexpr const char* g_schema = "mm-desk/sounds";
		constexpr size_t g_dataSize = 256, g_nameSize = 64;

		bool isHex(const std::string& _s)
		{
			return std::all_of(_s.begin(), _s.end(), [](const char _c) { return (_c >= '0' && _c <= '9') || (_c >= 'a' && _c <= 'f'); });
		}

		std::string text(const json::Value& _of, const char* _key)
		{
			const auto* const v = _of.find(_key);
			return v && v->isString() ? v->asString() : std::string();
		}

		std::vector<std::string> texts(const json::Value* _list)
		{
			std::vector<std::string> out;
			if(_list && _list->isArray())
				for(const auto& v : _list->asArray())
					if(v.isString() && !v.asString().empty() && v.asString().size() <= g_dataSize && out.size() < g_most)
						out.push_back(v.asString());
			return out;
		}

		bool has(const std::vector<std::string>& _in, const std::string& _s) { return std::find(_in.begin(), _in.end(), _s) != _in.end(); }
	}

	Sounds from(const json::Value& _document)
	{
		Sounds s;
		if(const auto* const user = _document.find("user"); user && user->isArray())
			for(const auto& v : user->asArray())
			{
				Sound one{text(v, "name"), text(v, "group"), text(v, "data")};
				if(!one.name.empty() && one.name.size() <= g_nameSize && one.group.size() <= g_nameSize && one.data.size() == g_dataSize
					&& isHex(one.data) && s.user.size() < g_most)
					s.user.push_back(std::move(one));
			}
		s.fav = texts(_document.find("fav"));
		return s;
	}

	json::Value document(const Sounds& _sounds)
	{
		auto d = json::Value::object();
		d.set("schema", g_schema);
		d.set("version", 1);
		auto user = json::Value::array();
		for(const auto& s : _sounds.user)
		{
			auto one = json::Value::object();
			one.set("name", s.name);
			one.set("group", s.group);
			one.set("data", s.data);
			user.push(std::move(one));
		}
		d.set("user", std::move(user));
		auto fav = json::Value::array();
		for(const auto& f : _sounds.fav)
			fav.push(f);
		d.set("fav", std::move(fav));
		return d;
	}

	Sounds merged(const Sounds& _file, const Sounds& _sent, const std::vector<std::string>& _gone, const std::vector<std::string>& _goneFav)
	{
		Sounds out;
		for(const auto* const from : {&_sent, &_file})
		{
			for(const auto& s : from->user)
				if(!has(_gone, s.data) && out.user.size() < g_most
					&& std::none_of(out.user.begin(), out.user.end(), [&](const Sound& _o) { return _o.data == s.data; }))
					out.user.push_back(s);
			for(const auto& f : from->fav)
				if(!has(_goneFav, f) && !has(out.fav, f) && out.fav.size() < g_most)
					out.fav.push_back(f);
		}
		return out;
	}

	Sounds handle(const juce::File& _file, const json::Value& _message, std::string& _error)
	{
		_error.clear();
		// another window or another host may be at it
		juce::InterProcessLock lock("mdmm-sounds-" + juce::String::toHexString(_file.getFullPathName().hashCode64()));
		const bool locked = lock.enter(500);
		Sounds file;
		bool broken = false;
		if(_file.existsAsFile())
		{
			const auto read = json::parse(_file.loadFileAsString().toStdString());
			broken = !read || !read->isObject();
			if(!broken)
				file = from(*read);
		}
		const bool writes = _message.find("user") != nullptr;
		if(!writes)
		{
			if(locked)
				lock.exit();
			return file;
		}
		const auto all = merged(file, from(_message), texts(_message.find("gone")), texts(_message.find("goneFav")));
		if(!locked)
			_error = "Another window is saving sounds: try again.";
		else if(broken && !_file.moveFileTo(_file.getSiblingFile(_file.getFileName() + ".broken").getNonexistentSibling()))
			_error = "The file of your sounds cannot be read: " + _file.getFullPathName().toStdString();
		else if(broken || !(all == file))
		{
			_file.getParentDirectory().createDirectory();
			if(!_file.replaceWithText(juce::String::fromUTF8(json::write(document(all), 1).c_str()), false, false, "\n"))
				_error = "Your sounds could not be written to " + _file.getFullPathName().toStdString();
		}
		if(locked)
			lock.exit();
		return all;
	}
}
