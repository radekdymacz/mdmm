#pragma once

#include "fnaFilterTransitionCandidate.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

// The Machinedrum track chain's audio stages in our own float maths (owner decision, Radek 2026-11-01: every machine in our own high-performance
// float C++, "sounds the same" is the bar; the recovered integer code stays as the test oracle, MdTrackBlockCandidate::AudioPath::Exact).
//
// What the chain is, in DSP terms (read from the recovered recurrences, docs/MACHINES.md "MD track chain in float (review record)"):
//   AM        a gain y = x ((1 - d) + d w[phase]) with w the shared generated sine (GeneratedMdWave), d = AMD / 128, the phase stepping AMF / 8 a sample;
//   EQ        one direct-form-I biquad, y = (1 + 2 a1) y1 + a0 y2 + a2 x2 + a3 x1 + a4 x (the recovered coefficient words / 2^23);
//   filter    a band filter: the upper edge (base + width) is a 4-pole low-pass, two equal all-pole 2-pole sections y = (1 + a1) y1 + a2 y2 + af x, the
//             second fed two samples late; two samples after it the lower edge (base) is a 4-pole high-pass, two equal biquads with the numerator
//             af (1 - 2 z^-1 + z^-2); the coefficients glide over a block on the recovered quadratic transition (FilterTransitionCandidate, integer
//             control maths, one transition a track instead of one a channel);
//   SRR       the recovered sample-and-hold counter (exact integer phase);
//   drive     d = clip(x g) (the 56-bit product wraps at 256 x full scale, kept), then a leaky differentiator / DC blocker y = (1 - L) y1 + G (d - d1).
// Every recursive stage runs a linear pass first (the recursion as one multiply-add on the critical path, no store limit) and keeps it when nothing in
// the block reached full scale; otherwise the block runs again from the same state with the original's saturating stores (the accumulator runs on,
// the stored words feed back, the next block starts from the stored word). Same result where nothing clips, the original's overload where something
// does. Recurrences run in double (the direct forms at low cutoffs need it; WebAssembly and the M-series do f64 at the f32 rate for this serial work),
// buffers in float; left and right are two lanes of each loop. No floor rounding (the original's -0.5 LSB bias is gone), no libm in the loops.
namespace fna
{
    namespace mdfloat
    {
        constexpr double wordInv = 1.0 / 8388608.0;
        constexpr double hi = 8388607.0 / 8388608.0;
        inline double sat(const double v) { return v < -1.0 ? -1.0 : (v > hi ? hi : v); }
        inline void flush(double& v, const double tiny) { if(v < tiny && v > -tiny) v = 0.0; }
    }

    struct MdTrackChainFloat
    {
        static constexpr size_t frames = 32;
        // The chain's output level: 1.0 = the recovered internal level (a default MD hit peaks around -24 dBFS). A later phase moves the mix to plug-in levels here.
        static constexpr float kOutputLevel = 1.0f;

        // Histories only: every accumulator equals its stored (saturated) value at a block boundary, so it is not state.
        struct Eq { double y1 = 0, y2 = 0, x1 = 0, x2 = 0; };
        struct Upper { double m1 = 0, m2 = 0, o1 = 0, o2 = 0; };
        struct Lower { double m1 = 0, m2 = 0, x1 = 0, x2 = 0, o1 = 0, o2 = 0; };
        struct Drive { double out = 0, prevIn = 0, prevGain = 0; };
        struct Lane { Eq eq; Upper upper; Lower lower; Drive drive; };

        std::array<Lane, 2> lane{};
        FilterTransitionCandidate lowerTransition{true}, upperTransition{false};

        MdTrackChainFloat() { reset(); }
        void reset() { lane = {}; resetFilter(); }
        void resetEq() { for(auto& l : lane) l.eq = {}; }
        void resetFilter()
        {
            for(auto& l : lane) { l.upper = {}; l.lower = {}; }
            lowerTransition = FilterTransitionCandidate{true};
            upperTransition = FilterTransitionCandidate{false};
            lowerTransition.seed(0);
            upperTransition.seed(0);
        }
        void resetDrive() { for(auto& l : lane) l.drive = {}; }

        // True when the AM-to-filter part holds no history: with a zero input its output is zero.
        bool preSrrSilent() const
        {
            for(const auto& l : lane)
            {
                const auto& e = l.eq; const auto& u = l.upper; const auto& w = l.lower;
                if(e.y1 != 0 || e.y2 != 0 || e.x1 != 0 || e.x2 != 0 || u.m1 != 0 || u.m2 != 0 || u.o1 != 0 || u.o2 != 0 ||
                   w.m1 != 0 || w.m2 != 0 || w.x1 != 0 || w.x2 != 0 || w.o1 != 0 || w.o2 != 0) return false;
            }
            return true;
        }

        // AM: y = sat(x ((1 - d) + d w[phase])). `phase` is the caller's (the recovered AM's) phase; it is not advanced here.
        static void am(float* __restrict l, float* __restrict r, const int32_t* wave, const uint32_t phase, const uint32_t step, const int64_t depthWord)
        {
            const double d = double(depthWord) * mdfloat::wordInv, base = 1.0 - d, dw = d * mdfloat::wordInv;
            uint32_t p = phase;
            for(size_t n = 0; n < frames; ++n)
            {
                const double g = base + dw * double(wave[p]);
                l[n] = float(mdfloat::sat(double(l[n]) * g));
                r[n] = float(mdfloat::sat(double(r[n]) * g));
                p = (p + step) & 32767u;
            }
        }
        static void admit(float* __restrict l, float* __restrict r)
        {
            for(size_t n = 0; n < frames; ++n) { l[n] = float(mdfloat::sat(l[n])); r[n] = float(mdfloat::sat(r[n])); }
        }

        void eq(float* __restrict l, float* __restrict r, const std::array<int32_t, 5>& c)
        {
            const double a0 = c[0] * mdfloat::wordInv, a1 = 2.0 * c[1] * mdfloat::wordInv, a2 = c[2] * mdfloat::wordInv, a3 = c[3] * mdfloat::wordInv,
                         a4 = c[4] * mdfloat::wordInv, b1 = 1.0 + a1;
            Eq L = lane[0].eq, R = lane[1].eq;
            float ol[frames], orr[frames];
            double peak = 0;
            for(size_t n = 0; n < frames; ++n)
            {
                const double xl = l[n], xr = r[n];
                const double yl = b1 * L.y1 + (a0 * L.y2 + a2 * L.x2 + a3 * L.x1 + a4 * xl);
                const double yr = b1 * R.y1 + (a0 * R.y2 + a2 * R.x2 + a3 * R.x1 + a4 * xr);
                L.x2 = L.x1; L.x1 = xl; L.y2 = L.y1; L.y1 = yl;
                R.x2 = R.x1; R.x1 = xr; R.y2 = R.y1; R.y1 = yr;
                peak = std::max(peak, std::max(std::fabs(yl), std::fabs(yr)));
                ol[n] = float(yl); orr[n] = float(yr);
            }
            if(peak < mdfloat::hi)
            {
                lane[0].eq = L; lane[1].eq = R;
                for(size_t n = 0; n < frames; ++n) { l[n] = ol[n]; r[n] = orr[n]; }
                return;
            }
            L = lane[0].eq; R = lane[1].eq;
            double accL = L.y1, accR = R.y1;
            for(size_t n = 0; n < frames; ++n)
            {
                const double xl = l[n], xr = r[n];
                accL += a0 * L.y2 + a1 * L.y1 + a2 * L.x2 + a3 * L.x1 + a4 * xl;
                accR += a0 * R.y2 + a1 * R.y1 + a2 * R.x2 + a3 * R.x1 + a4 * xr;
                const double yl = mdfloat::sat(accL), yr = mdfloat::sat(accR);
                L.x2 = L.x1; L.x1 = xl; L.y2 = L.y1; L.y1 = yl;
                R.x2 = R.x1; R.x1 = xr; R.y2 = R.y1; R.y1 = yr;
                l[n] = float(yl); r[n] = float(yr);
            }
            lane[0].eq = L; lane[1].eq = R;
        }

        // Coefficients of one frame as doubles: a2 (feedback2), a1 (feedback1), af (forward), am (middle).
        struct Co { double a2 = 0, a1 = 0, af = 0, am = 0; };
        static Co co(const FilterTransitionCandidate::Frame& f)
        {
            return {f.coefficients[0] * mdfloat::wordInv, f.coefficients[1] * mdfloat::wordInv, f.coefficients[2] * mdfloat::wordInv, f.middle * mdfloat::wordInv};
        }

        // Upper edge: m = (1 + a1) m1 + a2 m2 + af x, o = (1 + a1) o1 + a2 o2 + af m2 (the second section reads the first two samples late).
        template<class At>
        static bool upperLinear(Upper& L, Upper& R, const float* __restrict l, const float* __restrict r, float* __restrict ol, float* __restrict orr, const At& at)
        {
            double peak = 0;
            for(size_t n = 0; n < frames; ++n)
            {
                const Co c = at(n);
                const double b1 = 1.0 + c.a1;
                const double oL = b1 * L.o1 + (c.a2 * L.o2 + c.af * L.m2), oR = b1 * R.o1 + (c.a2 * R.o2 + c.af * R.m2);
                const double mL = b1 * L.m1 + (c.a2 * L.m2 + c.af * double(l[n])), mR = b1 * R.m1 + (c.a2 * R.m2 + c.af * double(r[n]));
                L.o2 = L.o1; L.o1 = oL; L.m2 = L.m1; L.m1 = mL;
                R.o2 = R.o1; R.o1 = oR; R.m2 = R.m1; R.m1 = mR;
                peak = std::max(peak, std::max(std::max(std::fabs(oL), std::fabs(oR)), std::max(std::fabs(mL), std::fabs(mR))));
                ol[n] = float(oL); orr[n] = float(oR);
            }
            return peak < mdfloat::hi;
        }
        template<class At>
        static void upperClip(Upper& L, Upper& R, const float* __restrict l, const float* __restrict r, float* __restrict ol, float* __restrict orr, const At& at)
        {
            double amL = L.m1, aoL = L.o1, amR = R.m1, aoR = R.o1;
            for(size_t n = 0; n < frames; ++n)
            {
                const Co c = at(n);
                aoL += c.a2 * L.o2 + c.a1 * L.o1 + c.af * L.m2;
                aoR += c.a2 * R.o2 + c.a1 * R.o1 + c.af * R.m2;
                amL += c.a2 * L.m2 + c.a1 * L.m1 + c.af * double(l[n]);
                amR += c.a2 * R.m2 + c.a1 * R.m1 + c.af * double(r[n]);
                const double mL = mdfloat::sat(amL), mR = mdfloat::sat(amR), oL = mdfloat::sat(aoL), oR = mdfloat::sat(aoR);
                L.o2 = L.o1; L.o1 = oL; L.m2 = L.m1; L.m1 = mL;
                R.o2 = R.o1; R.o1 = oR; R.m2 = R.m1; R.m1 = mR;
                ol[n] = float(oL); orr[n] = float(oR);
            }
        }
        // Lower edge: m = (1 + 2 a1) m1 + a2 m2 + af (x + x2) + am x1, o = (1 + 2 a1) o1 + a2 o2 + af (m + m2) + am m1.
        template<class At>
        static bool lowerLinear(Lower& L, Lower& R, const float* __restrict l, const float* __restrict r, float* __restrict ol, float* __restrict orr, const At& at)
        {
            double peak = 0;
            for(size_t n = 0; n < frames; ++n)
            {
                const Co c = at(n);
                const double b1 = 1.0 + 2.0 * c.a1;
                const double xl = l[n], xr = r[n];
                const double mL = b1 * L.m1 + (c.a2 * L.m2 + c.af * (L.x2 + xl) + c.am * L.x1);
                const double mR = b1 * R.m1 + (c.a2 * R.m2 + c.af * (R.x2 + xr) + c.am * R.x1);
                const double oL = b1 * L.o1 + (c.a2 * L.o2 + c.af * (L.m2 + mL) + c.am * L.m1);
                const double oR = b1 * R.o1 + (c.a2 * R.o2 + c.af * (R.m2 + mR) + c.am * R.m1);
                L.x2 = L.x1; L.x1 = xl; L.o2 = L.o1; L.o1 = oL; L.m2 = L.m1; L.m1 = mL;
                R.x2 = R.x1; R.x1 = xr; R.o2 = R.o1; R.o1 = oR; R.m2 = R.m1; R.m1 = mR;
                peak = std::max(peak, std::max(std::max(std::fabs(oL), std::fabs(oR)), std::max(std::fabs(mL), std::fabs(mR))));
                ol[n] = float(oL); orr[n] = float(oR);
            }
            return peak < mdfloat::hi;
        }
        template<class At>
        static void lowerClip(Lower& L, Lower& R, const float* __restrict l, const float* __restrict r, float* __restrict ol, float* __restrict orr, const At& at)
        {
            double amL = L.m1, aoL = L.o1, amR = R.m1, aoR = R.o1;
            for(size_t n = 0; n < frames; ++n)
            {
                const Co c = at(n);
                const double f1 = 2.0 * c.a1;
                const double xl = l[n], xr = r[n];
                amL += c.a2 * L.m2 + f1 * L.m1 + c.af * L.x2 + c.am * L.x1 + c.af * xl;
                amR += c.a2 * R.m2 + f1 * R.m1 + c.af * R.x2 + c.am * R.x1 + c.af * xr;
                const double mL = mdfloat::sat(amL), mR = mdfloat::sat(amR);
                aoL += c.a2 * L.o2 + f1 * L.o1 + c.af * L.m2 + c.am * L.m1 + c.af * mL;
                aoR += c.a2 * R.o2 + f1 * R.o1 + c.af * R.m2 + c.am * R.m1 + c.af * mR;
                const double oL = mdfloat::sat(aoL), oR = mdfloat::sat(aoR);
                L.x2 = L.x1; L.x1 = xl; L.o2 = L.o1; L.o1 = oL; L.m2 = L.m1; L.m1 = mL;
                R.x2 = R.x1; R.x1 = xr; R.o2 = R.o1; R.o1 = oR; R.m2 = R.m1; R.m1 = mR;
                ol[n] = float(oL); orr[n] = float(oR);
            }
        }
        template<class At>
        void upperStage(const float* l, const float* r, float* ol, float* orr, const At& at)
        {
            Upper L = lane[0].upper, R = lane[1].upper;
            if(!upperLinear(L, R, l, r, ol, orr, at)) { L = lane[0].upper; R = lane[1].upper; upperClip(L, R, l, r, ol, orr, at); }
            lane[0].upper = L; lane[1].upper = R;
        }
        template<class At>
        void lowerStage(const float* l, const float* r, float* ol, float* orr, const At& at)
        {
            Lower L = lane[0].lower, R = lane[1].lower;
            if(!lowerLinear(L, R, l, r, ol, orr, at)) { L = lane[0].lower; R = lane[1].lower; lowerClip(L, R, l, r, ol, orr, at); }
            lane[0].lower = L; lane[1].lower = R;
        }

        // The band filter. `lowerIndex` / `upperIndex` and the wide targets are the plan's (FilterPairCandidate::Plan). False only when a transition
        // refuses (out-of-range plan), which leaves the state unchanged.
        bool filter(float* __restrict l, float* __restrict r, const uint16_t lowerIndex, const FilterTransitionCandidate::WideTriplet& lowerWide,
                    const uint16_t upperIndex, const FilterTransitionCandidate::WideTriplet& upperWide)
        {
            auto lowerT = lowerTransition, upperT = upperTransition;
            if(!lowerT.beginBlock(lowerIndex, lowerWide) || !upperT.beginBlock(upperIndex, upperWide)) return false;
            FilterTransitionCandidate::Frame lowerOne, upperOne;
            const bool lowerConstant = lowerT.nextBlockConstant(lowerOne), upperConstant = upperT.nextBlockConstant(upperOne);
            std::array<FilterTransitionCandidate::Frame, frames> lowerFrames, upperFrames;
            if(!lowerConstant && !lowerT.nextBlock(lowerFrames)) return false;
            if(!upperConstant && !upperT.nextBlock(upperFrames)) return false;
            // the lower edge reads the upper output two samples late: the two retained upper outputs, then the first 30 of this block
            float upL[frames + 2], upR[frames + 2];
            upL[0] = float(lane[0].upper.o2); upL[1] = float(lane[0].upper.o1);
            upR[0] = float(lane[1].upper.o2); upR[1] = float(lane[1].upper.o1);
            if(upperConstant) { const Co c = co(upperOne); upperStage(l, r, upL + 2, upR + 2, [&](size_t) { return c; }); }
            else upperStage(l, r, upL + 2, upR + 2, [&](size_t n) { return co(upperFrames[n]); });
            if(lowerConstant) { const Co c = co(lowerOne); lowerStage(upL, upR, l, r, [&](size_t) { return c; }); }
            else lowerStage(upL, upR, l, r, [&](size_t n) { return co(lowerFrames[n]); });
            lowerTransition = lowerT; upperTransition = upperT;
            return true;
        }

        // A skipped block (a resting chain): the transitions move to the plan as filter() would, the filter history stays as it is.
        bool skipFilter(const uint16_t lowerIndex, const FilterTransitionCandidate::WideTriplet& lowerWide, const uint16_t upperIndex, const FilterTransitionCandidate::WideTriplet& upperWide)
        {
            auto lowerT = lowerTransition, upperT = upperTransition;
            if(!lowerT.skipBlock(lowerIndex, lowerWide) || !upperT.skipBlock(upperIndex, upperWide)) return false;
            lowerTransition = lowerT; upperTransition = upperT;
            return true;
        }

        // Drive: `inputGain` / `gainWord` as the recovered plan's (TrackDriveAudioCandidate::Plan inputGain, gainWord(plan)).
        void drive(float* __restrict l, float* __restrict r, const int32_t inputGain, const int32_t gainWord)
        {
            constexpr double leak = 16777.0 * mdfloat::wordInv;
            const double gIn = double(inputGain) / 16384.0, g = double(gainWord) * mdfloat::wordInv;
            double dl[frames], dr[frames];
            for(size_t n = 0; n < frames; ++n)
            {
                // the original's 56-bit product wraps at 256 x full scale (reached only at the top DIST settings on a loud input), then the store saturates
                double vl = double(l[n]) * gIn, vr = double(r[n]) * gIn;
                if(vl >= 256.0 || vl < -256.0) vl -= 512.0 * std::floor((vl + 256.0) * (1.0 / 512.0));
                if(vr >= 256.0 || vr < -256.0) vr -= 512.0 * std::floor((vr + 256.0) * (1.0 / 512.0));
                dl[n] = mdfloat::sat(vl); dr[n] = mdfloat::sat(vr);
            }
            Drive L = lane[0].drive, R = lane[1].drive;
            {   // y = (1 - L) y1 + G d - G1 d1 (the stored word feeds the leak back: linear while nothing clips)
                double peak = 0, yl = L.out, yr = R.out, pl = L.prevIn * L.prevGain, pr = R.prevIn * R.prevGain;
                float ol[frames], orr[frames];
                for(size_t n = 0; n < frames; ++n)
                {
                    const double gl = g * dl[n], gr = g * dr[n];
                    yl = (1.0 - leak) * yl + (gl - pl);
                    yr = (1.0 - leak) * yr + (gr - pr);
                    pl = gl; pr = gr;
                    peak = std::max(peak, std::max(std::fabs(yl), std::fabs(yr)));
                    ol[n] = float(yl); orr[n] = float(yr);
                }
                if(peak < mdfloat::hi)
                {
                    L.out = yl; R.out = yr;
                    L.prevIn = dl[frames - 1]; R.prevIn = dr[frames - 1]; L.prevGain = R.prevGain = g;
                    lane[0].drive = L; lane[1].drive = R;
                    for(size_t n = 0; n < frames; ++n) { l[n] = ol[n]; r[n] = orr[n]; }
                    return;
                }
            }
            double accL = L.out, accR = R.out;
            for(size_t n = 0; n < frames; ++n)
            {
                accL += g * dl[n] - L.prevGain * L.prevIn - leak * L.out;
                accR += g * dr[n] - R.prevGain * R.prevIn - leak * R.out;
                L.out = mdfloat::sat(accL); R.out = mdfloat::sat(accR);
                L.prevIn = dl[n]; L.prevGain = g; R.prevIn = dr[n]; R.prevGain = g;
                l[n] = float(L.out); r[n] = float(R.out);
            }
            lane[0].drive = L; lane[1].drive = R;
        }

        // Tiny tails end (WebAssembly has no flush-to-zero): every history under `tiny` becomes exact zero. Called once a block; with a zero input
        // block the caller passes 2^-40 (-240 dBFS), else 1e-30 (never a denormal in double, nothing audible either way).
        void flushTiny(const double tiny)
        {
            for(auto& l : lane)
                for(double* v : {&l.eq.y1, &l.eq.y2, &l.eq.x1, &l.eq.x2, &l.upper.m1, &l.upper.m2, &l.upper.o1, &l.upper.o2,
                                 &l.lower.m1, &l.lower.m2, &l.lower.x1, &l.lower.x2, &l.lower.o1, &l.lower.o2, &l.drive.out, &l.drive.prevIn})
                    mdfloat::flush(*v, tiny);
        }
    };
}
