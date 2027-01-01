#include "nativeWaves.h"

#include "fnaMmDproRom.h"
#include "fnaMmSid.h"

#include <algorithm>

namespace mdNative
{
	namespace
	{
		// REC-PLAY's recordings at middle C: the highest value of each of 64 parts of the loudest. Fixed here, as reading them all takes
		// seconds; nativeMonomachineTest's "waves" compares them with the files and prints the lines to put here
		constexpr const char* g_recordings[] =
		{
			"0101000000000100010003080c1d2d5a6b747ba6cfe2fffdeaeaecfbf7f1f0e6ebecf1f6eaf2e7e9f2efecf3ecedf6ede8e4eaf0e9eae6dec5908e998b674816",
			"7b85998c8eaccce6b8aba2d6c5c3cad6c0ced8d5ecf9eae7edeafffcf2ebfabdd3b7e6e0ddd4dcd2d7cbc9efd7c5ecd5e7e7e3b79ba7b8c9d1d1ccd2d5c9bf78",
			"36add8e9e6efeff4f9fdfdf1f3fcfcfefaf8f9f8f9fcfbfafbf9f7fafcfdfefefffbfbfbf9faf6f7f8f8f7f5f5f7f3ebe6e8dec3c7d0d1cdcbb4b7bebfc0c1b2",
			"214d616a6b6464636669696a6b7076858d99a0a2a6a7b0b1aeacb4c3c5cbcac8c9c5becdd6e1e0c6cae6eee7e0ced7f1f0f6ebe2e5ccf6fff0d2b9cff6f9ee8b",
			"8987cee4e6e4e0c7e9eff7ede1d4fef7fae8e9e1e0d4d5ccd4e7eddad7bfc4ccd9e5e6e0cfe5f2f2e8dfcaddf2fbfff2f4f4f9e3dde0e4e4e2dabbd5ded9e1e1",
			"41a1b4cdd2d5d0d2d2d8dee4e7ebedf8f3f4f2f2f2f2f3f3faf9fffefbfdf4f1f0f4f5f1e9e4ebeaf3f8fbfafaf6faf7f9f7f8faf8f5f9f4f3f2f6f3f5f6f891",
			"1c5bb4b7bccdd7d3ccc1daeae2c0caeef2e0b0bbf4fae6c0e3f2f2cdc2e9fae9bde4f5efdcd1e7eef0c7f2f7f8c8d1e6f5fff4d4f3f7e6c4ebfbfaddd0ececb7",
			"96d1f9fff9caa1a1aca9a69f9a979695969592908f8f8e8d8c8b8987827d78746f6b6762605b5855514e4c494643413e3c3a38363432302e2d2b292827252010",
			"43648eaaadb0b5babfcbd2d9dce1e1dedae0e3e9e8efebf2f2f0eef6f4f1f5f4f8f7f4f1efeff0f1f0f1f4f9f7fbfffafcfdf8efe9ecf0eff2f1f1eeedeceaca",
			"c8f1ffceb3b7c2b3adb1a5ac9bb7989f9a9e99a795a08c9290919c8d8b938e83838e89848a858a867c897f7c8079818783777676717779747172706e6d6e6f48",
			"fff0d1c5b8b2aaa8a1a197948c897e797774716d6e69635954463e2d271f1c212226272924241e1b19191b1d1c1919191a17170f0d090e0f11110f0e0a090705",
			"fffee7dad1c7c2c0bdbbb8b6b4b2b0adaba9a7a5a1989089817a726b67625d58534f4a45423f3c393633312d2b2927252321201e1c1b19181716151413121109",
			"355481b9beced1d3d8e3e4e7eaf0fdfbfbfffbf8eff1f1eeececf1eae5e8e0d9dde0ded7d7ded8d2ccd2d0cad2d4d4cad0d3cac2c6c9c6c0cccdc9bfc3c8bb81",
			"aeacaba9a5a1a0a39f9f9f9ca1a6a3a3a8afb3b7b4ada9c2ddfeffe7d2cac8c7c5c7c2c0b9b3b7b8b8b8b1afb3b2b6b6b5b6b3aad5eafff2d9cecac8c5bcb263",
			"c3ffbcdac8a9a78d90868a7f7a7b7f7f7a6d7a7673686f6466615d5c545b4c584d4f494d4c494443463e3d3736342d282c24282425222320201c1a1b1c1a140d",
			"263b5f848b84aab3ac9e9a9fb498cecaaac7afab98b49fd1c7cadcc0abc2b1c2c2d0cac3d9ffb3bbead4b5e6d8c5bfc1a592dbd0c1b9c4a8a7aaadadc6c5af80",
			"516f8e92909799869aa6a1b5b9aeadb0a5aea4aab5b1abb6bfb0b4aeb099a6a2afc2c3c2ceeeeddfe2effdfffffff0e6e7dde7e4d4dde7e8f0e6ceeeecdaa58e",
			"255c7a8b8f9ba8b0b5b5b7bbbfc6d0d9e2e8eef2f6f7f9faf9f8f9fafaf9fbfdfdfffdfcfbfbfcfbfcfbfcfafbfafafafafafafaf8f9f9f8f9f7f7f6f6f7f7a9",
			"204596ded5ebcaccd6c1cfbeafabdec7f0e4ccb2f3c1c9d4cfb5e5f0eedfffb7c6ebe09fe5c2e7bbf5bbe1bedac1f9cef4f7dfcffec3dae5a5d4b9abcffbd87e",
			"21365f6ca7b498cbd0a9d9cab6dbd6bcf4ded6c2cde5d3ffc8b7f1d0dac4b9cfd1f9f5b7b5b399afefcfb9d0c3eeadd4c2afc7dbcde0aeb6c7cbbcb2c0dec871",
			"0403046a5f5883b1ffb8bf9b9a7d5b6a695f550e0a0705575a4e413b4a24281420222422417b8b3e302542262414185f180d06060416120d0705040402020100",
			"ff957b6e6d6761605f5d5d5b5b5c5b5b575a575755585554535453525152504c494a4744413e3f3b373838353331302e2e2d2b29282925242221201e1e1d1b0c",
			"fafdffd8dfdbd7c9ceb6847061585b4a3d423933302d282726231f201c1f1e1c1b1e1d1c1d1a1d1c201c1e191819171b1b17171a14161614181618191715110d",
			"ffa98f6d64584f453c33302a24201d1a18161412100f0d0c0b0b0909080707060605050504040404030303030302020202020202020101010101010101010100",
		};
	}

	deskCore::Waves::List monomachineWaves()
	{
		using Waves = deskCore::Waves;
		const fna::mm::DproAudio audio;
		const fna::mm::DproWaveMemory memory;
		const auto& recorded = fna::originalSamples();
		const auto tables = fna::effectiveTableSource(fna::TableSource::Original);
		const fna::mm::SidWaveTable sid(tables);
		Waves::List l;
		l.original = (audio.original() || recorded.dproWaves.is(fna::mm::DproAudio::waveWords))
			&& (memory.original() || recorded.dproFrames.is(size_t{fna::mm::DproWaveMemory::frames} * fna::mm::DproWaveMemory::frame));

		// each point the mean of its part of the cycle
		// (the SID's is there in every build that has the tables; the drums are, with the recordings, when all 24 are)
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
		constexpr uint32_t blockWords = 256;
		// 12 bits a sample, two a word, the upper one first
		const auto sample = [&](const uint32_t _base, const int _n)
		{
			const auto word = static_cast<uint32_t>(audio.y(_base + static_cast<uint32_t>(_n / 2)));
			const auto code = static_cast<int>((_n & 1 ? word : word >> 12) & 0xfff);
			return (code ^ 0x800) - 0x800;
		};
		for(uint32_t b = 0; b < fna::mm::DproAudio::waveWords / blockWords; ++b)
			l.single.push_back(cycle(512, [&](const int _n)
			{
				return sample(fna::mm::DproAudio::waveBase + b * blockWords, _n);
			}));
		for(uint32_t d = 0; d < fna::mm::DproAudio::sampleCount; ++d)
		{
			const auto start = static_cast<uint32_t>(audio.y(fna::mm::DproAudio::startBase + d));
			const int length = 2 * (audio.y(fna::mm::DproAudio::startBase + d + 1) - static_cast<int>(start));
			Waves::Drum drum{};
			for(int i = 0; i < static_cast<int>(Waves::g_points); ++i)
			{
				const int from = length * i / static_cast<int>(Waves::g_points), to = length * (i + 1) / static_cast<int>(Waves::g_points);
				int high = -2048, low = 2047;
				for(int n = from; n < to; ++n)
				{
					high = std::max(high, sample(start, n));
					low = std::min(low, sample(start, n));
				}
				drum[static_cast<size_t>(i) * 2] = static_cast<int16_t>(from < to ? high : 0);
				drum[static_cast<size_t>(i) * 2 + 1] = static_cast<int16_t>(from < to ? low : 0);
			}
			l.drums.push_back(drum);
		}
		l.sid.push_back(cycle(static_cast<int>(fna::mm::SidWaveTable::kSize), [&](const int _n) { return sid[static_cast<size_t>(_n)] >> 8; }));
		l.recordings = {std::begin(g_recordings), std::end(g_recordings)};
		for(uint32_t w = 0; w < fna::mm::DproWaveMemory::frames; ++w)
			l.digipro.push_back(cycle(1024, [frame = memory.frameData(w)](const int _n) { return frame[_n] >> 8; }));
		return l;
	}

	void provideWaves() { deskCore::Waves::provide(monomachineWaves); }
}
