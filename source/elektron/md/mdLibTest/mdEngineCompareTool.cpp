// How close the native engine (elektron/native) sounds to the original's firmware: both play the same factory kits and
// patterns of the user's own ROM, driven by the same MIDI, and every hit and every track is compared.
//   mdEngineCompareTool <md|mm> <ROM> kits [n]             one hit of every track of the first n factory kits, per machine
//   mdEngineCompareTool <md|mm> <ROM> pattern <1-128>...   each pattern whole, and each of its tracks alone (both at 120 BPM)
//   mdEngineCompareTool <md|mm> <ROM> steps <1-128>...     the same, with the level of every sixteenth and the third octaves of each track
//   mdEngineCompareTool <md|mm> <ROM> hit <kit>:<track>... one hit in detail: the level over time and the loudest bands of each
//                                                        (<kit>:<a>+<b>: a hit of b 0.3 s after one of a, for effect tracks)
//   mdEngineCompareTool <md|mm> <ROM> mix <pattern>:<tracks>[,<track>.<CC>=<value>][,r<track>=<outputs>.<input>]...
//                                                        only these tracks (57:26; a to g: 10 to 16), with changes to the kit: a
//                                                        track's control change, a Monomachine track's outputs (AB 1, CD 2, EF 4) and input
// Level: ours minus the ROM's, dB RMS. Distance: how far the A-weighted third-octave levels are apart over time, dB (the
// phase does not count: 0-1 the same sound, 3 a clear difference, above 6 another sound). By hand; prints, writes nothing.

#include "mdFirmwareSession.h"

#include "mdJucePlugin/mdFactorySource.h"

#include "nativeMachinedrum.h"
#include "nativeMonomachine.h"
#include "nativeOriginalContent.h"

#include "elektronData/mdCommands.h"
#include "elektronData/mdMachines.h"
#include "elektronData/mmCommands.h"
#include "elektronData/mmMachines.h"

#include <cmath>
#include <complex>
#include <map>
#include <memory>

namespace
{
	namespace ed = elektronData;
	using Bytes = std::vector<uint8_t>;
	using Audio = std::vector<float>;
	constexpr double g_rate = 44100;
	constexpr double g_silent = -75;	// dB RMS

	// ---- the two machines ----

	struct Player
	{
		virtual ~Player() = default;
		virtual void send(const Bytes& _m) = 0;
		virtual Audio run(double _seconds) = 0;		// left and right, one after the other
		virtual void play() = 0;
		virtual void stop() = 0;
	};

	struct Rom final : Player
	{
		mdFirmwareSession::Machine m;
		Rom(const Bytes& _rom, const std::string& _name, const md::MachineModel _model) : m(_rom, _name, {}, true, _model) {}
		void send(const Bytes& _m) override { m.send(_m); }
		Audio run(const double _seconds) override
		{
			const auto from = m.left().size();
			m.run(_seconds * 1000);
			Audio a(m.left().begin() + static_cast<std::ptrdiff_t>(from), m.left().end());
			a.insert(a.end(), m.right().begin() + static_cast<std::ptrdiff_t>(from), m.right().end());
			return a;
		}
		void play() override { m.panel(md::PanelControl::Play); }
		void stop() override
		{
			m.panel(md::PanelControl::Stop);
			m.panel(md::PanelControl::Stop);
		}
	};

	template<typename Machine>
	struct Own final : Player
	{
		Machine m;
		void send(const Bytes& _m) override
		{
			m.receive(_m.data(), _m.size(), 0);
			run(0.002);
		}
		Audio run(const double _seconds) override
		{
			constexpr size_t block = 64;
			const auto blocks = static_cast<size_t>(_seconds * g_rate / block) + 1;
			Audio l(blocks * block), r(blocks * block);
			for(size_t b = 0; b < blocks; ++b)
			{
				float* out[Machine::g_outputs]{l.data() + b * block, r.data() + b * block};
				m.render(nullptr, out, block);
				(void)m.takeOutput();
			}
			l.insert(l.end(), r.begin(), r.end());
			return l;
		}
		void play() override { m.play(); }
		void stop() override
		{
			m.stop();
			m.stop();
		}
	};

	// ---- the comparison ----

	double level(const Audio& _a)
	{
		double e = 0;
		for(const auto v : _a)
			e += double{v} * v;
		return 10 * std::log10(std::max(e / static_cast<double>(std::max<size_t>(_a.size(), 1)), 1e-12));
	}

	constexpr size_t g_fft = 2048;
	void fft(std::vector<std::complex<double>>& _x)
	{
		const auto n = _x.size();
		for(size_t i = 1, j = 0; i < n; ++i)
		{
			auto bit = n >> 1;
			for(; j & bit; bit >>= 1)
				j ^= bit;
			j ^= bit;
			if(i < j)
				std::swap(_x[i], _x[j]);
		}
		for(size_t len = 2; len <= n; len <<= 1)
		{
			const auto step = std::polar(1.0, -2 * 3.14159265358979 / static_cast<double>(len));
			for(size_t i = 0; i < n; i += len)
			{
				std::complex<double> w = 1;
				for(size_t k = 0; k < len / 2; ++k, w *= step)
				{
					const auto a = _x[i + k], b = _x[i + k + len / 2] * w;
					_x[i + k] = a + b;
					_x[i + k + len / 2] = a - b;
				}
			}
		}
	}

	double aWeight(const double _f)
	{
		const auto f2 = _f * _f;
		const auto a = 12194.0 * 12194.0 * f2 * f2 / ((f2 + 20.6 * 20.6) * std::sqrt((f2 + 107.7 * 107.7) * (f2 + 737.9 * 737.9)) * (f2 + 12194.0 * 12194.0));
		return 20 * std::log10(a) + 2.0;
	}

	using Bands = std::vector<std::array<double, 29>>;	// a frame's third octaves, 25 Hz to 16 kHz, dB
	Bands bands(const Audio& _a)
	{
		const auto n = _a.size() / 2;
		Bands all;
		for(size_t at = 0; at + g_fft <= n; at += g_fft / 2)
		{
			std::array<double, 29> e{};
			for(const auto channel : {size_t{0}, n})
			{
				std::vector<std::complex<double>> x(g_fft);
				for(size_t i = 0; i < g_fft; ++i)
					x[i] = _a[channel + at + i] * (0.5 - 0.5 * std::cos(2 * 3.14159265358979 * static_cast<double>(i) / g_fft));
				fft(x);
				for(size_t k = 1; k < g_fft / 2; ++k)
				{
					const auto band = std::lround(3 * std::log2(static_cast<double>(k) * g_rate / g_fft / 25));
					if(band >= 0 && band < 29)
						e[static_cast<size_t>(band)] += std::norm(x[k]) / (g_fft * g_fft);
				}
			}
			for(size_t b = 0; b < e.size(); ++b)
				e[b] = 10 * std::log10(e[b] + 1e-14) + aWeight(25 * std::pow(2, static_cast<double>(b) / 3));
			all.push_back(e);
		}
		return all;
	}

	// The first sample within 40 dB of the peak
	size_t onset(const Audio& _a)
	{
		const auto n = _a.size() / 2;
		float peak = 0;
		for(const auto v : _a)
			peak = std::max(peak, std::abs(v));
		size_t at = 0;
		while(at < n && std::max(std::abs(_a[at]), std::abs(_a[n + at])) < peak * 0.01f)
			++at;
		return at;
	}

	Audio part(const Audio& _a, const size_t _at, const double _seconds)
	{
		const auto n = _a.size() / 2;
		const auto length = static_cast<size_t>(_seconds * g_rate);
		Audio out(length * 2);
		for(size_t i = 0; i < length && _at + i < n; ++i)
		{
			out[i] = _a[_at + i];
			out[length + i] = _a[n + _at + i];
		}
		return out;
	}
	Audio fromOnset(const Audio& _a, const double _seconds) { return part(_a, onset(_a), _seconds); }

	// Where ours is what the ROM plays at _at: the machines answer some ms apart, and a tail or a soft step may be the first
	// thing heard on one of them. The envelopes, 1 ms each, differ least there; _reach: at most so many ms away.
	size_t aligned(const Audio& _rom, const Audio& _own, const size_t _at, const int _reach)
	{
		constexpr size_t hop = 44;
		const auto envelope = [](const Audio& _a)
		{
			const auto n = _a.size() / 2;
			std::vector<double> e(n / hop);
			for(size_t i = 0; i < e.size(); ++i)
			{
				for(size_t k = i * hop; k < (i + 1) * hop; ++k)
					e[i] += double{_a[k]} * _a[k] + double{_a[n + k]} * _a[n + k];
				e[i] = std::sqrt(e[i]);
			}
			return e;
		};
		const auto a = envelope(_rom), b = envelope(_own);
		// the smallest difference, not the best likeness of shape: an even decay looks like its own tail
		double best = 1e30;
		int lag = 0;
		for(int l = -_reach; l <= _reach; ++l)
		{
			double sum = 0;
			for(size_t i = _at / hop; i < a.size(); ++i)
			{
				const auto j = static_cast<ptrdiff_t>(i) + l;
				const auto d = a[i] - (j < 0 || j >= static_cast<ptrdiff_t>(b.size()) ? 0 : b[static_cast<size_t>(j)]);
				sum += d * d;
			}
			if(sum < best)
			{
				best = sum;
				lag = l;
			}
		}
		return static_cast<size_t>(std::max<ptrdiff_t>(static_cast<ptrdiff_t>(_at) + static_cast<ptrdiff_t>(lag) * static_cast<ptrdiff_t>(hop), 0));
	}

	double distance(const Audio& _rom, const Audio& _own)
	{
		const auto a = bands(_rom), b = bands(_own);
		double top = -200;
		for(const auto& f : a)
			top = std::max(top, *std::max_element(f.begin(), f.end()));
		const auto floor = top - 60;
		double sum = 0;
		size_t count = 0;
		for(size_t i = 0; i < std::min(a.size(), b.size()); ++i)
			for(size_t k = 0; k < a[i].size(); ++k)
			{
				const auto x = std::max(a[i][k], floor), y = std::max(b[i][k], floor);
				if(x <= floor && y <= floor)
					continue;
				sum += (x - y) * (x - y);
				++count;
			}
		return count ? std::sqrt(sum / static_cast<double>(count)) : 0;
	}

	struct Difference
	{
		double rom = -120, own = -120, distance = 0;
		bool silent() const { return rom < g_silent && own < g_silent; }
	};
	Difference compare(const Audio& _rom, const Audio& _own, const double _seconds, const int _reach)
	{
		const auto at = onset(_rom);
		const auto a = part(_rom, at, _seconds), b = part(_own, aligned(_rom, _own, at, _reach), _seconds);
		Difference d;
		d.rom = level(a);
		d.own = level(b);
		// the shape of the sound: the level is its own number
		auto same = b;
		const auto gain = static_cast<float>(std::pow(10, (d.rom - d.own) / 20));
		if(d.rom > g_silent && d.own > g_silent)
			for(auto& v : same)
				v *= gain;
		d.distance = distance(a, same);
		return d;
	}

	double median(std::vector<double> _v)
	{
		std::sort(_v.begin(), _v.end());
		return _v.empty() ? 0 : _v[_v.size() / 2];
	}

	// ---- what differs between the models ----

	struct Model
	{
		md::MachineModel id;
		size_t tracks;
		std::function<Bytes()> tempo;	// 120 BPM
		std::function<Bytes(uint8_t)> loadKit, loadPattern;
		std::function<Bytes(uint8_t, bool)> note, mute;	// of a track
		std::function<Bytes(uint8_t, uint8_t, uint8_t)> control;	// a control change of a track (the Machinedrum: of its group's channel)
		std::function<std::string(uint8_t, size_t)> machine;	// of a kit and a track
		std::function<std::string(uint8_t)> kitName;
		std::function<uint8_t(uint8_t)> patternKit;
		std::unique_ptr<Player> own;
	};

	Model machinedrum()
	{
		auto own = std::make_unique<Own<mdNative::Machinedrum>>();
		auto& md = own->m;
		std::vector<ed::MdKit> kits;
		std::vector<ed::MdPattern> patterns;
		for(const auto& d : mdNative::splitDumps(mdNative::originalContent().machinedrum, mdNative::originalContent().machinedrumSize))
			if(const auto k = ed::decodeMdKit(d))
				kits.push_back(*k);
		std::array<uint8_t, 16> notes{};
		for(uint8_t n = 127; n < 128; --n)
			if(const auto t = md.global().keymap[n]; t < 16)
				notes[t] = n;
		const auto channel = md.global().baseChannel;
		Model m{md::MachineModel::Machinedrum, 16, [] { return ed::mdSetTempo(120 * 24); }, [](const uint8_t _k) { return ed::mdLoadKit(_k); }, [](const uint8_t _p) { return ed::mdLoadPattern(_p); },
			[=](const uint8_t _t, const bool _on) { return Bytes{static_cast<uint8_t>(0x90 | channel), notes[_t], static_cast<uint8_t>(_on ? 127 : 0)}; },
			[=](const uint8_t _t, const bool _on) { return Bytes{static_cast<uint8_t>(0xb0 | (channel + _t / 4)), static_cast<uint8_t>(12 + _t % 4), static_cast<uint8_t>(_on ? 1 : 0)}; },
			[=](const uint8_t _t, const uint8_t _cc, const uint8_t _v) { return Bytes{static_cast<uint8_t>(0xb0 | (channel + _t / 4)), _cc, _v}; },
			[=](const uint8_t _k, const size_t _t) { return std::string(ed::mdMachineName(kits[_k].models[_t])); },
			[=](const uint8_t _k) { return std::string(reinterpret_cast<const char*>(kits[_k].name.data()), strnlen(reinterpret_cast<const char*>(kits[_k].name.data()), kits[_k].name.size())); },
			[&md](const uint8_t _p) { return md.pattern(_p).kit; }, nullptr};
		m.own = std::move(own);
		return m;
	}

	Model monomachine()
	{
		auto own = std::make_unique<Own<mdNative::Monomachine>>();
		auto& mm = own->m;
		std::vector<ed::MmKit> kits;
		for(const auto& d : mdNative::splitDumps(mdNative::originalContent().monomachine, mdNative::originalContent().monomachineSize))
			if(const auto k = ed::decodeMmKit(d))
				kits.push_back(*k);
		const auto channel = mm.global().baseChannel;
		Model m{md::MachineModel::Monomachine, 6, [] { return ed::mmSetTempo(120); }, [](const uint8_t _k) { return ed::mmLoadKit(_k); }, [](const uint8_t _p) { return ed::mmLoadPattern(_p); },
			[=](const uint8_t _t, const bool _on) { return Bytes{static_cast<uint8_t>(0x90 | (channel + _t)), 60, static_cast<uint8_t>(_on ? 100 : 0)}; },
			[=](const uint8_t _t, const bool _on) { return Bytes{static_cast<uint8_t>(0xb0 | (channel + _t)), 3, static_cast<uint8_t>(_on ? 1 : 0)}; },
			[=](const uint8_t _t, const uint8_t _cc, const uint8_t _v) { return Bytes{static_cast<uint8_t>(0xb0 | (channel + _t)), _cc, _v}; },
			[=](const uint8_t _k, const size_t _t) { const auto* const i = ed::mmMachine(kits[_k].machines[_t]); return std::string(i ? i->name : "?"); },
			[=](const uint8_t _k) { return std::string(reinterpret_cast<const char*>(kits[_k].name.data()), strnlen(reinterpret_cast<const char*>(kits[_k].name.data()), kits[_k].name.size())); },
			[&mm](const uint8_t _p) { return static_cast<uint8_t>(mm.pattern(_p).kit & 0x7f); }, nullptr};
		m.own = std::move(own);
		return m;
	}

	// ---- the two ways ----

	void kits(Model& _m, Player& _rom, const size_t _count)
	{
		struct Row
		{
			std::vector<double> level, distance;
			double worst = 0;
			std::string at;
			size_t romSilent = 0, ownSilent = 0;
		};
		std::map<std::string, Row> machines;
		for(size_t k = 0; k < _count; ++k)
		{
			const auto kit = static_cast<uint8_t>(k);
			std::array<Player*, 2> players{&_rom, _m.own.get()};
			for(auto* p : players)
			{
				p->send(_m.loadKit(kit));
				p->send(_m.tempo());
				p->run(0.4);
			}
			for(uint8_t t = 0; t < _m.tracks; ++t)
			{
				const auto name = _m.machine(kit, t);
				if(name.empty() || name == "GND-GND" || name.rfind("GND---", 0) == 0 || name.rfind("MID", 0) == 0 || name.rfind("CTR", 0) == 0 || name.rfind("INP", 0) == 0 || name.rfind("RAM", 0) == 0)
					continue;
				std::array<Audio, 2> sound;
				for(size_t i = 0; i < 2; ++i)
				{
					players[i]->send(_m.note(t, true));
					sound[i] = players[i]->run(0.6);
					players[i]->send(_m.note(t, false));
					const auto rest = players[i]->run(1.4);
					// left and right of both parts
					const auto a = sound[i].size() / 2, b = rest.size() / 2;
					Audio all(sound[i].begin(), sound[i].begin() + static_cast<std::ptrdiff_t>(a));
					all.insert(all.end(), rest.begin(), rest.begin() + static_cast<std::ptrdiff_t>(b));
					all.insert(all.end(), sound[i].begin() + static_cast<std::ptrdiff_t>(a), sound[i].end());
					all.insert(all.end(), rest.begin() + static_cast<std::ptrdiff_t>(b), rest.end());
					sound[i] = std::move(all);
				}
				const auto d = compare(sound[0], sound[1], 0.8, 30);
				auto& row = machines[name];
				if(d.silent())
					continue;
				if(d.rom < g_silent || d.own < g_silent)
				{
					++(d.rom < g_silent ? row.romSilent : row.ownSilent);
					std::printf("  kit %3zu %-16s T%-2d %-10s only one sounds: ROM %.1f, ours %.1f dB\n", k + 1, _m.kitName(kit).c_str(), t + 1, name.c_str(), d.rom, d.own);
					continue;
				}
				row.level.push_back(d.own - d.rom);
				row.distance.push_back(d.distance);
				if(d.distance > row.worst)
				{
					row.worst = d.distance;
					row.at = _m.kitName(kit) + " T" + std::to_string(t + 1);
				}
				if(d.distance > 6 || std::abs(d.own - d.rom) > 6)
					std::printf("  kit %3zu %-16s T%-2d %-10s level %+5.1f dB, distance %4.1f dB\n", k + 1, _m.kitName(kit).c_str(), t + 1, name.c_str(), d.own - d.rom, d.distance);
			}
		}
		std::vector<std::pair<std::string, Row>> rows(machines.begin(), machines.end());
		std::sort(rows.begin(), rows.end(), [](const auto& _a, const auto& _b) { return median(_a.second.distance) > median(_b.second.distance); });
		std::printf("\nmachine      hits   level (median)  distance (median)   worst\n");
		for(const auto& [name, r] : rows)
			std::printf("%-12s %4zu   %+5.1f dB        %4.1f dB            %4.1f %s%s\n", name.c_str(), r.distance.size(), median(r.level), median(r.distance), r.worst, r.at.c_str(),
				r.romSilent || r.ownSilent ? (" (silent: ROM " + std::to_string(r.romSilent) + ", ours " + std::to_string(r.ownSilent) + ")").c_str() : "");
	}

	void hit(Model& _m, Player& _rom, const uint8_t _kit, const uint8_t _track, const int _before)
	{
		std::printf("kit %d %s, T%d %s%s\n", _kit + 1, _m.kitName(_kit).c_str(), _track + 1, _m.machine(_kit, _track).c_str(),
			_before >= 0 ? (" after T" + std::to_string(_before + 1)).c_str() : "");
		constexpr double seconds = 1.2;
		size_t i = 0;
		for(auto* p : {&_rom, _m.own.get()})
		{
			p->send(_m.loadKit(_kit));
			p->send(_m.tempo());
			p->run(0.4);
			if(_before >= 0)
			{
				p->send(_m.note(static_cast<uint8_t>(_before), true));
				p->run(0.6);
				p->send(_m.note(static_cast<uint8_t>(_before), false));
				p->run(0.3);
			}
			p->send(_m.note(_track, true));
			const auto a = fromOnset(p->run(seconds + 0.3), seconds);
			p->send(_m.note(_track, false));
			p->run(1);
			const auto n = a.size() / 2;
			std::printf("  %-4s level %6.1f dB, per 50 ms:", i++ ? "ours" : "ROM", level(a));
			for(size_t at = 0; at + 2205 <= n; at += 2205)
			{
				Audio one(a.begin() + static_cast<std::ptrdiff_t>(at), a.begin() + static_cast<std::ptrdiff_t>(at + 2205));
				one.insert(one.end(), a.begin() + static_cast<std::ptrdiff_t>(n + at), a.begin() + static_cast<std::ptrdiff_t>(n + at + 2205));
				std::printf(" %.0f", level(one));
			}
			// the third octaves of the first 100 ms and of 300 to 400 ms, without the weighting
			const auto all = bands(a);
			for(const auto& [from, to] : {std::pair<size_t, size_t>{0, 4}, {13, 17}})
			{
				std::printf("\n       bands at %3zu ms:", from * 1000 * g_fft / 2 / 44100);
				for(size_t b = 0; b < 29; ++b)
				{
					double e = 0;
					for(auto f = from; f < std::min(to, all.size()); ++f)
						e += std::pow(10, all[f][b] / 10);
					const auto hz = 25 * std::pow(2, static_cast<double>(b) / 3);
					std::printf(" %.0f", 10 * std::log10(e / static_cast<double>(to - from) + 1e-14) - aWeight(hz));
				}
			}
			std::printf("\n");
		}
		std::printf("       (bands: third octaves from 25 Hz to 16 kHz)\n");
	}

	// Four seconds from the ROM's first sound on: the level of every sixteenth at 120 BPM, and the third octaves of the whole
	void steps(const std::array<Audio, 2>& _sound)
	{
		const auto at = onset(_sound[0]);
		const std::array<size_t, 2> from{at, aligned(_sound[0], _sound[1], at, 300)};
		for(size_t i = 0; i < 2; ++i)
		{
			const auto a = part(_sound[i], from[i], 4);
			const auto n = a.size() / 2;
			constexpr size_t step = 5512;
			std::printf("    %s steps:", i ? "ours" : "ROM ");
			for(size_t s = 0; (s + 1) * step <= n; ++s)
			{
				Audio one(a.begin() + static_cast<std::ptrdiff_t>(s * step), a.begin() + static_cast<std::ptrdiff_t>((s + 1) * step));
				one.insert(one.end(), a.begin() + static_cast<std::ptrdiff_t>(n + s * step), a.begin() + static_cast<std::ptrdiff_t>(n + (s + 1) * step));
				std::printf(" %.1f", level(one));
			}
			const auto all = bands(a);
			std::printf("\n    %s bands:", i ? "ours" : "ROM ");
			for(size_t b = 0; b < 29; ++b)
			{
				double e = 0;
				for(const auto& f : all)
					e += std::pow(10, f[b] / 10);
				std::printf(" %.0f", 10 * std::log10(e / static_cast<double>(all.size()) + 1e-14) - aWeight(25 * std::pow(2, static_cast<double>(b) / 3)));
			}
			std::printf("\n");
		}
	}

	// Some tracks of a pattern together, the kit changed on the way: what a part of the mix does
	void mix(Model& _m, Player& _rom, const std::string& _what)
	{
		const auto colon = _what.find(':');
		mdFirmwareSession::require(colon != std::string::npos, "mix <pattern>:<tracks>[,...]");
		const auto pattern = static_cast<uint8_t>(std::clamp(std::atoi(_what.c_str()), 1, 128) - 1);
		const auto comma = _what.find(',');
		const auto tracks = _what.substr(colon + 1, comma == std::string::npos ? comma : comma - colon - 1);
		std::array<Audio, 2> sound;
		std::array<Player*, 2> players{&_rom, _m.own.get()};
		for(size_t i = 0; i < 2; ++i)
		{
			auto& p = *players[i];
			p.send(_m.loadPattern(pattern));
			p.send(_m.tempo());
			for(auto at = comma; at != std::string::npos; at = _what.find(',', at + 1))
			{
				const auto* const c = _what.c_str() + at + 1;
				int track = 0, a = 0, b = 0;
				if(std::sscanf(c, "r%d=%d.%d", &track, &a, &b) == 3)
					p.send(ed::mmSetRouting(static_cast<uint8_t>(track - 1), static_cast<uint8_t>(a), static_cast<uint8_t>(b)));
				else if(std::sscanf(c, "%d.%d=%d", &track, &a, &b) == 3)
					p.send(_m.control(static_cast<uint8_t>(track - 1), static_cast<uint8_t>(a), static_cast<uint8_t>(b)));
			}
			p.run(0.4);
			for(uint8_t t = 0; t < _m.tracks; ++t)
				p.send(_m.mute(t, tracks != "all" && tracks.find(static_cast<char>(t < 9 ? '1' + t : 'a' + t - 9)) == std::string::npos));
			p.play();
			sound[i] = p.run(9);
			p.stop();
			p.run(3);
			for(uint8_t t = 0; t < _m.tracks; ++t)
				p.send(_m.mute(t, false));
		}
		const auto d = compare(sound[0], sound[1], 8, 300);
		std::printf("mix %s: ROM %6.1f dB, ours %6.1f dB (%+5.1f), distance %4.1f dB\n", _what.c_str(), d.rom, d.own, d.own - d.rom, d.distance);
		if(!d.silent())
			steps(sound);
	}

	void pattern(Model& _m, Player& _rom, const uint8_t _pattern, const bool _steps)
	{
		const auto kit = _m.patternKit(_pattern);
		std::printf("pattern %d, kit %d %s\n", _pattern + 1, kit + 1, _m.kitName(kit).c_str());
		for(int solo = -1; solo < static_cast<int>(_m.tracks); ++solo)
		{
			std::array<Audio, 2> sound;
			std::array<Player*, 2> players{&_rom, _m.own.get()};
			for(size_t i = 0; i < 2; ++i)
			{
				auto& p = *players[i];
				p.send(_m.loadPattern(_pattern));
				p.send(_m.tempo());
				p.run(0.4);
				for(uint8_t t = 0; t < _m.tracks; ++t)
					p.send(_m.mute(t, solo >= 0 && solo != t));
				p.play();
				sound[i] = p.run(solo < 0 ? 9 : 5);
				p.stop();
				p.run(3);	// an echo's tail
			}
			const auto d = compare(sound[0], sound[1], solo < 0 ? 8 : 4, 300);
			const auto name = solo < 0 ? std::string("all") : "T" + std::to_string(solo + 1) + " " + _m.machine(kit, static_cast<size_t>(solo));
			if(d.silent())
				std::printf("  %-16s silent on both\n", name.c_str());
			else
			{
				std::printf("  %-16s ROM %6.1f dB, ours %6.1f dB (%+5.1f), distance %4.1f dB\n", name.c_str(), d.rom, d.own, d.own - d.rom, d.distance);
				if(_steps)
					steps(sound);
			}
		}
		for(auto* p : {&_rom, _m.own.get()})
			for(uint8_t t = 0; t < _m.tracks; ++t)
				p->send(_m.mute(t, false));
	}
}

int main(const int _argc, char** _argv)
{
	std::setvbuf(stdout, nullptr, _IOLBF, 1024);
	const std::string which = _argc > 3 ? _argv[1] : "", what = _argc > 3 ? _argv[3] : "";
	if((which != "md" && which != "mm") || (what != "kits" && what != "pattern" && what != "steps" && what != "hit" && what != "mix"))
	{
		std::fputs("mdEngineCompareTool <md|mm> <ROM> kits [n] | pattern <1-128>... | steps <1-128>... | hit <kit>:<track>... | mix <pattern>:<tracks>[,<track>.<CC>=<value>]...\n", stderr);
		return 2;
	}
	try
	{
		const std::string path = _argv[2];
		const auto rom = mdFirmwareSession::load(path);
		const auto name = path.substr(path.find_last_of("/\\") + 1);
		const bool mm = which == "mm";
		const auto id = mm ? md::MachineModel::Monomachine : md::MachineModel::Machinedrum;
		const auto factory = mdJucePlugin::MdFactorySource::read(rom, name, id);
		mdFirmwareSession::require(factory.error.empty(), factory.error);
		Bytes dumps;
		for(const auto& d : factory.dumps)
			dumps.insert(dumps.end(), d.begin(), d.end());
		mdNative::OriginalContent content;
		(mm ? content.monomachine : content.machinedrum) = dumps.data();
		(mm ? content.monomachineSize : content.machinedrumSize) = dumps.size();
		mdNative::setOriginalContentForTest(&content);
		auto model = mm ? monomachine() : machinedrum();
		const auto machine = std::make_unique<Rom>(rom, name, id);
		if(what == "kits")
			kits(model, *machine, std::min<size_t>(_argc > 4 ? static_cast<size_t>(std::atoi(_argv[4])) : 128, mm ? 128 : 64));
		else if(what == "hit")
			for(int i = 4; i < _argc; ++i)
			{
				const std::string at = _argv[i];
				const auto colon = at.find(':'), plus = at.find('+');
				const auto trackAt = [&](const size_t _from) { return std::clamp(std::atoi(at.c_str() + _from + 1), 1, static_cast<int>(model.tracks)) - 1; };
				const auto first = colon == std::string::npos ? 0 : trackAt(colon);
				hit(model, *machine, static_cast<uint8_t>(std::clamp(std::atoi(at.c_str()), 1, mm ? 128 : 64) - 1),
					static_cast<uint8_t>(plus == std::string::npos ? first : trackAt(plus)), plus == std::string::npos ? -1 : first);
			}
		else if(what == "mix")
			for(int i = 4; i < _argc; ++i)
				mix(model, *machine, _argv[i]);
		else
			for(int i = 4; i < _argc; ++i)
				pattern(model, *machine, static_cast<uint8_t>(std::clamp(std::atoi(_argv[i]), 1, 128) - 1), what == "steps");
	}
	catch(const std::exception& _e)
	{
		std::fprintf(stderr, "%s\n", _e.what());
		return 1;
	}
	return 0;
}
