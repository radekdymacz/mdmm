#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna {
// Isolated original-instruction-derived candidate. Raw coefficient plans are
// research inputs, not a firmware knob map. See MD-REVERB-AUDIO-REVIEW.md.
class ReverbCandidate {
public:
    static constexpr size_t blockFrames = 32;
    static constexpr double sampleRate = 44100, scale = 8388608;
    using StereoBlock = std::array<std::array<float, 2>, blockFrames>;
    struct Diffusion { int32_t gain = 0; uint32_t length = 1; };
    struct Tank { int32_t decay = 0, damping = 0; uint32_t length = 64; };
    struct Plan {
        uint32_t highpass = 0, lowpass = 0, level = 0, gateBlocks = 0;
        uint32_t echoFeed = 0, predelayWords = 0;
        std::array<Diffusion, 5> diffusion{};
        std::array<Tank, 6> tank{};
        // Caller-specified reset state, relative to cleared write heads. The
        // all-32 default preserves the initial controlled comparison fixture;
        // it is not a claim about original firmware boot initialization.
        std::array<uint32_t, 6> initialReadOffsets{32, 32, 32, 32, 32, 32};
    };
    bool prepare(double rate, const Plan& p) {
        if(rate != sampleRate || !valid(p)) return false;
        predelay.fill(0);
        for(auto& r:diff) r.fill(0);
        for(auto& r:tank) r.fill(0);
        dp={}; write={}; previousDiff={}; damped={}; previousTank={};
        high={}; low={}; previousInput={}; position=0; age=0;
        detector=previousPeak=gate=0;
        plan = p; prepared = true;
        for(size_t j=0;j<6;++j) read[j]=p.initialReadOffsets[j];
        return true;
    }
    bool setPlan(const Plan& p) {
        if(!valid(p)) return false;
        if(prepared) {
            for(size_t j=0;j<5;++j) if(p.diffusion[j].length!=plan.diffusion[j].length) return false;
            for(size_t j=0;j<6;++j) if(p.tank[j].length!=plan.tank[j].length ||
                p.initialReadOffsets[j]!=plan.initialReadOffsets[j]) return false;
        }
        plan=p; return true;
    }
    // Requires the entire input block before output: gate detector and ring write
    // ordering are block dependent. Host adaptation needs explicit buffering.
    // modulationWord is the raw bounded phase source; no original wave table is
    // embedded. Its replacement generator remains a separate evidence gate.
    bool processBlock(const StereoBlock& direct, const StereoBlock& echo,
                      int32_t modulationWord, StereoBlock& output) {
        if(!prepared || modulationWord < -8388608 || modulationWord > 8388607) return false;
        for(size_t n=0;n<32;++n) for(size_t ch=0;ch<2;++ch)
            if(!sample(direct[n][ch]) || !sample(echo[n][ch])) return false;
        std::array<double,32> mono{};
        for(size_t n=0;n<32;++n) for(size_t ch=0;ch<2;++ch)
            predelay[(position+2*n+ch)%16384] = q(double(direct[n][ch])*scale + double(plan.echoFeed)*echo[n][ch]);
        for(size_t n=0;n<32;++n) {
            const size_t r=(position+16384-plan.predelayWords+2*n)%16384;
            mono[n]=q(.5*(predelay[r]+predelay[(r+1)%16384]));
        }
        position=(position+64)%16384;
        for(size_t j=0;j<5;++j) {
            const double g=double(plan.diffusion[j].gain)/scale;
            for(size_t n=0;n<32;++n) {
                double result=q(diff[j][dp[j]]-g*q(previousDiff[j]));
                diff[j][dp[j]]=q(previousDiff[j]);
                dp[j]=(dp[j]+1)%plan.diffusion[j].length;
                previousDiff[j]=mono[n]+g*diff[j][dp[j]];
                mono[n]=result;
            }
            previousDiff[j]=q(previousDiff[j]);
        }
        std::array<std::array<double,32>,6> t{};
        const int offset=int(std::floor(double(modulationWord)/1048576));
        const double fraction=double(modulationWord-offset*1048576)*8;
        // Both modulated tanks share the fifth damping coefficient in the original.
        const double d=plan.tank[4].damping;
        const double w0=std::floor(d*(8388607-fraction)/scale)/scale;
        const double w1=std::floor(d*fraction/scale)/scale;
        for(size_t j=0;j<6;++j) {
            const int length=int(plan.tank[j].length);
            for(size_t n=0;n<32;++n) {
                t[j][n]=q(damped[j]);
                if(j<4) {
                    damped[j]+=double(plan.tank[j].damping)/scale*(previousTank[j]-t[j][n]);
                    previousTank[j]=tank[j][read[j]];
                } else {
                    const size_t r=size_t((int(read[j])+offset+length)%length);
                    damped[j]+=w0*tank[j][r]+w1*tank[j][(r+1)%length]-d/scale*t[j][n];
                }
                read[j]=(read[j]+1)%length;
            }
            if(j<4) damped[j]=std::floor(damped[j]);
        }
        std::array<std::array<double,2>,32> wet{};
        for(size_t n=0;n<32;++n) {
            std::array<double,6> v{};
            for(size_t j=0;j<6;++j) v[j]=double(plan.tank[j].decay)/scale*t[j][n];
            wet[n]={q(2*(v[2]-v[5]-v[3]+v[1])),q(2*(v[2]-v[5]-v[3]+v[0]))};
            const std::array<double,6> feedback{q(-v[4]+v[5]),q(v[0]+v[3]),q(v[0]-v[3]),q(-v[4]-v[5]),q(v[1]+v[2]),q(v[1]-v[2])};
            for(size_t j=0;j<6;++j) {
                tank[j][write[j]]=q(feedback[j]+double(0x155556)/scale*mono[n]);
                write[j]=(write[j]+1)%plan.tank[j].length;
            }
        }
        double peak=0;
        for(double x:mono) { detector=double(0x7fef9e)/scale*q(detector)+double(0x1062)/scale*q(std::abs(x)); peak=std::max(peak,detector); }
        detector=q(detector);
        const double delta=peak-previousPeak; previousPeak=q(peak);
        age=age>=plan.gateBlocks?0x7ffff0:age+1;
        bool open=plan.gateBlocks==0x7fffff || delta>=168 || age<plan.gateBlocks;
        if(plan.gateBlocks!=0x7fffff && delta>=168) age=0;
        for(size_t n=0;n<32;++n) {
            double gain;
            if(open) gain=q(gate+double(n)*0x147ae);
            else { gain=n%2?q(gate*double(0x7f5bc0)/scale):q(gate); if(n%2) gate=q(gate*double(0x7eb852)/scale); }
            for(size_t ch=0;ch<2;++ch) {
                const double input=q(wet[n][ch]*gain/scale), h=q(high[ch]), l=q(low[ch]);
                high[ch]+=.5*(input-previousInput[ch])-double(plan.highpass)/scale*h;
                previousInput[ch]=input;
                low[ch]+=double(plan.lowpass)/scale*(h-l);
                output[n][ch]=float(q(16*double(plan.level)/scale*l)/scale);
            }
        }
        if(open) gate=q(gate+32.0*0x147ae);
        return true;
    }
private:
    static double q(double v) { return std::floor(std::fmax(-8388608,std::fmin(8388607,v))); }
    static bool sample(float v) { return std::isfinite(v)&&v>=-1&&v<1; }
    static bool valid(const Plan& p) {
        if(p.highpass>0x7fffff || p.lowpass>0x7fffff || p.level>0x7fffff || p.gateBlocks>0x7fffff || p.echoFeed>0x7fffff || p.predelayWords>16382 || p.predelayWords%2) return false;
        for(auto v:p.diffusion) if(v.gain < -8388608 || v.gain>8388607 || !v.length || v.length>256) return false;
        for(auto v:p.tank) if(v.decay<0 || v.decay>8388607 || v.damping<0 || v.damping>8388607 || v.length<64 || v.length>4096) return false;
        for(size_t j=0;j<6;++j) if(p.initialReadOffsets[j]>=p.tank[j].length) return false;
        return true;
    }
    Plan plan{}; bool prepared=false;
    std::array<double,16384> predelay{};
    std::array<std::array<double,256>,5> diff{};
    std::array<std::array<double,4096>,6> tank{};
    std::array<size_t,5> dp{};
    std::array<size_t,6> read{},write{};
    std::array<double,5> previousDiff{};
    std::array<double,6> damped{},previousTank{};
    std::array<double,2> high{},low{},previousInput{};
    size_t position=0; uint32_t age=0;
    double detector=0,previousPeak=0,gate=0;
};
}
