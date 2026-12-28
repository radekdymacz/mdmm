#pragma once
// The engine -> UI snapshot (docs/UI.md (UI core: one value, one queue, one frame) 3.3): one fixed-layout record of 32-bit words, offsets generated from
// contract/schema/snapshot.layout.json (fnaSnapshotLayout.h). The audio thread fills a free slot and publishes it; a reader on any
// other thread copies the newest published record. Triple buffer: three preallocated slots and one atomic word. Neither side waits,
// locks, allocates or parses anything; the writer never touches a slot the reader holds. One writer thread, one reader at a time
// (a host with several bridge threads serialises its readers).
#include "fnaSnapshotLayout.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace fna
{
	using SnapshotWords = std::array<uint32_t, snapshot::words>;

	class SnapshotBuffer
	{
	public:
		// Writer: the slot to fill. It holds whatever an earlier record left in it, so a writer sets every field.
		SnapshotWords& writeSlot() { return m_slots[m_write]; }
		// Writer: hand the filled slot over; the slot that was waiting becomes the next one to fill.
		void publish()
		{
			const uint32_t previous = m_middle.exchange(m_write | dirty, std::memory_order_acq_rel);
			m_write = previous & indexMask;
			m_published.store(true, std::memory_order_release);
		}
		// Reader: copies the newest published record into _out. False while nothing was ever published.
		bool take(SnapshotWords& _out)
		{
			if(!m_published.load(std::memory_order_acquire)) return false;
			if(m_middle.load(std::memory_order_acquire) & dirty)
				m_read = m_middle.exchange(m_read, std::memory_order_acq_rel) & indexMask;   // our slot goes to the middle, clean; we get the new record
			_out = m_slots[m_read];
			return true;
		}

	private:
		static constexpr uint32_t dirty = 4u, indexMask = 3u;
		std::array<SnapshotWords, 3> m_slots{};
		uint32_t m_write = 0, m_read = 2;                 // slot 1 starts in the middle
		std::atomic<uint32_t> m_middle{1};
		std::atomic<bool> m_published{false};
	};

	// Typed access to one record by field (writers and tests). memcpy keeps it alignment- and aliasing-safe.
	class SnapshotView
	{
	public:
		explicit SnapshotView(uint32_t* _words) : m_w(_words) {}
		void u32(const snapshot::Field _f, const uint32_t _v, const size_t _i = 0) { m_w[_f.off + _i] = _v; }
		void i32(const snapshot::Field _f, const int32_t _v, const size_t _i = 0) { std::memcpy(m_w + _f.off + _i, &_v, 4); }
		void f32(const snapshot::Field _f, const float _v, const size_t _i = 0) { std::memcpy(m_w + _f.off + _i, &_v, 4); }
		void u64(const snapshot::Field _f, const uint64_t _v) { std::memcpy(m_w + _f.off, &_v, 8); }
		void f64(const snapshot::Field _f, const double _v) { std::memcpy(m_w + _f.off, &_v, 8); }
		void i16(const snapshot::Field _f, const int16_t _v, const size_t _i) { std::memcpy(reinterpret_cast<char*>(m_w + _f.off) + 2 * _i, &_v, 2); }
		[[nodiscard]] uint32_t getU32(const snapshot::Field _f, const size_t _i = 0) const { return m_w[_f.off + _i]; }
		[[nodiscard]] int32_t getI32(const snapshot::Field _f, const size_t _i = 0) const { int32_t v; std::memcpy(&v, m_w + _f.off + _i, 4); return v; }
		[[nodiscard]] float getF32(const snapshot::Field _f, const size_t _i = 0) const { float v; std::memcpy(&v, m_w + _f.off + _i, 4); return v; }
		[[nodiscard]] uint64_t getU64(const snapshot::Field _f) const { uint64_t v; std::memcpy(&v, m_w + _f.off, 8); return v; }
		[[nodiscard]] double getF64(const snapshot::Field _f) const { double v; std::memcpy(&v, m_w + _f.off, 8); return v; }
		[[nodiscard]] int16_t getI16(const snapshot::Field _f, const size_t _i) const { int16_t v; std::memcpy(&v, reinterpret_cast<const char*>(m_w + _f.off) + 2 * _i, 2); return v; }

	private:
		uint32_t* m_w;
	};
}
