#pragma once

// Players (docs/PLAYERS.md, Core C4s): the sequencer interface. A Player is one sequencer instance, its type plus its
// parameters, that drives one or many tracks through its outputs (lanes). The linear step sequencer is type 0: a track no Player
// drives plays its own steps exactly as before, so a project with no Players renders bit for bit what it rendered before C4s.
//
// Every other type is a pure function (player, step) -> hit: the decision for absolute step s depends only on the Player's values,
// its seed and s (no clock, no rand(), no state that a seek cannot recompute). The Sequencer keeps the tick clock, swing, the
// 96-frame service lattice, locks, ratchets and micro-timing of the driven track: a Player only decides whether the step trigs and
// with which velocity. Header-only plain values: the document side (fna::core::Model) and the engine share them.
//
// Our own code. No Mutable Instruments Grids table or code is used (docs/PLAYERS.md "Licence").

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna
{
	constexpr size_t maximumPlayers = 16;          // Player slots of a project
	constexpr size_t maximumPlayerLanes = 8;       // lanes (outputs' sources) of one Player
	constexpr size_t maximumMarkovStates = 16;     // states of a Markov matrix
	constexpr size_t maximumPlayerOutputs = 16;    // routed outputs of one Player (a lane may drive several tracks)
	constexpr uint8_t maximumPlayerSteps = 64;     // a Euclidean lane's length and a Markov loop's length

	// The type registry (fixed ids, like machines; contract/schema/players.json names them). Append only.
	enum class PlayerType : uint8_t { Linear = 0, Euclid = 1, Markov = 2 };
	constexpr uint8_t playerTypeCount = 3;

	// Euclidean / polymeter lane: `pulses` hits spread as evenly as possible over `steps`, rotated right by `rotate`. Each lane loops at
	// its own length, so lanes of one Player run as a polymeter. velocity 0 = the plain trig (accent rules of the track apply).
	struct PlayerLane { uint8_t pulses = 0, steps = 16, rotate = 0, velocity = 0; };
	// One state of a Markov matrix: the lanes it fires (bit l = lane l), their velocity (0 = plain), and the weights of the next state.
	struct MarkovState { uint8_t lanes = 0, velocity = 0; std::array<uint8_t, maximumMarkovStates> next{}; };
	// An output routes a lane to a track (-1: unrouted). velocityScale in percent (100 = as the lane plays it).
	struct PlayerOutput { int16_t track = -1; uint8_t lane = 0; uint8_t velocityScale = 100; };

	struct Player
	{
		PlayerType type = PlayerType::Linear;
		uint32_t seed = 0;
		uint8_t density = 127;      // 0..127: the share of the Player's hits that play (127 all); a control offset adds to it
		uint8_t length = 16;        // Markov: the loop the walk restarts at (1..64 steps)
		uint8_t states = 1;         // Markov: states in use (1..16)
		uint8_t variations = 0;     // Markov: 0 = every loop walks anew, N = the walks repeat every N loops
		std::array<PlayerLane, maximumPlayerLanes> lanes{};
		std::array<MarkovState, maximumMarkovStates> markov{};
		std::array<PlayerOutput, maximumPlayerOutputs> outputs{};
		[[nodiscard]] bool drives() const { return type == PlayerType::Euclid || type == PlayerType::Markov; }
		bool operator==(const Player& o) const
		{
			if(type != o.type || seed != o.seed || density != o.density || length != o.length || states != o.states || variations != o.variations) return false;
			for(size_t l = 0; l < maximumPlayerLanes; ++l)
				if(lanes[l].pulses != o.lanes[l].pulses || lanes[l].steps != o.lanes[l].steps || lanes[l].rotate != o.lanes[l].rotate || lanes[l].velocity != o.lanes[l].velocity) return false;
			for(size_t s = 0; s < maximumMarkovStates; ++s)
				if(markov[s].lanes != o.markov[s].lanes || markov[s].velocity != o.markov[s].velocity || markov[s].next != o.markov[s].next) return false;
			for(size_t k = 0; k < maximumPlayerOutputs; ++k)
				if(outputs[k].track != o.outputs[k].track || outputs[k].lane != o.outputs[k].lane || outputs[k].velocityScale != o.outputs[k].velocityScale) return false;
			return true;
		}
	};

	namespace player
	{
		// SplitMix64 (the roll's PRNG): the only randomness of a Player, a pure function of its input.
		constexpr uint64_t mix(uint64_t x)
		{
			x += 0x9e3779b97f4a7c15ull;
			x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
			x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
			return x ^ (x >> 31);
		}
		constexpr uint64_t draw(const uint32_t seed, const uint64_t a, const uint64_t b, const uint64_t salt)
		{
			return mix(mix(mix(uint64_t(seed) ^ (salt << 32)) ^ a) ^ (b * 0x9e3779b97f4a7c15ull));
		}

		// k hits over n steps, rotated right by r: step j (0..n-1) is a hit when (j * k) mod n < k (the even spread, first hit on step 0).
		constexpr bool euclid(const uint32_t k, const uint32_t n, const uint32_t r, const uint64_t step)
		{
			if(n == 0 || k == 0) return false;
			if(k >= n) return true;
			const uint64_t j = (step % n + n - r % n) % n;
			return (j * k) % n < k;
		}

		// The Markov state after `state` at walk index i of loop `loop`: a draw over the state's row of weights; a row of zeros moves to the next state.
		inline uint32_t markovNext(const Player& p, const uint32_t state, const uint64_t loop, const uint64_t i)
		{
			const uint32_t count = p.states < 1 ? 1u : (p.states > maximumMarkovStates ? uint32_t(maximumMarkovStates) : p.states);
			const auto& row = p.markov[state % count].next;
			uint32_t sum = 0;
			for(uint32_t s = 0; s < count; ++s) sum += row[s];
			if(sum == 0) return (state + 1) % count;
			uint32_t x = uint32_t(draw(p.seed, loop, i, 1) % sum);
			for(uint32_t s = 0; s < count; ++s)
			{
				if(x < row[s]) return s;
				x -= row[s];
			}
			return count - 1;
		}
		inline uint64_t markovLoop(const Player& p, const uint64_t step)
		{
			const uint64_t length = p.length ? p.length : 1;
			const uint64_t loop = step / length;
			return p.variations ? loop % p.variations : loop;
		}
		// The state at an absolute step: the walk starts at state 0 at each loop start (bounded: at most 63 draws).
		inline uint32_t markovStateAt(const Player& p, const uint64_t step)
		{
			const uint64_t length = p.length ? p.length : 1;
			const uint64_t loop = markovLoop(p, step);
			uint32_t state = 0;
			for(uint64_t i = 1; i <= step % length; ++i) state = markovNext(p, state, loop, i);
			return state;
		}
		// One step on from the state at step - 1 (the same result as markovStateAt(p, step)).
		inline uint32_t markovAdvance(const Player& p, const uint32_t previous, const uint64_t step)
		{
			const uint64_t length = p.length ? p.length : 1;
			if(step % length == 0) return 0;
			return markovNext(p, previous, markovLoop(p, step), step % length);
		}

		struct Hit { bool on = false; uint8_t velocity = 0; };
		// Whether lane `lane` of `p` plays at absolute step `step` (markovState: the state at that step, Markov only), with the density gate.
		inline Hit hit(const Player& p, const uint32_t lane, const uint64_t step, const uint32_t markovState, const int densityOffset)
		{
			Hit h;
			if(lane >= maximumPlayerLanes) return h;
			if(p.type == PlayerType::Euclid)
			{
				const auto& l = p.lanes[lane];
				h.on = euclid(l.pulses, l.steps ? l.steps : 1, l.rotate, step);
				h.velocity = l.velocity;
			}
			else if(p.type == PlayerType::Markov)
			{
				const auto& s = p.markov[markovState % maximumMarkovStates];
				h.on = (s.lanes >> lane) & 1;
				h.velocity = s.velocity;
			}
			if(!h.on) return h;
			int density = int(p.density) + densityOffset;
			density = density < 0 ? 0 : (density > 127 ? 127 : density);
			if(density < 127) h.on = int(draw(p.seed, step, lane, 2) % 127) < density;
			return h;
		}
	}
}
