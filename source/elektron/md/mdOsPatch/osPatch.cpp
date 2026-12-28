#include "osPatch.h"

#include "osPack.h"

#include "elektronData/json.h"
#include "mdmmUpdate/updateCore.h"

#include <algorithm>
#include <optional>

namespace mdOsPatch
{
	namespace
	{
		using elektronData::json::Value;
		using Bytes = std::vector<uint8_t>;

		constexpr size_t g_maxOs = md::g_osFlashEnd - md::g_osFlashBegin;
		constexpr size_t g_maxUnpacked = 0x400000;
		constexpr size_t g_headerSize = 8;	// of a packed section: its length and sum, which the loader does not check

		std::string sha256(const uint8_t* _data, const size_t _size)
		{
			return mdmmUpdate::toHex(mdmmUpdate::Sha256::of(_data, _size));
		}

		std::string text(const Value& _object, const char* _key)
		{
			const auto* v = _object.find(_key);
			return v && v->isString() ? v->asString() : std::string();
		}

		std::optional<size_t> number(const Value& _object, const char* _key)
		{
			const auto* v = _object.find(_key);
			if(!v || !v->isNumber() || !(v->asNumber() >= 0 && v->asNumber() <= g_maxUnpacked))
				return std::nullopt;
			return static_cast<size_t>(v->asNumber());
		}

		bool decodeBase64(Bytes& _out, const std::string& _text)
		{
			uint32_t bits = 0;
			int count = 0;
			for(const char c : _text)
			{
				if(c == '=')
					break;
				uint32_t v = 0;
				if(c >= 'A' && c <= 'Z')		v = static_cast<uint32_t>(c - 'A');
				else if(c >= 'a' && c <= 'z')	v = static_cast<uint32_t>(c - 'a') + 26;
				else if(c >= '0' && c <= '9')	v = static_cast<uint32_t>(c - '0') + 52;
				else if(c == '+')				v = 62;
				else if(c == '/')				v = 63;
				else
					return false;
				bits = (bits << 6) | v;
				count += 6;
				if(count >= 8)
				{
					count -= 8;
					_out.push_back(static_cast<uint8_t>(bits >> count));
				}
			}
			return true;
		}

		// The official OS: as it lies in the flash, and its first section unpacked
		struct Sources
		{
			Bytes flash;
			Bytes os;
		};

		bool copy(Bytes& _out, const Bytes& _from, const Value& _piece)
		{
			const auto offset = number(_piece, "offset");
			const auto length = number(_piece, "length");
			if(!offset || !length || *offset > _from.size() || *length > _from.size() - *offset)
				return false;
			_out.insert(_out.end(), _from.begin() + static_cast<std::ptrdiff_t>(*offset), _from.begin() + static_cast<std::ptrdiff_t>(*offset + *length));
			return true;
		}

		bool addPiece(Bytes& _out, const Sources& _sources, const Value& _piece)
		{
			const auto kind = text(_piece, "kind");
			if(kind == "copy_flash")
				return copy(_out, _sources.flash, _piece);
			if(kind == "copy_os")
				return copy(_out, _sources.os, _piece);
			if(kind == "owned")
				return decodeBase64(_out, text(_piece, "base64")) && _out.size() <= g_maxUnpacked;
			if(kind == "zero")
			{
				const auto length = number(_piece, "length");
				if(!length || *length > g_maxUnpacked - std::min(g_maxUnpacked, _out.size()))
					return false;
				_out.insert(_out.end(), *length, uint8_t{0});
				return true;
			}
			return false;
		}

		bool addPacked(Bytes& _out, const Sources& _sources, const Value& _piece)
		{
			const auto* header = _piece.find("header");
			const auto* pieces = _piece.find("plain");
			if(!header || !pieces || !pieces->isArray())
				return false;
			const auto kind = text(*header, "kind");
			if(kind == "zero")
				_out.insert(_out.end(), g_headerSize, uint8_t{0});
			else if(kind == "stock_flash")
			{
				const auto offset = number(*header, "offset");
				if(!offset || *offset > _sources.flash.size() || g_headerSize > _sources.flash.size() - *offset)
					return false;
				_out.insert(_out.end(), _sources.flash.begin() + static_cast<std::ptrdiff_t>(*offset),
					_sources.flash.begin() + static_cast<std::ptrdiff_t>(*offset + g_headerSize));
			}
			else
				return false;
			Bytes plain;
			for(const auto& p : pieces->asArray())
				if(!addPiece(plain, _sources, p) || plain.size() > g_maxUnpacked)
					return false;
			const auto packed = pack(plain);
			_out.insert(_out.end(), packed.begin(), packed.end());
			return true;
		}
	}

	const std::vector<Recipe>& recipes()
	{
		static const std::vector<Recipe> known
		{
			{"em's Monomachine firmware 26910", md::MachineModel::Monomachine, "7274a231aa8072177d45c86348c28fd19ddc19f86a8f23f18a9f073268ebd70d"},
		};
		return known;
	}

	const Recipe* identify(const std::string& _recipeJson)
	{
		const auto have = sha256(reinterpret_cast<const uint8_t*>(_recipeJson.data()), _recipeJson.size());
		for(const auto& r : recipes())
			if(have == r.sha256)
				return &r;
		return nullptr;
	}

	bool apply(Bytes& _image, const Bytes& _official, const std::string& _recipeJson, std::string& _error)
	{
		const auto recipe = elektronData::json::parse(_recipeJson);
		const auto* source = recipe ? recipe->find("source") : nullptr;
		const auto* flash = recipe ? recipe->find("flash") : nullptr;
		const auto schema = recipe ? number(*recipe, "schema_version") : std::nullopt;
		const auto flashSize = source ? number(*source, "flash_size") : std::nullopt;
		const auto osSize = source ? number(*source, "os_size") : std::nullopt;
		if(!schema || *schema != 1 || !flash || !flash->isArray() || !flashSize || !osSize || *flashSize > g_maxOs || *flashSize <= g_headerSize)
		{
			_error = "it is not a firmware patch the editor can read";
			return false;
		}

		Sources sources;
		if(_official.size() >= md::g_osFlashEnd)
			sources.flash.assign(_official.begin() + md::g_osFlashBegin, _official.begin() + md::g_osFlashBegin + static_cast<std::ptrdiff_t>(*flashSize));
		if(sources.flash.empty() || sha256(sources.flash.data(), sources.flash.size()) != text(*source, "flash_sha256"))
		{
			_error = "it is made for another version of the official OS";
			return false;
		}
		auto os = unpack(sources.flash.data() + g_headerSize, sources.flash.size() - g_headerSize, *osSize);
		if(!os || sha256(os->data(), os->size()) != text(*source, "os_sha256"))
		{
			_error = "the official OS could not be unpacked";
			return false;
		}
		sources.os = std::move(*os);

		Bytes out;
		bool afterPacked = false;
		for(const auto& piece : flash->asArray())
		{
			// What follows a packed section stays where the official OS has it: the code there is found by its address.
			if(const auto offset = number(piece, "offset"); afterPacked && offset && text(piece, "kind") == "copy_flash")
			{
				if(out.size() > *offset)
				{
					_error = "the patched OS does not fit";
					return false;
				}
				out.resize(*offset, uint8_t{0});
			}
			afterPacked = text(piece, "kind") == "packed";
			if(!(afterPacked ? addPacked(out, sources, piece) : addPiece(out, sources, piece)))
			{
				_error = "a piece of the patch does not fit the official OS";
				return false;
			}
			if(out.size() > g_maxOs)
			{
				_error = "the patched OS does not fit";
				return false;
			}
		}

		_image = _official;
		std::fill(_image.begin() + md::g_osFlashBegin, _image.begin() + md::g_osFlashEnd, uint8_t{0xff});
		std::copy(out.begin(), out.end(), _image.begin() + md::g_osFlashBegin);
		return true;
	}
}
