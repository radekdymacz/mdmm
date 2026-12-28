#pragma once

#include "fnaExtraLfo.h"
#include "fnaModAnimator.h"
#include "fnaModChaos.h"
#include "fnaModEnvelope.h"
#include "fnaModMseg.h"

#include <array>
#include <cstdint>
#include <type_traits>

namespace fna::mod
{
    // One modulator slot (docs/MIXER.md (Modulators (spec, 2026-10-29)) section 3). A slot is a fixed-size value: no heap, no virtual
    // dispatch, no I/O; the owner (MdControlPass) ticks it on the control lattice and applies its outputs with the
    // overlay law. M1: the Lfo type (the recovered MD LFO model, MdLfo inside ExtraLfo). M2: the Animator (XY
    // shapes, fnaModAnimator.h). Every other type name is reserved for its milestone and behaves as Off until then.
    enum class Type : uint8_t { Off, Lfo, LfoPlus, Random, Mseg, Animator, Chaos, Turing, Follower, Envelope };   // Chaos: the strange attractors (fnaModChaos.h)
    enum class Trig : uint8_t { NoteOn, PatternStart, Manual };

    constexpr int32_t outUnit = 16384;    // outputs are signed Q14 like MdLfo (+-16384)
    constexpr size_t paramCount = 24;     // plain numbers; meaning per type
    constexpr size_t targetCount = 4;     // one slot may drive up to 4 targets (M6; M1 uses targets[0])

    // What a tick needs to know about time: the engine's tempo scalar T = BPM * 24 (as the LFO speed law reads it)
    // and the tick period in internal frames (the MD regular pass: 384).
    struct Clock
    {
        uint32_t tempoScalar = 120u * 24u;
        uint32_t tickFrames = 384;
    };

    // A destination: (track, param) in the owner's word space; 255 = none. M6: a slot drives up to targetCount of them.
    // targets[0] is the primary: its depth magnitude is the owner's depth word (smoothed, lockable), so its `depth` field
    // holds the sign only (-1 inverted, 0 / +1 plain). targets[1..3] carry their own signed depth in knob steps
    // (-127..127; 0 = off, the sign inverts the outputs). `output` picks X or Y of a dual type.
    struct Target
    {
        uint8_t track = 255, param = 255;
        int8_t depth = 0;
        uint8_t output = 0;   // 0 = X, 1 = Y
        uint8_t layer = 0;    // Layers track (docs/MULTI.md): 0 = the track's own word space; 1..3 = the word of that layer (2..4) of the owner's own Layers track (track is then ignored)
        bool valid() const { return track != 255 && param != 255; }
    };

    // Lfo type: p[speedWord] is the effective speed word the owner read from its bank for this tick.
    namespace lfo { constexpr size_t speedWord = 0; }

    struct Slot
    {
        Type type = Type::Off;
        uint8_t retrig = 0, sync = 0;
        bool unipolar = false;
        std::array<int32_t, paramCount> p{};
        std::array<Target, targetCount> targets{};
        // seed: fixed per slot by the owner. For the Lfo type it is the slot's index in its track: 0 = the official
        // LFO (random words 0 / 666 and MdLfo::reset's exact boot), n > 0 = extra n (ExtraLfo::reset(n - 1): its own
        // random words, the random step index back at 0).
        uint32_t seed = 0;
        union State
        {
            ExtraLfo lfo;
            animator::State anim;
            envelope::State env;
            mseg::State seg;
            chaos::State chaos;
            State() : lfo() {}
        } s;
    };
    static_assert(std::is_trivially_copyable<Slot>::value, "a slot is a plain value");
    static_assert(std::is_trivially_destructible<Slot>::value, "a slot owns no resource");

    // Outside the audio thread: computes rates from the sample rate; sizes nothing. The Lfo type has nothing to
    // compute (its speed law is in tempo units).
    inline void prepare(Slot&, double /*sampleRate*/, const Clock&) {}

    // Boot state: phase 0, outputs 0, PRNG at the seed. Routing (targets) is kept. The Lfo type resets as the recovered
    // model does (shapes and mode cleared too); the owner re-applies its settings, as the engine does at a kit load.
    inline void reset(Slot& slot)
    {
        switch(slot.type)
        {
        case Type::Lfo:
            if(slot.seed == 0) slot.s.lfo.core().reset();   // the official model's boot (recovered): its random step index is kept
            else slot.s.lfo.reset(unsigned(slot.seed) - 1);
            break;
        case Type::Animator: animator::reset(slot.s.anim); animator::evaluate(slot.s.anim, slot.p.data()); break;
        case Type::Envelope: envelope::reset(slot.s.env); envelope::publish(slot.s.env); break;
        case Type::Mseg: mseg::reset(slot.s.seg); mseg::publish(slot.s.seg); break;
        case Type::Chaos: chaos::reset(slot.s.chaos); break;   // placed and published by the first service() or tick(), which read the owner's params
        default: break;
        }
    }

    // A note (or a sequencer trig), or the start of the sequencer's pattern (Trig::PatternStart: transport start and every pass). Only the MSEG with the
    // restart mode Pattern reacts to the pattern start (taken on its next control tick); every other type ignores it.
    inline void trigger(Slot& slot, Trig kind)
    {
        if(kind == Trig::PatternStart) { if(slot.type == Type::Mseg) slot.s.seg.patternPending = true; return; }
        switch(slot.type)
        {
        case Type::Lfo: slot.s.lfo.trigger(); break;
        case Type::Animator: slot.s.anim.pending = true; break;
        case Type::Envelope: slot.s.env.pending = true; break;
        case Type::Mseg: slot.s.seg.pending = true; break;
        case Type::Chaos: slot.s.chaos.pending = true; break;
        default: break;
        }
    }
    // The owner has a note off (an MM track's Mod 4): the Envelope and the MSEG then hold their gate from the trig to release() instead of a computed length.
    // The flag survives reset and a changed type's state only if set again by the owner after setting the type.
    inline void setNoteGated(Slot& slot, bool gated)
    {
        if(slot.type == Type::Envelope) slot.s.env.noteGated = gated;
        else if(slot.type == Type::Mseg) slot.s.seg.noteGated = gated;
    }
    // The note off of a note-gated slot (MM). A slot that is not note-gated ignores it.
    inline void release(Slot& slot)
    {
        if(slot.type == Type::Envelope) envelope::noteOff(slot.s.env);
        else if(slot.type == Type::Mseg) mseg::noteOff(slot.s.seg);
    }
    inline bool pending(const Slot& slot)
    {
        switch(slot.type)
        {
        case Type::Lfo: return slot.s.lfo.pending();
        case Type::Animator: return slot.s.anim.pending;
        case Type::Envelope: return slot.s.env.pending;
        case Type::Mseg: return slot.s.seg.pending;
        case Type::Chaos: return slot.s.chaos.pending;
        default: return false;
        }
    }

    // Trigger service: consume a pending trig and evaluate the outputs at the current phase (no time passes).
    inline void service(Slot& slot)
    {
        switch(slot.type)
        {
        case Type::Lfo: slot.s.lfo.dispatch(); break;
        case Type::Animator: animator::service(slot.s.anim, slot.retrig, slot.p.data()); break;
        case Type::Envelope: envelope::service(slot.s.env, slot.retrig, slot.p.data()); break;
        case Type::Mseg: mseg::service(slot.s.seg, slot.retrig, slot.sync != 0, slot.p.data()); break;
        case Type::Chaos: chaos::service(slot.s.chaos, slot.retrig, slot.p.data()); break;
        default: break;
        }
    }

    // One control tick: time advances by clock.tickFrames. No allocation, no locks, no I/O.
    inline void tick(Slot& slot, const Clock& clock, uint64_t /*frame*/)
    {
        switch(slot.type)
        {
        case Type::Lfo: slot.s.lfo.clockTick(uint32_t(slot.p[lfo::speedWord]), clock.tempoScalar); break;
        case Type::Animator:
        {
            uint32_t num = 0, den = 1;
            if(slot.sync != 0 && slot.sync < ExtraLfo::divisionCount) ExtraLfo::divisionRatio(slot.sync, num, den);
            animator::tick(slot.s.anim, slot.retrig, slot.sync, slot.p.data(), clock.tempoScalar, clock.tickFrames, num, den);
            break;
        }
        case Type::Envelope: envelope::tick(slot.s.env, slot.retrig, slot.p.data(), clock.tempoScalar, clock.tickFrames); break;
        case Type::Mseg: mseg::tick(slot.s.seg, slot.retrig, slot.sync != 0, slot.p.data(), clock.tempoScalar, clock.tickFrames); break;
        case Type::Chaos: chaos::tick(slot.s.chaos, slot.retrig, slot.p.data(), clock.tickFrames); break;
        default: break;
        }
    }

    // The tick of a slot nobody listens to (depth 0 or no target, docs/MIXER.md (Modulators (spec, 2026-10-29)) "Always on"): time advances exactly as
    // in tick() (phase, tempo-lock remainder, trig state), the outputs are not evaluated. A later service() or tick()
    // evaluates at the phase the slot would have had. The Lfo type ticks fully: its integer model is the cheap part and
    // its slew follower is state.
    inline void advance(Slot& slot, const Clock& clock)
    {
        switch(slot.type)
        {
        case Type::Animator:
        {
            uint32_t num = 0, den = 1;
            if(slot.sync != 0 && slot.sync < ExtraLfo::divisionCount) ExtraLfo::divisionRatio(slot.sync, num, den);
            animator::advance(slot.s.anim, slot.retrig, slot.sync, slot.p.data(), clock.tempoScalar, clock.tickFrames, num, den);
            break;
        }
        default: tick(slot, clock, 0); break;   // the Lfo, Envelope and Mseg types tick fully: integer state, a few operations
        }
    }

    // The slot's outputs as of the last service or tick, signed Q14. The Lfo type's two outputs are its shapes A
    // and B (the owner mixes them with the MIX word in MdLfo::overlay); a dual type returns X and Y, a mono type X
    // for both. A typed slot with `unipolar` maps -16384..16384 to 0..16384.
    inline int32_t out(const Slot& slot, unsigned index)
    {
        switch(slot.type)
        {
        case Type::Lfo: return slot.s.lfo.out(index);
        case Type::Animator:
        {
            const int32_t v = slot.s.anim.out[index & 1];
            return slot.unipolar ? (v + outUnit) >> 1 : v;
        }
        case Type::Envelope: return slot.s.env.out[index & 1];   // 0..16384, always unipolar
        case Type::Mseg: return slot.s.seg.out[index & 1];       // signed, level / 127
        case Type::Chaos: return slot.s.chaos.out[index & 1];    // signed, the picked coordinate normalised
        default: return 0;
        }
    }

    // Whether the owner mixes the two outputs with its MIX word (the Lfo type's recovered law) or applies one
    // picked output through overlay() below.
    inline bool typed(const Slot& slot) { return slot.type != Type::Off && slot.type != Type::Lfo; }

    // Overlay law of a typed slot (MODULATORS.md section 3): clamp(S + ((out * D) >> 14)) with S, D 14-bit words.
    inline uint16_t overlay(int32_t S, int32_t D, int32_t out)
    {
        int32_t v = S + ((out * D) >> 14);
        if(v > MdLfo::wordMax) v = MdLfo::wordMax;
        if(v < 0) v = 0;
        return uint16_t(v);
    }
}
