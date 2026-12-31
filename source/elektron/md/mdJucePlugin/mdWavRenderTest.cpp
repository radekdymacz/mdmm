// Export as WAV (mdWavRender.h) on our own engine, no ROM: the file's length, its seam, its end, and what it says it is.
#include "mdWavRender.h"

#include "nativeMachinedrum.h"
#include "nativeMonomachine.h"

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>

namespace
{
	int g_failed = 0;

	void check(const bool _ok, const std::string& _what)
	{
		if(_ok)
			return;
		++g_failed;
		std::cout << "FAILED: " << _what << '\n';
	}

	uint32_t get(const std::vector<uint8_t>& _b, const size_t _at, const int _bytes)
	{
		uint32_t v = 0;
		for(int i = 0; i < _bytes; ++i)
			v |= uint32_t{_b[_at + static_cast<size_t>(i)]} << (8 * i);
		return v;
	}

	double sample(const std::vector<uint8_t>& _b, const size_t _frame, const size_t _channel = 0)
	{
		const auto v = static_cast<int32_t>(get(_b, 44 + _frame * 6 + _channel * 3, 3) << 8) >> 8;
		return v / 8388608.0;
	}

	double loudest(const std::vector<uint8_t>& _b, const size_t _from, const size_t _to)
	{
		double p = 0;
		for(size_t i = _from; i < _to; ++i)
			p = std::max({p, std::fabs(sample(_b, i)), std::fabs(sample(_b, i, 1))});
		return p;
	}

	// A01 twice, the whole round once more, END: four times 16 steps at 125 BPM.
	std::vector<uint8_t> songDump(const mdNative::Machinedrum&)
	{
		elektronData::MdSong s;
		elektronData::MdSongRow a, loop;
		a.pattern = 0;
		a.repeats = 1;
		loop.pattern = elektronData::MdSongRow::g_loopRow;
		loop.repeats = 1;
		loop.target = 0;
		s.rows = {a, loop, elektronData::MdSongRow{}};
		return elektronData::encodeMdSong(s);
	}
	std::vector<uint8_t> songDump(const mdNative::Monomachine&)
	{
		namespace at = elektronData::mmSongRow;
		elektronData::MmSong s;
		for(auto& r : s.rows)
		{
			r.bytes[at::g_pattern] = elektronData::MmSong::g_end;
			r.bytes[at::g_tempo] = r.bytes[at::g_tempo + 1] = 0xff;
		}
		s.rows[0].bytes[at::g_pattern] = 0;
		s.rows[0].bytes[at::g_repeats] = 1;
		s.rows[0].bytes[at::g_length] = 16;
		s.rows[1].bytes[at::g_pattern] = elektronData::MmSong::g_loop;
		s.rows[1].bytes[at::g_repeats] = 1;
		return elektronData::encodeMmSong(s);
	}

	template<typename Machine> void run(const bool _mono, const std::string& _name, const std::string& _keep)
	{
		using namespace mdJucePlugin;
		Machine m;
		std::vector<uint8_t> content;
		m.getState(content);
		const auto names = wavRender::names(_mono, content);
		std::cout << _name << ": " << names.pattern << ", " << names.song << '\n';
		check(names.pattern.size() > 7 && names.pattern.substr(names.pattern.size() - 4) == " BPM" && names.song.rfind("Song ", 0) == 0, _name + ": the names");

		wavRender::Job job;
		job.mono = _mono;
		job.content = content;
		job.times = 1;
		const auto one = wavRender::render(job);
		job.times = 2;
		double part = 0;
		bool forward = true;
		const auto two = wavRender::render(job, [&](const double _p) { forward = forward && _p >= part; part = _p; });
		check(one.error.empty() && one.frames && !one.wav.empty(), _name + ": the pattern once: " + one.error);
		if(one.wav.empty() || two.wav.empty())
			return;
		check(one.name == names.pattern, _name + ": the file has the pattern's name");
		check(forward && part == 1, _name + ": the progress goes on to its end");
		check(std::llabs(static_cast<long long>(two.frames) - 2 * static_cast<long long>(one.frames)) <= 1, _name + ": twice is twice as long");
		const auto& w = two.wav;
		check(w.size() == 44 + two.frames * 6 && get(w, 40, 4) == two.frames * 6 && get(w, 24, 4) == 44100 && get(w, 34, 2) == 24 && get(w, 22, 2) == 2, _name + ": its header");
		const auto peak = loudest(w, 0, two.frames);
		check(peak > .02 && peak <= .945, _name + ": it sounds, under the limit: " + std::to_string(peak));
		// the seam: no step larger than the sound's own
		double inside = 0;
		for(size_t i = 1; i < two.frames; ++i)
			inside = std::max(inside, std::fabs(sample(w, i) - sample(w, i - 1)));
		check(std::fabs(sample(w, 0) - sample(w, two.frames - 1)) <= inside, _name + ": it joins its own start");

		job.times = 1;
		job.loop = false;
		const auto ring = wavRender::render(job);
		check(ring.frames >= one.frames && ring.frames <= one.frames + 20 * 44100, _name + ": rung out it is as long or longer");
		check(loudest(ring.wav, ring.frames - std::min<size_t>(ring.frames, 32), ring.frames) < .01, _name + ": and it ends in silence");

		std::atomic<bool> stop{true};
		check(wavRender::render(job, {}, &stop).wav.empty(), _name + ": given up: no file");

		job.song = true;
		const auto song = wavRender::render(job);
		check((song.frames > 0) == song.error.empty() && song.name == names.song, _name + ": the song: " + song.error);
		std::cout << _name << ": pattern " << one.frames << ", rung out " << ring.frames << ", song " << song.frames << " frames, peak " << peak << '\n';
		std::vector<uint8_t> after;
		m.getState(after);
		check(after == content, _name + ": the machine that plays is as it was");

		const auto dump = songDump(m);
		m.receive(dump.data(), dump.size(), 0);
		std::vector<float> l(1024), r(1024);
		float* out[Machine::g_outputs]{l.data(), r.data()};
		m.render(nullptr, out, l.size());	// messages are taken as it runs
		job.content.clear();
		m.getState(job.content);
		for(const bool loop : {true, false})
		{
			job.loop = loop;
			const auto filled = wavRender::render(job);
			const size_t want = 64 * 5292;	// a step at 125 BPM
			check(loop ? filled.frames == want : filled.frames >= want, _name + ": a song with a repeat and a loop: " + std::to_string(filled.frames) + " " + filled.error);
			check(!filled.wav.empty() && loudest(filled.wav, want - 5292 * 16, want) > .02, _name + ": its last bar sounds");
		}

		if(!_keep.empty())
		{
			std::ofstream f(_keep + "/" + _name + ".wav", std::ios::binary);
			f.write(reinterpret_cast<const char*>(w.data()), static_cast<std::streamsize>(w.size()));
		}
	}
}

int main(const int _argc, char** _argv)
{
	const std::string keep = _argc > 1 ? _argv[1] : "";
	run<mdNative::Machinedrum>(false, "md", keep);
	run<mdNative::Monomachine>(true, "mm", keep);
	if(g_failed)
		return EXIT_FAILURE;
	std::cout << "mdWavRenderTest: all passed\n";
	return EXIT_SUCCESS;
}
