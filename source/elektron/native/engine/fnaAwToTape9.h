#pragma once
// Our port of the Airwindows ToTape9 tape model (Chris Johnson, MIT; upstream commit e68f75154ed0, docs/PROVENANCE.md "Airwindows code
// (MIT)"). The upstream *Proc.cpp is vendored for the port test only (engine/third_party/airwindows/); this file is written for the engine.
// Same signal path as upstream's double path: input gain, Dubly encode, flutter (a 1000-sample line read at a wandering offset), tiny
// hysteresis, the TapeHack2 slew-steered averaging before and after TapeHack (an odd 11th-order sine series), the two head-bump
// band-passes, Dubly decode, output gain and the ClipOnly3 ceiling.
// Port changes (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 6): the dither and the tiny-noise denormal lines are gone (the dither's xorshift step stays, so
// the flutter and ClipOnly3 noise draw the same sequence as upstream from the same seed); the generator starts from fixed seeds and a reset
// restores them, so native and WASM render the same; sin and ln are our own polynomials (no libm per sample, identical on every host); the
// derived constants are computed when a knob changes, not per call; the first stage refuses a non-finite sample (upstream's fmin / fmax would swallow a NaN and leave the Dubly states poisoned); the bias routine (knob F) is not ported, F is fixed at its neutral
// 0.5 where upstream skips it; state is double and flushed per block; a non-finite block resets the core.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace fna
{
    namespace mix
    {
        // sin for |x| <= 3 pi: fold into [-pi/2, pi/2], Taylor to x^13 (error below 1e-9).
        inline double toTapeSin(double x)
        {
            constexpr double pi = 3.14159265358979323846;
            if(x > pi) x -= 2.0 * pi; else if(x < -pi) x += 2.0 * pi;
            if(x > 0.5 * pi) x = pi - x; else if(x < -0.5 * pi) x = -pi - x;
            const double x2 = x * x;
            return x * (1.0 + x2 * (-1.0 / 6.0 + x2 * (1.0 / 120.0 + x2 * (-1.0 / 5040.0 + x2 * (1.0 / 362880.0 + x2 * (-1.0 / 39916800.0 + x2 * (1.0 / 6227020800.0)))))));
        }
        // ln v for a normal v > 0: the exponent from the bits, a degree-9 minimax polynomial in (m - 1) on the mantissa folded to [sqrt(1/2), sqrt(2))
        // (error 5e-9, no division).
        inline double toTapeLn(const double v)
        {
            uint64_t bits;
            std::memcpy(&bits, &v, sizeof bits);
            int e = int((bits >> 52) & 0x7ffu) - 1023;
            bits = (bits & 0x000fffffffffffffull) | 0x3ff0000000000000ull;
            double m;
            std::memcpy(&m, &bits, sizeof m);
            if(m > 1.4142135623730951) { m *= 0.5; ++e; }
            const double u = m - 1.0;
            return double(e) * 0.6931471805599453
                 + u * (0.9999998711566951 + u * (-0.4999999004237252 + u * (0.3333507827538882 + u * (-0.2500225701023801 + u * (0.19936631311303862
                 + u * (-0.1655103383903522 + u * (0.15102581483873923 + u * (-0.14478238613848282 + u * 0.08491323916057116))))))));
        }

        class ToTape9Core
        {
        public:
            // The upstream knobs 0..1 (F, the bias, is fixed at 0.5).
            struct Knobs { double a = 0.5, b = 0.5, c = 0.5, d = 0.5, e = 0.5, g = 0.5, h = 0.5, i = 0.5; };

            static constexpr uint32_t seedL = 0x1badc0deu, seedR = 0x02f6e2b1u;

            void prepare(const double rate)
            {
                m_rate = rate > 0 ? rate : 44100.0;
                m_scale = m_rate / 44100.0;
                m_spacing = std::clamp(int(std::floor(m_scale)), 1, 16);
                m_slewsing = std::clamp(int(std::floor(m_scale * 2.0)), 2, 32);
                m_headBumpCubic = 0.0618 / std::sqrt(m_scale);
                m_hdbFreq = -1.0;
                reset();
                setKnobs(Knobs{});
            }
            void reset()
            {
                std::memset(&m_s, 0, sizeof m_s);
                for(int c = 0; c < 2; ++c) { m_s.compEnc[c] = 1.0; m_s.compDec[c] = 1.0; m_s.sweep[c] = 3.14159265358979323846; m_s.nextmax[c] = 0.5; }
                m_s.fpd[0] = seedL; m_s.fpd[1] = seedR;
            }
            void setKnobs(const Knobs& k)
            {
                m_inputGain = std::pow(k.a * 2.0, 2.0);
                m_dublyAmount = k.b * 2.0;
                m_outlyAmount = std::max((1.0 - k.b) * -2.0, -1.0);
                m_iirEncFreq = (1.0 - k.c) / m_scale;
                m_iirDecFreq = k.c / m_scale;
                m_flutDepth = std::min(std::pow(k.d, 6.0) * m_scale * 50.0, 498.0);
                m_flutFrequency = (0.02 * std::pow(k.e, 3.0)) / m_scale;
                m_headBumpDrive = (k.g * 0.1) / m_scale;
                m_headBumpMix = k.g * 0.5;
                m_outputGain = k.i * 2.0;
                const double freq = (((k.h * k.h) * 175.0) + 25.0) / m_rate;
                if(freq != m_hdbFreq)
                {
                    m_hdbFreq = freq;
                    constexpr double reso = 0.618033988749894848204586;
                    designBandPass(freq, reso, m_hdb[0]);
                    designBandPass(freq * 0.9375, reso, m_hdb[1]);
                }
            }
            // In place, stereo. Returns false when the block went non-finite (the core is reset and the block silenced). Each stage of the signal path
            // runs over a whole chunk before the next one starts (the stages' state is private, so the result equals the frame-by-frame order of upstream):
            // the long dependent chains of one frame then overlap across frames.
            bool process(float* l, float* r, const uint32_t n)
            {
                double guard = 0.0;
                m_bad = false;
                for(uint32_t base = 0; base < n; base += chunk)
                    guard += run(l + base, r + base, std::min(chunk, n - base));
                if(m_bad || !std::isfinite(guard))
                {
                    reset();
                    std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f);
                    return false;
                }
                flush();
                return true;
            }

        private:
            static constexpr uint32_t chunk = 128;
            // One chunk; returns the sum of the output (the non-finite guard).
            double run(float* l, float* r, const uint32_t m)
            {
                State& s = m_s;
                double b[2][chunk];
                uint32_t seed[2][chunk];   // the generator value ClipOnly3 sees in each frame
                float* out[2] = {l, r};
                // Input gain and Dubly encode
                for(uint32_t i = 0; i < m; ++i)
                    for(int c = 0; c < 2; ++c)
                    {
                        double x = double(out[c][i]);
                        if(!(std::fabs(x) < 1e6)) { x = 0.0; m_bad = true; }   // NaN, inf or absurd: fmin / fmax downstream would swallow a NaN and leave the states poisoned
                        if(m_inputGain != 1.0) x *= m_inputGain;
                        s.iirEnc[c] = s.iirEnc[c] * (1.0 - m_iirEncFreq) + x * m_iirEncFreq;
                        double highPart = (x - s.iirEnc[c]) * 2.848;
                        highPart += s.avgEnc[c]; s.avgEnc[c] = (x - s.iirEnc[c]) * 1.152;
                        highPart = std::clamp(highPart, -1.0, 1.0);
                        double dubly = std::fabs(highPart);
                        if(dubly > 0.0)
                        {
                            const double lg = toTapeLn(1.0 + 255.0 * dubly);   // upstream: adjust = lg / 2.40823996531; dubly /= adjust
                            if(lg > 0.0) dubly = dubly * 2.40823996531 / lg;
                            s.compEnc[c] = s.compEnc[c] * (1.0 - m_iirEncFreq) + dubly * m_iirEncFreq;
                            x += (highPart * s.compEnc[c]) * m_dublyAmount;
                        }
                        b[c][i] = x;
                    }
                // Flutter: the two channels watch each other's sweep, left first. This stage also owns the generator: a flutter draw (at a sweep wrap)
                // and the per-frame step (upstream's dither step, whose add is dropped) keep upstream's order, and each frame's value is kept for ClipOnly3.
                for(uint32_t i = 0; i < m; ++i)
                {
                    if(m_flutDepth > 0.0)
                    {
                        if(s.gcount < 0 || s.gcount > 999) s.gcount = 999;
                        for(int c = 0; c < 2; ++c)
                        {
                            const int o = 1 - c;
                            s.line[c][s.gcount] = b[c][i];
                            int count = s.gcount;
                            const double offset = m_flutDepth + m_flutDepth * toTapeSin(s.sweep[c]);
                            s.sweep[c] += s.nextmax[c] * m_flutFrequency;
                            if(s.sweep[c] > 2.0 * 3.14159265358979323846)
                            {
                                s.sweep[c] -= 2.0 * 3.14159265358979323846;
                                const double flutA = 0.24 + (s.fpd[c] / double(UINT32_MAX) * 0.74);
                                xorshift(s.fpd[c]);
                                const double flutB = 0.24 + (s.fpd[c] / double(UINT32_MAX) * 0.74);
                                const double other = toTapeSin(s.sweep[o] + s.nextmax[o]);
                                s.nextmax[c] = std::fabs(flutA - other) < std::fabs(flutB - other) ? flutA : flutB;
                            }
                            const double whole = std::floor(offset), frac = offset - whole;
                            count += int(whole);
                            b[c][i] = s.line[c][count - ((count > 999) ? 1000 : 0)] * (1.0 - frac) + s.line[c][count + 1 - ((count + 1 > 999) ? 1000 : 0)] * frac;
                        }
                        --s.gcount;
                    }
                    for(int c = 0; c < 2; ++c) { seed[c][i] = s.fpd[c]; xorshift(s.fpd[c]); }
                }
                // Tiny hysteresis, TapeHack2 (slew-steered averaging), TapeHack (the odd sine series) and the same averaging after it
                for(uint32_t i = 0; i < m; ++i)
                {
                    const int pos = int((uint32_t(s.avgPos) + i) & 31u);
                    for(int c = 0; c < 2; ++c)
                    {
                        double x = b[c][i];
                        const double applyHysteresis = (1.0 - std::fabs(x)) * (1.0 - std::fabs(x)) * 0.012;
                        s.hysteresis[c] = std::fmax(std::fmin(s.hysteresis[c] + (x * std::fabs(x)), 0.011449), -0.011449) * 0.999;
                        x += s.hysteresis[c] * applyHysteresis;
                        const double dark = average(s.avg, c, pos, x);
                        double avgSlew = std::fmin(std::fabs(s.lastDark[c] - x) * 0.12 * m_scale, 1.0);
                        avgSlew = 1.0 - (1.0 - avgSlew * 1.0 - avgSlew);
                        x = x * (1.0 - avgSlew) + dark * avgSlew;
                        s.lastDark[c] = dark;
                        const double v = tapeHack(x);
                        const double postDark = average(s.post, c, pos, v);
                        b[c][i] = v * (1.0 - avgSlew) + postDark * avgSlew;
                    }
                }
                s.avgPos = int((uint32_t(s.avgPos) + m) & 31u);
                // Head bump, Dubly decode and output gain
                for(uint32_t i = 0; i < m; ++i)
                    for(int c = 0; c < 2; ++c)
                    {
                        double x = b[c][i], bump = 0.0;
                        if(m_headBumpMix > 0.0)
                        {
                            s.headBump[c] += x * m_headBumpDrive;
                            s.headBump[c] -= s.headBump[c] * s.headBump[c] * s.headBump[c] * m_headBumpCubic;
                            const double first = (s.headBump[c] * m_hdb[0].a0) + s.hdb[0][c][0];
                            s.hdb[0][c][0] = -(first * m_hdb[0].b1) + s.hdb[0][c][1];
                            s.hdb[0][c][1] = (s.headBump[c] * m_hdb[0].a2) - (first * m_hdb[0].b2);
                            bump = (first * m_hdb[1].a0) + s.hdb[1][c][0];
                            s.hdb[1][c][0] = -(bump * m_hdb[1].b1) + s.hdb[1][c][1];
                            s.hdb[1][c][1] = (first * m_hdb[1].a2) - (bump * m_hdb[1].b2);
                        }
                        x += bump * m_headBumpMix;
                        s.iirDec[c] = s.iirDec[c] * (1.0 - m_iirDecFreq) + x * m_iirDecFreq;
                        double highPart = (x - s.iirDec[c]) * 2.628;
                        highPart += s.avgDec[c]; s.avgDec[c] = (x - s.iirDec[c]) * 1.372;
                        highPart = std::clamp(highPart, -1.0, 1.0);
                        double dubly = std::fabs(highPart);
                        if(dubly > 0.0)
                        {
                            const double lg = toTapeLn(1.0 + 255.0 * dubly);
                            if(lg > 0.0) dubly = dubly * 2.40823996531 / lg;
                            s.compDec[c] = s.compDec[c] * (1.0 - m_iirDecFreq) + dubly * m_iirDecFreq;
                            x += (highPart * s.compDec[c]) * m_outlyAmount;
                        }
                        if(m_outputGain != 1.0) x *= m_outputGain;
                        b[c][i] = x;
                    }
                // ClipOnly3 and the generator step
                double guard = 0.0;
                for(uint32_t i = 0; i < m; ++i)
                    for(int c = 0; c < 2; ++c)
                    {
                        const double x = clipOnly3(c, b[c][i], seed[c][i]);
                        out[c][i] = float(x);
                        guard += x;
                    }
                return guard;
            }
            static double tapeHack(double v)
            {
                v = std::fmax(std::fmin(v, 2.305929007734908), -2.305929007734908);
                const double addtwo = v * v;
                double empower = v * addtwo;
                v -= empower / 6.0;
                empower *= addtwo; v += empower / 69.0;
                empower *= addtwo; v -= empower / 2530.08;
                empower *= addtwo; v += empower / 224985.6;
                empower *= addtwo; v -= empower / 9979200.0;
                return v;
            }
            struct Biquad { double a0 = 0, a2 = 0, b1 = 0, b2 = 0; };   // a1 is 0 in upstream's head bump
            static void designBandPass(const double freq, const double reso, Biquad& q)
            {
                const double k = std::tan(3.14159265358979323846 * freq);
                const double norm = 1.0 / (1.0 + k / reso + k * k);
                q.a0 = k / reso * norm;
                q.a2 = -q.a0;
                q.b1 = 2.0 * (k * k - 1.0) * norm;
                q.b2 = (1.0 - k / reso + k * k) * norm;
            }
            static void xorshift(uint32_t& v) { v ^= v << 13; v ^= v >> 17; v ^= v << 5; }

            struct Averages   // the 32/16/8/4/2-sample running means of TapeHack2, per channel
            {
                double m32[2][33], m16[2][17], m8[2][9], m4[2][5], m2[2][3];
            };
            // The cascade of upstream's slewsing stages: each stage averages the previous stage's output over its window.
            double average(Averages& a, const int c, const int pos, const double in) const
            {
                double dark = in;
                if(m_slewsing > 31) { a.m32[c][pos] = dark; dark = sum(a.m32[c], 32) / 32.0; }
                if(m_slewsing > 15) { a.m16[c][pos % 16] = dark; dark = sum(a.m16[c], 16) / 16.0; }
                if(m_slewsing > 7) { a.m8[c][pos % 8] = dark; dark = sum(a.m8[c], 8) / 8.0; }
                if(m_slewsing > 3) { a.m4[c][pos % 4] = dark; dark = sum(a.m4[c], 4) / 4.0; }
                if(m_slewsing > 1) { a.m2[c][pos % 2] = dark; dark = sum(a.m2[c], 2) / 2.0; }
                return dark;
            }
            static double sum(const double* v, const int count) { double t = 0.0; for(int i = 0; i < count; ++i) t += v[i]; return t; }

            // ClipOnly3: a soft ceiling at 0.9085 whose repair follows the sample, with a jittered knee from the generator.
            double clipOnly3(const int c, double in, const uint32_t seed)
            {
                State& s = m_s;
                const double noise = 1.0 - ((double(seed) / double(UINT32_MAX)) * 0.076);
                double& last = s.lastSample[c];
                if(s.wasPosClip[c])
                {
                    if(in < last) last = (0.9085097 * noise) + (in * (1.0 - noise));
                    else last = 0.94;
                }
                s.wasPosClip[c] = false;
                if(in > 0.9085097) { s.wasPosClip[c] = true; in = (0.9085097 * noise) + (last * (1.0 - noise)); }
                if(s.wasNegClip[c])
                {
                    if(in > last) last = (-0.9085097 * noise) + (in * (1.0 - noise));
                    else last = -0.94;
                }
                s.wasNegClip[c] = false;
                if(in < -0.9085097) { s.wasNegClip[c] = true; in = (-0.9085097 * noise) + (last * (1.0 - noise)); }
                double* slew = s.slew[c];
                double* inter = s.intermediate[c];
                const int sp = m_spacing;
                slew[sp * 2] = std::fabs(last - in);
                for(int x = sp * 2; x > 0; --x) slew[x - 1] = slew[x];
                inter[sp] = in; in = last;
                for(int x = sp; x > 0; --x) inter[x - 1] = inter[x];
                last = inter[0];
                if(s.wasPosClip[c] || s.wasNegClip[c])
                {
                    for(int x = sp; x > 0; --x) last += inter[x];
                    last /= sp;
                }
                double finalSlew = 0.0;
                for(int x = sp * 2; x >= 0; --x) if(finalSlew < slew[x]) finalSlew = slew[x];
                const double postclip = 0.94 / (1.0 + (finalSlew * 1.3986013));
                if(in > postclip) in = postclip;
                if(in < -postclip) in = -postclip;
                return in;
            }

            void flush()
            {
                auto z = [](double& v) { if(std::fabs(v) < 1e-30) v = 0.0; };
                for(int c = 0; c < 2; ++c)
                {
                    z(m_s.iirEnc[c]); z(m_s.iirDec[c]); z(m_s.avgEnc[c]); z(m_s.avgDec[c]); z(m_s.hysteresis[c]); z(m_s.headBump[c]);
                    z(m_s.hdb[0][c][0]); z(m_s.hdb[0][c][1]); z(m_s.hdb[1][c][0]); z(m_s.hdb[1][c][1]);
                }
            }

            struct State
            {
                double iirEnc[2], iirDec[2], compEnc[2], compDec[2], avgEnc[2], avgDec[2];
                double line[2][1002];
                double sweep[2], nextmax[2];
                int gcount;
                double hysteresis[2], headBump[2];
                double hdb[2][2][2];   // [stage][channel][z1, z2]
                Averages avg, post;
                double lastDark[2];
                int avgPos;
                double lastSample[2], intermediate[2][18], slew[2][34];
                bool wasPosClip[2], wasNegClip[2];
                uint32_t fpd[2];
            };
            State m_s{};
            Biquad m_hdb[2]{};
            double m_rate = 44100.0, m_scale = 1.0, m_headBumpCubic = 0.0618, m_hdbFreq = -1.0;
            double m_inputGain = 1.0, m_dublyAmount = 1.0, m_outlyAmount = -1.0, m_iirEncFreq = 0.5, m_iirDecFreq = 0.5, m_flutDepth = 0.0, m_flutFrequency = 0.0,
                   m_headBumpDrive = 0.0, m_headBumpMix = 0.0, m_outputGain = 1.0;
            int m_spacing = 1, m_slewsing = 2;
            bool m_bad = false;
        };
    }
}
