#include "mdWavRender.h"

#include "nativeMachinedrum.h"
#include "nativeMonomachine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <type_traits>

namespace mdJucePlugin::wavRender
{
	namespace
	{
		namespace ed = elektronData;

		constexpr size_t g_rate = 44100;
		constexpr size_t g_block = 128;
		constexpr size_t g_settle = 22016;			// a multiple of the voices' control cycles: the first step lies in the middle of what they add
		constexpr size_t g_ringMax = 20 * g_rate;
		constexpr size_t g_fade = g_rate;
		constexpr size_t g_join = 441;
		constexpr float g_quiet = 1e-4f;
		constexpr float g_top = .944f;				// the page's limiter

		double stepFrames(const uint16_t _tempo) { return g_rate * 60.0 * 24.0 / _tempo / 4.0; }
		uint16_t tempo24(const int _tempo) { return static_cast<uint16_t>(std::clamp(_tempo, 30 * 24, 300 * 24)); }
		double unit(const uint8_t _multiplier)
		{
			constexpr std::array<double, 4> g_faster{1, 2, .75, 1.5};
			return 1.0 / (_multiplier < g_faster.size() ? g_faster[_multiplier] : 1);
		}

		// A row of either machine's song.
		struct Row
		{
			enum class Kind { Pattern, Go, End } kind = Kind::End;
			uint8_t pattern = 0;
			size_t target = 0;
			int repeats = 0;
			int steps = 0;			// 0: the pattern's
			int start = 0;
			int tempo = 0;			// x 24; 0: as before
		};

		struct Md
		{
			using Machine = mdNative::Machinedrum;
			static constexpr size_t g_heard = 266;	// frames from a step to its sound, measured: left out, so a hit stands on its step
			static void play(Machine& _m) { _m.pressKey("play"); }
			static void stop(Machine& _m) { _m.pressKey("stop"); }
			static uint8_t multiplier(const ed::MdPattern& _p) { return _p.tempoMultiplier; }
			static size_t rows(const ed::MdSong& _s) { return _s.rows.size(); }
			static Row row(const ed::MdSong& _s, const size_t _i)
			{
				const auto& r = _s.rows[_i];
				Row o;
				const auto kind = ed::songRowKind(r, _i);
				if(kind == ed::MdSongRowKind::Pattern)
				{
					o.kind = Row::Kind::Pattern;
					o.start = r.start;
					o.steps = r.end ? std::max(0, r.end - r.start) : 0;
					o.tempo = r.tempo == ed::MdSongRow::g_noTempo ? 0 : tempo24(r.tempo);
				}
				else if(kind == ed::MdSongRowKind::Loop || kind == ed::MdSongRowKind::Jump)
					o.kind = Row::Kind::Go;
				o.pattern = r.pattern;
				o.target = r.target;
				o.repeats = r.repeats;
				return o;
			}
		};

		struct Mm
		{
			using Machine = mdNative::Monomachine;
			static constexpr size_t g_heard = 96;
			static void play(Machine& _m) { _m.play(); }
			static void stop(Machine& _m) { _m.stop(); }
			static uint8_t multiplier(const ed::MmPattern& _p) { return _p.multiplier; }
			static size_t rows(const ed::MmSong& _s) { return ed::mmSongUsedRows(_s); }
			static Row row(const ed::MmSong& _s, const size_t _i)
			{
				namespace at = ed::mmSongRow;
				const auto& r = _s.rows[_i];
				Row o;
				if(r.pattern() < 128)
				{
					o.kind = Row::Kind::Pattern;
					o.start = r.bytes[at::g_offset];
					o.steps = r.bytes[at::g_length];
					o.tempo = r.tempo() == ed::MmSong::g_keepTempo ? 0 : tempo24(r.tempo() * 24);
				}
				else if(r.pattern() == ed::MmSong::g_loop && r.bytes[at::g_target] != _i)
					o.kind = Row::Kind::Go;
				o.pattern = r.pattern();
				o.target = r.bytes[at::g_target];
				o.repeats = r.bytes[at::g_repeats];
				return o;
			}
		};

		template<typename T> std::unique_ptr<typename T::Machine> machine(const Bytes& _content)
		{
			auto m = std::make_unique<typename T::Machine>();
			if(!_content.empty())
				(void)m->setState(_content.data(), _content.size());
			return m;
		}

		template<typename T> double steps(const typename T::Machine& _m, const uint8_t _pattern)
		{
			const auto& p = _m.pattern(_pattern);
			return p.length ? p.length : 16;
		}

		template<typename T> double pass(const typename T::Machine& _m)
		{
			const auto p = static_cast<uint8_t>(_m.status().pattern);
			return steps<T>(_m, p) * unit(T::multiplier(_m.pattern(p))) * stepFrames(tempo24(_m.tempo()));
		}

		// The rows in the order they play; one that goes back for ever ends it.
		template<typename T> double through(const typename T::Machine& _m)
		{
			const auto& song = _m.song();
			auto tempo = tempo24(_m.tempo());
			double frames = 0;
			std::map<size_t, int> left;
			for(size_t i = 0, guard = 0; guard < 20000 && i < T::rows(song); ++guard)
			{
				const auto r = T::row(song, i);
				if(r.kind == Row::Kind::End)
					break;
				if(r.kind == Row::Kind::Pattern)
				{
					if(r.tempo)
						tempo = static_cast<uint16_t>(r.tempo);
					const double n = r.steps ? r.steps : steps<T>(_m, r.pattern) - r.start;
					frames += std::max(0.0, n) * (r.repeats + 1) * unit(T::multiplier(_m.pattern(r.pattern))) * stepFrames(tempo);
					++i;
				}
				else if(r.target > i)
					i = r.target;
				else if(!r.repeats)
					break;
				else
				{
					const auto it = left.emplace(i, r.repeats).first;
					if(it->second-- > 0)
						i = r.target;
					else
					{
						left.erase(it);
						++i;
					}
				}
			}
			return frames;
		}

		template<typename T> Names namesOf(const typename T::Machine& _m)
		{
			const auto s = _m.status();
			const double bpm = std::round(tempo24(_m.tempo()) / 2.4) / 10;
			std::array<char, 40> b{};
			std::snprintf(b.data(), b.size(), "%c%02d %g BPM", 'A' + ((s.pattern >> 4) & 7), (s.pattern & 15) + 1, bpm);
			Names n;
			n.pattern = b.data();
			std::snprintf(b.data(), b.size(), "Song %02d", _m.songSlot() + 1);
			n.song = b.data();
			n.inSong = s.songMode;
			return n;
		}

		void put(Bytes& _b, const uint32_t _v, const int _bytes)
		{
			for(int i = 0; i < _bytes; ++i)
				_b.push_back(static_cast<uint8_t>(_v >> (8 * i)));
		}
		void word(Bytes& _b, const char* _s) { _b.insert(_b.end(), _s, _s + 4); }

		// Through the page's limiter (mdmm-limit, elektron/web/page/mdmmWorklet.js) into 24 bits.
		Bytes pack(const std::vector<float>& _l, const std::vector<float>& _r, const size_t _frames, const bool _loop)
		{
			Bytes b;
			b.reserve(44 + _frames * 6);
			const auto data = static_cast<uint32_t>(_frames * 6);
			word(b, "RIFF"); put(b, 36 + data, 4); word(b, "WAVE");
			word(b, "fmt "); put(b, 16, 4); put(b, 1, 2); put(b, 2, 2); put(b, g_rate, 4); put(b, g_rate * 6, 4); put(b, 6, 2); put(b, 24, 2);
			word(b, "data"); put(b, data, 4);
			const float back = 1 - std::exp(-1.0f / (.08f * g_rate));
			float g = 1;
			const auto next = [&](const size_t _i)
			{
				const float p = std::max(std::fabs(_l[_i]), std::fabs(_r[_i]));
				g += (1 - g) * back;
				if(p * g > g_top)
					g = g_top / p;
			};
			if(_loop)	// the start goes on from the end, here too
				for(size_t i = _frames > 2 * g_rate ? _frames - 2 * g_rate : 0; i < _frames; ++i)
					next(i);
			const auto sample = [&](const float _s) { put(b, static_cast<uint32_t>(std::clamp(std::lround(_s * 8388607.0f), -8388607L, 8388607L)), 3); };
			for(size_t i = 0; i < _frames; ++i)
			{
				next(i);
				sample(_l[i] * g);
				sample(_r[i] * g);
			}
			return b;
		}

		template<typename T> Result renderOf(const Job& _job, const std::function<void(double)>& _progress, const std::atomic<bool>* const _stop)
		{
			Result out;
			const auto m = machine<T>(_job.content);
			if constexpr(std::is_same_v<T, Mm>)
				m->setExtras(_job.extras);
			const auto title = namesOf<T>(*m);
			out.name = _job.song ? title.song : title.pattern;
			const double once = pass<T>(*m);
			const auto total = static_cast<size_t>(std::llround(_job.song ? through<T>(*m) : once * std::clamp(_job.times, 1, 64)));
			if(!total)
			{
				out.error = _job.song ? "The song is empty." : "There is nothing to play.";
				return out;
			}
			// a WAV holds 4 GB at most; an hour is far below it, and what the memory can take
			if(total > g_rate * 3600)
			{
				out.error = "That is longer than an hour. Export a part of it.";
				return out;
			}
			// A pattern goes round by itself: one time more, and the first is left out. In a song the ring-out is laid over the start
			// instead. No two times are quite the same where an oscillator or an LFO runs freely: the first 10 ms go over from what
			// follows the end.
			const bool round = _job.loop && !_job.song;
			const size_t before = round ? static_cast<size_t>(std::llround(once)) : 0;
			const size_t tail = round ? g_join : g_ringMax;
			const size_t last = T::g_heard + before + total, whole = last + tail, stop = round ? whole : total;
			std::vector<float> left(total + tail), right(total + tail);

			const auto tempo = tempo24(m->tempo());
			const auto sysex = [&](std::initializer_list<uint8_t> _b)
			{
				Bytes b{0xf0, 0x00, 0x20, 0x3c, static_cast<uint8_t>(_job.mono ? 3 : 2), 0x00};
				b.insert(b.end(), _b);
				b.push_back(0xf7);
				m->receive(b.data(), b.size(), 0);
			};
			sysex({0x71, 0x10, static_cast<uint8_t>(_job.song ? 1 : 0)});
			sysex({0x61, static_cast<uint8_t>(tempo >> 7), static_cast<uint8_t>(tempo & 127)});

			std::array<float, g_block> l{}, r{};
			std::array<float*, T::Machine::g_outputs> outputs{};
			outputs[0] = l.data();
			outputs[1] = r.data();
			const auto run = [&](const size_t _n)
			{
				m->render(nullptr, outputs.data(), _n);
				if(m->hasOutput())
					(void)m->takeOutput();
			};
			for(size_t n = 0; n < g_settle; n += g_block)
				run(g_block);
			T::play(*m);
			// a machine that waits for a clock from outside gets one tick of it, and goes on by its own tempo
			constexpr uint8_t tick = 0xf8;
			m->receive(&tick, 1, 0);

			size_t at = 0, quiet = 0, blocks = 0;
			bool stopped = false;
			while(at < whole)
			{
				if(at == stop && !stopped)
				{
					T::stop(*m);
					stopped = true;
				}
				const size_t n = std::min({g_block, whole - at, at < stop ? stop - at : g_block});
				run(n);
				float peak = 0;
				for(size_t k = 0; k < n; ++k)
				{
					if(at + k < T::g_heard + before)
						continue;
					const size_t to = at + k - T::g_heard - before;
					left[to] = l[k];
					right[to] = r[k];
					peak = std::max({peak, std::fabs(l[k]), std::fabs(r[k])});
				}
				at += n;
				if(!round && at >= last)
				{
					quiet = peak < g_quiet ? quiet + n : 0;
					if(quiet >= g_rate / 2)
						break;
				}
				if(!(++blocks % 64))
				{
					if(_stop && *_stop)
						return out;
					if(_progress)
						_progress(static_cast<double>(at) / static_cast<double>(whole) * .97);
				}
			}

			size_t end = total;
			if(round)
				for(size_t k = 0; k < g_join; ++k)
				{
					const float g = static_cast<float>(k) / g_join;
					left[k] = left[k] * g + left[total + k] * (1 - g);
					right[k] = right[k] * g + right[total + k] * (1 - g);
				}
			else
			{
				end = std::max(total, at - T::g_heard - quiet);
				if(quiet < g_rate / 2)	// it would sound for ever
					for(size_t k = std::max(total, end - std::min(end, g_fade)); k < end; ++k)
					{
						const float g = static_cast<float>(end - k) / g_fade;
						left[k] *= g;
						right[k] *= g;
					}
				if(_job.loop)
				{
					for(size_t k = total; k < end; ++k)
					{
						left[k % total] += left[k];
						right[k % total] += right[k];
					}
					end = total;
				}
			}
			out.wav = pack(left, right, end, _job.loop);
			out.frames = end;
			if(_progress)
				_progress(1);
			return out;
		}
	}

	Names names(const bool _mono, const Bytes& _content)
	{
		return _mono ? namesOf<Mm>(*machine<Mm>(_content)) : namesOf<Md>(*machine<Md>(_content));
	}

	Result render(const Job& _job, const std::function<void(double)>& _progress, const std::atomic<bool>* const _stop)
	{
		return _job.mono ? renderOf<Mm>(_job, _progress, _stop) : renderOf<Md>(_job, _progress, _stop);
	}
}
