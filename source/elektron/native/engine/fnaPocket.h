#pragma once

#include "fnaEngine.h"
#include "fnaSequencer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

// The pocket layer (docs/SEQUENCER.md (Clock and pocket) part 2): an optional frame-offset layer after the exact Machinedrum sequencer. Disabled by default and then
// not even entered: the event stream is byte-identical to the sequencer's. Enabled, each per-track event of a step moves by the same offset (a role's
// placement scaled by FEEL, plus small pink motion scaled by TIGHT), positive-only after a fixed pre-delay, never changing the order of a track's events.
//
// The pink motion (Voss-McCartney octaves, a white part and a correction term, a pure function of the seed, the absolute step and the limb) is copied
// from xox-plocks (source/engine/XoxEngine.cpp: humanMotion, mix), Radek's own closed code; the placement table starts from its docs/SEQUENCER.md (Clock and pocket) §2.1.
namespace fna
{
	class Pocket
	{
	public:
		enum class Role : uint8_t { Kick, Snare, Hats, Ghost, Perc, Bass, Other, None };   // None: never placed (a control track), moved by the pre-delay only
		enum class Strategy : uint8_t { Shift, Flam, Anchor };
		enum class Limb : uint8_t { RightHand, LeftHand, RightFoot, None };
		static constexpr size_t roleCount = 7;                    // the roles that have a placement
		static constexpr uint8_t autoRole = 0xff;                  // a track whose role the host has not set: Other
		// The fixed pre-delay while the pocket is enabled, internal frames (20 ms at 44,100 Hz): the price of a negative offset (docs/SEQUENCER.md (Clock and pocket) 2.4).
		static constexpr uint32_t preDelayFrames = 882;
		static constexpr double maximumMotion = 0.025;             // of a beat: the trained listener's threshold; TIGHT 1 reaches it at 3 sigma
		static constexpr size_t queueCapacity = 1024;

		struct Settings
		{
			bool enabled = false;
			float feel = 0.0f;                  // -1 (pushed) .. 1 (laid back)
			float tight = 0.0f;                 // 0 .. 1: the motion's size, 1 = 2.5 % of a beat at 3 sigma
			Strategy strategy = Strategy::Anchor;
			uint32_t seed = 1;
			float ensemble = 0.3f;              // 0 each limb on its own .. 1 the whole drummer breathing together
			float correction = 0.5f;            // the share of the last step's quick error taken back
			// Per role {pushed ms (<= 0), laid back ms (>= 0)}: xox-plocks POCKET.md 2.1 starting values, to tune by ear.
			std::array<std::array<float, 2>, roleCount> placement{{{-2.0f, 2.0f}, {-4.0f, 12.0f}, {-8.0f, 6.0f}, {-3.0f, 8.0f}, {-4.0f, 4.0f}, {-2.0f, 2.0f}, {0.0f, 0.0f}}};
			std::array<uint8_t, maxTrackCount> roles = filledRoles();   // Role value, or autoRole
			static constexpr std::array<uint8_t, maxTrackCount> filledRoles() { std::array<uint8_t, maxTrackCount> r{}; for(auto& v : r) v = autoRole; return r; }
		};

		// ---- pure functions ----

		// A uniform value in [-1, 1) from a 64-bit key: splitmix64's finaliser (xox-plocks mix).
		static constexpr uint64_t mix(uint64_t x)
		{
			x += 0x9E3779B97F4A7C15ull;
			x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
			x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
			return x ^ (x >> 31);
		}
		// Pink motion of a limb at an absolute step: unit sigma, clamped to [-3, 3], a pure function of (seed, step, limb, correction). Octave i holds a value
		// that changes every 2^i steps (Voss-McCartney): the sum over eight octaves is close to 1/f. A white part with a share taken back from the last step
		// gives the short-range correction.
		static double motion(const uint32_t seed, const int64_t step, const uint32_t limb, const double correction)
		{
			const uint64_t k = static_cast<uint64_t>(step + (int64_t{1} << 40));   // non-negative, so octaves split evenly before the origin too
			double pink = 0.0;
			for(uint64_t i = 1; i <= 8; ++i) pink += uniform(seed, limb, i, k >> i);
			const double white = uniform(seed, limb, 0, k), before = uniform(seed, limb, 0, k - 1);
			// uniform values have variance 1/3: normalise the sum to unit sigma
			const double norm = std::sqrt((8.0 + 1.0 + correction * correction) / 3.0);
			return std::clamp((pink + white - correction * before) / norm, -3.0, 3.0);
		}
		// The slow part every limb shares (octaves 4..8 only: a few steps to many bars), unit sigma.
		static double sharedMotion(const uint32_t seed, const int64_t step)
		{
			const uint64_t k = static_cast<uint64_t>(step + (int64_t{1} << 40));
			double slow = 0.0;
			for(uint64_t i = 4; i <= 8; ++i) slow += uniform(seed, sharedLimb, i, k >> i);
			return std::clamp(slow / std::sqrt(5.0 / 3.0), -3.0, 3.0);
		}
		static constexpr Limb limbOf(const Role role)
		{
			switch(role)
			{
			case Role::Hats: return Limb::RightHand;
			case Role::Snare: case Role::Ghost: case Role::Perc: return Limb::LeftHand;
			case Role::Kick: return Limb::RightFoot;
			default: return Limb::None;
			}
		}
		// The default role of a machine by its name ("TRX-BD", "E12-SD", "EFM-HH", ...), from the part after the last dash. Unknown names are Other.
		static Role roleForMachineName(const char* name)
		{
			if(!name) return Role::Other;
			if(std::strncmp(name, "MID-", 4) == 0 || std::strncmp(name, "CTR-", 4) == 0) return Role::None;   // control tracks send MIDI or write other tracks' parameters: never placed
			const char* tail = name;
			for(const char* c = name; *c; ++c) if(*c == '-') tail = c + 1;
			char s[8] = {};
			size_t n = 0;
			for(const char* c = tail; *c && n < 7; ++c, ++n) s[n] = static_cast<char>(*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
			const auto is = [&](const char* word) { return std::strcmp(s, word) == 0; };
			if(is("BD")) return Role::Kick;
			if(is("SD") || is("S2") || is("CP")) return Role::Snare;
			if(is("CH") || is("OH") || is("HH") || is("HAT") || is("CY") || is("CYM") || is("RC") || is("RD") || is("RIDE") || is("CC") || is("CR")) return Role::Hats;
			if(is("XT") || is("HT") || is("MT") || is("LT") || is("TOM")) return Role::Ghost;
			if(is("RS") || is("CB") || is("CL") || is("MA") || is("XC") || is("BELL") || is("CLAP2")) return Role::Perc;
			return Role::Other;
		}
		static Role roleOf(const Settings& settings, const size_t track)
		{
			if(track >= settings.roles.size()) return Role::Other;
			const uint8_t value = settings.roles[track];
			return value <= static_cast<uint8_t>(Role::None) ? static_cast<Role>(value) : Role::Other;
		}
		// The placement of a role in milliseconds for a FEEL: pushed side for a negative feel, laid back for a positive one.
		static double placementMs(const Settings& settings, const Role role)
		{
			if(static_cast<size_t>(role) >= roleCount) return 0.0;
			const auto& table = settings.placement[static_cast<size_t>(role)];
			const double feel = std::clamp(static_cast<double>(settings.feel), -1.0, 1.0);
			return feel >= 0.0 ? feel * static_cast<double>(table[1]) : -feel * static_cast<double>(table[0]);
		}
		// The offset of an event of a role at an absolute step, in internal frames, without the pre-delay. framesPerQuarter: the beat the sequencer makes now.
		// coincident: a track of another role trigs in the same step (the FLAM strategy moves a voice only then). Bounded to [-preDelay, a quarter step + 2.5 % beat].
		static int64_t offsetFrames(const Settings& settings, const Role role, const uint32_t step, const bool coincident, const double framesPerQuarter)
		{
			if(role == Role::None) return 0;
			if(settings.strategy == Strategy::Anchor && (role == Role::Kick || role == Role::Bass)) return 0;   // the anchor stays exactly on the grid
			double frames = 0.0;
			if(settings.strategy != Strategy::Flam || coincident)
			{
				const double limit = framesPerQuarter / 16.0;   // placement is capped at a quarter of a step
				frames = std::clamp(placementMs(settings, role) * 44.1, -limit, limit);
			}
			const double tight = std::clamp(static_cast<double>(settings.tight), 0.0, 1.0);
			if(tight > 0.0)
			{
				const Limb limb = limbOf(role);
				const double ensemble = std::clamp(static_cast<double>(settings.ensemble), 0.0, 1.0);
				const double own = limb == Limb::None ? 0.0 : motion(settings.seed, step, static_cast<uint32_t>(limb), settings.correction);
				const double mixed = ensemble * sharedMotion(settings.seed, step) + (1.0 - ensemble) * own;
				frames += std::clamp(mixed, -3.0, 3.0) / 3.0 * tight * maximumMotion * framesPerQuarter;
			}
			const double upper = framesPerQuarter / 16.0 + maximumMotion * framesPerQuarter;
			return static_cast<int64_t>(std::llround(std::clamp(frames, -static_cast<double>(preDelayFrames), upper)));
		}
		// The events a step's offset applies to (the control clock and the kit load are never moved).
		static constexpr bool movable(const Event::Type type)
		{
			return type != Event::Type::Tick && type != Event::Type::KitLoad && type != Event::Type::AllNotesOff && type != Event::Type::Mute;
		}

		// ---- the layer ----

		// True while events may still be held (the layer is enabled, or draining after it was switched off).
		[[nodiscard]] bool busy() const { return m_count != 0; }
		void reset() { m_count = 0; m_last.fill(0); m_dropped = 0; }
		[[nodiscard]] uint32_t dropped() const { return m_dropped; }

		// Takes the sequencer's events of [from, to) (frame order, with the absolute step of each, see Sequencer::appendEvents) and writes the events due in that
		// window, in frame order: moved events delayed by the pre-delay plus their offset, the rest unmoved. Events not yet due stay held for later windows.
		// Order inside a track never changes: a target is never earlier than the track's previous one. Disabled (draining) events pass at their own frames.
		size_t process(const Settings& settings, const Sequencer& sequencer, const Event* in, const uint32_t* steps, const size_t count,
		               const uint64_t from, const uint64_t to, Event* out, const size_t capacity)
		{
			const double framesPerQuarter = 4.0 * sequencer.stepFrames();
			for(size_t i = 0; i < count; ++i)
			{
				Event event = in[i];
				if(movable(event.type) && event.track < maxTrackCount)
				{
					int64_t shift = 0;
					if(settings.enabled)
					{
						const Role role = roleOf(settings, event.track);
						bool coincident = false;
						if(settings.strategy == Strategy::Flam && steps[i] != 0)
						{
							const TrackMask mask = sequencer.stepTrigMask(steps[i]);
							for(size_t t = 0; t < maxTrackCount && !coincident; ++t)
								if(mask.test(t) && t != event.track) { const Role other = roleOf(settings, t); coincident = other != role && other != Role::None; }
						}
						shift = static_cast<int64_t>(preDelayFrames) + offsetFrames(settings, role, steps[i], coincident, framesPerQuarter);
					}
					uint64_t target = static_cast<uint64_t>(std::max<int64_t>(0, static_cast<int64_t>(event.frame) + shift));
					target = std::max(target, m_last[event.track]);
					m_last[event.track] = target;
					event.frame = target;
				}
				insert(event);
			}
			size_t written = 0;
			while(m_count != 0 && written < capacity && m_items[0].frame < to)
			{
				Event event = m_items[0];
				event.frame = std::max(event.frame, from);
				out[written++] = event;
				std::memmove(&m_items[0], &m_items[1], (m_count - 1) * sizeof(Event));
				--m_count;
			}
			return written;
		}

	private:
		static constexpr uint32_t sharedLimb = 7;
		static double uniform(const uint32_t seed, const uint32_t limb, const uint64_t a, const uint64_t b)
		{
			return static_cast<double>(mix(mix(seed + 0x5bd1e995u * (limb + 1)) ^ mix(a * 0x9E3779B97F4A7C15ull + b)) >> 11) * (2.0 / 9007199254740992.0) - 1.0;
		}
		// A stable insertion by frame (later arrivals go after equal frames).
		void insert(const Event& event)
		{
			if(m_count == queueCapacity) { ++m_dropped; return; }
			size_t position = m_count++;
			while(position > 0 && m_items[position - 1].frame > event.frame) { m_items[position] = m_items[position - 1]; --position; }
			m_items[position] = event;
		}

		std::array<Event, queueCapacity> m_items{};
		size_t m_count = 0;
		std::array<uint64_t, maxTrackCount> m_last{};
		uint32_t m_dropped = 0;
	};
}
