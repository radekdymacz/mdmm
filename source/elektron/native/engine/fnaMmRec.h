#pragma once

// REC-PLAY, machine 40: our own, no machine of the original has it. It plays a recording (fnaRecordings.h) through the
// Monomachine's track chain, at the pitch of the note, from a place that can differ with every note.
//
// Words, 24 bit, a knob's 0..127 in the top seven: y4 REC (which recording), y5 STRT (where it starts), y6 RAND (how far the
// start of each note strays), y7 LOOP (0 plays it once; from there on the length of the loop), y8 KEY (how much the note
// moves the pitch), y9 REV (from half on: backwards). The pitch word x(-0x27) has the note, glide, LFOs and TUNE.
// State: x(0x10) the recording + 1, x/y(0x11) the position (frames, 24-bit fraction), x(0x12) the loop's start, y(0x12) its
// length (0: none), x(0x13) the fade's length, y(0x13) 1 once the loop has gone round, x(0x14) the random word.

#include "fnaMmDsp.h"
#include "fnaMmRecord.h"
#include "fnaRecordings.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace fna::mm
{
	struct RecPlay
	{
		static constexpr int32_t g_full = 0x800000;
		static constexpr int g_pitchZero = 341;		// the pitch word of MIDI note 0 with TUNE in the middle: TUNE adds two semitones there
		static constexpr float g_level = 0.5f;

		static double knob(const Record& _r, const int _word) { return std::clamp(_r.y(_word) / (127.0 * 65536.0), 0.0, 1.0); }

		static size_t setOf(const Record& _r)
		{
			const auto v = std::clamp(_r.y(4), 0, g_full - 1);
			return static_cast<size_t>((static_cast<int64_t>(v) * static_cast<int64_t>(Recordings::setCount)) >> 23);
		}

		// The note that sounds, in cents of a MIDI note number.
		static double noteOf(const Record& _r) { return (_r.x(-0x27) - g_pitchZero) * (1200.0 / 2048.0); }

		static void init(Record& _r)
		{
			static std::atomic<uint32_t> seeds{1};
			for(int i = 0x10; i <= 0x14; ++i)
				_r.x(i) = _r.y(i) = 0;
			_r.x(0x14) = static_cast<int32_t>((seeds.fetch_add(1) * 0x9e3779u) & 0x7fffff) | 1;	// two voices never stray alike
		}

		static double random(Record& _r)
		{
			auto s = static_cast<uint32_t>(_r.x(0x14));
			s = (s * 1140671485u + 12820163u) & 0xffffff;
			_r.x(0x14) = static_cast<int32_t>(s);
			return s / 16777216.0;
		}

		// The recording is chosen by the note that was asked for, not by where a glide stands.
		static void trigger(Record& _r)
		{
			_r.x(0x10) = 0;
			const auto* const all = recordings();
			if(!all)
				return;
			const auto set = setOf(_r);
			const auto& of = all->sets[set];
			const auto* const rec = all->find(set, static_cast<int>(_r.y(1) * (1200.0 / 2048.0)));
			if(!rec || rec->pcm.size() < 64)
				return;
			const auto frames = static_cast<double>(rec->pcm.size());
			const auto stray = random(_r) * knob(_r, 6);
			const auto start = std::floor(std::min(knob(_r, 5) * 0.9 + stray * 0.8, 0.9) * frames);
			const auto rest = frames - start;
			const auto loop = knob(_r, 7);
			const auto length = loop > 0 ? std::floor(rest * (0.05 + 0.45 * loop)) : 0.0;
			_r.x(0x10) = static_cast<int32_t>(rec - of.data()) + 1;
			_r.y(0x10) = static_cast<int32_t>(set);
			_r.x(0x11) = static_cast<int32_t>(start);
			_r.y(0x11) = 0;
			_r.x(0x12) = static_cast<int32_t>(start + std::floor(rest * 0.3));
			_r.y(0x12) = static_cast<int32_t>(length);
			_r.x(0x13) = static_cast<int32_t>(std::floor(length * 0.35));
			_r.y(0x13) = 0;
		}

		// Between four samples (Hermite), outside of the recording silence.
		static float read(const Recording& _rec, const bool _backwards, const double _at)
		{
			const auto count = static_cast<int64_t>(_rec.pcm.size());
			const auto whole = static_cast<int64_t>(_at);
			const auto f = static_cast<float>(_at - static_cast<double>(whole));
			const auto at = [&](const int64_t _i) -> float
			{
				if(_i < 0 || _i >= count)
					return 0.0f;
				return _rec.pcm[static_cast<size_t>(_backwards ? count - 1 - _i : _i)];
			};
			const auto a = at(whole - 1), b = at(whole), c = at(whole + 1), d = at(whole + 2);
			const auto c1 = 0.5f * (c - a), c2 = a - 2.5f * b + 2.0f * c - 0.5f * d, c3 = 0.5f * (d - a) + 1.5f * (b - c);
			return ((c3 * f + c2) * f + c1) * f + b;
		}

		static void render(Record& _r, int32_t* _out)
		{
			const auto* const all = recordings();
			if(!all || !_r.x(0x10))
			{
				std::fill_n(_out, blockWords, 0);
				return;
			}
			const auto& rec = all->sets[static_cast<size_t>(_r.y(0x10))][static_cast<size_t>(_r.x(0x10) - 1)];
			const auto key = knob(_r, 8);
			const auto cents = (noteOf(_r) - rec.note) * key;
			const auto step = std::min(std::exp2(cents / 1200.0) * (Recordings::rate / 44100.0), 16.0);
			const auto backwards = _r.y(9) >= g_full / 2;
			const auto frames = static_cast<double>(rec.pcm.size());
			const double start = _r.x(0x12), length = _r.y(0x12), fade = _r.x(0x13);
			auto pos = _r.x(0x11) + static_cast<double>(_r.y(0x11) & 0xffffff) / 16777216.0;
			constexpr auto gain = static_cast<float>(Recordings::gain) * g_level * 256.0f;
			for(size_t i = 0; i < blockFrames; ++i)
			{
				if(length > 0 && pos >= start + length)
				{
					pos -= length * std::floor((pos - start) / length);
					_r.y(0x13) = 1;
				}
				if(pos >= frames)
				{
					_r.x(0x10) = 0;
					std::fill(_out + 2 * i, _out + blockWords, 0);
					return;
				}
				auto v = read(rec, backwards, pos);
				if(_r.y(0x13) && pos < start + fade)	// what would have come next goes on under the loop's start
				{
					const auto in = static_cast<float>((pos - start) / fade);
					v = v * std::sqrt(in) + read(rec, backwards, pos + length) * std::sqrt(1.0f - in);
				}
				const auto word = static_cast<int32_t>(std::clamp(v * gain, -8388607.0f, 8388607.0f));
				_out[2 * i] = _out[2 * i + 1] = word;
				pos += step;
			}
			const auto whole = std::floor(pos);
			_r.x(0x11) = static_cast<int32_t>(whole);
			_r.y(0x11) = static_cast<int32_t>((pos - whole) * 16777216.0);
		}
	};
}
