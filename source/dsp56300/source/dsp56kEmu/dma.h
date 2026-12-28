#pragma once

#include <array>
#include <vector>

#include "types.h"

namespace dsp56k
{
	class Dma;
	class IPeripherals;

	class DmaChannel
	{
	public:
		enum DcrBits
		{
			Dss0, Dss1,								// DMA Source Space
			Dds0, Dds1,								// DMA Destination Space
			Dam0, Dam1, Dam2, Dam3, Dam4, Dam5,		// DMA Address Mode
			D3d,									// Three-Dimensional Mode
			Drs0, Drs1, Drs2, Drs3, Drs4,			// DMA Request Source
			Dcon,									// DMA Continuous Mode Enable
			Dpr0, Dpr1,								// DMA Channel Priority
			Dtm0, Dtm1, Dtm2,						// DMA Transfer Mode
			Die,									// DMA Interrupt Enable
			De										// DMA Channel Enable
		};

		enum class AddressGenMode
		{
			DualCounterDOR0,
			DualCounterDOR1,
			DualCounterDOR2,
			DualCounterDOR3,
			SingleCounterAnoUpdate,
			SingleCounterApostInc,
			reserved110,
			reserved111
		};

		enum class CounterType
		{
			CounterA,
			CounterB,
			CounterC,
			CounterD,
			CounterE
		};

		enum class RequestSource
		{
			ExternalIRQA          = 0b00000, // External (IRQA pin)
			ExternalIRQB          = 0b00001, // External (IRQB pin)
			ExternalIRQC          = 0b00010, // External (IRQC pin)
			ExternalIRQD          = 0b00011, // External (IRQD pin)
			DMAChannel0           = 0b00100, // Transfer done from DMA channel 0
			DMAChannel1           = 0b00101, // Transfer done from DMA channel 1
			DMAChannel2           = 0b00110, // Transfer done from DMA channel 2
			DMAChannel3           = 0b00111, // Transfer done from DMA channel 3
			DMAChannel4           = 0b01000, // Transfer done from DMA channel 4
			DMAChannel5           = 0b01001, // Transfer done from DMA channel 5

			// DSP56362
			DaxTransmitData       = 0b01010, // DAX transmit data
			EsaiReceiveData       = 0b01011, // ESAI receive data (RDF=1)
			EsaiTransmitData      = 0b01100, // ESAI transmit data (TDE=1)
			ShiHtxEmpty           = 0b01101, // SHI HTX empty
			ShiFifoNotEmpty       = 0b01110, // SHI FIFO not empty
			ShiFifoFull           = 0b01111, // SHI FIFO full
			HostReceiveData       = 0b10000, // Host receive data
			HostTransmitData      = 0b10001, // Host transmit data
			Timer0                = 0b10010, // TIMER0 (TCF=1)
			Timer1                = 0b10011, // TIMER1 (TCF=1)
			Timer2                = 0b10100, // TIMER2 (TCF=1)
			Dsp56362Reserved      = 0b10101,

			// DSP56303
			Essi0ReceiveData      = 0b01010, // ESSI0 receive data (RDF0 = 1)
			Essi0TransmitData     = 0b01011, // ESSI0 transmit data (TDE0 = 1))
			Essi1ReceiveData      = 0b01100, // ESSI1 receive data (RDF1 = 1)
			Essi1TransmitData     = 0b01101, // ESSI1 transmit data (TDE1 = 1))
			Hi08ReceiveDataFull   = 0b10011, // Host receive data full (HRDF = 1)
			Hi08TransmitDataEmpty = 0b10100, // Host transmit data empty (HTDE = 1)
			Dsp56303Reserved      = 0b10101,

			Count = Dsp56303Reserved
		};

		static_assert(RequestSource::Dsp56362Reserved == RequestSource::Dsp56303Reserved, "update definition of Count in request sources");

		enum class TransferMode
		{
			BlockTriggerRequestClearDE,		// Mode = Block, Trigger = Request, Clear DE = yes
			WordTriggerRequestClearDE,		// Mode = Word, Trigger = Request, Clear DE = yes
			LineTriggerRequestClearDE,		// Mode = Line, Trigger = Request, Clear DE = yes
			BlockTriggerDEClearDE,			// Mode = Block, Trigger = DE, Clear DE = yes
			BlockTriggerRequest,			// Mode = Block, Trigger = Request, Clear DE = no
			WordTriggerRequest,				// Mode = Word, Trigger = Request, Clear DE = no
		};

		DmaChannel(Dma& _dma, IPeripherals& _peripherals, TWord _index);

		void setDSR(TWord _address);
		void setDDR(TWord _address);
		void setDCO(TWord _count);
		void setDCR(TWord _controlRegister);

		const TWord& getDSR() const;
		const TWord& getDDR() const;
		const TWord& getDCO() const;
		const TWord& getDCR() const;

		uint32_t exec();

		void triggerByRequest();

		/*	Serves up to _count requests of the channel's request source back to back, one word each, as if the
			source had raised them one after the other with nothing in between. With _source each word is taken
			from there instead of being read from the channel's source address, for a receive channel whose words
			did not come through the peripheral. Stops at the end of the channel's block, after its transfer done
			(interrupt, enable bit, transfer-done request of other channels), also in the mode that keeps the channel
			enabled for the next block, and stops when the channel is not enabled. Returns the number of words moved.
			Only for a channel that servesRequests(); any other channel is left alone and 0 returned.

			For an owner that carries a serial port's traffic itself (a burst handed over at one point in time
			instead of slot by slot) and still wants the channel's addresses, counters, enable bit, interrupt and
			transfer-done request to end up exactly as the DMA code leaves them.
		*/
		uint32_t execRequests(uint32_t _count, const TWord* _source = nullptr);

		/*	Stores the words that the next _count requests are going to move, at the addresses the channel will
			put them, and leaves the channel as it was: addresses, counters, enable bit, no interrupt. For an
			owner that has a burst before the time its transfer ends on the wire: the data can be in place as
			early as the first word would have arrived, while execRequests still ends the transfer at its time.
			Stops at the end of the channel's block. Memory destinations only: stops before a word that would go to
			a peripheral register, which would otherwise see it twice. Returns the
			number of words stored, 0 for a channel that is not enabled or not servesRequests().
		*/
		uint32_t previewRequests(uint32_t _count, const TWord* _source);

		/*	Whether execRequests and previewRequests serve the channel as it is configured, enabled or not: a word
			transfer mode in which one request moves one word. Not a line or block mode, and not post-increment on
			both sides outside three-dimensional mode, which execTransfer() moves as one block. Reserved address or
			counter modes are refused. Lets an owner tell a refused channel from one that had nothing left to move.
		*/
		bool servesRequests() const;

		/*	The words the channel moves before the end of its current block: the whole block for a channel just
			armed, fewer once it has moved some. 0 for a channel that is not enabled. In
			three-dimensional and two-dimensional modes the progress is in the working counters, not in DCO, so
			getDCO() alone cannot tell.
		*/
		uint32_t wordsLeftInBlock() const;

		TransferMode getTransferMode() const;
		TWord getPriority() const;
		RequestSource getRequestSource() const;
		TWord getAddressMode() const;
		EMemArea getSourceSpace() const;
		EMemArea getDestinationSpace() const;
		bool isRequestTrigger() const;
		bool isDEClearedAfterTransfer() const;
		AddressGenMode getSourceAddressGenMode() const;
		AddressGenMode getDestinationAddressGenMode() const;
		TWord getDAM() const;

		static EMemArea convertMemArea(TWord _space);

		bool isPeripheralAddr(EMemArea _area, TWord _first, TWord _count) const;
		bool isPeripheralAddr(EMemArea _area, TWord _addr) const;

		bool bridgedOverlap(EMemArea _area, TWord _first, TWord _count) const;

		void extractDCOHML(TWord& _h, TWord& _m, TWord& _l) const;

	private:
		// execTransfer() moves a whole block in one call when both sides post-increment (outside three-dimensional mode)
		static bool movesBlockPerCall(const AddressGenMode _source, const AddressGenMode _destination)
		{
			return _source == AddressGenMode::SingleCounterApostInc && _destination == AddressGenMode::SingleCounterApostInc;
		}

		void memCopy(EMemArea _dstArea, TWord _dstAddr, EMemArea _srcArea, TWord _srcAddr, TWord _count) const;
		void memFill(EMemArea _dstArea, TWord _dstAddr, EMemArea _srcArea, TWord _srcAddr, TWord _count) const;
		void memCopyToFixedDest(EMemArea _dstArea, TWord _dstAddr, EMemArea _srcArea, TWord _srcAddr, TWord _count) const;

		bool dualModeIncrement(TWord& _dst, TWord _dor);

		TWord memRead(EMemArea _area, TWord _addr) const;
		void memWrite(EMemArea _area, TWord _addr, TWord _value) const;

		TWord* getMemPtr(EMemArea _area, TWord _addr) const;

		bool execTransfer();
		// The words of a request burst that need no look at the counters, moved at once: up to the last word of a line or
		// of the block, which execTransfer() takes. Returns how many, 0 where there is no such run.
		uint32_t execRun(uint32_t _count, const TWord* _source);
		void finishTransfer();

		const TWord m_index;

		Dma& m_dma;
		IPeripherals& m_peripherals;

		TWord m_dsr = 0;
		TWord m_ddr = 0;
		TWord m_dco = 0;
		TWord m_dcr = 0;

		TWord m_dcoh = 0;
		TWord m_dcom = 0;
		TWord m_dcol = 0;

		TWord m_dcohInit = 0;
		TWord m_dcomInit = 0;
		TWord m_dcolInit = 0;

		int32_t m_pendingTransfer = 0;
		uint64_t m_lastClock = 0;

		mutable const TWord* m_requestWords = nullptr;	// execRequests/previewRequests: where the next word comes from, set only while execTransfer() runs
	};

	class Dma
	{
	public:
		enum DstrBits
		{
			Dtd0, Dtd1, Dtd2, Dtd3, Dtd4, Dtd5,		// DMA Transfer Done
			DstrUnusedBit6, DstrUnusedBit7,
			Dact,									// DMA Active
			Dch0, Dch1, Dch2,						// DMA Active Channel

			DchMask = (1<<Dch0) | (1<<Dch1) | (1<<Dch2)
		};

		using ChannelList = std::vector<DmaChannel*>;

		Dma(IPeripherals& _peripherals);

//		void setDSTR(TWord _value);
		const TWord& getDSTR() const;

		void setDOR(TWord _index, TWord _value);
		TWord getDOR(TWord _index) const;

		void setDSR(const TWord _channel, const TWord _address) { m_channels[_channel].setDSR(_address); }
		void setDDR(const TWord _channel, const TWord _address) { m_channels[_channel].setDDR(_address); }
		void setDCO(const TWord _channel, const TWord _count) { m_channels[_channel].setDCO(_count); }
		void setDCR(const TWord _channel, const TWord _controlRegister) { m_channels[_channel].setDCR(_controlRegister); }

		const TWord& getDSR(const TWord _channel) const { return m_channels[_channel].getDSR(); }
		const TWord& getDDR(const TWord _channel) const { return m_channels[_channel].getDDR(); }
		const TWord& getDCO(const TWord _channel) const { return m_channels[_channel].getDCO(); }
		const TWord& getDCR(const TWord _channel) const { return m_channels[_channel].getDCR(); }

		uint32_t execRequests(const TWord _channel, const uint32_t _count, const TWord* _source = nullptr) { return m_channels[_channel].execRequests(_count, _source); }
		uint32_t previewRequests(const TWord _channel, const uint32_t _count, const TWord* _source) { return m_channels[_channel].previewRequests(_count, _source); }
		bool servesRequests(const TWord _channel) const { return m_channels[_channel].servesRequests(); }
		uint32_t wordsLeftInBlock(const TWord _channel) const { return m_channels[_channel].wordsLeftInBlock(); }

		// execRequests() and previewRequests() move runs of memory instead of single words where they can
		void setMoveRuns(const bool _on) { m_moveRuns = _on; }
		bool getMoveRuns() const { return m_moveRuns; }

		uint32_t exec() noexcept;
		void setActiveChannel(TWord _channel);
		void clearActiveChannel(TWord _channel);

		bool hasTrigger(DmaChannel::RequestSource _source) const;
		bool trigger(DmaChannel::RequestSource _source) const;
		void addTriggerTarget(DmaChannel* _channel);
		void removeTriggerTarget(const DmaChannel* _channel);

	private:
		TWord m_dstr;
		std::array<DmaChannel, 6> m_channels;
		std::array<TWord, 4> m_dor{};
		bool m_moveRuns = false;
		std::array<ChannelList, static_cast<uint32_t>(DmaChannel::RequestSource::Count)> m_requestTargets;
	};
}
