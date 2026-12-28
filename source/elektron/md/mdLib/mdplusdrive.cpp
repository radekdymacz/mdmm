#include "mdplusdrive.h"

#include <algorithm>
#include <atomic>
#include <utility>

namespace md
{
	namespace
	{
		constexpr uint8_t g_clock = 0x04;
		constexpr uint8_t g_command = 0x08;
		constexpr std::array<uint8_t, 4> g_storageMagic{{'M', 'D', 'P', 'D'}};
		constexpr uint32_t g_storageVersion = 1;
		constexpr size_t g_storageHeaderSize = 16;
		constexpr size_t g_storageRecordSize = 4 + 512;
		constexpr uint32_t g_sectorCount = 2u * 1024u * 1024u * 1024u / 512u;
		// A Port A read this many CPU cycles or fewer after a clock edge samples
		// the data lines before the card has driven the new nibble. OS 1.63's bulk
		// reader (copied to internal SRAM, used for 16 KiB sample-bank chunks)
		// reads in the instruction right after each clock write and clocks twice
		// after the start token to compensate; its slower readers sample three or
		// more cycles after the edge.
		constexpr uint64_t g_dataOutputDelayCycles = 1;

		uint32_t readBe32(const uint8_t* const _data)
		{
			return (static_cast<uint32_t>(_data[0]) << 24)
				| (static_cast<uint32_t>(_data[1]) << 16)
				| (static_cast<uint32_t>(_data[2]) << 8) | _data[3];
		}

		void appendBe32(std::vector<uint8_t>& _data, const uint32_t _value)
		{
			_data.push_back(static_cast<uint8_t>(_value >> 24));
			_data.push_back(static_cast<uint8_t>(_value >> 16));
			_data.push_back(static_cast<uint8_t>(_value >> 8));
			_data.push_back(static_cast<uint8_t>(_value));
		}

		// Stable, standards-shaped identity values. The OS uses the CSD geometry and
		// OCR capacity flags; product text and serial fields are informational.
		constexpr std::array<uint8_t, 16> g_cid{{
			0x15, 0x01, 0x00, 'G', 'M', 'D', '+', 'D', 'R', 0x01,
			0x12, 0x34, 0x56, 0x78, 0x01, 0xff}};
		constexpr std::array<uint8_t, 16> g_csd{{
			0xd0, 0x0f, 0x00, 0x32, 0x0f, 0x59, 0x00, 0x00,
			0xed, 0xc8, 0x7f, 0x80, 0x0a, 0x40, 0x00, 0xff}};
	}

	void PlusDrive::reset()
	{
		m_clock = false;
		m_commandOutput = true;
		m_command.fill(0);
		m_commandBits = 0;
		m_response.fill(0xff);
		m_responseBits = 0;
		m_responseCursor = 0;
		m_responseDelay = 0;
		m_initialized = false;
		m_reading = false;
		m_singleBlock = false;
		m_dataDelay = 0;
		m_dataCursor = 0;
		m_dataOutput = 0xf0;
		m_dataOutputBeforeEdge = 0xf0;
		m_lastEdgeCycle = 0;
		m_lastEdgeTimed = false;
		m_readSector = 0;
		m_writeState = WriteState::Idle;
		m_singleWrite = false;
		m_writeSector = 0;
		m_writeCursor = 0;
		m_writeResponseCursor = 0;
		m_writeBlock.fill(0xff);
		m_writeSawIdleData = false;
		m_writeRejected = false;
		m_commandCount = 0;
		m_lastCommand = 0xff;
	}

	void PlusDrive::setEnabled(const bool _enabled)
	{
		if(m_enabled == _enabled)
			return;
		m_enabled = _enabled;
		reset();
	}

	const uint8_t* PlusDriveImage::find(const uint32_t _sector) const
	{
		const auto page = _sector / g_pageSectors;
		if(page >= m_pages.size() || !m_pages[page])
			return nullptr;
		const auto index = _sector % g_pageSectors;
		return m_pages[page]->has(index) ? m_pages[page]->data[index].data() : nullptr;
	}

	PlusDriveImage::Page& PlusDriveImage::writablePage(const uint32_t _page)
	{
		if(m_pages.empty())
			m_pages.resize(g_sectorCount / g_pageSectors);
		auto& page = m_pages[_page];
		if(!page)
			page = std::make_shared<Page>();
		else if(page.use_count() != 1)
			page = std::make_shared<Page>(*page);	// a snapshot holds it
		else
			// The last snapshot may just have let go of it on another thread: its reads are over before this write
			std::atomic_thread_fence(std::memory_order_acquire);
		return *page;
	}

	bool PlusDriveImage::write(const uint32_t _sector, const Sector& _data)
	{
		if(_sector >= g_sectorCount)
			return false;
		const auto* const stored = find(_sector);
		const auto index = _sector % g_pageSectors;
		if(std::all_of(_data.begin(), _data.end(), [](const uint8_t _byte) { return _byte == 0xff; }))
		{
			if(!stored)
				return false;
			auto& page = writablePage(_sector / g_pageSectors);
			page.used[index >> 6] &= ~(uint64_t{1} << (index & 63));
			--m_count;
			return true;
		}
		if(stored && std::equal(_data.begin(), _data.end(), stored))
			return false;
		const bool added = !stored;
		auto& page = writablePage(_sector / g_pageSectors);
		page.data[index] = _data;
		page.used[index >> 6] |= uint64_t{1} << (index & 63);
		if(added)
			++m_count;
		return true;
	}

	void PlusDriveImage::clear()
	{
		m_pages.clear();
		m_count = 0;
	}

	void PlusDriveImage::swap(PlusDriveImage& _other) noexcept
	{
		m_pages.swap(_other.m_pages);
		std::swap(m_count, _other.m_count);
	}

	std::vector<uint8_t> PlusDriveImage::serialize() const
	{
		std::vector<uint8_t> result;
		result.reserve(g_storageHeaderSize + m_count * g_storageRecordSize);
		result.insert(result.end(), g_storageMagic.begin(), g_storageMagic.end());
		appendBe32(result, g_storageVersion);
		appendBe32(result, 512);
		appendBe32(result, m_count);
		for(uint32_t p = 0; p < m_pages.size(); ++p)
		{
			if(!m_pages[p])
				continue;
			const auto& page = *m_pages[p];
			for(uint32_t i = 0; i < g_pageSectors; ++i)
			{
				if(!page.has(i))
					continue;
				appendBe32(result, p * g_pageSectors + i);
				result.insert(result.end(), page.data[i].begin(), page.data[i].end());
			}
		}
		return result;
	}

	bool PlusDriveImage::operator==(const PlusDriveImage& _other) const
	{
		if(m_count != _other.m_count)
			return false;
		for(uint32_t p = 0; p < m_pages.size(); ++p)
		{
			if(!m_pages[p] || (p < _other.m_pages.size() && m_pages[p] == _other.m_pages[p]))
				continue;
			for(uint32_t i = 0; i < g_pageSectors; ++i)
			{
				if(!m_pages[p]->has(i))
					continue;
				const auto* const theirs = _other.find(p * g_pageSectors + i);
				const auto& ours = m_pages[p]->data[i];
				if(!theirs || !std::equal(ours.begin(), ours.end(), theirs))
					return false;
			}
		}
		return true;	// equal counts, and every sector of ours is theirs
	}

	bool PlusDrive::validateStorage(const uint8_t* const _data, const size_t _size)
	{
		if(_size == 0)
			return true;
		if(_size < g_storageHeaderSize || !_data
			|| !std::equal(g_storageMagic.begin(), g_storageMagic.end(), _data)
			|| readBe32(_data + 4) != g_storageVersion
			|| readBe32(_data + 8) != 512)
			return false;
		const uint32_t count = readBe32(_data + 12);
		if(count > g_sectorCount
			|| _size != g_storageHeaderSize
				+ static_cast<size_t>(count) * g_storageRecordSize)
			return false;
		if(count == 0)
			return true;

		std::vector<uint8_t> seen((g_sectorCount + 7u) / 8u);
		size_t offset = g_storageHeaderSize;
		for(uint32_t i = 0; i < count; ++i, offset += g_storageRecordSize)
		{
			const uint32_t sector = readBe32(_data + offset);
			if(sector >= g_sectorCount)
				return false;
			const auto mask = static_cast<uint8_t>(1u << (sector & 7u));
			auto& byte = seen[sector >> 3u];
			if(byte & mask)
				return false;
			byte |= mask;
		}
		return true;
	}

	bool PlusDrive::replaceStorage(const std::vector<uint8_t>& _data, const bool _dirty)
	{
		if(_data.empty())
		{
			if(m_image.sectorCount())
			{
				m_image.clear();
				storageChanged(_dirty);
			}
			else if(!_dirty)
				m_persistedGeneration = m_storageGeneration;
			return true;
		}
		if(!validateStorage(_data))
			return false;
		const uint32_t count = readBe32(_data.data() + 12);

		PlusDriveImage image;
		size_t offset = g_storageHeaderSize;
		for(uint32_t i = 0; i < count; ++i, offset += g_storageRecordSize)
		{
			const uint32_t sector = readBe32(_data.data() + offset);
			PlusDriveImage::Sector block{};
			std::copy_n(_data.begin() + static_cast<std::ptrdiff_t>(offset + 4),
				block.size(), block.begin());
			image.write(sector, block);
		}
		if(m_image != image)
		{
			m_image.swap(image);
			storageChanged(_dirty);
		}
		else if(!_dirty)
			m_persistedGeneration = m_storageGeneration;
		return true;
	}

	void PlusDrive::storageChanged(const bool _dirty)
	{
		if(++m_storageGeneration == 0)
		{
			m_storageGeneration = 1;
			m_persistedGeneration = 0;
		}
		if(!_dirty)
			m_persistedGeneration = m_storageGeneration;
	}

	void PlusDrive::markStoragePersisted(const uint64_t _generation)
	{
		if(_generation > m_persistedGeneration && _generation <= m_storageGeneration)
			m_persistedGeneration = _generation;
	}

	void PlusDrive::exchangeStorage(PlusDrive& _other)
	{
		if(this == &_other)
			return;
		m_image.swap(_other.m_image);
		std::swap(m_storageGeneration, _other.m_storageGeneration);
		std::swap(m_persistedGeneration, _other.m_persistedGeneration);
	}

	void PlusDrive::portChanged(const uint8_t _direction, const uint8_t _output)
	{
		if(!m_enabled || !(_direction & g_clock))
		{
			m_clock = false;
			return;
		}
		if(m_writeState == WriteState::AwaitStart && (_direction & 0xf0) == 0xf0)
		{
			if((_output & 0xf0) == 0xf0)
				m_writeSawIdleData = true;
			else if((_output & 0xf0) == 0 && m_writeSawIdleData)
			{
				m_writeState = WriteState::Data;
				m_writeCursor = 0;
				m_writeBlock.fill(0xff);
				// This transition carries the four-bit start token. Data begins on
				// the following edge, so consume the clock phase without sampling it.
				m_clock = (_output & g_clock) != 0;
				return;
			}
		}

		const bool clock = (_output & g_clock) != 0;
		if(clock != m_clock)
			clockEdge(_direction, _output);
		m_clock = clock;
	}

	uint8_t PlusDrive::inputLevel() const
	{
		if(!m_enabled)
			return 0xff;
		// Data lines are pulled high while the block-transfer engine is idle.
		const bool settling = m_lastEdgeTimed && m_busCycleKnown
			&& m_busCycle - m_lastEdgeCycle <= g_dataOutputDelayCycles;
		return static_cast<uint8_t>(0x07
			| (settling ? m_dataOutputBeforeEdge : m_dataOutput)
			| (m_commandOutput ? g_command : 0));
	}

	void PlusDrive::clockEdge(const uint8_t _direction, const uint8_t _output)
	{
		if(_direction & g_command)
		{
			m_commandOutput = true;
			receiveCommandBit((_output & g_command) != 0);
			return;
		}

		if(m_responseDelay)
		{
			--m_responseDelay;
			m_commandOutput = true;
		}
		else if(m_responseCursor < m_responseBits)
		{
			const size_t byte = m_responseCursor / 8;
			const size_t bit = 7 - (m_responseCursor % 8);
			m_commandOutput = ((m_response[byte] >> bit) & 1) != 0;
			++m_responseCursor;
		}
		else
			m_commandOutput = true;
		m_dataOutputBeforeEdge = m_dataOutput;
		m_lastEdgeCycle = m_busCycle;
		m_lastEdgeTimed = m_busCycleKnown;
		advanceReadData(_direction);
		advanceWriteData(_direction, _output);
	}

	void PlusDrive::receiveCommandBit(const bool _bit)
	{
		if(!m_commandBits)
		{
			// MMC commands begin with a zero start bit. Ignore idle clocks.
			if(_bit)
				return;
			m_command.fill(0);
		}

		const size_t byte = m_commandBits / 8;
		m_command[byte] = static_cast<uint8_t>((m_command[byte] << 1) | (_bit ? 1 : 0));
		if(++m_commandBits == 48)
		{
			m_commandBits = 0;
			executeCommand();
		}
	}

	void PlusDrive::executeCommand()
	{
		// The top two bits are the MMC start/transmission framing; the command index
		// occupies the lower six bits.
		m_lastCommand = static_cast<uint8_t>(m_command[0] & 0x3f);
		const uint32_t argument = (static_cast<uint32_t>(m_command[1]) << 24)
			| (static_cast<uint32_t>(m_command[2]) << 16)
			| (static_cast<uint32_t>(m_command[3]) << 8) | m_command[4];
		++m_commandCount;
		switch(m_lastCommand)
		{
		case 0: // GO_IDLE_STATE: no response
			m_initialized = false;
			m_responseBits = 0;
			m_responseCursor = 0;
			m_responseDelay = 0;
			break;
		case 1: // SEND_OP_COND: ready, sector-addressed, supported voltage window
			queueShortResponse(0xc0ff8080u);
			break;
		case 2: // ALL_SEND_CID
			queueLongResponse(g_cid);
			break;
		case 3: // SET_RELATIVE_ADDR
			queueShortResponse(0x00000700u); // ready, STANDBY state
			break;
		case 6: // SWITCH
		case 7: // SELECT_CARD
		case 16: // SET_BLOCKLEN
			queueShortResponse(0x00000900u); // ready, TRANSFER state
			if(m_lastCommand == 16)
				m_initialized = true;
			break;
		case 9: // SEND_CSD
			queueLongResponse(g_csd);
			break;
		case 12: // STOP_TRANSMISSION
			m_reading = false;
			m_writeState = WriteState::Idle;
			m_dataOutput = 0xf0;
			queueShortResponse(0x00000900u);
			break;
		case 17: // READ_SINGLE_BLOCK
		case 18: // READ_MULTIPLE_BLOCK
			if(argument >= g_sectorCount)
			{
				queueShortResponse(0x80000900u); // OUT_OF_RANGE, TRANSFER state
				m_reading = false;
				m_writeState = WriteState::Idle;
				break;
			}
			queueShortResponse(0x00000900u);
			m_writeState = WriteState::Idle;
			m_reading = true;
			m_singleBlock = m_lastCommand == 17;
			m_readSector = argument;
			// R1 turnaround + 40 response bits + the host's trailing clocks.
			m_dataDelay = 52;
			m_dataCursor = 0;
			m_dataOutput = 0xf0;
			break;
		case 24: // WRITE_BLOCK
		case 25: // WRITE_MULTIPLE_BLOCK
			if(argument >= g_sectorCount)
			{
				queueShortResponse(0x80000900u); // OUT_OF_RANGE, TRANSFER state
				m_reading = false;
				m_writeState = WriteState::Idle;
				break;
			}
			queueShortResponse(0x00000900u);
			m_reading = false;
			m_writeState = WriteState::AwaitStart;
			m_singleWrite = m_lastCommand == 24;
			m_writeSector = argument;
			m_writeCursor = 0;
			m_writeResponseCursor = 0;
			m_writeSawIdleData = false;
			m_writeBlock.fill(0xff);
			break;
		default:
			// R1 with ILLEGAL_COMMAND. This keeps unsupported operations bounded and
			// visible to the guest instead of leaving the command line floating.
			queueShortResponse(1u << 22);
			break;
		}
	}

	void PlusDrive::advanceReadData(const uint8_t _direction)
	{
		if(!m_reading || (_direction & 0xf0) != 0)
			return;
		if(m_dataDelay)
		{
			--m_dataDelay;
			m_dataOutput = 0xf0;
			return;
		}

		constexpr size_t dataNibbles = 512 * 2;
		constexpr size_t crcNibbles = 16;
		if(m_dataCursor == 0)
			m_dataOutput = 0x00; // four-bit start token
		else if(m_dataCursor <= dataNibbles)
		{
			const size_t nibble = m_dataCursor - 1;
			const auto* const sector = m_image.find(m_readSector);
			const uint8_t byte = sector ? sector[nibble / 2] : 0xff;
			m_dataOutput = static_cast<uint8_t>((nibble & 1)
				? (byte << 4) : (byte & 0xf0));
		}
		else if(m_dataCursor <= dataNibbles + crcNibbles)
			m_dataOutput = 0x00; // one CRC16 per data line
		else
		{
			m_dataOutput = 0xf0;
			if(m_singleBlock)
				m_reading = false;
			else
			{
				if(m_readSector + 1 >= g_sectorCount)
				{
					m_reading = false;
					return;
				}
				++m_readSector;
				m_dataDelay = 2;
				m_dataCursor = 0;
				return;
			}
		}
		++m_dataCursor;
	}

	void PlusDrive::advanceWriteData(const uint8_t _direction, const uint8_t _output)
	{
		if(m_writeState == WriteState::Idle)
			return;

		const bool hostDrivesData = (_direction & 0xf0) == 0xf0;
		if(hostDrivesData)
		{
			const uint8_t nibble = static_cast<uint8_t>(_output >> 4);
			switch(m_writeState)
			{
			case WriteState::AwaitStart:
				break;
			case WriteState::Data:
			{
				const size_t byte = m_writeCursor / 2;
				if((m_writeCursor & 1) == 0)
					m_writeBlock[byte] = static_cast<uint8_t>(nibble << 4);
				else
					m_writeBlock[byte] |= nibble;
				if(++m_writeCursor == 512 * 2)
				{
					m_writeState = WriteState::Crc;
					m_writeCursor = 0;
				}
				break;
			}
			case WriteState::Crc:
				if(++m_writeCursor == 16)
				{
					// A drive a project could no longer be saved with takes no new sector: the card answers with
					// a write error instead of the save failing later
					m_writeRejected = m_image.full() && !m_image.find(m_writeSector)
						&& std::any_of(m_writeBlock.begin(), m_writeBlock.end(),
							[](const uint8_t _byte) { return _byte != 0xff; });
					if(!m_writeRejected && m_image.write(m_writeSector, m_writeBlock))
						storageChanged(true);
					if(m_writeSector + 1 >= g_sectorCount)
						m_singleWrite = true;
					++m_writeSector;
					m_writeState = WriteState::Response;
					m_writeResponseCursor = 0;
					m_dataOutput = 0xf0;
				}
				break;
			case WriteState::Response:
			case WriteState::Idle:
				break;
			}
			return;
		}

		if(m_writeState != WriteState::Response)
			return;

		// Four idle edges, then the five-bit status token (00101 accepted, 01101
		// write error), a short busy interval, and finally DAT0 high/ready.
		const std::array<bool, 5> accepted{{false, m_writeRejected, true, false, true}};
		if(m_writeResponseCursor < 4)
			m_dataOutput = 0xf0;
		else if(m_writeResponseCursor < 4 + accepted.size())
			m_dataOutput = accepted[m_writeResponseCursor - 4] ? 0xf0 : 0x70;
		else if(m_writeResponseCursor < 4 + accepted.size() + 8)
			m_dataOutput = 0x70;
		else
		{
			m_dataOutput = 0xf0;
			m_writeState = m_singleWrite ? WriteState::Idle : WriteState::AwaitStart;
			m_writeCursor = 0;
			m_writeSawIdleData = false;
			return;
		}
		++m_writeResponseCursor;
	}

	void PlusDrive::queueShortResponse(const uint32_t _value)
	{
		const std::array<uint8_t, 5> response{{
			0x3f,
			static_cast<uint8_t>(_value >> 24),
			static_cast<uint8_t>(_value >> 16),
			static_cast<uint8_t>(_value >> 8),
			static_cast<uint8_t>(_value)}};
		queueResponse(response.data(), response.size());
	}

	void PlusDrive::queueLongResponse(const std::array<uint8_t, 16>& _value)
	{
		std::array<uint8_t, 17> response{};
		response[0] = 0x3f;
		std::copy(_value.begin(), _value.end(), response.begin() + 1);
		queueResponse(response.data(), response.size());
	}

	void PlusDrive::queueResponse(const uint8_t* const _bytes, const size_t _size)
	{
		m_response.fill(0xff);
		std::copy_n(_bytes, std::min(_size, m_response.size()), m_response.begin());
		m_responseBits = std::min(_size, m_response.size()) * 8;
		m_responseCursor = 0;
		// The host supplies two turnaround edges before it starts polling CMD.
		m_responseDelay = 2;
		m_commandOutput = true;
	}
}
