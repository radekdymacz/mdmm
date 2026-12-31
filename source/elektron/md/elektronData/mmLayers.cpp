#include "mmLayers.h"

#include "mmDump.h"
#include "mmMachines.h"

#include <algorithm>

namespace elektronData
{
	namespace
	{
		using Bytes = std::vector<uint8_t>;

		constexpr uint8_t g_id = 0x7d;

		std::optional<std::vector<Bytes>> dumpsOf(const Bytes& _m)
		{
			if(mmOwnKind(_m) != MmOwn::Document)
				return std::nullopt;
			std::vector<Bytes> dumps;
			for(size_t at = g_mmOwnData; at + 1 < _m.size();)
			{
				if(_m.size() - at < 4)
					return std::nullopt;
				const auto size = static_cast<size_t>(_m[at] << 14 | _m[at + 1] << 7 | _m[at + 2]);
				at += 3;
				if(size > _m.size() - 1 - at)
					return std::nullopt;
				Bytes d{0xf0};
				d.insert(d.end(), _m.begin() + static_cast<std::ptrdiff_t>(at), _m.begin() + static_cast<std::ptrdiff_t>(at + size));
				d.push_back(0xf7);
				dumps.push_back(std::move(d));
				at += size;
			}
			return dumps;
		}

		template<typename Doc, typename Encode>
		Bytes encodeAll(const Doc& _doc, const Encode& _encode)
		{
			if(!mmUsesLayers(_doc))
				return _encode(_doc);
			Bytes data;
			const auto add = [&](const Bytes& _dump)
			{
				const auto size = _dump.size() - 2;
				for(const int shift : {14, 7, 0})
					data.push_back(static_cast<uint8_t>((size >> shift) & 0x7f));
				data.insert(data.end(), _dump.begin() + 1, _dump.end() - 1);
			};
			add(_encode(_doc));
			for(size_t i = 0; i < mmLayersKept(_doc); ++i)
				add(_encode(_doc.more[i]));
			return mmOwn(MmOwn::Document, data);
		}

		template<typename Doc, typename Decode>
		std::optional<Doc> decodeAll(const Bytes& _m, const Decode& _decode)
		{
			const auto dumps = dumpsOf(_m);
			if(!dumps)
			{
				auto doc = _decode(_m);
				if(doc)
					mmAddLayers(*doc);
				return doc;
			}
			if(dumps->size() == 1)		// said to be all there is (mmDocument)
				return decodeAll<Doc>(dumps->front(), _decode);
			auto doc = _decode(dumps->front());
			if(!doc || (dumps->size() != 1 + g_mmLayers && dumps->size() != 1 + mmLayersIn(*doc)))
				return std::nullopt;
			for(size_t i = 1; i < dumps->size(); ++i)
			{
				auto layer = _decode((*dumps)[i]);
				if(!layer)
					return std::nullopt;
				doc->more.push_back(std::move(*layer));
			}
			mmAddLayers(*doc);
			mmSyncLayers(*doc);
			return doc;
		}

		// What of a song row belongs to its tracks: the synth tracks' mutes and transposes.
		MmSongRow layerRow(const MmSongRow& _of, const MmSongRow& _tracks)
		{
			auto r = _of;
			r.bytes[mmSongRow::g_mutes] = _tracks.bytes[mmSongRow::g_mutes];
			r.bytes[mmSongRow::g_midiMutes] = 0;
			for(size_t t = 0; t < 6; ++t)
			{
				r.bytes[mmSongRow::g_trackTranspose + t] = _tracks.bytes[mmSongRow::g_trackTranspose + t];
				r.bytes[mmSongRow::g_midiTranspose + t] = 0;
			}
			return r;
		}
	}

	// ---- blank layers ----

	MmKit mmBlankLayer(const MmKit& _of)
	{
		using Page = std::array<uint8_t, 8>;
		constexpr uint8_t gndSin = 1;
		// what the editor and our engine start a new machine at
		constexpr Page lfo{0, mmEnumValue(4, 8), 0, 0, 0, 64, 0, 0};
		std::array<Page, 7> pages{{{}, {0, 0, 64, 64, 64, 64, 64, 0}, {0, 127, 0, 0, 0, 32, 64, 64}, {64, 64, 0, 64, 64, 28, 0, 127}, lfo, lfo, lfo}};
		for(size_t i = 0; i < 8; ++i)
			if(*mmMachine(gndSin)->synth[i])
				pages[0][i] = 64;
		MmKit k;
		k.version = _of.version;
		k.revision = _of.revision;
		for(size_t t = 0; t < MmKit::g_tracks; ++t)
		{
			k.machines[t] = gndSin;
			k.levels[t] = 100;
			k.tracks[t].pages = pages;
			k.tracks[t].midi = {6, 100, 64, 0, 0, 0, 0, 0};
			k.tracks[t].multiEnv = {0, 0, 127, 127, 0, 0};
			mmSetKitOutputs(k, t, 1);
			// JOY R/L bends two semitones
			k.assignDest[t][0] = 1;
			k.assignAdd[t][0] = 63;
		}
		k.trigPos.fill(MmKit::g_noTrigPos);
		k.position = _of.position;
		k.name = _of.name;
		return k;
	}

	MmKit mmBlankLayer(const MmKit& _of, const size_t _layer)
	{
		auto k = mmBlankLayer(_of);
		if(_layer >= g_mmLayers)
			for(auto& t : k.tracks)
			{
				t.midi = g_mmSecondStart;
				t.multiEnv = g_mmTextureStart;
			}
		return k;
	}

	MmPattern mmBlankLayer(const MmPattern& _of)
	{
		MmPattern p;
		p.version = _of.version;
		p.revision = _of.revision;
		p.position = _of.position;
		p.length = _of.length;
		p.multiplier = _of.multiplier;
		p.kit = _of.kit;
		p.swingAmount = _of.swingAmount;
		p.patternTranspose = _of.patternTranspose;
		for(auto& t : p.notes)
			t.fill(MmPattern::g_noNote);
		for(auto& r : p.lockRows)
			r.fill(MmPattern::g_noLock);
		p.midiNotes.fill(0xffff);
		p.chordNotes.fill(0xffff);
		p.swing.fill(0xaaaaaaaaaaaaaaaaull);
		p.midiSwing = p.swing;
		for(auto* a : {&p.arp, &p.midiArp})
		{
			a->speed.fill(5);
			a->length.fill(8);
			for(auto& s : a->steps)
				s.fill(0x40);
		}
		p.arp.trigs.fill(7);
		return p;
	}

	MmSong mmBlankLayer(const MmSong& _of)
	{
		MmSong s;
		s.version = _of.version;
		s.revision = _of.revision;
		s.position = _of.position;
		s.name = _of.name;
		s.x0e = _of.x0e;
		for(size_t i = 0; i < MmSong::g_rows; ++i)
			s.rows[i] = layerRow(_of.rows[i], {});
		return s;
	}

	// ---- the shared values ----

	void mmSyncLayers(MmKit& _k)
	{
		for(auto& l : _k.more)
		{
			l.version = _k.version;
			l.revision = _k.revision;
			l.position = _k.position;
			l.name = _k.name;
		}
	}

	void mmSyncLayers(MmPattern& _p)
	{
		for(auto& l : _p.more)
		{
			l.version = _p.version;
			l.revision = _p.revision;
			l.position = _p.position;
			l.length = _p.length;
			l.multiplier = _p.multiplier;
			l.kit = _p.kit;
			l.swingAmount = _p.swingAmount;
			l.patternTranspose = _p.patternTranspose;
		}
	}

	void mmSyncLayers(MmSong& _s)
	{
		for(auto& l : _s.more)
		{
			l.version = _s.version;
			l.revision = _s.revision;
			l.position = _s.position;
			l.name = _s.name;
			l.x0e = _s.x0e;
			for(size_t i = 0; i < MmSong::g_rows; ++i)
				l.rows[i] = layerRow(_s.rows[i], l.rows[i]);
		}
	}

	std::vector<uint8_t> mmKitRawAll(const MmKit& _kit)
	{
		auto raw = mmKitRaw(_kit);
		for(const auto& l : _kit.more)
		{
			const auto more = mmKitRaw(l);
			raw.insert(raw.end(), more.begin(), more.end());
		}
		return raw;
	}

	std::optional<MmKit> mmKitFromRawAll(const std::vector<uint8_t>& _raw, const uint8_t _position)
	{
		constexpr auto size = static_cast<std::ptrdiff_t>(MmKit::g_rawSize);
		const auto layers = _raw.size() / MmKit::g_rawSize - 1;
		if(_raw.size() % MmKit::g_rawSize || (layers != g_mmLayers && layers != g_mmKitLayers))
			return mmKitFromRaw(_raw, _position);
		auto k = mmKitFromRaw({_raw.begin(), _raw.begin() + size}, _position);
		for(size_t i = 1; k && i <= layers; ++i)
		{
			const auto at = _raw.begin() + size * static_cast<std::ptrdiff_t>(i);
			k->more.push_back(*mmKitFromRaw({at, at + size}, _position));
		}
		if(k)
			mmAddLayers(*k);
		return k;
	}

	// ---- messages ----

	std::vector<uint8_t> mmChannelFor(const uint8_t _track, const uint8_t _status, const uint8_t _data1, const uint8_t _data2)
	{
		return mmOwn(MmOwn::Channel, {_track, static_cast<uint8_t>((_status >> 4) & 7), static_cast<uint8_t>(_data1 & 0x7f), static_cast<uint8_t>(_data2 & 0x7f)});
	}

	std::vector<uint8_t> mmOwn(const MmOwn _kind, const std::vector<uint8_t>& _data)
	{
		Bytes m{0xf0, g_id, 'M', 'M', static_cast<uint8_t>(_kind)};
		m.reserve(m.size() + _data.size() + 1);
		for(const auto b : _data)
			m.push_back(b & 0x7f);
		m.push_back(0xf7);
		return m;
	}

	std::vector<uint8_t> mmOwnSolo(const bool _on, const uint32_t _tracks, const uint32_t _mutes)
	{
		Bytes data{static_cast<uint8_t>(_on ? 1 : 0)};
		for(const auto mask : {_tracks, _mutes})
			for(int i = 0; i < 4; ++i)
				data.push_back(static_cast<uint8_t>((mask >> (7 * i)) & 127));
		return mmOwn(MmOwn::Solo, data);
	}

	std::optional<MmOwn> mmOwnKind(const std::vector<uint8_t>& _m)
	{
		if(_m.size() < g_mmOwnData + 1 || _m[0] != 0xf0 || _m[1] != g_id || _m[2] != 'M' || _m[3] != 'M' || _m.back() != 0xf7
			|| _m[4] < static_cast<uint8_t>(MmOwn::Document) || _m[4] > static_cast<uint8_t>(MmOwn::Unrecorded))
			return std::nullopt;
		return static_cast<MmOwn>(_m[4]);
	}

	std::vector<uint8_t> encodeMmPatternAll(const MmPattern& _p) { return encodeAll(_p, encodeMmPattern); }
	std::vector<uint8_t> encodeMmKitAll(const MmKit& _k) { return encodeAll(_k, encodeMmKit); }
	std::vector<uint8_t> encodeMmSongAll(const MmSong& _s) { return encodeAll(_s, encodeMmSong); }
	std::optional<MmPattern> decodeMmPatternAll(const std::vector<uint8_t>& _m) { return decodeAll<MmPattern>(_m, decodeMmPattern); }
	std::optional<MmKit> decodeMmKitAll(const std::vector<uint8_t>& _m) { return decodeAll<MmKit>(_m, decodeMmKit); }
	std::optional<MmSong> decodeMmSongAll(const std::vector<uint8_t>& _m) { return decodeAll<MmSong>(_m, decodeMmSong); }

	std::vector<uint8_t> mmDocument(const std::vector<uint8_t>& _all)
	{
		if(mmOwnKind(_all) == MmOwn::Document || _all.size() < 2)
			return _all;
		const auto n = _all.size() - 2;
		Bytes data{static_cast<uint8_t>(n >> 14 & 127), static_cast<uint8_t>(n >> 7 & 127), static_cast<uint8_t>(n & 127)};
		data.insert(data.end(), _all.begin() + 1, _all.end() - 1);
		return mmOwn(MmOwn::Document, data);
	}

	std::vector<uint8_t> mmFirstDump(const std::vector<uint8_t>& _m)
	{
		const auto dumps = dumpsOf(_m);
		return !dumps ? _m : dumps->empty() ? Bytes{} : dumps->front();
	}

	bool mmSameDocument(const std::vector<uint8_t>& _a, const std::vector<uint8_t>& _b)
	{
		if(_a == _b)
			return true;
		const auto a = dumpsOf(_a).value_or(std::vector<Bytes>{_a}), b = dumpsOf(_b).value_or(std::vector<Bytes>{_b});
		return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const Bytes& _x, const Bytes& _y)
		{
			const auto x = unpackMmDump(_x), y = unpackMmDump(_y);
			return x && y && *x == *y;
		});
	}
}
