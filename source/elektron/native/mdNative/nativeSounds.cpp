#include "nativeSounds.h"

#include "nativeMachinedrum.h"
#include "nativeMonomachine.h"
#include "nativeOriginalContent.h"
#include "nativePresets.h"
#include "nativeSoundLoudness.h"

#include "fnaOriginalSamples.h"

#include "elektronData/mdCommands.h"
#include "elektronData/mdMachines.h"
#include "elektronData/mmDump.h"
#include "elektronData/mmLayers.h"
#include "elektronData/mmMachines.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>

namespace mdNative
{
	namespace ed = elektronData;

	namespace
	{
		constexpr size_t g_mdVol = 17, g_mdLfoDepth = 22;
		constexpr size_t g_mmAmp = 1, g_mmVol = 5;
		// a sound more than this far (dB) from the middle one is brought to this distance
		constexpr double g_spread = 9;

		struct Word
		{
			const char* code;
			const char* kind;
			const char* text;
		};
		// The Machinedrum's machines by the last part of their names, in words
		constexpr Word g_drums[] = {{"BD", "kick", "bass drum"}, {"B2", "kick", "bass drum 2"}, {"SD", "snare", "snare drum"}, {"S2", "snare", "snare drum 2"},
			{"BR", "snare", "brushed snare"}, {"CP", "clap", "clap"}, {"CH", "hat", "closed hi-hat"}, {"OH", "hat", "open hi-hat"}, {"HH", "hat", "hi-hat"},
			{"CY", "cymbal", "cymbal"}, {"RC", "cymbal", "ride cymbal"}, {"CC", "cymbal", "crash cymbal"}, {"XT", "tom", "tom"}, {"MT", "tom", "tom"},
			{"HT", "tom", "high tom"}, {"LT", "tom", "low tom"}, {"XC", "perc", "conga"}, {"BC", "perc", "bongo"}, {"RS", "perc", "rim shot"},
			{"CB", "perc", "cow bell"}, {"CL", "perc", "claves"}, {"MA", "perc", "maracas"}, {"SH", "perc", "shaker"}, {"TA", "perc", "tambourine"},
			{"TR", "perc", "triangle"}, {"ML", "perc", "metal"}};
		// and a sample by the letters its name starts with
		constexpr Word g_samples[] = {{"BD", "kick", ""}, {"BA", "kick", ""}, {"KI", "kick", ""}, {"SD", "snare", ""}, {"SN", "snare", ""}, {"CP", "clap", ""},
			{"CL", "clap", ""}, {"HH", "hat", ""}, {"CH", "hat", ""}, {"OH", "hat", ""}, {"CY", "cymbal", ""}, {"RC", "cymbal", ""}, {"CC", "cymbal", ""},
			{"RD", "cymbal", ""}, {"TM", "tom", ""}, {"TO", "tom", ""}, {"LT", "tom", ""}, {"HT", "tom", ""}, {"MT", "tom", ""}, {"RS", "perc", ""},
			{"CB", "perc", ""}, {"RI", "perc", ""}, {"TB", "perc", ""}, {"SH", "perc", ""}, {"PE", "perc", ""}, {"PC", "perc", ""}};
		constexpr Word g_synths[] = {{"GND-SIN", "sine", "Sine"}, {"GND-NOIS", "sine", "Noise"}, {"SID-6581", "chip", "SID chip"}, {"SWAVE-SAW", "saw", "Saw"},
			{"SWAVE-PULS", "saw", "Pulse"}, {"SWAVE-ENS", "saw", "Ensemble"}, {"DPRO-WAVE", "digital", "Digital wave"}, {"DPRO-BBOX", "drums", "Beatbox"},
			{"DPRO-DDRW", "digital", "Two digital waves"}, {"DPRO-DENS", "digital", "Digital ensemble"}, {"FM+STAT", "fm", "FM static"},
			{"FM+PAR", "fm", "FM parallel"}, {"FM+DYN", "fm", "FM dynamic"}, {"VO-6", "voice", "Voice"}, {"REC-PLAY", "digital", "Recording"}};

		// tracks of the original Monomachine kits that stay nearly silent with their VOL all the way up, also on a long note
		constexpr const char* g_tooQuiet[] = {"FACTORY 5", "MULTI BBOX 4", "SPEIS 6", "FREEJAZZ 2", "BROKEN 1", "MULTI MONO 2", "HORNYACID 4"};

		template<size_t N> const Word* find(const Word (&_words)[N], const std::string& _code)
		{
			const auto it = std::find_if(std::begin(_words), std::end(_words), [&](const Word& _w) { return _code == _w.code; });
			return it == std::end(_words) ? nullptr : it;
		}

		template<size_t N> std::string text(const std::array<uint8_t, N>& _name)
		{
			std::string s;
			for(const auto c : _name)
			{
				if(c < 0x20 || c > 0x7e)
					break;
				s += static_cast<char>(c);
			}
			while(!s.empty() && s.back() == ' ')
				s.pop_back();
			return s;
		}

		// LEVEL and VOL both count squared, so a ratio r of either is 40 log r. The track that takes a sound keeps its own LEVEL.
		// _dB: how loud each sound would be at the same LEVEL; empty: not measured, all stay as they are
		template<typename Sound> void balance(std::vector<Sound>& _sounds, const std::vector<double>& _dB)
		{
			if(_dB.size() != _sounds.size() || _dB.empty())
				return;
			auto sorted = _dB;
			std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2), sorted.end());
			const auto middle = sorted[sorted.size() / 2];
			for(size_t i = 0; i < _sounds.size(); ++i)
				if(const auto off = _dB[i] - middle; std::abs(off) > g_spread)
					_sounds[i].volume = static_cast<uint8_t>(std::clamp(std::lround(_sounds[i].volume * std::pow(10.0, ((off > 0 ? g_spread : -g_spread) - off) / 40)), 1l, 127l));
		}
		double atSameLevel(const int8_t _dB, const uint8_t _level)
		{
			return _dB - 40 * std::log10(std::max<int>(_level, 1) / 100.0);
		}

		// what the machine calls it, for people, and its kind; nothing: not a sound to browse
		std::optional<std::pair<std::string, std::string>> describe(const std::string& _machine)
		{
			const auto dash = _machine.rfind('-');
			if(dash == std::string::npos)
				return {};
			const auto family = _machine.substr(0, dash), code = _machine.substr(dash + 1);
			if(family == "GND")
				return code == "EMPTY" ? std::nullopt : std::optional(std::pair<std::string, std::string>{code == "NS" ? "Noise" : code == "IM" ? "Impulse" : "Sine", "tone"});
			if(family == "ROM")
			{
				const auto slot = static_cast<size_t>(std::max(0, std::atoi(code.c_str()))) - 1;
				const auto& slots = fna::originalSamples().romSlots;
				std::string name = slot < slots.size() && slots[slot].name ? slots[slot].name : "";
				while(!name.empty() && name.back() == ' ')
					name.pop_back();
				const auto* w = find(g_samples, name.substr(0, 2));
				return std::pair<std::string, std::string>{"Sample " + (name.empty() ? code : name), w ? w->kind : "sample"};
			}
			const auto* w = find(g_drums, code);
			const std::string by = family == "EFM" ? "FM " : family == "E12" ? "12-bit " : family == "P-I" ? "Physical " : family == "TRX" ? "Analogue " : "";
			if(!w || by.empty())
				return {};
			return std::pair<std::string, std::string>{by + w->text, w->kind};
		}
	}

	deskCore::Sounds<ed::MdKit>::List machinedrumSounds()
	{
		deskCore::Sounds<ed::MdKit>::List l;
		const auto& original = originalContent();
		for(const auto& dump : splitDumps(original.machinedrum, original.machinedrumSize))
			if(ed::mdDumpCommand(dump) == ed::g_mdKitDump)
				if(auto k = ed::decodeMdKit(dump))
					l.kits.push_back(std::move(*k));
		const bool measured = !l.kits.empty();
		if(!measured)
		{
			std::vector<ed::MdPattern> patterns;
			starterContent(l.kits, patterns);
		}
		std::vector<double> dB;
		for(size_t n = 0; n < l.kits.size(); ++n)
		{
			auto& k = l.kits[n];
			for(size_t t = 0; t < ed::MdKit::g_tracks; ++t)
			{
				const auto machine = ed::mdMachineName(k.models[t], ed::mdKitOs(k));
				const auto what = describe(machine);
				if(!what)
					continue;
				const auto loud = measured && k.position < loudness::g_machinedrum.size() ? loudness::g_machinedrum[k.position][t] : loudness::g_silent;
				if(measured && loud == loudness::g_silent)
					continue;
				// an LFO that moved another track was never a part of this sound
				if(k.lfos[t].track != t)
					k.params[t][g_mdLfoDepth] = 0;
				k.lfos[t].track = static_cast<uint8_t>(t);
				if(std::any_of(l.sounds.begin(), l.sounds.end(), [&](const auto& _s) { return l.kits[_s.kit].models[_s.track] == k.models[t] && l.kits[_s.kit].params[_s.track] == k.params[t]; }))
					continue;	// the same sound in two kits
				l.sounds.push_back({what->first, what->second, text(k.name), machine, n, t, k.params[t][g_mdVol]});
				if(measured)
					dB.push_back(atSameLevel(loud, k.levels[t]));
			}
		}
		balance(l.sounds, dB);
		// two of the same machine in one kit: the track tells them apart ("HITHOT 3")
		std::vector<bool> twice(l.sounds.size());
		for(size_t i = 0; i < l.sounds.size(); ++i)
			twice[i] = std::count_if(l.sounds.begin(), l.sounds.end(), [&](const auto& _s) { return _s.kit == l.sounds[i].kit && _s.name == l.sounds[i].name; }) > 1;
		for(size_t i = 0; i < l.sounds.size(); ++i)
			if(twice[i])
				l.sounds[i].from += " " + std::to_string(l.sounds[i].track + 1);
		return l;
	}

	deskCore::Sounds<ed::MmKit>::List monomachineSounds()
	{
		deskCore::Sounds<ed::MmKit>::List l;
		const auto& original = originalContent();
		for(const auto& dump : splitDumps(original.monomachine, original.monomachineSize))
			if(dump.size() > 7 && dump[6] == ed::g_mmKitDump)
				if(auto k = ed::decodeMmKitAll(dump))
					l.kits.push_back(std::move(*k));
		const bool measured = !l.kits.empty();
		if(!measured)
		{
			std::vector<ed::MmPattern> patterns;
			monomachineStarter(l.kits, patterns);
		}
		std::vector<double> dB;
		for(size_t n = 0; n < l.kits.size(); ++n)
		{
			const auto& k = l.kits[n];
			const auto name = text(k.name);
			if(name.empty())
				continue;	// a slot nobody filled
			for(size_t t = 0; t < k.machines.size(); ++t)
			{
				const auto* const m = ed::mmMachine(k.machines[t]);
				const auto* const what = m ? find(g_synths, m->name) : nullptr;
				const auto loud = measured && k.position < loudness::g_monomachine.size() ? loudness::g_monomachine[k.position][t] : loudness::g_silent;
				if(!what || (measured && loud == loudness::g_silent))
					continue;
				if(std::any_of(l.sounds.begin(), l.sounds.end(), [&](const auto& _s)
					{ return l.kits[_s.kit].machines[_s.track] == k.machines[t] && l.kits[_s.kit].tracks[_s.track].pages == k.tracks[t].pages; }))
					continue;
				if(measured && std::any_of(std::begin(g_tooQuiet), std::end(g_tooQuiet), [&](const char* _q) { return name + " " + std::to_string(t + 1) == _q; }))
					continue;
				// a hundred of them are saws: the kit's name says more than the machine's
				l.sounds.push_back({name + " " + std::to_string(t + 1), what->kind, what->text, m->name, n, t, k.tracks[t].pages[g_mmAmp][g_mmVol]});
				if(measured)
					dB.push_back(atSameLevel(loud, k.levels[t]));
			}
		}
		balance(l.sounds, dB);
		// the instruments with two sounds, by group
		for(auto& p : presets())
		{
			l.sounds.push_back({p.name, p.group, p.machines, ed::mmMachine(p.kit.machines[0])->name, l.kits.size(), 0, p.kit.tracks[0].pages[g_mmAmp][g_mmVol], p.alone});
			l.kits.push_back(std::move(p.kit));
		}
		return l;
	}

	void provideSounds()
	{
		deskCore::Sounds<ed::MdKit>::provide(machinedrumSounds);
		deskCore::Sounds<ed::MmKit>::provide(monomachineSounds);
		deskCore::Sounds<ed::MmKit>::provideMaker([](const std::string& _group, const uint32_t _seed) { return makePreset(_group, _seed).kit; });
	}
}
