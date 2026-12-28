#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

#include "mc68k/mc68k.h"
#include "mc68k/hdi08.h"
#include "hardwareLib/am29f.h"

#include "mdflash.h"
#include "mdmemorymap.h"
#include "mdsim.h"
#include "mdturbomidi.h"
#include "mdtypes.h"

#include "baseLib/compilerdefs.h"
#include "synthLib/midiBufferParser.h"

namespace md
{
	class Rom;
	class FrontPanel;
	class Hardware;

	// ColdFire MCF5206E microcontroller for the Elektron Machinedrum.
	//
	// This is the memory-map backend of the machine: it selects the ColdFire CPU
	// type on the shared Musashi core and routes the 32-bit ColdFire address space
	// to the ROM/RAM regions. The SIM peripheral window (0x300000) is modelled by
	// md::Sim; the two DSP HI08 host-port windows (0x500000 / 0x600000) are backed by
	// real dsp56kEmu DSP56303s (md::Dsp).
	//
	// Address map (from the public MAME skeleton's elektron_map; see COLDFIRE notes):
	//   0x00000000-0x000fffff  ROM  (flash low 1 MB)
	//   0x00100000-0x001fffff  patch RAM (bootstrap)            aliased at 0x00700000 (OS)
	//   0x00200000-0x002fffff  main RAM                         aliased at 0x20000000 / 0x40000000
	//   0x00300000-0x0030ffff  SIM peripheral window            (trap-logged)
	//   0x00310000-0x003fffff  upper loader RAM
	//   0x00500000-0x00500007  DSP 1 HI08                       (md::Dsp)
	//   0x00600000-0x00600007  DSP 2 HI08                       (md::Dsp)
	//   0x01000000-0x01001fff  ColdFire internal SRAM (8 KB)
	//   0x10000000-0x107fffff  ROM  (full 8 MB flash)
	class Microcontroller final : public mc68k::Mc68k, public MidiByteSink
	{
	public:
		Microcontroller(const Rom& _rom, MachineModel _model = MachineModel::Machinedrum,
			const std::vector<uint8_t>& _initialPatchRam = {},
			const std::vector<uint8_t>& _initialFlash = {});
		Microcontroller(const Rom& _rom, MachineModel _model,
			const std::vector<uint8_t>& _initialPatchRam,
			const std::vector<uint8_t>& _initialFlash,
			const std::vector<uint8_t>& _initialUserFlash);

		// mc68k::Mc68k overrides
		// One instruction, then the SIM and interrupt wiring it advanced. Inline: the
		// scheduler runs it for every ColdFire instruction.
		uint32_t exec() override
		{
			const auto cycles = execInstruction();
			advanceAfterCpu(cycles);
			return cycles;
		}
		uint32_t readIrqUserVector(uint8_t _level) override;
		uint16_t readImm16(uint32_t _addr) override;

		// Let the CPU core raise its standard illegal-instruction exception.
		uint32_t onIllegalInstruction(uint32_t _opcode) override;

		uint8_t  read8 (uint32_t _addr) override;
		uint16_t read16(uint32_t _addr) override;
		void     write8 (uint32_t _addr, uint8_t  _val) override;
		void     write16(uint32_t _addr, uint16_t _val) override;

		// Native 32 bit accesses, picked up by mc68k::memoryOps instead of its two-16-bit
		// default. Plain RAM is served in one step; everything else (flash, SIM, HI08,
		// patch RAM) is still two 16 bit accesses, high word first.
		uint32_t read32(uint32_t _addr);
		void     write32(uint32_t _addr, uint32_t _val);
		uint32_t readImm32(uint32_t _addr);

		// The memory fast lane (L11: fastRam and the native 32 bit accesses) can be turned off, which
		// sends every access through the full memory map, in two 16 bit steps for the 32 bit ones,
		// as before it. Same results either way; md::Hardware::setSpeedUps drives it, under the
		// owning Plugin device lock. The instruction page cache (readImm16) is not part of it.
		void setMemoryFastLane(const bool _on) { m_memoryFastLane = _on; }
		bool memoryFastLane() const { return m_memoryFastLane; }

		uint32_t getResetPC() override;
		uint32_t getResetSP() override;

		// ColdFire-facing HI08 register files for the two DSPs. The Hardware owns the
		// md::Dsp wrappers and registers their boot/bridge callbacks on these; the
		// Microcontroller just maps them into the address space (0x500000 / 0x600000).
		mc68k::Hdi08& getHdi08Dsp1() { return m_hdi08Dsp1; }	// DSP1 = mixer/codec
		mc68k::Hdi08& getHdi08Dsp2() { return m_hdi08Dsp2; }	// DSP2 = voice producer

		Sim& getSim() { return m_sim; }
		const Sim& getSim() const { return m_sim; }

		// Attach a front-panel decoder to receive the post-handshake UART2 host->panel
		// stream (LCD framebuffer + LED banks). Owned by the caller (md::Hardware).
		void setFrontPanel(FrontPanel* _fp) { m_frontPanel = _fp; }
		void setPanelLedTransitionCallback(
			std::function<void(uint8_t, uint8_t, uint64_t)> _callback)
		{
			m_panelLedTransitionCallback = std::move(_callback);
		}

		// Present a panel->host byte to the firmware over UART2 RX (the same channel as the
		// startup handshake). Used to deliver button/encoder events. Call from the CPU thread.
		bool tryQueuePanelRx(uint8_t _byte)
		{
			return m_sim.tryQueueRx(Sim::g_uartPanel, _byte);
		}
		void queuePanelRx(uint8_t _byte) { (void)tryQueuePanelRx(_byte); }
		size_t availablePanelRxBytes() const
		{
			return m_sim.availableRxBytes(Sim::g_uartPanel);
		}

		// B-010: UART1 sends at most _bytesPerSecond (0: at once). Call from the CPU thread.
		void setMidiTransmitRate(const uint32_t _bytesPerSecond)
		{
			m_sim.setMidiTransmitCharacterCycles(_bytesPerSecond ? static_cast<uint32_t>(g_ucClockHz / _bytesPerSecond) : 0);
		}
		// Present a MIDI byte to the firmware over UART1 RX. Call from the CPU thread.
		bool tryQueueMidiRx(uint8_t _byte)
		{
			return m_sim.tryQueueRx(Sim::g_uartMidi, _byte);
		}
		bool tryWriteMidiByte(uint8_t _byte) override
		{
			return tryQueueMidiRx(_byte);
		}
		void queueMidiRx(uint8_t _byte) { (void)tryQueueMidiRx(_byte); }
		size_t queuedMidiRxBytes() const
		{
			return m_sim.queuedRxBytes(Sim::g_uartMidi);
		}
		size_t queuedMidiByteCount() const override
		{
			return queuedMidiRxBytes();
		}
		size_t availableMidiRxBytes() const
		{
			return m_sim.availableRxBytes(Sim::g_uartMidi);
		}
		size_t midiRxOverflowCount() const
		{
			return m_sim.rxOverflowCount(Sim::g_uartMidi);
		}
		uint64_t midiRxConsumedCount() const
		{
			return m_sim.rxConsumedCount(Sim::g_uartMidi);
		}
		bool isMidiReceiveReady() const
		{
			return m_sim.isReceiveInterruptEnabled(Sim::g_uartMidi);
		}
		bool isPanelHandshakeComplete() const { return m_panelDisplayReady; }

		// Drain complete MIDI messages written by the firmware to UART1 TX.
		void readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut, uint64_t _nativeOrigin = 0);
		uint64_t midiTxOverflowCount() const
		{
			return m_midiTxOverflow.load(std::memory_order_relaxed);
		}
		// Every byte the firmware has sent on UART1 (B-195 diagnostics)
		uint64_t midiTxBytes() const { return m_midiTxBytes.load(std::memory_order_relaxed); }
		// Observe raw UART1 TX bytes without consuming normal plug-in MIDI output.
		// The callback runs synchronously on the emulation scheduler thread.
		void setMidiTransmitTap(std::function<void(uint8_t)> _tap)
		{
			m_midiTransmitTap = std::move(_tap);
		}
		std::vector<uint8_t> copyPatchRam() const;
		// I-024: the same into _out, reusing its capacity (the machine memory's look, under the plug-in's lock)
		void copyPatchRamTo(std::vector<uint8_t>& _out) const;
		// I-024: a part of it (the machine memory's look copies in chunks); false when out of range
		bool copyPatchRamRange(uint8_t* _out, size_t _offset, size_t _size) const;
		// Tests (I-024): a byte of the patch RAM changed as the firmware would
		void pokePatchRamForTest(size_t _offset, uint8_t _value);
		bool replacePatchRam(const std::vector<uint8_t>& _data);
		std::vector<uint8_t> copyFlashData() const;
		std::vector<uint8_t> copyUserFlash() const;
		// Scheduler-thread-only bounded state transfer. The containing Hardware is
		// serialized by synthLib::Plugin, so these avoid taking a callback-time lock.
		bool copyFlashDataRangeRealtime(uint8_t* _destination, size_t _offset,
			size_t _size) const;
		bool flashDirty() const { return m_flashDirty; }
		uint64_t flashIdleCycles() const;
		// Every change of the flash's bytes counted (a programmed word, an erased sector, a replaced or exchanged
		// image): a copy taken in parts is the flash of one moment when this did not move while it was taken.
		// Under the owning Plugin device lock, like the writes.
		uint64_t flashWrites() const { return m_flashWrites; }
		// Counts the changes of the patch RAM (the firmware's writes, a restore, a replacement): a copy taken in parts
		// is of one moment when it did not move meanwhile. Read where the scheduler owner's work is excluded (the
		// plug-in's device lock), as flashWrites
		uint64_t patchRamWrites() const { return m_patchRamWrites; }
		// Write marks by piece of memory (DESIGN-audio-lock.md, copies taken in parts): a number that moves whenever a
		// byte of that piece may have changed (a write into it, or the whole memory replaced). A copy of a piece whose
		// mark did not move since it was taken is still the memory as it is. Patch RAM in 16 KiB pieces, flash in
		// 64 KiB (an erase or program, Machinedrum or Monomachine, marks its own pieces; a replaced or exchanged image marks all).
		// _offset: in the patch RAM (copyPatchRamRange) or the flash (copyFlashDataRangeRealtime). As patchRamWrites
		static constexpr size_t g_patchRamMarkSize = 0x4000;
		static constexpr size_t g_flashMarkSize = 0x10000;
		uint64_t patchRamMark(const size_t _offset) const
		{
			const auto i = _offset / g_patchRamMarkSize;
			return m_patchRamEpoch + (i < m_patchRamMarks.size() ? m_patchRamMarks[i] : 0);
		}
		uint64_t flashMark(const size_t _offset) const
		{
			const auto i = _offset / g_flashMarkSize;
			return m_flashEpoch + (i < m_flashMarks.size() ? m_flashMarks[i] : 0);
		}
		size_t flashSize() const { return m_flashData.size(); }
		// The patch RAM is _data, compared in place (no copy)
		bool patchRamEquals(const std::vector<uint8_t>& _data) const;
		// Optional diagnostic observation of decoded NOR operations. The observer
		// runs synchronously under the flash lock and must not reenter this device.
		using FlashOperationObserver = std::function<void(const FlashCommandDecoder::Operation&, uint64_t)>;
		void setFlashOperationObserver(FlashOperationObserver observer) { m_flashOperationObserver = std::move(observer); }
		// B-195 diagnostics (tests only): every access of the CPU to the flash that the trace covers, while one is set
		// (null: none, the default): reads of the Monomachine's user flash, every write to the flash (commands too)
		struct FlashAccess
		{
			uint32_t addr;
			uint32_t pc;
			uint16_t value;
			uint8_t kind;	// 0 read8, 1 read16, 2 write8 (dropped), 3 write16 that programmed or erased, 4 write16 that did not
		};
		void setFlashAccessTrace(std::vector<FlashAccess>* _trace) { m_flashAccessTrace = _trace; }
		// and with this set, every access that takes the slow path (kinds 5 read8, 6 read16, 7 write8, 8 write16; the
		// fast lane off sends RAM there too)
		void setTraceAllAccesses(const bool _all) { m_traceAllAccesses = _all; }
		bool replaceFlashData(const std::vector<uint8_t>& _data, bool _dirty);
		enum class StateImagePublishResult
		{
			Published,
			Busy,
			Invalid
		};
		// Publish a fully prepared flash/RAM pair between scheduler intervals. Both
		// vectors are exchanged without copying, allocating, freeing, or waiting.
		StateImagePublishResult publishStateImagesRealtime(
			std::vector<uint8_t>& _flash, std::vector<uint8_t>& _patchRam, bool _dirty);

		// Machinedrum +Drive backing store. These require the same exclusive access
		// as other machine-storage copies (the owning Device lock or a stopped
		// scheduler).
		std::vector<uint8_t> copyPlusDriveData() const
		{
			return m_sim.getPlusDrive().copyStorage();
		}
		bool replacePlusDriveData(const std::vector<uint8_t>& _data, const bool _dirty = false)
		{
			return m_sim.getPlusDrive().replaceStorage(_data, _dirty);
		}
		bool plusDriveDirty() const { return m_sim.getPlusDrive().storageDirty(); }
		uint64_t plusDriveGeneration() const
		{
			return m_sim.getPlusDrive().storageGeneration();
		}
		void markPlusDrivePersisted(const uint64_t _generation)
		{
			m_sim.getPlusDrive().markStoragePersisted(_generation);
		}

	private:
		friend class Hardware;
		friend struct IdleSelfBranchTestAccess;
		// Exchange complete flash backing stores between two stopped scheduler
		// owners. Device uses this during a patch-only cold reboot so the final
		// process-lock commit remains O(1) instead of copying 8 MiB twice.
		bool exchangeFlashState(Microcontroller& _other);

		// A resolved backing store for an address. If 'peripheral' is set the address
		// falls in an unmodelled peripheral / unmapped window (trap-logged by the caller).
		struct Region
		{
			uint8_t* data      = nullptr;
			uint32_t offset    = 0;
			uint32_t size      = 0;
			bool     writable  = false;
			bool     peripheral = false;
		};

		Region resolve(uint32_t _addr);

		// Fast lane for the plain RAM windows (main RAM and its two aliases, the ColdFire
		// SRAM, the upper loader RAM): host pointer to _addr if the whole _length byte
		// access lies inside one of them, else null (always null with the lane off). No side
		// effects and no locks.
		// Patch RAM (state-transfer lock), flash (command decoder), the SIM and the HI08
		// windows are never served here; they and every access that leaves a window take
		// the *Slow functions, which are the complete memory map.
		uint8_t* fastRam(uint32_t _addr, uint32_t _length);
		BASELIB_NOINLINE uint8_t  read8Slow(uint32_t _addr);
		BASELIB_NOINLINE uint16_t read16Slow(uint32_t _addr);
		BASELIB_NOINLINE void     write8Slow(uint32_t _addr, uint8_t _val);
		BASELIB_NOINLINE void     write16Slow(uint32_t _addr, uint16_t _val);
		void logPeripheral(uint32_t _addr, uint32_t _value, uint8_t _size, bool _write);
		void onPanelTransmit(uint8_t _byte);	// minimal response from the absent panel controller

		const MachineModel m_model;
		const Rom& m_rom;
		FlashCommandDecoder m_flashCommands;
		FlashOperationObserver m_flashOperationObserver;
		std::vector<FlashAccess>* m_flashAccessTrace = nullptr;
		bool m_traceAllAccesses = false;
		void traceFlash(const uint32_t _addr, const uint16_t _value, const uint8_t _kind)
		{
			if(!m_flashAccessTrace)
				return;
			const bool user = memorymap::g_mmUserFlash.contains(_addr);
			if(_kind < 2 ? !user : !(user || memorymap::g_flashFull.contains(_addr) || memorymap::g_flashLow.contains(_addr)))
				return;
			m_flashAccessTrace->push_back({_addr, getPC(), _value, _kind});
		}
		// Each emulated machine owns a private flash image. Firmware may program this
		// copy without changing the user's ROM file or another plug-in instance.
		std::vector<uint8_t> m_flashData;
		std::unique_ptr<hwLib::Am29f> m_monomachineFlash;
		mutable std::shared_mutex m_flashMutex;
		bool m_flashDirty = false;
		uint64_t m_lastFlashWriteCycle = 0;
		uint64_t m_flashWrites = 0;		// flashWrites()
		uint64_t m_patchRamWrites = 0;	// patchRamWrites()
		// patchRamMark / flashMark: the pieces' counts, plus one count for a whole replacement
		std::vector<uint32_t> m_patchRamMarks;
		uint64_t m_patchRamEpoch = 0;
		std::vector<uint32_t> m_flashMarks;
		uint64_t m_flashEpoch = 0;
		void markPatchRam(const size_t _offset, const size_t _size = 1)
		{
			++m_patchRamWrites;
			for(auto i = _offset / g_patchRamMarkSize; i <= (_offset + _size - 1) / g_patchRamMarkSize && i < m_patchRamMarks.size(); ++i)
				++m_patchRamMarks[i];
		}
		void markFlash(const size_t _offset, const size_t _size)
		{
			for(auto i = _offset / g_flashMarkSize; i <= (_offset + _size - 1) / g_flashMarkSize && i < m_flashMarks.size(); ++i)
				++m_flashMarks[i];
		}

		Sim m_sim;	// on-chip SIM peripheral window (MBAR base 0x300000)
		struct MidiTxBuffer
		{
			std::array<uint8_t, Sim::g_uartTxCapacity> bytes{};
			std::array<uint64_t, Sim::g_uartTxCapacity> cycles{};
			size_t size = 0;
		};

		// UART production swaps between two fixed buffers. The producer mutex protects
		// both the active index and its write cursor; the drain mutex serializes the
		// stateful MIDI parser while a detached buffer is consumed.
		mutable std::mutex m_midiTxMutex;
		std::mutex m_midiTxDrainMutex;
		std::array<MidiTxBuffer, 2> m_midiTxBuffers;
		size_t m_midiTxProducerIndex = 0;
		size_t m_midiTxDrainIndex = 1;
		bool m_midiTxDiscontinuity = false;
		std::atomic<uint64_t> m_midiTxOverflow{0};
		std::atomic<uint64_t> m_midiTxBytes{0};
		std::function<void(uint8_t)> m_midiTransmitTap;
		synthLib::MidiBufferParser m_midiTxParser{synthLib::MidiEventSource::Device};

		// ColdFire-facing HI08 register files for the two DSP host-port windows. The
		// md::Dsp wrappers (owned by md::Hardware) attach boot/bridge callbacks to these;
		// mdmc routes 0x500000-7 / 0x600000-7 to them (see read/write below).
		mc68k::Hdi08 m_hdi08Dsp1;	// DSP 1 HI08 window at 0x00500000..0x00500007
		mc68k::Hdi08 m_hdi08Dsp2;	// DSP 2 HI08 window at 0x00600000..0x00600007

		// RAM regions. Bytes are stored in natural (big-endian / 68k) order, matching
		// the firmware image, so mc68k::memoryOps read/write helpers work directly.
		std::vector<uint8_t> m_patchRam;		// 0x00100000..0x001fffff (aliased at 0x00700000)
		mutable std::shared_mutex m_patchRamMutex;
		std::vector<uint8_t> m_mainRam;			// 0x00200000..0x002fffff (aliased at 0x20000000 / 0x40000000)
		std::vector<uint8_t> m_loaderRam;		// 0x00310000..0x003fffff
		std::vector<uint8_t> m_internalSram;	// 0x01000000..0x0100ffff (64 KB)

		// Instruction and extension fetches are normally sequential within one
		// host-backed page. Cache only that page's pointer, never its contents:
		// writes remain immediately visible to self-modifying RAM code.
		uint32_t m_immPageAddress = 0xffffffffu;
		const uint8_t* m_immPageData = nullptr;

		bool     m_memoryFastLane = true;	// see setMemoryFastLane

		uint8_t  m_panelProbeIndex = 0;	// progress matching the UART2 startup probe
		uint8_t  m_mmPanelProbeIndex = 0;
		bool     m_mmPanelHandshakeDone = false;

		bool     m_panelDisplayReady = false;	// enabled once the panel startup handshake completes

		void advanceAfterCpu(const uint32_t _cycles)
		{
			m_sim.exec(_cycles);
			// Most instructions raise no interrupt: one test here, the delivery out of line.
			if(m_sim.needsInterruptCheck() || m_externalIrq4Pending || m_sim.externalIrq4Asserted())
				deliverInterrupts();
		}
		BASELIB_NOINLINE void deliverInterrupts();
		uint32_t idleSelfBranchInstructions(uint32_t _maxCycles);
		// The instruction just run was BRA.B -2 (0x60fe): the one shape idleSelfBranchInstructions can skip. A cheap
		// test that tells the scheduler when a probe can pay (SpeedUpLever::UcIdleProbe).
		bool lastInstructionWasSelfBranch() const;
		void advanceIdleSelfBranch(uint32_t _instructions);
		// True when the CPU has just executed a byte read of the absolute address _address
		// (MOVE.B (xxx).L,Dn or TST.B (xxx).L), the next instruction is a short conditional
		// branch straight back to that read which is taken with the flags the read left, and
		// no interrupt is due. The two instructions then repeat without changing any CPU or
		// memory state for as long as the read returns the same value. No firmware location
		// or memory signature is used.
		bool atByteReadWaitLoop(uint32_t _address);
		// Account whole iterations of such a loop: the CPU state stays as the last executed
		// read left it, only time advances.
		void advanceWaitLoop(uint32_t _cycles);

		// Instruction runs, see Hardware::runUC. Inside a run the SIM is not stepped after every
		// instruction; the cycles are owed to it and paid before anything can observe SIM state:
		// at the first access outside plain RAM (which also ends the run after that instruction)
		// and when the run ends.
		void beginRun()
		{
			m_runActive = true;
			m_runBreak = false;
			m_runLeftRam = false;
			m_runEndsHere = false;
			m_simOwedCycles = 0;
		}
		// The run ended only because its last instruction accessed something outside plain RAM.
		bool runOnlyLeftRam() const { return m_runLeftRam && !m_runEndsHere; }
		// Runs instructions through the CPU core's own loop until _limit cycles, an access outside
		// plain RAM, an interrupt acknowledge or the idle self-branch. Returns the last instruction's
		// cycles, which the caller settles with endRun; _hostClock has received all the others.
		uint32_t execRun(uint64_t _limit, uint64_t& _hostClock, uint64_t& _elapsed, uint64_t& _instructions);
		void withdrawImmPage();
		void endRun(const uint32_t _lastCycles)
		{
			m_runActive = false;
			// The owed cycles hold no SIM event; the last instruction, which may reach one, is stepped on its own.
			paySimOwed();
			advanceAfterCpu(_lastCycles);
		}
		void paySimOwed()
		{
			if(!m_simOwedCycles)
				return;
			m_sim.exec(m_simOwedCycles);
			m_simOwedCycles = 0;
		}
		void runLeavesRam()
		{
			paySimOwed();
			m_runBreak = true;
			m_runLeftRam = true;
		}
		// The CPU core fetches from the cached instruction page itself (SpeedUpLever::UcRun).
		void setPublishImmPage(const bool _on)
		{
			if(_on == m_publishImmPage)
				return;
			m_publishImmPage = _on;
			withdrawImmPage();
		}
		bool m_publishImmPage = false;
		bool m_runActive = false;
		bool m_runBreak = false;
		bool m_runLeftRam = false;
		bool m_runEndsHere = false;
		uint32_t m_simOwedCycles = 0;
		void decodePanelByte(uint8_t _byte);
		void serviceExternalIrq4();
		bool m_externalIrq4Pending = false;
		uint8_t m_externalIrq4PendingLevel = 0;
		uint8_t m_externalIrq4PendingVector = 0;


		FrontPanel* m_frontPanel = nullptr;	// optional LCD/LED decoder (owned by md::Hardware)
		std::function<void(uint8_t, uint8_t, uint64_t)> m_panelLedTransitionCallback;
	};
}
