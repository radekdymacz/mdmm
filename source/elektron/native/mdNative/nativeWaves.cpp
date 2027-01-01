#include "nativeWaves.h"

#include "fnaMmDproRom.h"

namespace mdNative
{
	deskCore::Waves::List monomachineWaves()
	{
		using Waves = deskCore::Waves;
		const fna::mm::DproAudio audio;
		const fna::mm::DproWaveMemory memory;
		const auto& recorded = fna::originalSamples();
		Waves::List l;
		l.original = (audio.original() || recorded.dproWaves.is(fna::mm::DproAudio::waveWords))
			&& (memory.original() || recorded.dproFrames.is(size_t{fna::mm::DproWaveMemory::frames} * fna::mm::DproWaveMemory::frame));

		// each point the mean of its part of the cycle
		const auto cycle = [](const int _samples, const auto& _at)
		{
			const int part = _samples / static_cast<int>(Waves::g_points);
			Waves::Cycle c{};
			for(int i = 0; i < static_cast<int>(c.size()); ++i)
			{
				int sum = 0;
				for(int k = 0; k < part; ++k)
					sum += _at(i * part + k);
				c[static_cast<size_t>(i)] = static_cast<int16_t>(sum / part);
			}
			return c;
		};
		constexpr uint32_t blockWords = 256;	// 512 samples of 12 bits, two a word, the upper one first
		for(uint32_t b = 0; b < fna::mm::DproAudio::waveWords / blockWords; ++b)
			l.single.push_back(cycle(512, [&](const int _n)
			{
				const auto word = static_cast<uint32_t>(audio.y(fna::mm::DproAudio::waveBase + b * blockWords + static_cast<uint32_t>(_n / 2)));
				const auto code = static_cast<int>((_n & 1 ? word : word >> 12) & 0xfff);
				return (code ^ 0x800) - 0x800;
			}));
		for(uint32_t w = 0; w < fna::mm::DproWaveMemory::frames; ++w)
			l.digipro.push_back(cycle(1024, [frame = memory.frameData(w)](const int _n) { return frame[_n] >> 8; }));
		return l;
	}

	void provideWaves() { deskCore::Waves::provide(monomachineWaves); }
}
