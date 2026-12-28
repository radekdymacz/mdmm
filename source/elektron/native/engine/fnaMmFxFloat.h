#pragma once
// The Monomachine FX machines in float (the product path since 2026-11-01, owner decision "as long as it sounds the same"; the integer transliterations
// fnaMmFx*.h stay as the test oracle, `VoicePath::Exact`).
//
// What stays integer: the control words of a block (fade-in counters, the table rows a knob selects, the gate's hold counter, the smoothers of the knob
// words) and the modulation signals (the coupled-form LFO, the width rotation, the delay positions of FX-CHORUS / FX-FLANGER, the all-pass coefficient of
// FX-PHASER): they are the machines' "phases" (cheap, and an exact LFO cannot drift against the oracle). Everything the audio passes through is float:
// the input scaling, the reverb's diffusers, combs, matrix, gate, one-pole high and low pass, the chorus / flanger delay reads (linear, four-point
// Lagrange), their feedback, the phaser's all-pass cascades, the compressor's detector and gain, the dry / wet mixes.
//
// Delay memory: the per-track processor RAM (FxContext::ram, 0x4000 words a track) holds float samples in its 32-bit words on this path (zero words are
// 0.0f; every FX machine on the product path writes floats; the oracle path writes words into its own memory). The ring pointers stay the original's
// absolute addresses in the record, so the oracle and the float machine walk the same rings. Saturation is kept where the original's limiter can act
// (stores into the rings and the feedback states, outputs); tiny values are flushed to zero on every ring store and block state (no denormal tails).
// FX-RINGMOD: the carrier and the control stages stay the transliteration's words, its two all-pass chains are float (FxRingmodFloat, below).
#include "fnaMmDecimatorFloat.h"
#include "fnaMmFxChorus.h"
#include "fnaMmFxDynamix.h"
#include "fnaMmFxFlanger.h"
#include "fnaMmFxPhaser.h"
#include "fnaMmFxRingmod.h"
#include "fnaMmFxReverb.h"
#include "fnaMmFxThru.h"
#include <cmath>
#include <cmath>
#include <cstdint>

namespace fna::mm
{
    namespace fxf
    {
        // The RAM words as floats: a may-alias view (the memory is an int32_t array everywhere else).
#if defined(__GNUC__) || defined(__clang__)
        typedef float __attribute__((__may_alias__)) RamFloat;
#else
        typedef float RamFloat; // MSVC has no type-based alias analysis
#endif
        constexpr float kW = 1.0f / 8388608.0f;
        constexpr float kHi = 8388607.0f / 8388608.0f;
        // Half a word's LSB (-144 dBFS): below it a ring store or a feedback state is zero, so a tail ends where the original's 24-bit words end it
        // (no denormals, and the voice comes to rest as early as the oracle's).
        constexpr float kTiny = 1.0f / 16777216.0f;
        inline float wf(const int32_t w) { return float(w) * kW; }
        inline float clip(const float v) { return v < -1.0f ? -1.0f : (v > kHi ? kHi : v); }
        inline float flush(const float v) { return std::fabs(v) < kTiny ? 0.0f : v; }
        inline float store(const float v) { return flush(clip(v)); }
        // The 0x4000-word slot that holds `address` lies in the track's memory.
        inline RamFloat* slotRam(const FxContext& c, const uint32_t address)
        {
            const uint32_t area = (address & 0xffffff) & ~0x3fffu;
            if(c.ram == nullptr || area < c.ramBase || area - c.ramBase + 0x4000u > c.ramWords) return nullptr;
            return reinterpret_cast<RamFloat*>(c.ram);
        }
        // A modulo ring of the original (m + 1 words from the aligned base): the base offset in the RAM and the index of `address`.
        struct Ring
        {
            RamFloat* d; uint32_t lower, size, idx;
            Ring(RamFloat* ram, const FxContext& c, const uint32_t address, const uint32_t m)
            {
                const uint32_t a = address & 0xffffff;
                lower = a & ~moduloMask(m); size = m + 1; d = ram + (lower - c.ramBase);
                idx = a - lower; if(idx >= size) idx %= size;
            }
            void step() { idx = idx + 1 == size ? 0 : idx + 1; }
            void back() { idx = idx == 0 ? size - 1 : idx - 1; }
            [[nodiscard]] uint32_t at(const int32_t n) const { int64_t v = int64_t(idx) + n; v %= int64_t(size); if(v < 0) v += size; return uint32_t(v); }
            [[nodiscard]] int32_t address() const { return int32_t(lower + idx); }
        };
        // The input block scaled by 4 v^2 (v = INP, Y(+0xb)), as FX-THRU and the modulated effects do.
        inline float inputGain(const Record& r) { const int32_t v = r.y(0xb); return 4.0f * wf(limitWord(mpy(v, v))); }
    }

    struct FxThruFloat
    {
        static constexpr float kOutputLevel = 1.0f;
        static void init(Record& r, int slot = 0) { FxThru::init(r, slot); }
        static void trigger(Record&) {}
        static void render(Record& r, const FxContext&, const int32_t* in, int32_t* out)
        {
            r.x(-0x19) = 0;
            const float g = fxf::inputGain(r) * fxf::kW * kOutputLevel;
            for(size_t i = 0; i < 32; ++i) out[i] = floatToWord(float(in[i]) * g);
        }
    };

    struct FxDynamixFloat
    {
        static constexpr float kOutputLevel = 1.0f;
        // fs: 0 the detector, 1 the smoothed gain
        static void init(Record& r, int slot = 0) { FxDynamix::init(r, slot); r.fs[0] = r.fs[1] = 0.0f; }
        static void trigger(Record&) {}
        static void render(Record& r, const FxContext& ctx, const int32_t* in, int32_t* out)
        {
            FNA_MM_FLOAT_FAST
            using namespace fxf;
            const FxRomReader& rom = ctx.rom != nullptr ? *ctx.rom : FxRomReader::original();
            r.x(-0x19) = 0;
            const float gIn = inputGain(r) * kW;
            float s[32];
            for(size_t i = 0; i < 32; ++i) s[i] = clip(float(in[i]) * gIn);
            // the detector: u += c (p - u) over the larger square of each frame
            const float c = wf(rom.x(0x1446c6 + u24(limitWord(mpy(r.y(0xa), 0x80)))));
            float u = r.fs[0];
            int64_t energy[16];
            for(size_t k = 0; k < 16; ++k)
            {
                const float p = std::fmax(s[2 * k] * s[2 * k], s[2 * k + 1] * s[2 * k + 1]);
                u += c * (p - u);
                // the gain computer reads the energy as the original's 48-bit pair (a log / exp law through two ROM curves, control arithmetic)
                const float q = u < 0.0f ? 0.0f : (u > kHi ? kHi : u);
                energy[k] = int64_t(double(q) * 140737488355328.0);   // 2^47
            }
            r.fs[0] = flush(u);
            // the gain target per frame (the oracle's control arithmetic) and the smoothed gain
            const float attack = wf(rom.x(0x1446c6 + u24(limitWord(mpy(r.y(4), 0x80)))));
            const float release = wf(rom.x(0x144746 + u24(limitWord(mpy(r.y(5), 0x80)))));
            int32_t last = r.x(0x11);
            float a = r.fs[1];
            float gain[16];
            for(size_t k = 0; k < 16; ++k)
            {
                const int32_t t = target(r, rom, energy[k]);
                const float coefficient = last >= t ? attack : release;
                last = t;
                a += coefficient * (wf(t) - a);
                gain[k] = a;
            }
            r.fs[1] = flush(a);
            r.x(0x11) = last;
            // compress and mix
            const int32_t mix = r.y(7);
            const float dry = wf(limitWord(wrap56(fromWord(0x7fffff) - fromWord(mix))));
            int32_t y1 = limitWord(mpy(r.y(9), r.y(9)));
            y1 = limitWord(wrap56(mpy(y1, 0x7f8000) + fromWord(0x8000)));
            const float wet = 256.0f * wf(limitWord(mpy(mix, y1)));
            for(size_t k = 0; k < 16; ++k)
            {
                out[2 * k] = floatToWord((clip(s[2 * k] * gain[k]) * wet + dry * s[2 * k]) * kOutputLevel);
                out[2 * k + 1] = floatToWord((clip(s[2 * k + 1] * gain[k]) * wet + dry * s[2 * k + 1]) * kOutputLevel);
            }
        }
        // FX-DYNAMIX step 4 (fnaMmFxDynamix.h): the gain target of one frame from the detector's energy.
        static int32_t target(const Record& r, const FxRomReader& rom, int64_t a)
        {
            a = withHiWord(a, hiBits(a) | 1u);
            int64_t b = fromWord(clb(a));
            a = normf(hiWord(b), a);
            a = mpy(hiWord(a), 0x200);
            const uint32_t index = u24(hiWord(a));
            b = wrap56(-b);
            b = withA0(b, uint32_t(rom.x(0x1444c6 + index)));
            b = asl(b, 0x11);
            int64_t t = mpy(r.y(6), sext24(0xd00000));
            t = wrap56(t + fromWord(0x320000));
            const int32_t y0 = limitWord(b);
            b = wrap56(b - t);
            const int32_t y1 = limitWord(t);
            int64_t u = fromWord(0x400000);
            u = mac(u, r.y(8), sext24(0xc04000));
            u = asl(u, 1);
            u = mpy(limitWord(u), limitWord(b));
            u = wrap56(u + fromWord(y1));
            u = wrap56(u - fromWord(y0));
            if(u < 0) u = 0;
            u = rnd(asr(u, 7));
            const int64_t shifted = asr(u, 11);
            u = wrap56(-andHigh(u, 0x7ff));
            int64_t m = fromWord(rom.x(0x1407ff + u24(hiWord(u))));
            m = asr(m, hiWord(shifted) & 0x3f);
            return limitWord(m);
        }
    };

    struct FxPhaserFloat
    {
        static constexpr float kOutputLevel = 1.0f;
        // fs: the seven stage states of the left (0..6) and the right (7..13) cascade
        static void init(Record& r, int slot = 0) { FxPhaser::init(r, slot); for(size_t i = 0; i < 14; ++i) r.fs[i] = 0.0f; }
        static void trigger(Record&) {}
        static void render(Record& r, const FxContext& ctx, const int32_t* in, int32_t* out)
        {
            FNA_MM_FLOAT_FAST
            using namespace fxf;
            r.x(-0x19) = 0;
            // the modulation (exact): the oscillator, the width rotation, centre and depth, as the oracle (fnaMmFxPhaser.h steps 2-4)
            int32_t lfoA[16], lfoB[16];
            {
                const int32_t c = limitWord(mpy(limitWord(mpy(r.y(6), r.y(6))), 0x9566));
                int64_t a = fromWord(r.x(0x11)), b = fromWord(r.x(0x12));
                int32_t x1 = limitWord(a);
                for(size_t k = 0; k < 16; ++k)
                {
                    const int32_t bOld = limitWord(b), aOld = limitWord(a);
                    lfoB[k] = bOld; lfoA[k] = aOld;
                    const int64_t nb = mac(b, -int64_t(x1), c);
                    const int64_t na = mac(a, bOld, c);
                    x1 = aOld; a = na; b = nb;
                }
                r.x(0x11) = limitWord(a); r.x(0x12) = limitWord(b);
            }
            int32_t sinRamp[16], cosRamp[16];
            {
                int64_t a = fromWord(r.y(0x1b));
                const int32_t y1 = limitWord(a);
                a = mac(a, r.y(9), 0x28f5c);
                a = mac(a, y1, sext24(0xfd70a4));
                r.y(0x1b) = limitWord(a);
                const uint32_t index = u24(limitWord(mpy(limitWord(a), 0x800)));
                const int32_t sine = ctx.sine[index & 8191], cosine = ctx.sine[(index + 0x800) & 8191];
                const int32_t oldCosine = r.y(0x1c), oldSine = r.y(0x1d);
                r.y(0x1c) = cosine; r.y(0x1d) = sine;
                const int32_t dSine = limitWord(wrap56(fromWord(sine) - fromWord(oldSine)));
                const int32_t dCosine = limitWord(wrap56(fromWord(cosine) - fromWord(oldCosine)));
                int64_t sa = fromWord(oldSine), sb = fromWord(oldCosine);
                for(size_t k = 0; k < 16; ++k)
                {
                    sinRamp[k] = limitWord(sa); cosRamp[k] = limitWord(sb);
                    sa = mac(sa, dSine, 0x080000);
                    sb = mac(sb, 0x080000, dCosine);
                }
            }
            int32_t depth[16];
            int32_t centre = 0;
            {
                int64_t b = fromPair(r.x(0x18), uint32_t(r.y(0x18)) & 0xffffff);
                int32_t x1 = limitWord(b);
                b = mac(b, r.y(4), 0x28f5c);
                b = mac(b, x1, sext24(0xfd70a4));
                r.x(0x18) = hiWord(b); r.y(0x18) = sext24(loWord(b));
                int64_t a = fromPair(r.x(0x19), uint32_t(r.y(0x19)) & 0xffffff);
                x1 = limitWord(a);
                a = mac(a, r.y(5), 0x28f5c);
                a = mac(a, x1, sext24(0xfd70a4));
                r.x(0x19) = hiWord(a); r.y(0x19) = sext24(loWord(a));
                const int32_t x0 = limitWord(a);
                b = asl(wrap56(b - fromWord(0x400000)), 1);
                centre = limitWord(b);
                b = wrap56(-wrap56(abs56(b) + fromWord(sext24(0x800000))));
                a = mpy(x0, limitWord(b));
                const int32_t previous = r.y(0x1a);
                r.y(0x1a) = limitWord(a);
                const int32_t delta = limitWord(wrap56(a - fromWord(previous)));
                int64_t ramp = fromWord(previous);
                for(size_t k = 0; k < 16; ++k) { depth[k] = limitWord(ramp); ramp = mac(ramp, 0x80000, delta); }
            }
            float mod[32];
            for(size_t k = 0; k < 16; ++k)
            {
                const int64_t cx = mpy(cosRamp[k], lfoB[k]);
                const int32_t rotA = limitWord(mac(cx, sinRamp[k], lfoA[k]));
                const int32_t rotB = limitWord(wrap56(cx - mpy(sinRamp[k], lfoA[k])));
                mod[k] = wf(limitWord(wrap56(mpy(rotA, depth[k]) + fromWord(centre))));
                mod[16 + k] = wf(limitWord(wrap56(mpy(rotB, depth[k]) + fromWord(centre))));
            }
            float feedback[16];
            {
                int64_t a = asl(wrap56(fromWord(r.y(8)) - fromWord(0x400000)), 1);
                int64_t b = fromWord(r.y(0x13));
                r.y(0x13) = limitWord(a);
                a = mpy(limitWord(wrap56(a - b)), 0x80000);
                for(size_t k = 0; k < 16; ++k) { feedback[k] = wf(limitWord(b)); b = wrap56(b + a); }
            }
            // the cascades (float): u = in + fb x s6, out_i = s_{i-1} + m (out_{i-1} - s_i), wet = 0.7071 (in + out_6)
            const float gIn = inputGain(r) * kW;
            const int32_t mixWord = r.y(7);
            const float mix = wf(mixWord), dry = wf(limitWord(wrap56(fromWord(0x7fffff) - fromWord(mixWord))));
            constexpr float kWet = float(0x5a8241) * kW;
            // the two channels run in lockstep (their recursions are independent: twice the work per step of the serial chain); every stage is limited
            // as the original's stores are (with a strong feedback the cascade saturates, and that is part of the sound: measured, not optional)
            float result[2][16];
            float sl[7], sr[7];
            for(int j = 0; j < 7; ++j) { sl[j] = r.fs[size_t(j)]; sr[j] = r.fs[size_t(7 + j)]; }
            for(size_t k = 0; k < 16; ++k)
            {
                const float xl = clip(float(in[2 * k]) * gIn), xr = clip(float(in[2 * k + 1]) * gIn);
                const float ml = mod[k], mr = mod[16 + k];
                float pl = clip(xl + feedback[k] * sl[6]), pr = clip(xr + feedback[k] * sr[6]);
                float cl = sl[0], cr = sr[0];
                sl[0] = pl; sr[0] = pr;
                for(int j = 1; j < 7; ++j)
                {
                    const float ol = clip(cl + ml * (pl - sl[j])), orr = clip(cr + mr * (pr - sr[j]));
                    cl = sl[j]; sl[j] = ol; pl = ol;
                    cr = sr[j]; sr[j] = orr; pr = orr;
                }
                result[0][k] = dry * xl + mix * clip(kWet * (xl + pl));
                result[1][k] = dry * xr + mix * clip(kWet * (xr + pr));
            }
            for(int j = 0; j < 7; ++j) { r.fs[size_t(j)] = flush(sl[j]); r.fs[size_t(7 + j)] = flush(sr[j]); }
            for(size_t k = 0; k < 16; ++k) { out[2 * k] = floatToWord(result[0][k] * kOutputLevel); out[2 * k + 1] = floatToWord(result[1][k] * kOutputLevel); }
        }
    };

    struct FxChorusFloat
    {
        static constexpr float kOutputLevel = 1.0f;
        // fs: the low pass of the feedback (left, right)
        static void init(Record& r, int slot = 0) { FxChorus::init(r, slot); r.fs[0] = r.fs[1] = 0.0f; }
        static void trigger(Record&) {}
        static void render(Record& r, const FxContext& ctx, const int32_t* in, int32_t* out)
        {
            FNA_MM_FLOAT_FAST
            using namespace fxf;
            RamFloat* const ram = slotRam(ctx, uint32_t(r.y(0x10)));
            if(ram == nullptr) { FxChorus::render(r, ctx, in, out); return; }
            const FxRomReader& rom = ctx.rom != nullptr ? *ctx.rom : FxRomReader::original();
            r.x(-0x19) = 0;
            {
                int64_t a = fromWord(r.y(0x21)), b = fromWord(0x7fffff);
                if(!(a >= fromWord(0x80))) { a = wrap56(a + fromWord(1)); b = 0; }
                r.y(0x21) = limitWord(a);
                r.y(0x20) = limitWord(b);
            }
            // the modulation and the 96 delay positions (exact, the oracle's control code)
            fxlfo::Scratch X{}, Y{};
            fxlfo::oscillator(r, 0x956, X, Y);
            std::array<int32_t, 16> sinRamp{}, cosRamp{};
            fxlfo::widthRamps(r, ctx, 0x80, X, Y, sinRamp, cosRamp);
            for(size_t k = 0; k < 16; ++k)
            {
                const int32_t lx = X[0x20 + k], ly = Y[0x20 + k];
                X[0x50 + k] = limitWord(mac(mpy(cosRamp[k], lx), sinRamp[k], ly));
                Y[0x50 + k] = limitWord(mac(mpy(ly, cosRamp[k]), -int64_t(lx), sinRamp[k]));
            }
            for(int pass = 0; pass < 2; ++pass)
            {
                const int32_t y0 = sext24(0xc00000), y1 = pass == 0 ? 0x6ed9ec : sext24(0x912614);
                for(size_t k = 0; k < 16; ++k)
                {
                    X[0x30 + 16 * size_t(pass) + k] = limitWord(mac(mpy(y0, X[0x20 + k]), y1, Y[0x20 + k]));
                    X[0x60 + 16 * size_t(pass) + k] = limitWord(mac(mpy(y0, X[0x50 + k]), y1, Y[0x50 + k]));
                }
            }
            fxlfo::delayAndDepth(r, wrap56(mpy(r.y(4), sext24(0xfffc20)) + fromWord(sext24(0xfffff0))), 16, 8, 0x80, X, Y);
            fxlfo::positions(r, 96, 8, 0x80, X, Y);
            // the 96 linearly interpolated reads (float)
            Ring lineA(ram, ctx, uint32_t(r.y(0x10)), 0x7ff), lineB(ram, ctx, uint32_t(r.y(0x10)) + 0x800, 0x7ff);
            float voice[96];
            for(size_t n = 0; n < 96; ++n)
            {
                const Ring& line = n < 48 ? lineA : lineB;
                const uint32_t p = line.at(X[0x20 + n]);
                const float x0 = line.d[p], x1 = line.d[p + 1 == line.size ? 0 : p + 1];
                voice[n] = x0 + (x1 - x0) * (float(uint32_t(Y[0x20 + n]) & 0xffffff) * (1.0f / 16777216.0f));
            }
            const float gIn = inputGain(r) * kW;
            const float third = wf(limitWord(mpy(r.y(0x20), 0x2aaaab)));
            const float c = wf(rom.x(0x144ac7 + uint32_t(r.y(0xa) >> 16)));
            int64_t a = wrap56(wrap56(-fromWord(r.y(8))) - fromWord(0xfd71));
            const float fbWet = wf(limitWord(a)), fbDry = wf(limitWord(asr(wrap56(fromWord(0x7fffff) - a), 1)));
            const int32_t mixWord = r.y(7);
            const float mix = wf(mixWord) * kOutputLevel, dry = wf(limitWord(wrap56(fromWord(0x7fffff) - fromWord(mixWord)))) * kOutputLevel;
            float lpL = r.fs[0], lpR = r.fs[1];
            for(size_t k = 0; k < 16; ++k)
            {
                const float xl = clip(float(in[2 * k]) * gIn), xr = clip(float(in[2 * k + 1]) * gIn);
                const float wl = clip(third * (voice[k] + voice[16 + k] + voice[32 + k]));
                const float wr = clip(third * (voice[48 + k] + voice[64 + k] + voice[80 + k]));
                // the lines take the dry input and the low-passed wet signal back (the low pass outputs its state before the step)
                lineA.d[lineA.idx] = store(xl * fbDry + fbWet * lpL); lineA.step();
                lineB.d[lineB.idx] = store(xr * fbDry + fbWet * lpR); lineB.step();
                lpL += c * (wl - lpL); lpR += c * (wr - lpR);
                out[2 * k] = floatToWord(dry * xl + mix * wl);
                out[2 * k + 1] = floatToWord(dry * xr + mix * wr);
            }
            r.fs[0] = flush(lpL); r.fs[1] = flush(lpR);
            r.y(0x10) = sext24(uint32_t(lineA.address()));
        }
    };

    struct FxFlangerFloat
    {
        static constexpr float kOutputLevel = 1.0f;
        static void init(Record& r, int slot = 0) { FxFlanger::init(r, slot); }
        static void trigger(Record&) {}
        static void render(Record& r, const FxContext& ctx, const int32_t* in, int32_t* out)
        {
            FNA_MM_FLOAT_FAST
            using namespace fxf;
            RamFloat* const ram = slotRam(ctx, uint32_t(r.y(0x10)));
            if(ram == nullptr) { FxFlanger::render(r, ctx, in, out); return; }
            r.x(-0x19) = 0;
            {
                int64_t a = fromWord(r.y(0x21)), b = fromWord(sext24(0x800000));
                if(!(a >= fromWord(0x80))) { a = wrap56(a + fromWord(1)); b = 0; }
                r.y(0x21) = limitWord(a);
                r.y(0x20) = limitWord(b);
            }
            // the modulation and the 32 delay positions (exact, the oracle's control code)
            fxlfo::Scratch X{}, Y{};
            fxlfo::oscillator(r, 0x9566, X, Y);
            std::array<int32_t, 16> sinRamp{}, cosRamp{};
            fxlfo::widthRamps(r, ctx, 0xe0, X, Y, sinRamp, cosRamp);
            for(size_t k = 0; k < 16; ++k)
            {
                const int32_t lx = X[0x20 + k], ly = Y[0x20 + k];
                const int64_t cx = mpy(cosRamp[k], lx);
                X[0x20 + k] = limitWord(mac(cx, sinRamp[k], ly));
                X[0x30 + k] = limitWord(wrap56(cx - mpy(sinRamp[k], ly)));
            }
            fxlfo::delayAndDepth(r, wrap56(mpy(r.y(4), sext24(0xfffc03)) - fromWord(3)), 2, 10, 0xe0, X, Y);
            fxlfo::positions(r, 32, 10, 0xe0, X, Y);
            // the feedback taps (per block): -gate x feedback x (1 - frac, frac) of the smoothed delay
            float tapWhole = 0.0f, tapNext = 0.0f;
            {
                const int32_t frac = int32_t((uint32_t(r.y(0x1d)) & 0xffffff) >> 1);
                int32_t x1 = limitWord(wrap56(fromWord(r.y(8)) - fromWord(0x400000)));
                x1 = limitWord(asl(mpy(x1, 0x410410), 2));
                x1 = limitWord(mpy(x1, 0x7eb852));
                const int32_t y0 = limitWord(mpy(x1, frac)), y1 = limitWord(mpy(x1, limitWord(wrap56(fromWord(0x7fffff) - fromWord(frac)))));
                const int32_t gate = r.y(0x20);
                tapNext = wf(limitWord(mpy(-int64_t(y0), gate)));
                tapWhole = wf(limitWord(mpy(-int64_t(gate), y1)));
            }
            const float gIn = inputGain(r) * kW;
            float x[32];
            for(size_t i = 0; i < 32; ++i) x[i] = clip(float(in[i]) * gIn);
            const uint32_t pointer = uint32_t(r.y(0x10)) & 0xffffff;
            Ring lines[2] = {Ring(ram, ctx, pointer, 0xfff), Ring(ram, ctx, pointer + 0x1000, 0xfff)};
            const int32_t whole = r.x(0x1d);
            for(int ch = 0; ch < 2; ++ch)
            {
                Ring w = lines[ch];
                uint32_t t = w.at(whole);
                for(size_t k = 0; k < 16; ++k)
                {
                    const float tap0 = w.d[t]; t = t + 1 == w.size ? 0 : t + 1;
                    const float tap1 = w.d[t];
                    w.d[w.idx] = store(tap0 * tapWhole + tapNext * tap1 + x[2 * k + size_t(ch)]); w.step();
                }
            }
            r.y(0x10) = sext24(advance(pointer, 16, 0xfff));
            // the four-point Lagrange read at each position (weights from the fraction t in [0, 1)), the wet sum and the mix
            const float gate = wf(r.y(0x20));
            constexpr float kHalf = float(0x5a8241) * kW;
            const float dryIn = -gate * kHalf;
            const int32_t mixWord = r.y(7);
            const float mix = wf(mixWord) * kOutputLevel, dry = wf(limitWord(wrap56(fromWord(0x7fffff) - fromWord(mixWord)))) * kOutputLevel;
            for(int ch = 0; ch < 2; ++ch)
            {
                const Ring& line = lines[ch];
                for(size_t k = 0; k < 16; ++k)
                {
                    const size_t n = 16 * size_t(ch) + k;
                    const float tt = float((uint32_t(Y[0x20 + n]) & 0xffffff) >> 1) * kW;
                    const float t2 = tt * tt, t3 = t2 * tt;
                    const float w0 = -t3 * (1.0f / 6.0f) + 0.5f * t2 - tt * (1.0f / 3.0f);
                    const float w1 = std::fmin(0.5f * t3 - t2 - 0.5f * tt + 1.0f, kHi);
                    const float w2 = -0.5f * t3 + 0.5f * t2 + tt;
                    const float w3 = (t3 - tt) * (1.0f / 6.0f);
                    uint32_t p = line.at(X[0x20 + n]);
                    float acc = 0.0f;
                    const float ws[4] = {w0, w1, w2, w3};
                    for(int j = 0; j < 4; ++j) { acc += line.d[p] * ws[j]; p = p + 1 == line.size ? 0 : p + 1; }
                    const float xd = x[2 * k + size_t(ch)];
                    const float wet = clip(xd * dryIn + kHalf * clip(acc));
                    out[2 * k + size_t(ch)] = floatToWord(dry * xd + mix * wet);
                }
            }
        }
    };

    struct FxReverbFloat
    {
        static constexpr float kOutputLevel = 1.0f;
        // fs: 0..4 the diffusers' carried input, 5..10 the combs' low passes, 11 the envelope follower, 12 the previous block's peak, 13 the gate gain,
        // 14..15 the high pass (left, right), 16..17 its last inputs, 18..19 the low pass
        static void init(Record& r, int slot = 0) { FxReverb::init(r, slot); for(size_t i = 0; i < 20; ++i) r.fs[i] = 0.0f; }
        static void trigger(Record&) {}
        static void render(Record& r, const FxContext& ctx, const int32_t* in, int32_t* out)
        {
            FNA_MM_FLOAT_FAST
            using namespace fxf;
            RamFloat* const ram = slotRam(ctx, uint32_t(r.y(0x33)));
            if(ram == nullptr || ctx.sine == nullptr) { FxReverb::render(r, ctx, in, out); return; }
            const FxRomReader& rom = ctx.rom != nullptr ? *ctx.rom : FxRomReader::original();
            r.x(-0x19) = 0;
            r.y(0x45) = 0x100;
            r.y(0x46) = int32_t(ctx.inputAddress);
            // the control words (exact): the fade-in, the table rows, the gate threshold
            {
                int64_t a = fromWord(r.y(0x48)), b = fromWord(0x7fffff);
                if(!(a >= fromWord(0x100))) { a = wrap56(a + fromWord(1)); b = 0; }
                r.y(0x48) = limitWord(a);
                r.y(0x47) = limitWord(b);
                uint32_t damp = 0x1457ac;
                if(r.y(0x47) != 0) damp = uint32_t(0x1457b2 + 6 * (r.y(5) >> 17));
                r.y(0x13) = int32_t(damp & 0xffffff);
                r.y(0x12) = int32_t(uint32_t(0x14562c + 6 * (r.y(4) >> 17)) & 0xffffff);
                int64_t g = asr(mpy(r.y(6), r.y(6)), 11);
                if(g > fromWord(0xfa0)) g = fromWord(0xf4240);
                r.y(0x25) = limitWord(g);
            }
            // the mono block
            float mono[16];
            {
                const int32_t v = r.y(0xb);
                const float g = 2.0f * wf(limitWord(mpy(v, v))) * kW;
                for(size_t k = 0; k < 16; ++k) mono[k] = clip(g * (float(in[2 * k]) + float(in[2 * k + 1])));
            }
            // five all-pass diffusers in place
            {
                const int32_t y1 = limitWord(mpy(limitWord(wrap56(mpy(r.y(4), 0x66666) + fromWord(0x59999a))), r.y(0x47)));
                for(int i = 0; i < 5; ++i)
                {
                    const uint32_t m = uint32_t(rom.x(0x14561c + 5 + uint32_t(i))) & 0xffffff;
                    Ring ring(ram, ctx, uint32_t(r.y(0x3f + i)), m);
                    const float k = wf(limitWord(mpy(y1, rom.x(0x14561c + uint32_t(i)))));
                    float b = r.fs[size_t(i)];
                    float x0 = ring.d[ring.idx];
                    for(size_t n = 0; n < 16; ++n)
                    {
                        const float a = x0 - k * b;
                        ring.d[ring.idx] = b; ring.step();
                        x0 = ring.d[ring.idx];
                        b = store(mono[n] + k * x0);
                        mono[n] = clip(a);
                    }
                    r.y(0x3f + i) = ring.address();
                    r.fs[size_t(i)] = b;
                }
            }
            // four fixed combs: a one-pole low pass (the damping row) on the delayed read, the output its state before the step
            alignas(16) float comb[6][16];
            const uint32_t row = uint32_t(r.y(0x13)) & 0xffffff;
            {
                constexpr uint32_t modulus[4] = {0xa76, 0x99e, 0x722, 0x664};
                for(int j = 0; j < 4; ++j)
                {
                    Ring ring(ram, ctx, uint32_t(r.y(0x33 + j)), modulus[j]);
                    const float c = wf(rom.x(row + uint32_t(j)));
                    float s = r.fs[size_t(5 + j)];
                    for(size_t k = 0; k < 16; ++k) { comb[j][k] = s; s += c * (ring.d[ring.idx] - s); ring.step(); }
                    r.y(0x33 + j) = ring.address();
                    r.fs[size_t(5 + j)] = flush(s);
                }
            }
            // two combs with an LFO-modulated, linearly interpolated read (the LFO step and the integer offset exact)
            {
                uint32_t r4 = uint32_t(r.y(0x32)) & 0xffffff;
                const int32_t sine = ctx.sine[(r4 - 0x14a000) & 8191];
                r.y(0x32) = int32_t(advance(r4, 0x10, 0x1fff));
                int64_t b = asr(fromWord(sine), 21);
                const int32_t n1 = hiWord(b);
                b = asr(withHiWord(b, 0), 1);
                const int32_t f = int32_t(loWord(b));
                const int32_t d = rom.x(row + 4);
                const float dd = wf(d), w0 = wf(limitWord(mpy(d, limitWord(wrap56(fromWord(0x7fffff) - fromWord(f)))))), w1 = wf(limitWord(mpy(f, d)));
                for(int j = 4; j < 6; ++j)
                {
                    Ring ring(ram, ctx, uint32_t(r.y(0x33 + j)), j == 4 ? 0x7ff : 0x3ff);
                    const uint32_t start = ring.idx;
                    uint32_t p = ring.at(n1);
                    float acc = r.fs[size_t(5 + j)];
                    float s = ring.d[p];
                    for(size_t k = 0; k < 16; ++k)
                    {
                        comb[j][k] = acc;
                        p = p + 1 == ring.size ? 0 : p + 1;
                        const float s1 = ring.d[p];
                        acc += w0 * s + w1 * s1 - dd * acc;
                        s = s1;
                    }
                    ring.idx = start; ring.idx = ring.at(16);
                    r.y(0x33 + j) = ring.address();
                    r.fs[size_t(5 + j)] = flush(acc);
                }
            }
            // the matrix (wet out) and the six comb inputs (sum / difference pairs plus a sixth of the diffused input)
            const uint32_t decay = uint32_t(r.y(0x12)) & 0xffffff;
            float dg[6];
            for(uint32_t i = 0; i < 6; ++i) dg[i] = wf(rom.x(decay + i));
            alignas(16) float wet[32];
            {
                constexpr float sixth = float(0x155556) * kW;
                Ring rings[6] = {Ring(ram, ctx, uint32_t(r.y(0x39)), uint32_t(rom.x(0x145626)) & 0xffffff), Ring(ram, ctx, uint32_t(r.y(0x3a)), uint32_t(rom.x(0x145627)) & 0xffffff),
                                 Ring(ram, ctx, uint32_t(r.y(0x3b)), uint32_t(rom.x(0x145628)) & 0xffffff), Ring(ram, ctx, uint32_t(r.y(0x3c)), uint32_t(rom.x(0x145629)) & 0xffffff),
                                 Ring(ram, ctx, uint32_t(r.y(0x3d)), uint32_t(rom.x(0x14562a)) & 0xffffff), Ring(ram, ctx, uint32_t(r.y(0x3e)), uint32_t(rom.x(0x14562b)) & 0xffffff)};
                for(size_t k = 0; k < 16; ++k)
                {
                    const float p0 = dg[0] * comb[0][k], p1 = dg[1] * comb[1][k], p2 = dg[2] * comb[2][k];
                    const float p3 = dg[3] * comb[3][k], p4 = dg[4] * comb[4][k], p5 = dg[5] * comb[5][k];
                    const float common = p2 - p5 - p3;
                    wet[2 * k] = clip(2.0f * (common + p1));
                    wet[2 * k + 1] = clip(2.0f * (common + p0));
                    const float feed[6] = {clip(p5 - p4), clip(p0 + p3), clip(p0 - p3), clip(-p4 - p5), clip(p1 + p2), clip(p1 - p2)};
                    const float x = mono[k] * sixth;
                    for(int j = 0; j < 6; ++j) { Ring& g = rings[j]; g.d[g.idx] = store(feed[j] + x); g.step(); }
                }
                for(int j = 0; j < 6; ++j) r.y(0x39 + j) = rings[j].address();
            }
            // the envelope follower of the diffused input and the gate (hold counter exact, gain ramp or decay)
            float gate[16];
            {
                constexpr float kKeep = float(0x7fef9e) * kW, kIn = float(0x1062) * kW;
                float a = r.fs[11], peak = 0.0f;
                for(size_t k = 0; k < 16; ++k) { a = a * kKeep + std::fabs(mono[k]) * kIn; peak = std::fmax(peak, a); }
                r.fs[11] = flush(a);
                const float rise = peak - r.fs[12];
                r.fs[12] = peak;
                const int32_t threshold = r.y(0x25);
                int64_t c = fromWord(r.y(0x20));
                bool open = true;
                if(c < fromWord(threshold)) { c = wrap56(c + fromWord(1)); r.y(0x20) = limitWord(c); }
                else r.y(0x20) = 0x7ffff0;
                if(threshold == 0x7fffff) open = true;
                else if(rise >= float(0xa8) * kW) { r.y(0x20) = 0; open = true; }
                else open = !(fromWord(r.y(0x20)) >= fromWord(threshold));
                float g = r.fs[13];
                if(open)
                {
                    for(size_t k = 0; k < 16; ++k) { gate[k] = std::fmin(g, kHi); g += float(0x147ae) * kW; }
                    g = std::fmin(g, kHi);
                }
                else
                {
                    constexpr float kDecay = float(0x7eb852) * kW;
                    float x1 = g;
                    for(size_t k = 0; k < 16; ++k) { const float old = g; gate[k] = old; g = x1 * kDecay; x1 = old; }
                }
                r.fs[13] = flush(g);
            }
            // the gate on the wet signal, the one-pole high pass (out = state before the step) and low pass, the dry / wet mix
            const float cHp = wf(rom.x(0x144ac7 + uint32_t(r.y(8) >> 16)));
            const float yHp = -0.5f * (cHp - 1.0f);
            const float cLp = wf(rom.x(0x144ac7 + uint32_t(r.y(9) >> 16)));
            const int32_t mixWord = r.y(7);
            const float mix = 4.0f * wf(mixWord) * kOutputLevel;
            const int32_t v = r.y(0xb);
            const float dry = 4.0f * wf(limitWord(mpy(limitWord(wrap56(fromWord(0x7fffff) - fromWord(mixWord))), limitWord(mpy(v, v))))) * kW * kOutputLevel;
            for(int ch = 0; ch < 2; ++ch)
            {
                float hp = r.fs[size_t(14 + ch)], last = r.fs[size_t(16 + ch)], lp = r.fs[size_t(18 + ch)];
                for(size_t k = 0; k < 16; ++k)
                {
                    const float x = clip(gate[k] * wet[2 * k + size_t(ch)]);
                    const float h = clip(hp);
                    hp += yHp * (x - last) - cHp * h;
                    last = x;
                    const float l = clip(lp);
                    lp += cLp * (h - l);
                    out[2 * k + size_t(ch)] = floatToWord(mix * l + dry * float(in[2 * k + size_t(ch)]));
                }
                r.fs[size_t(14 + ch)] = flush(hp); r.fs[size_t(16 + ch)] = last; r.fs[size_t(18 + ch)] = flush(lp);
            }
        }
    };

    // FX-RINGMOD: FxRingmod::renderT<true> (the carrier, the mixes and the control words as the transliteration, the two chains of four all-pass sections in float).
    struct FxRingmodFloat
    {
        static constexpr float kOutputLevel = 1.0f;
        static void init(Record& r, int slot = 0) { FxRingmod::init(r, slot); for(size_t i = 0; i < 32; ++i) r.fs[i] = 0.0f; }
        static void trigger(Record&) {}
        static void render(Record& r, const FxContext& ctx, const int32_t* in, int32_t* out) { FxRingmod::renderT<true>(r, ctx, in, out); }
    };
}
