#include "mdLib/mdmc.h"
#include "mdLib/mdmemorymap.h"
#include "mdLib/mdrom.h"
#include "mc68k/cpuState.h"

#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace md
{
	struct IdleSelfBranchTestAccess
	{
		static uint32_t limit(Microcontroller& c, uint32_t cycles)
		{
			return c.idleSelfBranchInstructions(cycles);
		}
		static void skip(Microcontroller& c, uint32_t instructions)
		{
			c.advanceIdleSelfBranch(instructions);
		}
		static void publishPage(Microcontroller& c, bool on)
		{
			c.setPublishImmPage(on);
		}
		// One instruction run of Hardware::runUC: until _budget cycles, a SIM event or an access outside RAM.
		// Returns the instructions executed; zero when the per-instruction path has to go first.
		static uint64_t instructionRun(Microcontroller& c, const uint64_t _budget, uint64_t& _clock)
		{
			if(c.getSim().needsInterruptCheck())
				return 0;
			const auto event = std::min(c.getSim().cyclesUntilNextTimerInterrupt(),
				c.getSim().cyclesUntilNextUartTransmit());
			if(!event)
				return 0;
			uint64_t elapsed = 0;
			uint64_t instructions = 0;
			c.beginRun();
			const auto last = c.execRun(std::min<uint64_t>(event, _budget), _clock, elapsed, instructions);
			c.endRun(last);
			_clock += last;
			return instructions;
		}
	};
}

namespace
{
	using Access = md::IdleSelfBranchTestAccess;
	using Sim = md::Sim;

	void require(bool c, const char* message)
	{
		if(!c)
			throw std::runtime_error(message);
	}

	const md::Rom rom(std::vector<uint8_t>(md::g_romSize, 0), "generated-empty-test-image");

	std::unique_ptr<md::Microcontroller> cpu(uint32_t pc = 0x200080)
	{
		auto c = std::make_unique<md::Microcontroller>(rom, md::MachineModel::Monomachine);
		c->write16(pc, 0x60fe);
		c->setPC(pc);
		m68k_set_reg(c->getCpuState(), M68K_REG_SR, 0x2000);
		m68k_set_reg(c->getCpuState(), M68K_REG_SP, 0x2fff00);
		m68k_set_reg(c->getCpuState(), M68K_REG_VBR, 0x200400);
		// Independently authored interrupt handlers branch to themselves. Each vector
		// has a distinct handler so a wrong level/order changes the compared PC.
		for(unsigned vector = 24; vector < 32; ++vector)
		{
			const uint32_t address = 0x200100 + vector * 4;
			c->write16(0x200400 + vector * 4, address >> 16);
			c->write16(0x200402 + vector * 4, address);
			c->write16(address, 0x60fe);
		}
		require(c->exec() == 2, "initial branch cycle count");
		return c;
	}

	void equal(md::Microcontroller& a, md::Microcontroller& b)
	{
		require(a.getCycles() == b.getCycles(), "CPU cycles differ");
		require(std::memcmp(static_cast<m68ki_cpu_core*>(a.getCpuState()),
			static_cast<m68ki_cpu_core*>(b.getCpuState()), M68KI_CPU_STATE_SIZE) == 0,
			"CPU architectural/internal state differs");
		for(unsigned base : {Sim::g_timer1Base, Sim::g_timer2Base})
			for(unsigned offset : {Sim::g_timerTmr, Sim::g_timerTrr, Sim::g_timerTcn, Sim::g_timerTer})
				require(a.getSim().read16(base + offset) == b.getSim().read16(base + offset),
					"timer register differs");
		require(a.getSim().cyclesUntilNextTimerInterrupt() == b.getSim().cyclesUntilNextTimerInterrupt(), "timer deadline differs");
		require(a.getSim().cyclesUntilNextUartTransmit() == b.getSim().cyclesUntilNextUartTransmit(), "UART deadline differs");
		require(a.getSim().needsInterruptCheck() == b.getSim().needsInterruptCheck(), "SIM interrupt scan state differs");
		for(uint32_t p = 0x2ffe80; p < 0x2fff00; p += 2)
			require(a.read16(p) == b.read16(p), "interrupt stack frame differs");
		for(unsigned level = 0; level < 8; ++level)
			for(unsigned vector = 24; vector < 32; ++vector)
				require(a.hasPendingInterrupt(vector, level) == b.hasPendingInterrupt(vector, level),
					"pending interrupt differs");
	}

	uint64_t skips = 0;

	void run(md::Microcontroller& c, uint32_t cycles, bool accelerated)
	{
		const auto stop = c.getCycles() + cycles;
		while(c.getCycles() < stop)
		{
			auto limit = accelerated ? Access::limit(c, static_cast<uint32_t>(stop - c.getCycles())) : 0;
			if(limit)
			{
				Access::skip(c, limit);
				skips += limit;
			}
			else
				c.exec();
		}
	}

	void timerConfiguration(bool restart, bool masked, unsigned prescale,
		unsigned clock, unsigned reference)
	{
		auto a = cpu();
		auto b = cpu();
		for(auto* c : {a.get(), b.get()})
		{
			auto& s = c->getSim();
			s.write16(Sim::g_imr, masked?0x3ffe:0);
			for(unsigned index = 0; index < 2; ++index)
			{
				auto base = index?Sim::g_timer2Base:Sim::g_timer1Base;
				s.write8(index?Sim::g_icrTimer2:Sim::g_icrTimer1, (index+1)<<2);
				s.write16(base+Sim::g_timerTrr, static_cast<uint16_t>(reference));
				s.write16(base + Sim::g_timerTmr, static_cast<uint16_t>(((prescale - 1) << 8)
					| (clock << 1) | Sim::g_tmrRst | Sim::g_tmrOri | (restart ? Sim::g_tmrFrr : 0)));
			}
		}
		// Compare at odd/even boundaries, across reference and counter wrap, then
		// clear a latched event and unmask/reconfigure it between scheduler slices.
		for(unsigned count : {1u, 2u, 15u, 16u, 17u, 61u, 1024u, 65539u})
		{
			run(*a, count, false);
			run(*b, count, true);
			equal(*a, *b);
		}
		for(auto* c : {a.get(), b.get()})
		{
			c->getSim().write8(Sim::g_timer1Base+Sim::g_timerTer, Sim::g_terRef);
			c->getSim().write16(Sim::g_imr, 0);
		}
		run(*a, 257, false);
		run(*b, 257, true);
		equal(*a, *b);
	}

	void timerMatrix()
	{
		unsigned cases = 0;
		for(bool restart : {false, true})
			for(bool masked : {false, true})
				for(unsigned prescale : {1u, 2u, 17u, 256u})
					for(unsigned clock : {1u, 2u})
						for(unsigned reference : {0u, 1u, 7u, 63u, 65535u})
						{
							timerConfiguration(restart, masked, prescale, clock, reference);
							++cases;
						}
		std::cout << "Timer matrix: " << cases << " configurations passed\n";
	}

	void guards()
	{
		for(uint32_t pc : {0x200080u, 0x2a0040u, 0x01000020u})
		{
			auto a = cpu(pc);
			auto b = cpu(pc);
			require(Access::limit(*b, 33) == 16, "odd cycle bound rounded up");
			require(Access::limit(*b, 15) == 0, "small batch accepted");
			run(*a, 1000, false);
			run(*b, 1000, true);
			equal(*a, *b);
			b->write16(pc, 0x4e71);
			require(Access::limit(*b, 1000) == 0, "modified instruction was skipped");
			b->write16(pc, 0x60fc);
			require(Access::limit(*b, 1000) == 0, "non-self branch accepted");
			b->write16(pc, 0x60fe);
			auto& state = *b->getCpuState();
			for(auto field : {&state.nmi_pending, &state.stopped, &state.reset_cycles,
				&state.t0_flag, &state.t1_flag, &state.run_mode})
			{
				auto old = *field;
				*field = 1;
				require(Access::limit(*b, 1000) == 0, "CPU guard failed");
				*field = old;
			}
			state.pmmu_enabled = 1;
			require(Access::limit(*b, 1000) == 0, "MMU mode accepted");
			state.pmmu_enabled = 0;
			auto oldPpc = state.ppc;
			state.ppc += 2;
			require(Access::limit(*b, 1000) == 0, "nonfixed program counter accepted");
			state.ppc = oldPpc;
			state.m68ki_initial_cycles = 2;
			require(Access::limit(*b, 1000) == 0, "non-single-instruction accounting accepted");
			state.m68ki_initial_cycles = 1;
			auto type = state.cpu_type;
			state.cpu_type = CPU_TYPE_020;
			require(Access::limit(*b, 1000) == 0, "legacy CPU accepted");
			state.cpu_type = type;
			b->injectInterrupt(28, 4);
			require(Access::limit(*b, 1000) == 0, "serviceable interrupt was skipped");
		}
		auto c = cpu();
		c->getSim().write16(Sim::g_imr, 0);
		c->getSim().write8(Sim::g_icrExtIrq4, 4 << 2);
		require(Access::limit(*c, 1000) == 0, "dirty SIM configuration was skipped");
		c->exec();
		c->getSim().setExternalIrq4(true);
		require(Access::limit(*c, 1000) == 0, "asserted external IRQ was skipped");
		m68k_set_reg(c->getCpuState(), M68K_REG_SR, 0x2700);
		c->exec();
		c->getSim().setExternalIrq4(false);
		require(Access::limit(*c, 1000) == 0, "pending external IRQ removal was skipped");
		c->exec();
		require(!c->hasPendingInterrupt(28, 4), "external IRQ not removed");
		require(Access::limit(*c, 1000) > 0, "idle acceleration did not resume");
		std::cout<<"CPU, code mutation and external IRQ guards passed\n";
	}

	// Instruction runs (SpeedUpLever::UcRun) against single steps: a loop in RAM that also reads a running
	// timer's counter, with timer interrupts whose handler clears the event and returns.
	std::unique_ptr<md::Microcontroller> busyCpu(const uint16_t _reference, const bool _masked)
	{
		auto c = cpu();
		const uint32_t sim = md::memorymap::g_sim.begin;
		const auto program = [&](uint32_t _address, const std::initializer_list<uint16_t> _words)
		{
			for(const auto w : _words)
			{
				c->write16(_address, w);
				_address += 2;
			}
		};
		program(0x201000, {
			0x5280,				// 1000  addq.l #1,d0
			0x2080,				// 1002  move.l d0,(a0)
			0xd280,				// 1004  add.l  d0,d1
			0x5382,				// 1006  subq.l #1,d2
			0x66f6,				// 1008  bne.s  $1000
			0x3611,				// 100a  move.w (a1),d3     the timer's counter
			0xd883,				// 100c  add.l  d3,d4
			0x2484,				// 100e  move.l d4,(a2)
			0x7405,				// 1010  moveq  #5,d2
			0x60ec});			// 1012  bra.s  $1000
		const uint32_t ter = sim + Sim::g_timer1Base + Sim::g_timerTer;
		program(0x201100, {
			0x5285,				// addq.l #1,d5
			0x13fc, Sim::g_terRef, static_cast<uint16_t>(ter >> 16), static_cast<uint16_t>(ter),	// move.b #REF,TER
			0x4e73});			// rte
		for(unsigned vector = 24; vector < 32; ++vector)
			program(0x200400 + vector * 4, {0x0020, 0x1100});
		m68k_set_reg(c->getCpuState(), M68K_REG_A0, 0x202000);
		m68k_set_reg(c->getCpuState(), M68K_REG_A1, sim + Sim::g_timer1Base + Sim::g_timerTcn);
		m68k_set_reg(c->getCpuState(), M68K_REG_A2, 0x202004);
		m68k_set_reg(c->getCpuState(), M68K_REG_D2, 5);
		c->setPC(0x201000);
		auto& s = c->getSim();
		s.write16(Sim::g_imr, _masked ? 0x3ffe : 0);
		s.write8(Sim::g_icrTimer1, 3 << 2);
		s.write16(Sim::g_timer1Base + Sim::g_timerTrr, _reference);
		s.write16(Sim::g_timer1Base + Sim::g_timerTmr, static_cast<uint16_t>((2 << 8) | (1 << 1)
			| Sim::g_tmrRst | Sim::g_tmrOri | Sim::g_tmrFrr));
		return c;
	}

	void instructionRuns()
	{
		uint64_t inRuns = 0;
		uint64_t all = 0;
		uint32_t interrupts = 0;
		for(const uint16_t reference : {uint16_t{37}, uint16_t{100}, uint16_t{5000}})
			for(const bool masked : {false, true})
				for(const bool deferred : {false, true})
				{
					auto a = busyCpu(reference, masked);
					auto b = busyCpu(reference, masked);
					a->getSim().setDeferStepping(deferred);
					b->getSim().setDeferStepping(deferred);
					Access::publishPage(*b, true);
					for(const unsigned slice : {1u, 2u, 7u, 100u, 999u, 20000u, 100000u})
					{
						const auto stop = a->getCycles() + slice;
						while(a->getCycles() < stop)
						{
							a->exec();
							++all;
						}
						uint64_t clock = b->getCycles();
						while(b->getCycles() < stop)
						{
							const auto n = Access::instructionRun(*b, stop - b->getCycles(), clock);
							if(!n)
								clock += b->exec();
							inRuns += n;
							require(clock == b->getCycles(), "host clock differs from the CPU clock");
						}
						equal(*a, *b);
						for(uint32_t p = 0x202000; p < 0x202008; p += 2)
							require(a->read16(p) == b->read16(p), "program output differs");
					}
					interrupts += a->getDReg(5);
				}
		require(interrupts > 100, "no timer interrupts were taken");
		require(inRuns * 10 > all * 9, "instruction runs were not exercised");
		std::cout << "Instruction runs: " << inRuns << " of " << all << " instructions, " << interrupts
			<< " interrupts, same state as single steps\n";
	}
}

int main()
{
	try
	{
		guards();
		timerMatrix();
		instructionRuns();
		require(skips > 100000, "accelerated path was not exercised");
		std::cout<<"Compared "<<skips<<" skipped instructions with individual execution\n";
	}
	catch(const std::exception& e)
	{
		std::cerr<<e.what()<<'\n';
		return 1;
	}
}
