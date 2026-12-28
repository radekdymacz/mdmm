// The packed sections' codec and the firmware patches (osPack.h, osPatch.h) on made-up data. No firmware.
// With the user's own OS 1.32B (GEARMULATOR_MM_FIRMWARE_BIN) and the recipe.json out of em's published patch
// (GEARMULATOR_MM_PATCH_RECIPE) also the real one; GEARMULATOR_MM_PATCH_IMAGE_OUT writes the image for other tests.
#include "osPack.h"
#include "osPatch.h"

#include "mdmmUpdate/updateCore.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

namespace
{
	using Bytes = std::vector<uint8_t>;
	int g_failures = 0;

	void check(const bool _ok, const std::string& _what)
	{
		std::printf("  %s %s\n", _ok ? "ok  " : "FAIL", _what.c_str());
		if(!_ok)
			++g_failures;
	}

	uint32_t random()
	{
		static uint32_t s = 1;
		s = s * 1664525u + 1013904223u;
		return s >> 16;
	}

	// something like code: bytes from a small set, repeats near and far, runs
	Bytes codeLike(const size_t _size)
	{
		Bytes b;
		while(b.size() < _size)
		{
			const auto r = random() % 10;
			const size_t n = 2 + random() % (r == 9 ? 3000 : 12);
			if(r < 4 || b.size() < 10)
				for(size_t i = 0; i < n; ++i)
					b.push_back(static_cast<uint8_t>(random() % 40));
			else if(r < 9)
			{
				const size_t back = 1 + (random() * 65536u + random()) % b.size();
				for(size_t i = 0; i < n; ++i)
					b.push_back(b[b.size() - back]);
			}
			else
				b.insert(b.end(), n, uint8_t{0});
		}
		b.resize(_size);
		return b;
	}

	void codec()
	{
		std::puts("codec");
		for(const size_t size : {0, 1, 2, 3, 5, 100, 5000, 300000})
		{
			const auto in = codeLike(size);
			const auto packed = mdOsPatch::pack(in);
			size_t used = 0;
			const auto out = mdOsPatch::unpack(packed.data(), packed.size(), in.size(), &used);
			check(out && *out == in && used == packed.size(), std::to_string(size) + " bytes packed to " + std::to_string(packed.size()) + " come back");
			if(size > 100)
			{
				check(packed.size() < in.size(), "and are fewer");
				check(!mdOsPatch::unpack(packed.data(), packed.size() / 2, in.size()), "half the stream is refused");
				check(!mdOsPatch::unpack(packed.data(), packed.size(), in.size() - 1), "more than the room there is, too");
			}
		}
		for(int i = 0; i < 2000; ++i)	// damaged streams end, and stay inside their memory
		{
			auto packed = mdOsPatch::pack(codeLike(400));
			packed[random() % packed.size()] ^= static_cast<uint8_t>(1 + random() % 255);
			const auto out = mdOsPatch::unpack(packed.data(), packed.size(), 1000);
			if(out && out->size() > 1000)
				check(false, "a damaged stream gave too much");
		}
	}

	std::string hex(const Bytes& _b) { return mdmmUpdate::toHex(mdmmUpdate::Sha256::of(_b.data(), _b.size())); }

	void patch()
	{
		std::puts("patch");
		const auto os = codeLike(20000);
		Bytes flash{1, 2, 3, 4, 5, 6, 7, 8};
		const auto packed = mdOsPatch::pack(os);
		flash.insert(flash.end(), packed.begin(), packed.end());
		flash.resize(flash.size() + 40, 0);		// room for a section that packs a little worse
		const auto second = flash.size();
		const auto data = codeLike(3000);
		flash.insert(flash.end(), data.begin(), data.end());
		Bytes official(0x800000, 0xff);
		for(size_t i = 0; i < 0x4000; ++i)
			official[i] = static_cast<uint8_t>(i);
		official[0x200000] = 0x42;
		std::copy(flash.begin(), flash.end(), official.begin() + 0x4000);

		const auto recipe = [&](const std::string& _pieces)
		{
			return R"({"schema_version":1,"source":{"flash_size":)" + std::to_string(flash.size()) + R"(,"flash_sha256":")" + hex(flash) + R"(","os_size":)"
				+ std::to_string(os.size()) + R"(,"os_sha256":")" + hex(os) + R"("},"flash":[)" + _pieces + "]}";
		};
		const auto n = [](const size_t _n) { return std::to_string(_n); };
		const auto first = R"({"kind":"packed","header":{"kind":"stock_flash","offset":0},"plain":[{"kind":"copy_os","offset":0,"length":500},{"kind":"owned","base64":"AQID"},{"kind":"copy_os","offset":503,"length":)" + n(os.size() - 503) + "}]},";
		const auto good = recipe(first + R"({"kind":"copy_flash","offset":)" + n(second) + R"(,"length":3000},{"kind":"packed","header":{"kind":"zero"},"plain":[{"kind":"owned","base64":"/+8="},{"kind":"zero","length":50}]},{"kind":"zero","length":1})");
		Bytes image;
		std::string error;
		const bool applied = mdOsPatch::apply(image, official, good, error);
		check(applied, "a patch is applied " + error);
		auto want = os;
		want[500] = 1; want[501] = 2; want[502] = 3;
		const auto at = [&](const size_t _offset) { return image.data() + 0x4000 + _offset; };
		if(image.size() == official.size())
		{
			const auto got = mdOsPatch::unpack(at(8), second - 8, 100000);
			check(got && *got == want, "the first section is the official OS with the author's bytes");
			check(!std::memcmp(at(0), flash.data(), 8), "with the official header");
			check(!std::memcmp(at(second), data.data(), data.size()), "the next section is where it was");
			Bytes last(52, 0);
			last[0] = 0xff; last[1] = 0xef;
			const auto added = mdOsPatch::unpack(at(second + 3000 + 8), 1000, 1000);
			check(added && *added == last && !at(second + 3000)[0], "the added section follows, with an empty header");
			check(!std::memcmp(image.data(), official.data(), 0x4000) && image[0x200000] == 0x42, "the boot loader and the rest of the flash are the user's");
			check(image[0xfffff] == 0xff, "the rest of the OS's flash is empty");
		}
		const auto before = image;
		const auto refused = [&](const std::string& _recipe, const Bytes& _official, const char* _what)
		{
			error.clear();
			const bool ok = !mdOsPatch::apply(image, _official, _recipe, error) && !error.empty() && image == before;
			check(ok, std::string(_what) + " is refused: " + error);
		};
		refused("{}", official, "another file");
		refused(good.substr(0, good.size() / 2), official, "half a patch");
		auto other = official;
		other[0x4100] ^= 1;
		refused(good, other, "another official OS");
		refused(good, Bytes(100), "a short image");
		refused(recipe(R"({"kind":"copy_flash","offset":10,"length":4000000})"), official, "a piece from outside the OS");
		refused(recipe(R"({"kind":"copy_os","offset":-1,"length":4})"), official, "a negative offset");
		refused(recipe(R"({"kind":"other"})"), official, "a kind of piece the editor does not know");
		refused(recipe(R"({"kind":"zero","length":2000000})"), official, "an OS too large");
		refused(recipe(first + R"({"kind":"copy_flash","offset":100,"length":3000})"), official, "a section that does not fit");
		check(!mdOsPatch::identify(good), "a made-up patch is not one the editor knows");
	}

	std::string readFile(const char* _path)
	{
		std::ifstream f(_path, std::ios::binary);
		return {std::istreambuf_iterator<char>(f), {}};
	}

	void real()
	{
		const auto* rom = std::getenv("GEARMULATOR_MM_FIRMWARE_BIN");
		const auto* path = std::getenv("GEARMULATOR_MM_PATCH_RECIPE");
		if(!path)
		{
			std::puts("skip: GEARMULATOR_MM_PATCH_RECIPE not set");
			return;
		}
		const auto json = readFile(path);
		const auto* known = mdOsPatch::identify(json);
		check(known, std::string("the recipe is known: ") + (known ? known->name : ""));
		if(!rom)
		{
			std::puts("skip: GEARMULATOR_MM_FIRMWARE_BIN not set");
			return;
		}
		const auto bytes = readFile(rom);
		const Bytes official(bytes.begin(), bytes.end());
		Bytes image;
		std::string error;
		if(!mdOsPatch::apply(image, official, json, error))
		{
			check(false, "applied to the user's image: " + error);
			return;
		}
		size_t end = md::g_osFlashEnd;
		while(end > md::g_osFlashBegin && image[end - 1] == 0xff)
			--end;
		const auto size = end - md::g_osFlashBegin;
		std::printf("  ok   applied to the user's image: OS of 0x%zx bytes, fingerprint 0x%016llx, SHA-256 %s\n", size,
			static_cast<unsigned long long>(md::fnv1a(image.data() + md::g_osFlashBegin, size)),
			mdmmUpdate::toHex(mdmmUpdate::Sha256::of(image.data() + md::g_osFlashBegin, size)).c_str());
		std::printf("  boot loader fingerprint 0x%016llx\n", static_cast<unsigned long long>(md::fnv1a(image.data(), md::g_osFlashBegin)));
		if(const auto* out = std::getenv("GEARMULATOR_MM_PATCH_IMAGE_OUT"))
			std::ofstream(out, std::ios::binary).write(reinterpret_cast<const char*>(image.data()), static_cast<std::streamsize>(image.size()));
	}
}

int main()
{
	codec();
	patch();
	real();
	std::printf("osPatchTest: %s (%d failures)\n", g_failures ? "FAIL" : "PASS", g_failures);
	return g_failures ? 1 : 0;
}
