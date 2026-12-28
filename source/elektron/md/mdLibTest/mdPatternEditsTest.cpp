// elektronData::patternEdits through md::DeskDevice::ramEdit and md::RamBridge, on a plain byte array laid out as each
// firmware keeps its patterns: whatever the editor makes of a pattern, the edits leave the memory holding it.
// No ROM: that the firmware plays and dumps these bytes is mdRamBridgeFirmwareTest's.
#include "mdPatternChanges.h"

#include "elektronData/patternEdits.h"
#include "mdLib/mddeskdevice.h"

#include <algorithm>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace
{
	using namespace elektronData;
	using namespace mdPatternChanges;

	void require(const bool _ok, const std::string& _what)
	{
		if(!_ok)
			throw std::runtime_error(_what);
	}

	class Memory final : public md::RamBridgeMemory
	{
	public:
		uint8_t read8(const uint32_t _addr) override
		{
			const auto it = m_bytes.find(_addr);
			return it == m_bytes.end() ? uint8_t{0} : it->second;
		}
		void write8(const uint32_t _addr, const uint8_t _value) override { m_bytes[_addr] = _value; }

		uint32_t get32(const uint32_t _addr)
		{
			uint32_t v = 0;
			for(uint32_t i = 0; i < 4; ++i)
				v = v << 8 | read8(_addr + i);
			return v;
		}
		void put32(const uint32_t _addr, const uint32_t _value)
		{
			for(uint32_t i = 0; i < 4; ++i)
				write8(_addr + i, static_cast<uint8_t>(_value >> (24 - 8 * i)));
		}

	private:
		std::unordered_map<uint32_t, uint8_t> m_bytes;
	};

	// doc/md_mm_ram_fields.md. _word(low, high, mask), _wide(address, value), _byte(address, value): each visits one field,
	// so writing and reading a pattern share the layout.
	template<typename Pattern, typename Word, typename Wide, typename Byte>
	void mdLayout(Pattern& _p, const Word& _word, const Wide& _wide, const Byte& _byte)
	{
		const uint32_t record = 0x1272c0 + _p.position * 0x896u, ext = 0x180000 + _p.position * 0x90cu, flags = 0x16bdc0 + _p.position * 0xccu;
		for(uint32_t t = 0; t < 16; ++t)
		{
			_word(record + t * 4, ext + t * 4, _p.trigs[t]);
			_wide(record + 0x40 + t * 4, _p.lockMasks[t]);
			_word(flags + 0x0c + t * 4, ext + 0x84c + t * 4, _p.trackAccent[t]);
			_word(flags + 0x4c + t * 4, ext + 0x88c + t * 4, _p.trackSlide[t]);
			_word(flags + 0x8c + t * 4, ext + 0x8cc + t * 4, _p.trackSwing[t]);
		}
		_word(record + 0x80, ext + 0x40, _p.accentPattern);
		_word(record + 0x84, ext + 0x44, _p.slidePattern);
		_word(record + 0x88, ext + 0x48, _p.swingPattern);
		_wide(record + 0x8c, _p.swingAmount);
		_byte(record + 0x90, _p.accentAmount);
		_byte(record + 0x91, _p.length);
		_byte(record + 0x92, _p.tempoMultiplier);
		_byte(record + 0x93, _p.scale);
		_byte(record + 0x94, _p.kit);
		_byte(record + 0x95, _p.lockedRows);
		_wide(flags, _p.accentEditAll);
		_wide(flags + 4, _p.slideEditAll);
		_wide(flags + 8, _p.swingEditAll);
		for(uint32_t r = 0; r < 64; ++r)
			for(uint32_t s = 0; s < 64; ++s)
				_byte(s < 32 ? record + 0x96 + r * 32 + s : ext + 0x4c + r * 32 + s - 32, _p.lockRows[r][s]);
	}

	void store(Memory& _mem, const MdPattern& _p)
	{
		mdLayout(_p, [&](const uint32_t _low, const uint32_t _high, const uint64_t _v)
		{
			_mem.put32(_low, static_cast<uint32_t>(_v));
			_mem.put32(_high, static_cast<uint32_t>(_v >> 32));
		}, [&](const uint32_t _a, const uint32_t _v) { _mem.put32(_a, _v); }, [&](const uint32_t _a, const uint8_t _v) { _mem.write8(_a, _v); });
	}

	MdPattern load(Memory& _mem, const MdPattern& _like)
	{
		auto p = _like;
		mdLayout(p, [&](const uint32_t _low, const uint32_t _high, uint64_t& _v) { _v = uint64_t{_mem.get32(_high)} << 32 | _mem.get32(_low); },
			[&](const uint32_t _a, uint32_t& _v) { _v = _mem.get32(_a); }, [&](const uint32_t _a, uint8_t& _v) { _v = _mem.read8(_a); });
		return p;
	}

	uint32_t mmRecord(const uint8_t _slot) { return 0x116ae4 + _slot * 0x1978u; }

	void store(Memory& _mem, const MmPattern& _p)
	{
		auto a = mmRecord(_p.position);
		for(const auto b : mmPatternRaw(_p))
			_mem.write8(a++, b);
	}

	MmPattern load(Memory& _mem, const MmPattern& _like)
	{
		std::vector<uint8_t> raw(MmPattern::g_rawSize);
		for(size_t i = 0; i < raw.size(); ++i)
			raw[i] = _mem.read8(mmRecord(_like.position) + static_cast<uint32_t>(i));
		auto p = mmPatternFromRaw(raw, _like.position);
		require(p.has_value(), "the MM record decodes");
		p->version = _like.version;
		p->revision = _like.revision;
		return *p;
	}

	template<typename Pattern>
	void apply(md::RamBridge& _bridge, Memory& _mem, const Pattern& _pattern, const std::vector<PatternEdit>& _edits)
	{
		// as they travel: packed into commands and back
		size_t n = 0;
		for(const auto& c : md::DeskDevice::patternEditCommands(_pattern.position, _edits))
		{
			require(c.a == _pattern.position, "the command names the pattern");
			for(size_t at = 0; at < c.size; at += md::DeskDevice::PatternEditBytes)
			{
				const auto* b = c.data.data() + at;
				const PatternEdit e{static_cast<PatternEdit::Kind>(b[0]), b[1], b[2], b[3], b[4], b[5] != 0};
				require(e == _edits.at(n++), "an edit survives its command");
				const auto ram = md::DeskDevice::ramEdit(static_cast<uint8_t>(c.a), e);
				require(ram.has_value(), "every edit has a RAM edit");
				const auto result = _bridge.apply(_mem, *ram);
				require(result == md::RamEditResult::Ok || result == md::RamEditResult::NoChange, "the machine's memory takes edit kind "
					+ std::to_string(static_cast<int>(e.kind)) + " (result " + std::to_string(static_cast<int>(result)) + ")");
			}
		}
		require(n == _edits.size(), "every edit travels");
	}

	template<typename Pattern>
	void randomEdits(const md::MachineModel _model, const Pattern& _start, const uint32_t _seed, const uint8_t _length)
	{
		Rng rng(_seed);
		md::RamBridge bridge(_model);
		Memory mem;
		auto shown = _start;
		shown.length = _length;
		store(mem, shown);
		auto held = shown;	// what the editor takes the machine to hold
		size_t edits = 0, dumps = 0;
		for(int round = 0; round < 700; ++round)
		{
			for(int n = 1 + pick(rng, 4); n; --n)
				shown = change(rng, shown);
			const auto plan = patternEdits(held, shown);
			if(plan)
			{
				apply(bridge, mem, shown, *plan);
				edits += plan->size();
			}
			else
			{
				++dumps;
				store(mem, shown);
			}
			require(samePattern(load(mem, shown), shown), "round " + std::to_string(round) + ", seed " + std::to_string(_seed) + ", length "
				+ std::to_string(_length) + ": the memory holds the pattern shown");
			held = round % 5 ? shown : load(mem, shown);	// now and then a read-back
		}
		std::printf("%s length %2d seed %u: %zu edits, %zu of 700 changes as dumps\n",
			_model == md::MachineModel::Monomachine ? "MM" : "MD", _length, _seed, edits, dumps);
		require(edits > 700, "edits were made");
		require(dumps < 35, "almost every change goes as edits");
	}

	void dumpsStay()
	{
		const auto md = emptyMd();
		const auto needsDump = [&](const char* _what, auto _change)
		{
			auto p = md;
			_change(p);
			require(!patternEdits(md, p), std::string("MD ") + _what + " goes as a dump");
		};
		needsDump("length", [](MdPattern& _p) { _p.length = 12; });
		needsDump("scale", [](MdPattern& _p) { _p.scale = 3; });
		needsDump("tempo multiplier", [](MdPattern& _p) { _p.tempoMultiplier = 1; });
		needsDump("kit", [](MdPattern& _p) { _p.kit = 9; });
		needsDump("a swing no percentage gives", [](MdPattern& _p) { _p.swingAmount = 7; });
		needsDump("a pattern filled", [](MdPattern& _p) { _p.trigs.fill(~uint64_t{0}); });
		require(patternEdits(md, md) && patternEdits(md, md)->empty(), "no difference, no edits");
		const auto mm = emptyMm();
		const auto mmNeedsDump = [&](const char* _what, auto _change)
		{
			auto p = mm;
			_change(p);
			require(!patternEdits(mm, p), std::string("MM ") + _what + " goes as a dump");
		};
		mmNeedsDump("length", [](MmPattern& _p) { _p.length = 12; });
		mmNeedsDump("a MIDI trig", [](MmPattern& _p) { _p.midiTrig[0] = 1; });
		mmNeedsDump("a MIDI note", [](MmPattern& _p) { _p.midiNoteCount = 1; _p.midiNotes[0] = 0x7800; });
		mmNeedsDump("a chord", [](MmPattern& _p) { _p.chord[0] = 1; });
		mmNeedsDump("the arpeggiator", [](MmPattern& _p) { _p.arp.speed[0] = 9; });
		mmNeedsDump("the transpose", [](MmPattern& _p) { _p.patternTranspose = 3; });
	}

	// A new trig with a lock: the lock is there before the trig can play; a trig that goes takes its locks first.
	void order()
	{
		const auto before = emptyMd();
		const auto after = *withLock(withTrig(before, 2, 5, true), 2, 7, 5, 99);
		const auto on = patternEdits(before, after);
		require(on && on->size() == 2 && (*on)[0].kind == PatternEdit::Kind::Lock && (*on)[1].kind == PatternEdit::Kind::Trig, "lock, then trig");
		const auto off = patternEdits(after, before);
		require(off && off->size() == 2 && (*off)[0].kind == PatternEdit::Kind::Unlock && (*off)[1].kind == PatternEdit::Kind::Trig, "unlock, then trig off");
	}

	void mirror()
	{
		PatternMirror<MdPattern> m;
		auto p = emptyMd();
		const auto next = withTrig(p, 0, 0, true);
		require(!m.editsTo(next), "nothing known: a dump");
		m.hold(p);
		require(m.editsTo(next) && !m.sentDirect(p.position), "known: edits");
		m.sent(next, true);
		require(m.sentDirect(p.position) && m.editsTo(next)->empty(), "sent as edits: the machine holds it");
		m.sent(p, false);
		require(!m.sentDirect(p.position), "sent as a dump");
		m.forget(p.position);
		require(!m.editsTo(next), "written by something else: a dump");
	}
}

int main()
{
	try
	{
		dumpsStay();
		order();
		mirror();
		for(const uint8_t length : {16, 32, 48, 64, 12, 45})
		{
			auto p = emptyMd();
			p.scale = static_cast<uint8_t>((length - 1) / 16);
			randomEdits(md::MachineModel::Machinedrum, p, length * 31u, length);
			randomEdits(md::MachineModel::Monomachine, emptyMm(), length * 17u, length);
		}
	}
	catch(const std::exception& e)
	{
		std::printf("FAIL: %s\n", e.what());
		return 1;
	}
	std::puts("PASS");
	return 0;
}
