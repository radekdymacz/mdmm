#pragma once

// What the processor tells our own engine (mdNativeDevice.h) from outside its device lock: how much of the time the sound takes
// (the guard against an overload, Monomachine::setLoad), whether it has more than the machine has and which track a MIDI keyboard plays (mdKeyTrack.h). Atomics only: the
// audio thread measures, the message thread chooses, and tell() hands it over under the device lock after each block. Pure,
// the device is a template for the test.

#include <atomic>
#include <cstdint>

namespace mdJucePlugin
{
	class OwnEngineFeed
	{
	public:
		static constexpr int g_byChannel = -1;
		static constexpr uint64_t g_windowNs = 50'000'000;	// a reading every 50 ms of sound

		// The audio thread, after each processBlock: its time, its frames. Offline nobody waits for the sound: every voice plays.
		void onBlock(const uint64_t _busyNs, const int _frames, const double _sampleRate, const bool _offline) noexcept
		{
			if(_offline)
			{
				m_busy = m_budget = 0;
				m_share.store(-1, std::memory_order_relaxed);
				m_readings.fetch_add(1, std::memory_order_release);
				return;
			}
			if(_frames <= 0 || !(_sampleRate > 0))
				return;
			m_busy += _busyNs;
			m_budget += static_cast<uint64_t>(static_cast<double>(_frames) * 1e9 / _sampleRate);
			if(m_budget < g_windowNs)
				return;
			m_share.store(static_cast<double>(m_busy) / static_cast<double>(m_budget), std::memory_order_relaxed);
			m_readings.fetch_add(1, std::memory_order_release);
			m_busy = m_budget = 0;
		}

		// Any thread: the synth track (0-15) a keyboard plays, or g_byChannel.
		void setKeysTrack(const int _track) noexcept { m_keysTrack.store(_track, std::memory_order_relaxed); }
		// EXTRA EFFECTS (Monomachine::setExtras), the person's setting.
		void setExtras(const bool _on) noexcept { m_extras.store(_on, std::memory_order_relaxed); }
		// A keyboard went away or its port was switched: the keys it held come up.
		void letGo() noexcept { m_letGo.store(true, std::memory_order_release); }

		// Under the device lock.
		template<typename Device>
		void tell(Device& _device)
		{
			if(m_letGo.exchange(false, std::memory_order_acquire))
				_device.releaseKeys();
			_device.setExtras(m_extras.load(std::memory_order_relaxed));
			_device.setKeysTrack(m_keysTrack.load(std::memory_order_relaxed));
			if(const auto n = m_readings.load(std::memory_order_acquire); n != m_told)
			{
				m_told = n;
				_device.setLoad(m_share.load(std::memory_order_relaxed));
			}
		}

	private:
		uint64_t m_busy = 0, m_budget = 0;	// the audio thread's
		uint32_t m_told = 0;				// the device lock's
		std::atomic<uint32_t> m_readings{0};
		std::atomic<double> m_share{0};
		std::atomic<int> m_keysTrack{g_byChannel};
		std::atomic<bool> m_letGo{false};
		std::atomic<bool> m_extras{true};
	};
}
