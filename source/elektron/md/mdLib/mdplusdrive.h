#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace md
{
	constexpr size_t g_plusDriveMaxSerializedBytes = 512u * 1024u * 1024u;

	// The +Drive's contents: 512-byte sectors in pages of 64 KiB, shared until written. A copy of this value is a
	// snapshot (a page table, no sector bytes), so a state save takes it under the device lock and serializes it after
	// the lock is released; the drive makes its own copy of a page a snapshot still holds before it writes to it.
	// Sectors that hold only 0xff (erased) are not stored.
	class PlusDriveImage
	{
	public:
		using Sector = std::array<uint8_t, 512>;
		// The most sectors a serialized image within g_plusDriveMaxSerializedBytes can hold
		static constexpr uint32_t g_maxStoredSectors =
			static_cast<uint32_t>((g_plusDriveMaxSerializedBytes - 16) / (4 + 512));

		size_t sectorCount() const { return m_count; }
		const uint8_t* find(uint32_t _sector) const;		// null: erased
		// True when the contents changed. An erased sector (all 0xff) is removed.
		bool write(uint32_t _sector, const Sector& _data);
		// The next stored sector would not fit g_plusDriveMaxSerializedBytes: a project could not be saved with it
		bool full() const { return m_count >= g_maxStoredSectors; }
		void clear();
		void swap(PlusDriveImage& _other) noexcept;
		std::vector<uint8_t> serialize() const;	// "MDPD", sectors ascending
		bool operator==(const PlusDriveImage& _other) const;
		bool operator!=(const PlusDriveImage& _other) const { return !(*this == _other); }

	private:
		static constexpr uint32_t g_pageSectors = 128;
		struct Page
		{
			std::array<uint64_t, 2> used{};
			std::array<Sector, g_pageSectors> data{};
			bool has(const uint32_t _i) const { return (used[_i >> 6] >> (_i & 63)) & 1; }
		};
		Page& writablePage(uint32_t _page);

		std::vector<std::shared_ptr<Page>> m_pages;	// empty until the first sector is stored
		uint32_t m_count = 0;
	};

	// Serial MMC device connected to the Machinedrum MKII Port A pins. The
	// ColdFire drives clock on bit 2 and uses bit 3 as the bidirectional command
	// line; bits 7..4 are the four data lines. Storage commands are implemented
	// separately from the wire protocol so a sparse backing store can be used.
	class PlusDrive
	{
	public:
		void reset();
		void setEnabled(bool _enabled);
		void portChanged(uint8_t _direction, uint8_t _output);
		uint8_t inputLevel() const;
		// CPU cycle of the Port A access in progress. Enables the data-output delay
		// model below; a host that never sets it (unit tests) sees no delay.
		void setBusCycle(uint64_t _cycle)
		{
			m_busCycle = _cycle;
			m_busCycleKnown = true;
		}

		bool enabled() const { return m_enabled; }
		bool initialized() const { return m_initialized; }
		uint64_t commandCount() const { return m_commandCount; }
		uint8_t lastCommand() const { return m_lastCommand; }
		size_t storedSectorCount() const { return m_image.sectorCount(); }
		std::vector<uint8_t> copyStorage() const { return m_image.serialize(); }
		PlusDriveImage image() const { return m_image; }
		const PlusDriveImage& storage() const { return m_image; }
		// The firmware reads or writes a block now: the storage may not be changed underneath it
		bool transferring() const { return m_reading || m_writeState != WriteState::Idle; }
		// Another image in the running machine (an edit of the editor's): O(1), _image leaves with the old one
		void exchangeImage(PlusDriveImage& _image)
		{
			m_image.swap(_image);
			storageChanged(true);
		}
		static bool validateStorage(const uint8_t* _data, size_t _size);
		static bool validateStorage(const std::vector<uint8_t>& _data)
		{
			return validateStorage(_data.data(), _data.size());
		}
		bool replaceStorage(const std::vector<uint8_t>& _data, bool _dirty = false);
		bool storageDirty() const { return m_storageGeneration != m_persistedGeneration; }
		uint64_t storageGeneration() const { return m_storageGeneration; }
		uint64_t persistedGeneration() const { return m_persistedGeneration; }
		void markStoragePersisted(uint64_t _generation);
		// O(1) ownership exchange of the backing store and its persistence
		// generations. Wire-protocol state stays with each drive.
		void exchangeStorage(PlusDrive& _other);

	private:
		void clockEdge(uint8_t _direction, uint8_t _output);
		void receiveCommandBit(bool _bit);
		void executeCommand();
		void advanceReadData(uint8_t _direction);
		void advanceWriteData(uint8_t _direction, uint8_t _output);
		void queueShortResponse(uint32_t _value);
		void queueLongResponse(const std::array<uint8_t, 16>& _value);
		void queueResponse(const uint8_t* _bytes, size_t _size);
		void storageChanged(bool _dirty);

		bool m_enabled = false;
		bool m_clock = false;
		bool m_commandOutput = true;
		std::array<uint8_t, 6> m_command{};
		size_t m_commandBits = 0;
		std::array<uint8_t, 17> m_response{};
		size_t m_responseBits = 0;
		size_t m_responseCursor = 0;
		size_t m_responseDelay = 0;
		bool m_initialized = false;
		bool m_reading = false;
		bool m_singleBlock = false;
		size_t m_dataDelay = 0;
		size_t m_dataCursor = 0;
		uint8_t m_dataOutput = 0xf0;
		// The data lines settle shortly after a clock edge: a read issued right
		// behind the edge still sees the previous nibble (see inputLevel()).
		uint8_t m_dataOutputBeforeEdge = 0xf0;
		uint64_t m_lastEdgeCycle = 0;
		bool m_lastEdgeTimed = false;
		uint64_t m_busCycle = 0;
		bool m_busCycleKnown = false;
		uint32_t m_readSector = 0;
		enum class WriteState { Idle, AwaitStart, Data, Crc, Response };
		WriteState m_writeState = WriteState::Idle;
		bool m_singleWrite = false;
		uint32_t m_writeSector = 0;
		size_t m_writeCursor = 0;
		size_t m_writeResponseCursor = 0;
		std::array<uint8_t, 512> m_writeBlock{};
		bool m_writeRejected = false;
		PlusDriveImage m_image;
		bool m_writeSawIdleData = false;
		uint64_t m_storageGeneration = 0;
		uint64_t m_persistedGeneration = 0;
		uint64_t m_commandCount = 0;
		uint8_t m_lastCommand = 0xff;
	};
}
