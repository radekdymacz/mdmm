#pragma once

#include "mmKit.h"
#include "mmPattern.h"
#include "mmSong.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace elektronData
{
	// Tracks 7-16 of our own engine's Monomachine. The machine has six tracks and its documents hold six; the ten more are
	// kept beside them, in layers of six in the same form (MmPattern::more, MmKit::more, MmSong::more: layer 1 is T7-T12,
	// layer 2 T13-T16, whose last two tracks are not used). A document without layers is the machine's own: the ROM engine
	// and a real Monomachine never see one, and what a layered document gives them is its first six tracks, byte for byte.
	// Each layer has its own lock rows and chord notes. A layer's MIDI tracks and its shared values (name, length, speed, kit
	// link, ...) are not used: the shared ones repeat the document's (mmSyncLayers).
	constexpr size_t g_mmLayers = 2;
	constexpr size_t g_mmMoreTracks = 10;
	constexpr size_t g_mmAllTracks = 6 + g_mmMoreTracks;

	// The editor numbers tracks 0-5 the synth tracks, 6-11 the MIDI tracks, 12-21 T7-T16.
	constexpr int g_mmMoreFirst = 12;
	constexpr int g_mmTrackEnd = g_mmMoreFirst + static_cast<int>(g_mmMoreTracks);
	constexpr bool mmIsMore(const int _t) { return _t >= g_mmMoreFirst && _t < g_mmTrackEnd; }
	constexpr bool mmIsSynth(const int _t) { return (_t >= 0 && _t < 6) || mmIsMore(_t); }
	// A synth track's place among all sixteen (0-15), and back.
	constexpr int mmPlaceOf(const int _t) { return _t < 6 ? _t : _t - 6; }
	constexpr int mmTrackAt(const int _place) { return _place < 6 ? _place : _place + 6; }
	// Track t of T7-T16: its layer (an index into more) and its track there.
	constexpr size_t mmLayerOf(const int _t) { return static_cast<size_t>(_t - g_mmMoreFirst) / 6; }
	constexpr size_t mmLayerTrack(const int _t) { return static_cast<size_t>(_t - g_mmMoreFirst) % 6; }

	// The layers a document gets that has none: GND-SIN at its start values and no notes, so they are silent.
	MmKit mmBlankLayer(const MmKit& _of);
	MmPattern mmBlankLayer(const MmPattern& _of);
	MmSong mmBlankLayer(const MmSong& _of);

	template<typename Doc> void mmAddLayers(Doc& _doc)
	{
		if(_doc.more.size() == g_mmLayers)
			return;
		_doc.more.clear();
		_doc.more.assign(g_mmLayers, mmBlankLayer(_doc));
	}
	// The document as the machine has it: T1-T6.
	template<typename Doc> Doc mmMachinePart(Doc _doc)
	{
		_doc.more.clear();
		return _doc;
	}
	// Do T7-T16 hold anything?
	template<typename Doc> bool mmUsesLayers(const Doc& _doc)
	{
		if(_doc.more.empty())
			return false;
		const auto blank = mmBlankLayer(_doc);
		for(const auto& l : _doc.more)
			if(l != blank)
				return true;
		return false;
	}
	// The values a document has once, repeated in its layers.
	void mmSyncLayers(MmKit& _kit);
	void mmSyncLayers(MmPattern& _pattern);
	void mmSyncLayers(MmSong& _song);

	// A kit's bytes with its layers behind them.
	std::vector<uint8_t> mmKitRawAll(const MmKit& _kit);
	std::optional<MmKit> mmKitFromRawAll(const std::vector<uint8_t>& _raw, uint8_t _position);

	// ---- the messages only our own engine takes: F0 7D 'M' 'M' <kind> ... F7 (7D: not a manufacturer's number) ----
	enum class MmOwn : uint8_t
	{
		Document = 1,	// a document's dump and its layers' dumps, each: length (3 x 7 bits, high first), its bytes without F0 and F7
		Request,		// a dump request's command and slot, answered with a Document
		Channel,		// track, status >> 4 & 7, two data bytes: a channel message for a track that has no channel
		Param,			// track, page, index, value (7 the level, 8 the mute)
		Nrpn,			// track, parameter, value
		Machine,		// track, machine, init, as 0x5B
		Routing,		// track, outputs, input, as 0x5C
		Select,			// track: the one in focus
		PlayFrom,		// song position (sixteenths, 2 x 7 bits, low first): plays from there, whatever TRANSPORT says about MIDI
		Solo,			// 1 while a solo holds, else 0; the tracks heard alone, the person's mutes (each 4 x 7 bits, low first, bit n: track n)
		Unrecorded		// (track, page, index, value) again and again: these values follow within half a second, as an Undo's: LIVE RECORDING makes no locks of them
	};
	// Tracks are the editor's numbers.
	std::vector<uint8_t> mmOwn(MmOwn _kind, const std::vector<uint8_t>& _data);
	// a channel message (its status with any channel) for T7-T16
	std::vector<uint8_t> mmChannelFor(uint8_t _track, uint8_t _status, uint8_t _data1, uint8_t _data2);
	// The solo of MmOwn::Solo and mdOwnSolo: the tracks heard alone (none: the solo is on the other machine) and the mutes the
	// person had before it, which the engine takes when a solo of its own tracks begins.
	std::vector<uint8_t> mmOwnSolo(bool _on, uint32_t _tracks, uint32_t _mutes);
	std::optional<MmOwn> mmOwnKind(const std::vector<uint8_t>& _sysex);
	constexpr size_t g_mmOwnData = 5;	// where a message's data begins

	// A document as our own engine and its projects keep it: a Document message, or the machine's own dump when T7-T16 are
	// blank. The readers take both; what they return always has its layers.
	std::vector<uint8_t> encodeMmPatternAll(const MmPattern& _pattern);
	std::vector<uint8_t> encodeMmKitAll(const MmKit& _kit);
	std::vector<uint8_t> encodeMmSongAll(const MmSong& _song);
	std::optional<MmPattern> decodeMmPatternAll(const std::vector<uint8_t>& _sysex);
	std::optional<MmKit> decodeMmKitAll(const std::vector<uint8_t>& _sysex);
	std::optional<MmSong> decodeMmSongAll(const std::vector<uint8_t>& _sysex);
	// What an encoder above gave, always as a Document message: the answer to a Request, so the reader knows that a dump alone
	// is the whole document and not the machine's six tracks of it.
	std::vector<uint8_t> mmDocument(const std::vector<uint8_t>& _all);
	// The machine's dump a message holds (a Document's first, or the message itself).
	std::vector<uint8_t> mmFirstDump(const std::vector<uint8_t>& _sysex);
	// Do two messages hold the same document, however each was encoded?
	bool mmSameDocument(const std::vector<uint8_t>& _a, const std::vector<uint8_t>& _b);
}
