#pragma once
// Sequencer trig feed (E1, docs/UI.md): which track fired at which absolute step, from the audio thread to the UI.
// A fixed single-producer single-consumer ring of plain structs: the producer (Session::render) never allocates, locks or waits;
// when the consumer is slow the NEWEST trig is dropped and counted (the UI only draws pulses, an old pulse is worth nothing).
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace fna
{
	struct TrigEvent
	{
		uint64_t frame = 0;     // internal (44.1 kHz domain) frame of the trig event
		uint32_t step = 0;      // absolute step since Start (the UI takes it modulo the pattern length)
		uint8_t track = 0;
		uint8_t flags = 0;      // bit 0: accented trig
	};

	class TrigFeed
	{
	public:
		static constexpr size_t capacity = 1024;    // power of two
		static constexpr uint8_t accentFlag = 1;

		// Producer (audio thread). False when full (counted in dropped()).
		bool push(const TrigEvent& _event)
		{
			const auto head = m_head.load(std::memory_order_relaxed);
			const auto tail = m_tail.load(std::memory_order_acquire);
			if(head - tail >= capacity) { m_dropped.fetch_add(1, std::memory_order_relaxed); return false; }
			m_ring[head & (capacity - 1)] = _event;
			m_head.store(head + 1, std::memory_order_release);
			return true;
		}
		// Consumer (one other thread, or the same one for the web build). Returns how many were written.
		size_t pop(TrigEvent* _out, size_t _max)
		{
			size_t n = 0;
			auto tail = m_tail.load(std::memory_order_relaxed);
			const auto head = m_head.load(std::memory_order_acquire);
			while(n < _max && tail != head) _out[n++] = m_ring[tail++ & (capacity - 1)];
			m_tail.store(tail, std::memory_order_release);
			return n;
		}
		[[nodiscard]] uint32_t dropped() const { return m_dropped.load(std::memory_order_relaxed); }
		[[nodiscard]] size_t size() const { return size_t(m_head.load(std::memory_order_acquire) - m_tail.load(std::memory_order_acquire)); }
		void reset() { m_tail.store(m_head.load(std::memory_order_acquire), std::memory_order_release); }   // consumer side

	private:
		std::array<TrigEvent, capacity> m_ring{};
		std::atomic<uint32_t> m_head{0}, m_tail{0};
		std::atomic<uint32_t> m_dropped{0};
	};
}
