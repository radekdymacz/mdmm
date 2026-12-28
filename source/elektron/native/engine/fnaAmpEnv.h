#pragma once
// Amp envelopes (docs/MODULAR-CHAIN.md 11c, Radek 2026-11-07): the envelope of the "Amp envelope" node (effect kind ins-ampenv) at audio rate, one small
// state per owner (the node of a mono track) or per pool voice. FNA design, not an MD/MM model. The laws are the Envelope modulator's (fnaModEnvelope.h, E1):
// the 0..127 time table (0 ms, 1 ms .. 8 s), bend(t) = t + c t (1 - t) with c = curve / 64, peak = 1 - vel x (1 - velocity), the MD gate max(one 16th,
// A + H + D) for an owner without a note off. Shapes: Pluck (attack, decay to silence; no gate), ADSR (no hold), AHDSR, MSEG (the points of an MSEG
// modulator, fnaModMseg.h: loops stop at the gate's end, then it plays on to the last point and falls to silence over 5 ms).
// Real time: no allocation, no lock, no libm in the frame loop (one division per stage start, per block for the MSEG timeline).
#include "fnaModMseg.h"

#include <algorithm>
#include <cstdint>

namespace fna::ampenv
{
    enum Shape : uint8_t { Pluck, Adsr, Ahdsr, Mseg, shapeCount };
    enum Stage : uint8_t { Idle, Attack, Hold, Decay, Sustain, Release, MsegRun, Fade };
    constexpr uint32_t gateOpen = 0xffffffffu;

    // The settings (the node's knobs in engine units). times are E1 knobs 0..127; sustain, vel 0..1; curve -64..63; depth -1..1 (the Gain target).
    struct Fields
    {
        uint8_t shape = Adsr, attack = 0, hold = 0, decay = 50, release = 40;
        int8_t curve = 0;
        float sustain = 1.0f, vel = 0.0f, depth = 1.0f;
    };

    // The timeline of one block: stage lengths in frames at the owner's rate, the MSEG points in frames, the MD gate length.
    struct Plan
    {
        uint32_t a = 0, h = 0, d = 0, r = 0, sixteenth = 5512, fade = 220;
        uint8_t shape = Adsr;
        float sustain = 1.0f, c = 0.0f, vel = 0.0f;
        // MSEG
        uint8_t count = 0, loopStart = 0, loopEnd = 0, sus = 0;   // sus: 0 none, else point index + 1
        bool loop = false;
        uint32_t t[mod::mseg::maxPoints] = {};
        float lvl[mod::mseg::maxPoints] = {}, pc[mod::mseg::maxPoints] = {};
    };

    inline uint32_t framesOf(const int knob, const double rate) { return uint32_t(double(mod::envelope::milliseconds(knob)) * rate / 1000.0 + 0.5); }

    // Builds the block's plan (control rate). mseg / beatSync: the points of the MSEG modulator the node names (null = the MSEG type's default points).
    inline Plan plan(const Fields& f, const double rate, const double bpm, const mod::mseg::Fields* mseg = nullptr, const bool beatSync = false)
    {
        Plan p;
        p.shape = f.shape < shapeCount ? f.shape : uint8_t(Adsr);
        p.a = framesOf(f.attack, rate);
        p.h = p.shape == Ahdsr ? framesOf(f.hold, rate) : 0;
        p.d = framesOf(f.decay, rate);
        p.r = framesOf(f.release, rate);
        p.sustain = p.shape == Pluck ? 0.0f : std::clamp(f.sustain, 0.0f, 1.0f);
        p.c = float(std::clamp<int>(f.curve, mod::envelope::curveMin, mod::envelope::curveMax)) / 64.0f;
        p.vel = std::clamp(f.vel, 0.0f, 1.0f);
        const double beat = rate * 60.0 / (bpm > 0 ? bpm : 120.0);
        p.sixteenth = uint32_t(beat / 4.0 + 0.5);
        p.fade = uint32_t(rate * 0.005 + 0.5);
        if(p.shape == Mseg)
        {
            const auto m = mod::mseg::sanitised(mseg ? *mseg : mod::mseg::Fields{});
            p.count = m.count; p.loopStart = m.loopStart; p.loopEnd = m.loopEnd; p.sus = m.sustain;
            p.loop = m.mode != mod::mseg::OneShot && m.loopEnd > m.loopStart;
            for(size_t i = 0; i < p.count; ++i)
            {
                const auto& pt = m.points[i];
                const double frames = beatSync ? double(pt.time) * beat / double(mod::mseg::ticksPerBeat) : double(pt.time) * rate / 1000.0;
                p.t[i] = uint32_t(std::min(frames, double(mod::mseg::capFrames) * rate / 44100.0) + 0.5);
                p.lvl[i] = std::max(0, int(pt.level)) / 127.0f;   // an amp is unipolar: a negative level is silence
                p.pc[i] = float(pt.curve) / 64.0f;
            }
        }
        return p;
    }

    struct State
    {
        uint8_t stage = Idle, seg = 0;
        bool noted = false;
        uint32_t pos = 0, elapsed = 0, gate = 0;
        float level = 0.0f, from = 0.0f, peak = 1.0f;
        [[nodiscard]] bool idle() const { return stage == Idle; }
    };

    inline float bend(const float t, const float c) { return t + c * t * (1.0f - t); }
    inline void enter(State& s, const uint8_t stage) { s.stage = stage; s.pos = 0; s.from = s.level; }

    // A trig (or a note on) at this frame: the attack starts from the present level (no jump). noted = a note off will end the gate.
    inline void trigger(State& s, const Plan& p, const float velocity, const bool noted)
    {
        s.peak = 1.0f - p.vel * (1.0f - std::clamp(velocity, 0.0f, 1.0f));
        s.elapsed = 0;
        s.noted = noted;
        if(p.shape == Mseg)
        {
            uint32_t gate = p.sixteenth;
            if(p.sus) gate = std::max(gate, p.t[p.sus - 1]);
            else if(p.loop) gate = std::max(gate, p.t[p.loopEnd]);
            s.gate = noted ? gateOpen : gate;
            s.stage = MsegRun; s.seg = 1; s.pos = 0; s.from = s.level;
            return;
        }
        s.gate = p.shape == Pluck ? gateOpen : noted ? gateOpen : std::max(p.sixteenth, p.a + p.h + p.d);
        enter(s, Attack);
    }

    // The note off of a note-gated owner: the gate ends now.
    inline void noteOff(State& s)
    {
        if(s.noted && s.gate == gateOpen && s.stage != Idle) s.gate = s.elapsed;
    }

    // One frame: moves the state and returns the level 0..1 (before the Gain depth).
    inline float step(State& s, const Plan& p)
    {
        if(s.stage == Idle) return 0.0f;
        const bool released = s.elapsed >= s.gate;
        if(s.elapsed != 0xffffffffu) ++s.elapsed;
        if(s.stage == MsegRun)
        {
            if(p.count < 2) { enter(s, Fade); return s.level; }
            // loops while the gate is held; a sustain point holds while it is held
            if(!released && p.loop && s.pos >= p.t[p.loopEnd])
            {
                s.pos = p.t[p.loopStart] + (s.pos - p.t[p.loopEnd]);
                s.seg = uint8_t(p.loopStart + 1); s.from = s.level;
            }
            if(!released && p.sus && s.pos >= p.t[p.sus - 1]) { s.level = p.lvl[p.sus - 1] * s.peak; s.pos = p.t[p.sus - 1]; s.seg = p.sus; s.from = s.level; return s.level; }
            while(s.seg < p.count && s.pos >= p.t[s.seg]) { s.from = p.lvl[s.seg] * s.peak; ++s.seg; }
            if(s.seg >= p.count) { s.level = s.from; enter(s, Fade); return s.level; }
            const uint32_t t0 = p.t[s.seg - 1], len = p.t[s.seg] - t0;
            const float t = len ? float(s.pos - t0) / float(len) : 1.0f;
            s.level = s.from + (p.lvl[s.seg] * s.peak - s.from) * bend(t, p.pc[s.seg]);
            ++s.pos;
            return s.level;
        }
        if(released && p.shape != Pluck && s.stage != Release && s.stage != Fade) enter(s, Release);
        for(int guard = 0; guard < 6; ++guard)
        {
            switch(s.stage)
            {
            case Attack:
                if(s.pos >= p.a) { s.level = s.peak; enter(s, Hold); continue; }
                s.level = s.from + (s.peak - s.from) * bend(float(s.pos) / float(p.a), p.c);
                ++s.pos; return s.level;
            case Hold:
                if(s.pos >= p.h) { enter(s, Decay); continue; }
                ++s.pos; return s.level;
            case Decay:
            {
                const float to = s.peak * p.sustain;
                if(s.pos >= p.d) { s.level = to; if(p.shape == Pluck) { s.stage = Idle; s.level = 0.0f; return 0.0f; } s.stage = Sustain; continue; }
                s.level = s.from + (to - s.from) * bend(float(s.pos) / float(p.d), p.c);
                ++s.pos; return s.level;
            }
            case Sustain:
                s.level = s.peak * p.sustain;
                return s.level;
            case Release:
            case Fade:
            {
                const uint32_t len = s.stage == Release ? p.r : p.fade;
                if(s.pos >= len) { s.stage = Idle; s.level = 0.0f; return 0.0f; }
                s.level = s.from * (1.0f - bend(float(s.pos) / float(len), s.stage == Release ? p.c : 0.0f));
                ++s.pos; return s.level;
            }
            default: return 0.0f;
            }
        }
        return s.level;
    }

    // The gain the Gain target applies for a level: depth +1 = the level, 0 = 1 (ungated), -1 = 1 - level (inverted).
    inline float gainOf(const float level, const float depth)
    {
        return depth >= 0.0f ? 1.0f + depth * (level - 1.0f) : 1.0f + depth * level;
    }
}
