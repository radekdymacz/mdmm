#pragma once

#include "fnaRomAlternatives.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

// The Monomachine track chain's audio stages in our own float maths (owner decision, Radek 2026-10-31: "as long as it sounds the same").
//
// What the chain is, in DSP terms (established by measuring the recovered integer chain, docs/MACHINES.md "MM chain in float (review record)"):
//   EQ        one constant-Q peaking section (an all-pass based peak/notch, the bandwidth a fixed fraction of the centre), at the base rate;
//   2x        a 4-tap half-band interpolator: the filters, the drive and the drive's smoothing poles run at twice the rate;
//   low-pass  a 2-pole all-pole resonator with unity DC gain: pole angle w = W0 2^(index / 128), pole radius exp(-0.7086 W0 2^((index - 1774 q) / 128 + 46 / 128)),
//             the resonance q tapered towards the top of the range; the AMP DIST knob below 64 is a level (0 = about -86 dB);
//   high-pass "input minus a resonant low-pass" of the same family (x 16): one zero at DC, the resonance a peak at the cutoff;
//   drive     a hard clip of the filtered signal with a DIST-dependent drive and make-up, then two one-pole low-passes at about 1.55 x the low-pass cutoff;
//   decimator a 6-tap symmetric half-band FIR back to the base rate;
//   then two one-pole high-passes at about 1.55 x the high-pass cutoff.
// The forms here are standard ones written for this product: TPT state-variable filters whose poles are placed where the measured chain puts them,
// one-pole filters, a direct-form all-pass, FIR taps as plain numbers. No DSP memory image, no registers, no fixed-point division. Coefficients are designed
// once per 16-frame block (only when a control word moved) and ramped linearly across the block. The integer transliteration (fnaMmFilter.h,
// fnaMmSrr.h, fnaMmDelay.h) stays in the tree as the test oracle (MmTrackChain::AudioPath::Exact); fnaMmFloatTest compares the two.
namespace fna
{
    namespace mmfloat
    {
        constexpr double pi = 3.14159265358979323846;
        constexpr double angleBase = 0.0002594417248;   // radians per sample at cutoff index 0 (at the rate the filter runs); 128 index steps = one octave
        inline double angle(const double index) { return angleBase * std::exp2(index / 128.0); }
        // One-pole smoothing coefficient of a cutoff angle w: c = 1 - exp(-F(1.5537 w)), F the soft-limited law of fnaRomAlternatives.h (equal to its argument
        // for small angles, bending over near Nyquist).
        inline double onePoleCoefficient(const double w) { return 1.0 - std::exp(-romAlt::detail::softLimit(1.5537414168963106 * w)); }
        inline float clampf(const float v, const float lo, const float hi) { return v < lo ? lo : (v > hi ? hi : v); }
        // Tiny tails end (WebAssembly has no flush-to-zero; review D1, 2026-11-01): a recursive state under 1e-20 (-400 dB, far under the 24-bit word) becomes
        // exact zero once a block, before its geometric decay reaches the subnormal range, where x86 runs 10-100x slower and a decay near 1 sticks forever.
        constexpr float tinyState = 1.0e-20f;
        inline void flushTiny(float& v) { if(v < tinyState && v > -tinyState) v = 0.0f; }
        inline bool subnormal(const float v) { return v != 0.0f && v < 1.17549435e-38f && v > -1.17549435e-38f; }

        // A TPT state-variable filter (Zavalishin / Simper form), run as its 2 x 2 state update (the same states, both updated at once: half the
        // dependency chain of the textbook order). The coefficient set is ramped linearly over a block.
        struct Svf
        {
            // state update [ic1 ic2]' = M [ic1 ic2] + B x; output y = d x + e1 ic1 + e2 ic2 (from the states before the update)
            struct Set { float m11 = 1.0f, m12 = 0.0f, m21 = 0.0f, m22 = 1.0f, b1 = 0.0f, b2 = 0.0f, d = 0.0f, e1 = 0.0f, e2 = 0.0f; };
            float ic1 = 0.0f, ic2 = 0.0f;
            // Places the poles at radius R and angle w (per sample) and sets the output mix. The all-pole low-pass with DC gain G is
            // G (low + 2 g band + g^2 high); "input minus that" is (1 - G g^2) high + (k - 2 g G) band + (1 - G) low.
            static Set design(const double R, const double w, const bool inputMinusLowPass, const double gain, const double G = 1.0)
            {
                const double m = 2.0 * R * std::cos(w) / (1.0 + R * R);
                const double g2 = std::max(1.0e-14, (1.0 - m) / (1.0 + m));
                const double g = std::sqrt(g2);
                const double r2 = R * R;
                const double t = (1.0 + g2) * (1.0 - r2) / (1.0 + r2);
                const double k = t / g;
                Set s;
                const double a1 = 1.0 / (1.0 + g * (g + k)), a2 = g * a1, a3 = g * a2;
                double low, band, high;
                if(inputMinusLowPass) { low = gain * (1.0 - G); band = gain * (k - 2.0 * g * G); high = gain * (1.0 - G * g2); }
                else { low = gain * G; band = gain * 2.0 * g * G; high = gain * G * g2; }
                // high = x - k band - low; band v1 = a1 ic1 + a2 (x - ic2), low v2 = ic2 + a2 ic1 + a3 (x - ic2); ic' = 2 v - ic
                const double cX = high, cBand = band - high * k, cLow = low - high;
                s.m11 = float(2.0 * a1 - 1.0); s.m12 = float(-2.0 * a2); s.b1 = float(2.0 * a2);
                s.m21 = float(2.0 * a2); s.m22 = float(1.0 - 2.0 * a3); s.b2 = float(2.0 * a3);
                s.d = float(cX + cBand * a2 + cLow * a3); s.e1 = float(cBand * a1 + cLow * a2); s.e2 = float(cLow * (1.0 - a3) - cBand * a2);
                return s;
            }
            float tick(const float x, const Set& s)
            {
                const float y = s.d * x + (s.e1 * ic1 + s.e2 * ic2);
                const float n1 = (s.m11 * ic1 + s.m12 * ic2) + s.b1 * x;
                const float n2 = (s.m21 * ic1 + s.m22 * ic2) + s.b2 * x;
                ic1 = n1; ic2 = n2;
                return y;
            }
            // The resonator's states are bounded as the original's are (its words saturate); without this a high resonance would run away.
            void bound(const float limit) { ic1 = clampf(ic1, -limit, limit); ic2 = clampf(ic2, -limit, limit); }
        };
        inline Svf::Set lerp(const Svf::Set& a, const Svf::Set& b, const float t)
        {
            Svf::Set s;
            s.m11 = a.m11 + (b.m11 - a.m11) * t; s.m12 = a.m12 + (b.m12 - a.m12) * t; s.m21 = a.m21 + (b.m21 - a.m21) * t; s.m22 = a.m22 + (b.m22 - a.m22) * t;
            s.b1 = a.b1 + (b.b1 - a.b1) * t; s.b2 = a.b2 + (b.b2 - a.b2) * t;
            s.d = a.d + (b.d - a.d) * t; s.e1 = a.e1 + (b.e1 - a.e1) * t; s.e2 = a.e2 + (b.e2 - a.e2) * t;
            return s;
        }
        inline bool same(const Svf::Set& a, const Svf::Set& b)
        {
            return a.m11 == b.m11 && a.m12 == b.m12 && a.m21 == b.m21 && a.m22 == b.m22 && a.b1 == b.b1 && a.b2 == b.b2 && a.d == b.d && a.e1 == b.e1 && a.e2 == b.e2;
        }
    }

    // S4..S9: EQ, 2x filters, drive, decimation and the two output high-passes, one 16-frame block at a time.
    class MmFloatFilter
    {
    public:
        static constexpr int blockFrames = 16;
        struct Controls
        {
            int32_t eqFrequency = 64 << 16, eqGain = 64 << 16;   // EFX EQF, EQG (knob << 16)
            int32_t lowPassResonance = 0, highPassResonance = 0;  // FLT LPQ, HPQ (knob << 16)
            int32_t distortion = 64 << 16;                       // AMP DIST (knob << 16)
            int32_t machineScale = 0x200000;                     // the machine's output scale (24-bit word): sets where the drive clips
            int32_t lowPassIndex = 0x700, highPassIndex = 0;     // cutoff indices from the cutoff law (MmCutoff)
            bool mono = false;                                   // one channel computed, copied to the other
        };

        // The one level constant, measured against the integer chain (fnaMmFloatTest pins it): output words per input word with every stage neutral (the
        // sign included: the original inverts). The drive clips at the same internal level, so its clip point in these units is the same number.
        static constexpr float outputLevel = -0.0533638f, driveLevel = 0.0533638f;

        void reset() { *this = MmFloatFilter{}; }

        // in: 32 words (L, R interleaved). out: 16 samples per channel in word units / 2^23 (the scale the gain stage multiplies).
        void process(const Controls& c, const int32_t* in, float* outLeft, float* outRight)
        {
            design(c);
            if(c.mono) runChannels<1>(in, outLeft, outRight);
            else runChannels<2>(in, outLeft, outRight);
            if(c.mono)
            {
                for(int k = 0; k < blockFrames; ++k) outRight[k] = outLeft[k];
                m_channel[1] = m_channel[0];
            }
            m_eqPrev = m_eq; m_lowPrev = m_low; m_highPrev = m_high; m_lowMid = m_low; m_highMid = m_high; m_dropPrev = m_drop; m_drivePrev = m_drive;
            m_hpCoefficientPrev = m_hpCoefficient; m_hpGainPrev = m_hpGain;
            m_first = false;
        }

    private:
        struct EqSet { float beta = 0.0f, b1 = 0.0f, dry = 1.0f, wet = 0.0f; };
        struct DriveSet { float pre = 1.0f, post = 1.0f; };
        struct Channel
        {
            float ax1 = 0, ax2 = 0, ay1 = 0, ay2 = 0;      // EQ all-pass
            float h0 = 0, h1 = 0, h2 = 0;                  // interpolator history (three previous base-rate samples)
            mmfloat::Svf low, high;
            float p1 = 0, p2 = 0;                          // the drive's two smoothing poles
            std::array<float, 5> tail{};                   // the decimator's history (the last five double-rate samples)
            float hpIn1 = 0, hpOut1 = 0, hpIn2 = 0, hpOut2 = 0;   // the two output high-passes
            float align0 = 0, align1 = 0;                  // two samples of delay: the output lines up with the original's frame for frame
        };

        void design(const Controls& c)
        {
            using namespace mmfloat;
            if(m_first || c.eqFrequency != m_last.eqFrequency || c.eqGain != m_last.eqGain)
            {
                // Peaking section: centre W = W0 2^((r + 527) / 128) at the base rate, bandwidth B = W0 2^((r + 402.93) / 128) (constant Q), gain A = 2^(0.078125 (G - 63))
                // (about +-30 dB). Cut: beta = (A - T) / (A + T), H = (1 + A) / 2 + (1 - A) / 2 AP. Boost: beta = (1 - T) / (1 + T), H = A + (1 - A) AP.
                const int r = int(std::floor(double(c.eqFrequency >> 16) * 1199.0 / 128.0));
                const double W = angle(double(r) + 527.0), T = std::tan(angle(double(r) + 402.932383438697657) / 2.0);
                const double A = std::exp2(0.078125 * (double(c.eqGain >> 16) - 63.0));
                const double V = std::min(A, 1.0);
                const double beta = (V - T) / (V + T);
                m_eq.beta = float(beta);
                m_eq.b1 = float(-std::cos(W) * (1.0 + beta));
                if(A < 1.0) { m_eq.dry = float(0.5 * (1.0 + A)); m_eq.wet = float(0.5 * (1.0 - A)); }
                else { m_eq.dry = float(A); m_eq.wet = float(1.0 - A); }
            }
            if(m_first || c.lowPassIndex != m_last.lowPassIndex || c.lowPassResonance != m_last.lowPassResonance || c.distortion != m_last.distortion)
            {
                double R, w, G; resonator(double(c.lowPassIndex), double(c.lowPassResonance), 22938.0, R, w, G);
                // DIST below 64 is a level: 2^(0.03885 (4 DIST - 255) / ln 2), the range of the original's gain curve (DIST 64..127 = 1).
                const int knob = std::max(0, c.distortion >> 16);
                const double level = std::exp(0.03884852775925064 * double(std::min(255, 4 * knob) - 255));
                m_low = Svf::design(R, w, false, level, G);
                // a moving cutoff glides through the design at the mean of the last and the new index (as the original's coefficient ramp)
                double Rm, wm, Gm; resonator(0.5 * double(m_last.lowPassIndex + c.lowPassIndex), 0.5 * (double(m_last.lowPassResonance) + double(c.lowPassResonance)), 22938.0, Rm, wm, Gm);
                m_lowMid = m_first ? m_low : Svf::design(Rm, wm, false, level, Gm);
                const int dropIndex = std::clamp(c.lowPassIndex, 0, 0x6a3);
                m_drop = float(onePoleCoefficient(angle(double(dropIndex))));
            }
            if(m_first || c.highPassIndex != m_last.highPassIndex || c.highPassResonance != m_last.highPassResonance)
            {
                double R, w, G; resonator(double(c.highPassIndex), double(c.highPassResonance), 9830.0, R, w, G);
                m_high = Svf::design(R, w, true, 16.0, G);   // the high-pass stage's gain of 16 folded in
                double Rm, wm, Gm; resonator(0.5 * double(m_last.highPassIndex + c.highPassIndex), 0.5 * (double(m_last.highPassResonance) + double(c.highPassResonance)), 9830.0, Rm, wm, Gm);
                m_highMid = m_first ? m_high : Svf::design(Rm, wm, true, 16.0, Gm);
                const int index = std::clamp(c.highPassIndex, 0, 0x63f);
                const double ch = onePoleCoefficient(angle(double(index) + 128.0));   // at the base rate: one octave above the double-rate angle
                m_hpCoefficient = float(ch); m_hpGain = float(1.0 - ch / 2.0);
            }
            if(m_first || c.distortion != m_last.distortion || c.machineScale != m_last.machineScale)
            {
                // Drive d = max(0, 2 DIST / 128 - 1); the clip's input gain 32 (0.01621 + 0.98378 d^2) / scale, the make-up shaper(d) x scale; their product (the
                // small-signal gain) does not depend on the machine scale, the clip point does.
                const double d = std::max(0.0, 2.0 * double(c.distortion) / 8388608.0 - 1.0);
                const double scale = std::max(1.0, double(c.machineScale)) / 8388608.0;
                const double j = std::floor(std::min(255.0, d * 256.0)), x2 = j * j / 1079.9063375450935;
                const double shaper = j < 33.0 ? 1.0 / (1.0 + x2) : std::max(1.0 / std::sqrt(2.0 + 2.0 * x2), 0.35355339059327373);
                const double pre = 512.0 * std::min(1.0, 0.0625 / scale) * (0.016211 + 0.98378 * d * d);   // the original's 1/16 / scale saturates at 1 for tiny scales
                m_drive.pre = float(pre * double(driveLevel));
                m_drive.post = float(shaper * scale / double(driveLevel));
            }
            m_last = c;
            if(m_first)
            {
                // A cold chain (a machine change) fades in over its first block, as the original's does: its stored coefficient sets start at zero, so the
                // low-pass output, the high-pass's subtraction, the drive's smoothing poles and the output high-passes ramp up from nothing.
                m_eqPrev = m_eq; m_drivePrev = m_drive;
                m_lowPrev = m_low; m_lowPrev.d = m_lowPrev.e1 = m_lowPrev.e2 = 0.0f;
                m_highPrev = m_high; m_highPrev.d = 16.0f; m_highPrev.e1 = m_highPrev.e2 = 0.0f;   // the subtraction off: 16 x the input
                m_dropPrev = 0.0f;
                m_hpCoefficientPrev = 0.0f; m_hpGainPrev = 0.0f;
            }
        }

        // The pole pair of the low-pass / high-pass family at the double rate. The resonance is tapered near the top of the index range.
        // G: the family's DC normalisation as the original voices it. Its gain is normalised with the cosine of the pole angle held to 24 bits (at the lowest
        // cutoffs that cosine reads as 1 - 2^-23 while the true value is closer to 1), so at low indices the low-pass part's DC gain comes out above one:
        // the low-pass stage boosts its (sub-audio) passband a little and the high-pass stage leaks DC, inverted (at index 0 about -22 against 16 in the
        // passband). Audible only through the drive that follows (a DC offset changes how it clips), so it is kept.
        static void resonator(const double indexWord, const double resonanceWord, const double topTaper, double& R, double& w, double& G)
        {
            const double raw = indexWord;
            const double over1 = std::max(0.0, raw - 1471.0), over2 = std::max(0.0, over1 - 128.0);
            const double index = std::clamp(raw, 0.0, 1599.0);
            const double taper = std::max(-1.0, -(1050.0 * index + 13108.0 * over1 + 2.0 * topTaper * over2) / 8388608.0);
            const double q = std::max(0.0, double(resonanceWord) / 8388608.0 * (1.0 + taper));
            w = mmfloat::angle(index);
            R = std::min(std::exp(-0.7086385 * mmfloat::angle(index - 1774.0 * q + 46.0)), 1.0 - 92.0 / 8388608.0);
            const double c = std::cos(w), heldCos = std::min(std::floor(c * 8388608.0 + 0.5), 8388607.0) / 8388608.0;
            const double heldR = std::floor(R * 8388608.0 + 0.5) / 8388608.0;
            const double ideal = 1.0 - 2.0 * R * c + R * R, voiced = 1.0 - 2.0 * heldR * heldCos + heldR * heldR;
            G = ideal > 0.0 ? voiced / ideal : 1.0;
        }

        // The channels run in lockstep (two independent chains per step for a stereo machine).
        template<int C> void runChannels(const int32_t* in, float* outLeft, float* outRight)
        {
            using namespace mmfloat;
            Channel s[C];
            for(int ch = 0; ch < C; ++ch) s[ch] = m_channel[size_t(ch)];   // local copies: the states stay in registers
            constexpr float i0 = -710467.0f / 8388608.0f, i1 = 4869616.0f / 8388608.0f;   // interpolator taps (outer, inner)
            constexpr float d1 = -568713.0f / 8388608.0f, d2 = 977800.0f / 8388608.0f, d3 = 3785217.0f / 8388608.0f;   // decimator taps (outer, middle, inner)
            const bool rampLow = !same(m_lowPrev, m_low), rampHigh = !same(m_highPrev, m_high);
            const bool rampEq = m_eqPrev.beta != m_eq.beta || m_eqPrev.b1 != m_eq.b1 || m_eqPrev.dry != m_eq.dry;
            const bool rampDrive = m_drivePrev.pre != m_drive.pre || m_drivePrev.post != m_drive.post || m_dropPrev != m_drop;
            float pre = m_drive.pre, post = m_drive.post, c = m_drop;
            float stream[C][2 * blockFrames + 5];
            for(int ch = 0; ch < C; ++ch) for(int i = 0; i < 5; ++i) stream[ch][i] = s[ch].tail[size_t(i)];
            constexpr float step = 1.0f / float(2 * blockFrames);
            Svf::Set lowSet = m_low, highSet = m_high;
            for(int n = 0; n < blockFrames; ++n)
            {
                // EQ (base rate)
                EqSet e = m_eq;
                if(rampEq)
                {
                    const float t = float(n + 1) * (1.0f / float(blockFrames));
                    e.beta = m_eqPrev.beta + (m_eq.beta - m_eqPrev.beta) * t; e.b1 = m_eqPrev.b1 + (m_eq.b1 - m_eqPrev.b1) * t;
                    e.dry = m_eqPrev.dry + (m_eq.dry - m_eqPrev.dry) * t; e.wet = m_eqPrev.wet + (m_eq.wet - m_eqPrev.wet) * t;
                }
                float pair[C][2];
                for(int ch = 0; ch < C; ++ch)
                {
                    Channel& q = s[ch];
                    // the original's EQ works at 1/136 of full scale, so input words under 136 (-96 dBFS) do not reach its output: the same floor here (a
                    // voice's long tail ends there instead of ringing at -100 dB, and the track comes to rest)
                    const int32_t word = in[2 * n + ch];
                    const float x = (word < 136 && word > -136) ? 0.0f : float(word) * (1.0f / 8388608.0f);
                    const float ap = e.beta * x + e.b1 * q.ax1 + q.ax2 - e.b1 * q.ay1 - e.beta * q.ay2;
                    q.ax2 = q.ax1; q.ax1 = x; q.ay2 = q.ay1; q.ay1 = ap;
                    const float eq = e.dry * x + e.wet * ap;
                    // 2x: the original sample (two behind) and the midpoint between it and the next
                    pair[ch][0] = q.h1;
                    pair[ch][1] = i0 * (q.h0 + eq) + i1 * (q.h1 + q.h2);
                    q.h0 = q.h1; q.h1 = q.h2; q.h2 = eq;
                }
                for(int half = 0; half < 2; ++half)
                {
                    const int m = 2 * n + half;
                    const float t = float(m + 1) * step;
                    if(rampLow) lowSet = t < 0.5f ? lerp(m_lowPrev, m_lowMid, 2.0f * t) : lerp(m_lowMid, m_low, 2.0f * t - 1.0f);
                    if(rampHigh) highSet = t < 0.5f ? lerp(m_highPrev, m_highMid, 2.0f * t) : lerp(m_highMid, m_high, 2.0f * t - 1.0f);
                    const float coldIn = m_first ? t * t * t : 1.0f;   // a cold chain: the resonator's input gain and rotation both grow from zero over the block
                    if(rampDrive)
                    {
                        pre = m_drivePrev.pre + (m_drive.pre - m_drivePrev.pre) * t;
                        post = m_drivePrev.post + (m_drive.post - m_drivePrev.post) * t;
                        c = m_dropPrev + (m_drop - m_dropPrev) * t;
                    }
                    for(int ch = 0; ch < C; ++ch)
                    {
                        Channel& q = s[ch];
                        const float lo = q.low.tick(coldIn * pair[ch][half], lowSet);
                        const float hi = q.high.tick(lo, highSet);
                        const float driven = clampf(pre * hi, -1.0f, 1.0f) * post;
                        const float o2 = q.p2;
                        q.p2 += c * (q.p1 - q.p2);
                        q.p1 += c * (driven - q.p1);
                        stream[ch][5 + m] = o2;
                    }
                }
            }
            const float cStep = (m_hpCoefficient - m_hpCoefficientPrev) * (1.0f / float(blockFrames)), gStep = (m_hpGain - m_hpGainPrev) * (1.0f / float(blockFrames));
            for(int ch = 0; ch < C; ++ch)
            {
                Channel& q = s[ch];
                q.low.bound(lowBound); q.high.bound(highBound);

                for(int i = 0; i < 5; ++i) q.tail[size_t(i)] = stream[ch][2 * blockFrames + i];
                float* const out = ch == 0 ? outLeft : outRight;
                for(int n = 0; n < blockFrames; ++n)
                {
                    const float cc = m_hpCoefficientPrev + float(n + 1) * cStep, g = m_hpGainPrev + float(n + 1) * gStep;
                    const float* p = stream[ch] + 2 * n;   // the six double-rate samples ending at index 2n (stream offset 5)
                    const float decimated = d1 * (p[0] + p[5]) + d2 * (p[1] + p[4]) + d3 * (p[2] + p[3]);
                    const float a = q.hpOut1 = (1.0f - cc) * q.hpOut1 + g * (decimated - q.hpIn1);
                    q.hpIn1 = decimated;
                    const float b = (1.0f - cc) * q.hpOut2 + g * (a - q.hpIn2);
                    q.hpIn2 = a;
                    q.hpOut2 = b;
                    out[n] = q.align0;
                    q.align0 = q.align1;
                    q.align1 = b * outputLevel;
                }
                for(float* v : {&q.ax1, &q.ax2, &q.ay1, &q.ay2, &q.h0, &q.h1, &q.h2, &q.low.ic1, &q.low.ic2, &q.high.ic1, &q.high.ic2, &q.p1, &q.p2,
                                &q.tail[0], &q.tail[1], &q.tail[2], &q.tail[3], &q.tail[4], &q.hpIn1, &q.hpOut1, &q.hpIn2, &q.hpOut2, &q.align0, &q.align1})
                    flushTiny(*v);
                m_channel[size_t(ch)] = q;
            }
        }

    public:
        // Test access (review D1): how many recursive states hold a subnormal float (0 after every block: flushTiny).
        [[nodiscard]] size_t subnormalStates() const
        {
            size_t n = 0;
            for(const Channel& q : m_channel)
                for(const float v : {q.ax1, q.ax2, q.ay1, q.ay2, q.h0, q.h1, q.h2, q.low.ic1, q.low.ic2, q.high.ic1, q.high.ic2, q.p1, q.p2,
                                     q.tail[0], q.tail[1], q.tail[2], q.tail[3], q.tail[4], q.hpIn1, q.hpOut1, q.hpIn2, q.hpOut2, q.align0, q.align1})
                    n += mmfloat::subnormal(v);
            return n;
        }
    private:
        static constexpr float lowBound = 1.0e6f, highBound = 1.0e6f;
        Controls m_last;
        bool m_first = true;
        EqSet m_eq, m_eqPrev;
        mmfloat::Svf::Set m_low, m_lowPrev, m_lowMid, m_high, m_highPrev, m_highMid;
        DriveSet m_drive, m_drivePrev;
        float m_drop = 1.0f, m_dropPrev = 1.0f;
        float m_hpCoefficient = 0.0f, m_hpGain = 1.0f, m_hpCoefficientPrev = 0.0f, m_hpGainPrev = 1.0f;
        std::array<Channel, 2> m_channel{};
    };

    // S12: the sample-rate reduction. The 17 gained samples per channel (the first is the previous block's last) are sampled at a reduced rate
    // (one sample every `ratio` frames, ratio = 1 + 0.1171875 x SRR, read by linear interpolation) and that stream is read back at the full rate, again by
    // linear interpolation, (1 + ratio) frames late. At SRR 0 it is a one-frame delay.
    struct MmFloatSrr
    {
        double phase = 0.0;                         // position of the next reduced sample, in input frames from this block's first gained sample
        float held1[2] = {0, 0}, held2[2] = {0, 0}; // the last two reduced samples per channel

        static int knob(const int32_t word)
        {
            int64_t scaled = int64_t(word) * 256 + 0x800000;   // round(word / 65536), a tie to even
            if((scaled & 0xffffff) == 0) scaled &= ~int64_t(0x1000000);
            return std::clamp(int(scaled >> 24), 0, 127);
        }
        void process(const int32_t srrWord, const float* const in[2], float* const out[2], const int channels)
        {
            const int index = knob(srrWord);
            const double ratio = 1.0 + 0.1171875 * double(index);
            if(index == 0) phase *= 0.5;
            if(index == 0 && phase < 1.0e-9)
            {
                // SRR 0, settled: a one-frame delay
                phase = 0.0;
                for(int ch = 0; ch < channels; ++ch)
                {
                    out[ch][0] = held2[ch];
                    for(int k = 1; k < 16; ++k) out[ch][k] = in[ch][k - 1];
                    held1[ch] = in[ch][14]; held2[ch] = in[ch][15];
                }
                return;
            }
            const int n = std::clamp(int(std::ceil((16.0 - phase) / ratio - 1.0e-12)), 1, 16);   // reduced samples that fall in this block
            for(int ch = 0; ch < channels; ++ch)
            {
                float stream[19];
                stream[0] = held1[ch]; stream[1] = held2[ch];
                const float* x = in[ch];
                for(int j = 0; j < n; ++j)
                {
                    const double t = phase + double(j) * ratio;
                    const int i = std::min(15, int(t));
                    const float f = float(t - double(i));
                    stream[2 + j] = x[i] + f * (x[i + 1] - x[i]);
                }
                stream[2 + n] = stream[1 + n];
                for(int k = 0; k < 16; ++k)
                {
                    const double u = (double(k) - ratio - phase) / ratio + 2.0;
                    if(u < 0.0)
                    {
                        // only right after the SRR knob came down (the carried position lies beyond the new ratio): read the input itself there (the
                        // original reads stale scratch for these few frames; either way the change of rate is a short discontinuity)
                        const double t = std::max(0.0, double(k) - ratio);
                        const int j = std::min(15, int(t));
                        out[ch][k] = x[j] + float(t - double(j)) * (x[j + 1] - x[j]);
                        continue;
                    }
                    const int i = std::min(int(u), n);
                    const float f = float(u - double(i));
                    out[ch][k] = stream[i] + f * (stream[i + 1] - stream[i]);
                }
                held1[ch] = stream[n]; held2[ch] = stream[n + 1];
            }
            // the next block starts at the first reduced sample past this block; the carried position keeps half of its fractional part (as the original)
            const double next = phase + double(n) * ratio - 16.0, whole = std::floor(next);
            phase = std::min(ratio, whole + 0.5 * (next - whole));
        }
    };

    // S13: the track delay and the output gain. Two lines of 16,384 samples (one per side) written at a rate that drops below one sample per frame when the
    // tempo-synced time is longer than the line (a long delay gets darker and grainier, as the original), read by linear interpolation; the delay time glides
    // at most 4 samples per block (the pitch bend of a time change); in the wet path a one-pole high-pass (DBAS) and low-pass (DBAS + DWID); the send is
    // smoothed by a one-pole low-pass that follows the line rate; feedback DFB (cut while the amplifier is killed); DSND above the centre crosses the sides
    // over. The output is (dry + wet) x track level^2 x multi level^2, ramped over the block. Control laws (time units, tempo divisors, the filter curves)
    // are the track's table set (MmRomSet::delay), read once per block.
    struct MmFloatDelay
    {
        static constexpr int lineFrames = 16384;
        struct Words
        {
            int32_t time = 0, send = 0x400000, feedback = 0, base = 0, width = 0, holdUnit = 0, tempo = 0, level = 0x7fffff, multiLevel = 0x7fffff;
            bool killed = false;
        };
        double rateTarget = 1.0, rate = 1.0, time = 0.0, writePosition = 0.0;
        float gainPrevious = 0.0f;
        float sendState[2] = {0, 0}, highIn[2] = {0, 0}, highState[2] = {0, 0}, lowState[2] = {0, 0}, lastWritten[2] = {0, 0};
        uint32_t quietFrames = 1u << 30;   // frames since the lines last received anything (a neutral send with quiet lines skips them)

        void resetState(int32_t* lines)
        {
            *this = MmFloatDelay{};
            if(lines != nullptr) std::fill_n(lines, 2 * lineFrames, 0);
        }
        // The time law: the target time in line samples and the rate target (1, or below 1 when the time does not fit the line).
        static void target(const Words& w, const int32_t* curves, double& timeTarget, double& rateTarget)
        {
            const int index = std::clamp(int((int64_t(w.time) + 0x8000) >> 16), 0, 127);
            const int64_t timeUnit = curves[258 + index], tempoDivisor = curves[386 + index];
            const int64_t unit = std::clamp<int64_t>((2 * int64_t(w.holdUnit) * 0x791fd0 * 32) >> 24, -0x800000, 0x7fffff);
            const int64_t a = 2 * timeUnit * unit;
            if(a < int64_t(0x4000) * 16777216) { timeTarget = double(a) / 16777216.0; rateTarget = 1.0; return; }
            const int64_t b0 = 2 * int64_t(w.tempo) * tempoDivisor;
            const int64_t hi = int32_t((((b0 >> 24) & 0xffffff) ^ 0x800000) - 0x800000), lo = b0 & 0xffffff;
            const int64_t b = ((2 * 0x21d10 * lo) >> 24) + 2 * 0x21d10 * hi;
            timeTarget = double(0x3ff0);
            rateTarget = double(b) / 16777216.0;
        }
        // A voice that starts from silence: the time and rate at their targets (the original's boot state), not gliding up from zero.
        void settle(const Words& w, const int32_t* curves) { target(w, curves, time, rateTarget); rate = rateTarget; }

        static float load(const int32_t* line, const int i) { float v; std::memcpy(&v, line + (i & (lineFrames - 1)), sizeof v); return v; }
        static void store(int32_t* line, const int i, const float v) { std::memcpy(line + (i & (lineFrames - 1)), &v, sizeof v); }
        static float read(const int32_t* line, const double position)
        {
            const double p = position - std::floor(position / double(lineFrames)) * double(lineFrames);
            const int i = int(p);
            const float f = float(p - double(i));
            const float a = load(line, i), b = load(line, i + 1);
            return a + f * (b - a);
        }

        // dry: 16 frames per channel; out: 16 frames per channel (clamped to full scale); mono: (left + right) / 2. lines: 2 x lineFrames words (float bits) or nullptr.
        void step(const Words& w, const int32_t* curves, const float* dryLeft, const float* dryRight, int32_t* lines, float* outLeft, float* outRight, float* mono)
        {
            constexpr float word = 1.0f / 8388608.0f;
            double timeTarget = 0.0, newRateTarget = 1.0;
            target(w, curves, timeTarget, newRateTarget);
            rateTarget = newRateTarget;
            double next = time, factor = 1.0;
            if(next != timeTarget)
            {
                if(next > timeTarget) { next += std::max(timeTarget - next, -4.0); factor = 1.25; }
                else { next += std::min(timeTarget - next, 4.0); factor = 0.75; }
            }
            const bool glide = rate * 1024.0 >= 1023.0;
            if(time >= double(0x3ff0)) rate = (838861.0 / 8388608.0) * rateTarget + (7549747.0 / 8388608.0) * rate;
            if(glide) time = next; else factor = 1.0;
            const double start = writePosition;
            writePosition += 16.0 * rate;
            writePosition -= std::floor(writePosition / double(lineFrames)) * double(lineFrames);

            const bool neutral = w.send == 0x400000;
            const bool active = lines != nullptr && (!neutral || quietFrames < uint32_t(16 * lineFrames));   // longer than the longest time between two repeats (DTIM 127 at 30 BPM)
            float wetA[16], wetB[16];
            if(active)
            {
                int32_t* const lineA = lines;
                int32_t* const lineB = lines + lineFrames;
                const bool cross = !(w.send < 0x400000);
                const double readStart = start - std::floor(time), step = rate * factor;
                const float cHigh = float(curves[std::clamp(w.base >> 16, 0, 127)]) * word, dHigh = 1.0f - cHigh * 0.5f;
                const int32_t sum = int32_t(std::clamp<int64_t>(int64_t(w.width) + int64_t(w.base), -0x800000, 0x7fffff));
                const float cLow = float(curves[std::clamp(sum >> 16, 0, 127)]) * word;
                const float cSend = float(curves[std::clamp(int((int64_t(rate * 16777216.0) >> 17) & 0xffffff) + 0x81, 0, 513)]) * word;
                const float law = std::min(1.0f, 2.0f * std::fabs(float(w.send) * word - 0.5f));
                const float sendGain = law * law;
                const float feedback = w.killed ? 0.0f : 2.0f * float(w.feedback) * word;
                float inputA[16], inputB[16];
                float energy = 0.0f;
                for(int k = 0; k < 16; ++k)
                {
                    const double r = readStart + double(k) * step;
                    // the read points of the original (its two line buffers sit one word apart in the scratch, and line A is laid one word later): line A is read one
                    // sample earlier by the left chain and one later by the right, line B on time
                    const float chainA = cross ? read(lineA, r + 1.0) : read(lineB, r), chainB = cross ? read(lineB, r) : read(lineA, r - 1.0);
                    // high-pass, then low-pass (each output one frame late, as the original)
                    const float hA = highState[0], hB = highState[1];
                    highState[0] = (1.0f - cHigh) * highState[0] + dHigh * (chainA - highIn[0]); highIn[0] = chainA;
                    highState[1] = (1.0f - cHigh) * highState[1] + dHigh * (chainB - highIn[1]); highIn[1] = chainB;
                    wetA[k] = lowState[0]; wetB[k] = lowState[1];
                    lowState[0] += cLow * (hA - lowState[0]);
                    lowState[1] += cLow * (hB - lowState[1]);
                    // the send low-pass (A follows the right side, B the left) and the new line input
                    const float sA = sendState[0], sB = sendState[1];
                    sendState[0] += cSend * (dryRight[k] - sendState[0]);
                    sendState[1] += cSend * (dryLeft[k] - sendState[1]);
                    // the line holds 24-bit words in the original: what falls under one word is gone (a feedback tail ends instead of ringing on in float)
                    const float inA = feedback * wetA[k] + sA * sendGain, inB = feedback * wetB[k] + sB * sendGain;
                    inputA[k] = std::fabs(inA) < 0.5f * word ? 0.0f : mmfloat::clampf(inA, -1.0f, 1.0f);
                    inputB[k] = std::fabs(inB) < 0.5f * word ? 0.0f : mmfloat::clampf(inB, -1.0f, 1.0f);
                    energy += inputA[k] * inputA[k] + inputB[k] * inputB[k] + wetA[k] * wetA[k] + wetB[k] * wetB[k];
                }
                quietFrames = energy > 1.0e-16f ? 0u : quietFrames + 16u;
                // the write: line sample floor(start) + j holds the input at frame (j + 1 - frac(start)) / rate - 1 (line A takes the left side's input)
                const double base = std::floor(start), phi = start - base, inverse = 1.0 / std::max(rate, 1.0e-6);
                const int first = int(base);
                for(int j = 0; j < 16; ++j)
                {
                    const double u = (double(j) + 1.0 - phi) * inverse - 1.0;
                    if(u > 15.0) break;
                    const int i = int(std::floor(u));
                    const float f = float(u - double(i));
                    const float a0 = i < 0 ? lastWritten[1] : inputB[i], a1 = inputB[std::min(15, i + 1)];
                    const float b0 = i < 0 ? lastWritten[0] : inputA[i], b1 = inputA[std::min(15, i + 1)];
                    store(lineA, first + j, a0 + f * (a1 - a0));
                    store(lineB, first + j, b0 + f * (b1 - b0));
                }
                lastWritten[0] = inputA[15]; lastWritten[1] = inputB[15];
                for(float* v : {&sendState[0], &sendState[1], &highIn[0], &highIn[1], &highState[0], &highState[1], &lowState[0], &lowState[1]}) mmfloat::flushTiny(*v);   // D1
            }
            else
            {
                std::fill_n(wetA, 16, 0.0f); std::fill_n(wetB, 16, 0.0f);
                if(quietFrames < (1u << 30)) quietFrames += 16u;
            }
            const float levelSquared = float(w.level) * word * float(w.level) * word;
            const float multiSquared = float(w.multiLevel) * word * float(w.multiLevel) * word;
            const float gain = levelSquared * multiSquared, previous = gainPrevious;
            gainPrevious = gain;
            const float delta = (gain - previous) * (1.0f / 16.0f);
            for(int k = 0; k < 16; ++k)
            {
                const float ramp = previous + float(k) * delta;
                const float l = ramp * (dryLeft[k] + wetB[k]), r = ramp * (dryRight[k] + wetA[k]);
                outLeft[k] = mmfloat::clampf(l, -1.0f, 1.0f);
                outRight[k] = mmfloat::clampf(r, -1.0f, 1.0f);
                mono[k] = mmfloat::clampf(0.5f * (l + r), -1.0f, 1.0f);
            }
        }
    };
}
