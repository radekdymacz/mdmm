#pragma once
// Helpers shared by the Engine translation units (fnaEngine.cpp, fnaEngineMachines.cpp, fnaEngineVoices.cpp, fnaEnginePool.cpp, fnaEngineMixer.cpp,
// fnaEngineLive.cpp, fnaEngineRender.cpp; split 2026-10-28, refactor 5: one file per concern, every function moved verbatim). Not part of the engine API.
#include "fnaPortableMath.h"
#include "fnaEngine.h"
#include "fnaInternalLevel.h"
#include "fnaProfile.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <new>
#include <stdexcept>
#include <type_traits>
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif

namespace fna
{
// Index of the lowest set bit of a non-zero 64-bit word (GCC/clang builtin, MSVC intrinsic).
inline unsigned lowestBit64(const unsigned long long v)
{
#if defined(_MSC_VER) && !defined(__clang__)
	unsigned long i = 0;
	_BitScanForward64(&i, v);
	return unsigned(i);
#else
	return unsigned(__builtin_ctzll(v));
#endif
}
}

namespace fna::engineDetail
{
    inline constexpr float pi = 3.14159265358979323846f;
    // Gain staging: MULTI and WAVE (our own full-scale sample engines) are calibrated to the MD/MM internal level at their output (fnaInternalLevel.h ownEngineTrimDb).
    inline void ownEngineTrim(std::array<float, 32>& block)
    {
        for(auto& v : block) v *= fna::mix::ownEngineTrimGain;
    }

    // Re-creates a (possibly very large) object where it lives. `x = {}` builds a temporary on the stack first: an Engine member such as
    // the voice array is several megabytes, more than a plug-in host's worker thread (or an ASan frame) has.
    template<class T> inline void reinit(T& value)
    {
        value.~T();
        new(static_cast<void*>(&value)) T();
    }

    inline float clamp(const float _value, const float _minimum, const float _maximum)
    {
        return std::max(_minimum, std::min(_maximum, _value));
    }

    inline float decayCoefficient(const float _seconds, const double _sampleRate)
    {
        // portable::exp, not std::exp: called per sample by several voices, and libm's expf differs in the last bit between platforms
        return static_cast<float>(portable::exp(double(-1.0f / std::max(0.0001f, _seconds * static_cast<float>(_sampleRate)))));
    }

    inline void approach(float& value, float target, uint32_t remaining)
    {
        value = remaining <= 1 ? target : value + (target - value) / static_cast<float>(remaining);
    }

	// A pooled voice's semitone offset scales the oscillator increment words (pitch and sweep depth), as for the
	// GND raw source; the result is clamped to the valid word range. Ratio 1 returns the controls untouched.
	inline fna::TrxBdCandidate::Raw pitchedTrxControls(fna::TrxBdCandidate::Raw raw, const double ratio)
	{
		if(ratio == 1.0) return raw;
		const auto scale = [ratio](int32_t word) { return int32_t(std::clamp(std::floor(double(word) * ratio + 0.5), 0.0, 8388607.0)); };
		raw.pitch = scale(raw.pitch);
		raw.rampK = scale(raw.rampK);
		return raw;
	}

	// A pooled voice's semitone offset scales TRX-SD's oscillator increments and bump depth, and moves the resonator
	// along its pitch index (the pole angle doubles every 205.5 steps); the index stays inside the table.
	inline fna::TrxSdCandidate::Raw pitchedTrxSdControls(fna::TrxSdCandidate::Raw raw, const double ratio)
	{
		if(ratio == 1.0) return raw;
		const auto scale = [ratio](int32_t word) { return int32_t(std::clamp(std::floor(double(word) * ratio + 0.5), 0.0, 8388607.0)); };
		raw.pitchA = scale(raw.pitchA);
		raw.pitchB = scale(raw.pitchB);
		raw.bump = scale(raw.bump);
		const double index = double(raw.pidx) + 205.503143 * std::log2(ratio);
		raw.pidx = int32_t(std::clamp(std::floor(index + 0.5), double(fna::TrxSdCandidate::pidxMinimum), double(fna::TrxSdCandidate::pidxMaximum)));
		return raw;
	}

	// A pooled voice's semitone offset scales TRX-XT's and TRX-XC's oscillator increment and sweep depth.
	inline fna::TrxXtCandidate::Raw pitchedTrxXtControls(fna::TrxXtCandidate::Raw raw, const double ratio)
	{
		if(ratio == 1.0) return raw;
		const auto scale = [ratio](int32_t word) { return int32_t(std::clamp(std::floor(double(word) * ratio + 0.5), 0.0, 8388607.0)); };
		raw.pitch = scale(raw.pitch);
		raw.rampK = scale(raw.rampK);
		return raw;
	}

	// A pooled voice's semitone offset scales TRX-RS's oscillator increment (the resonator and the burst are fixed).
	inline fna::TrxRsCandidate::Raw pitchedTrxRsControls(fna::TrxRsCandidate::Raw raw, const double ratio)
	{
		if(ratio == 1.0) return raw;
		raw.pitch = int32_t(std::clamp(std::floor(double(raw.pitch) * ratio + 0.5), 0.0, 8388607.0));
		return raw;
	}

	// A pooled voice's semitone offset scales TRX-B2's phase increment and its initial sweep value.
	inline fna::TrxB2Candidate::Raw pitchedTrxB2Controls(fna::TrxB2Candidate::Raw raw, const double ratio)
	{
		if(ratio == 1.0) return raw;
		const auto scale = [ratio](int32_t word) { return int32_t(std::clamp(std::floor(double(word) * ratio + 0.5), 0.0, 8388607.0)); };
		raw.inc = scale(raw.inc);
		raw.sweep0 = scale(raw.sweep0);
		return raw;
	}

	// A pooled voice's semitone offset moves the all-pole pair's and the high-pass's pitch indices along the resonator tables (the pole
	// angle doubles every 205.5 steps); the windows and the blocker are fixed. Ratio 1 returns the controls untouched.
	inline fna::TrxHatCandidate::Raw pitchedTrxHatControls(fna::TrxHatCandidate::Raw raw, const double ratio)
	{
		if(ratio == 1.0) return raw;
		raw.pidx1 = fna::trxArith::shiftedPitchIndex(raw.pidx1, ratio);
		raw.pidx2 = fna::trxArith::shiftedPitchIndex(raw.pidx2, ratio);
		return raw;
	}

	// A pooled voice's semitone offset moves TRX-CP's three resonators (the room all-pole pair, the high-pass and the output all-pole
	// pair) along the pitch tables (the pole angle doubles every 205.5 steps). Ratio 1 returns the controls untouched.
	inline fna::TrxCpCandidate::Raw pitchedTrxCpControls(fna::TrxCpCandidate::Raw raw, const double ratio)
	{
		if(ratio == 1.0) return raw;
		raw.pidxA = fna::trxArith::shiftedPitchIndex(raw.pidxA, ratio);
		raw.pidxB = fna::trxArith::shiftedPitchIndex(raw.pidxB, ratio);
		raw.pidxC = fna::trxArith::shiftedPitchIndex(raw.pidxC, ratio);
		return raw;
	}

	// A pooled voice's semitone offset scales TRX-CB's two oscillator steps and the bump depth (the step is a phase increment).
	inline fna::TrxCbCandidate::Raw pitchedTrxCbControls(fna::TrxCbCandidate::Raw raw, const double ratio)
	{
		if(ratio == 1.0) return raw;
		const auto scale = [ratio](int32_t word) { return int32_t(std::clamp(std::floor(double(word) * ratio + 0.5), 0.0, 8388607.0)); };
		raw.step1 = scale(raw.step1);
		raw.step2 = scale(raw.step2);
		raw.bump = scale(raw.bump);
		return raw;
	}

	// A pooled voice's semitone offset moves TRX-CY's three tunable resonators (path A's resonator and path B's high-pass and resonator) along the
	// pitch tables (the pole angle doubles every 205.5 steps); the fixed path-A high-pass and the windows stay. Ratio 1 returns the controls untouched.
	inline fna::TrxCyCandidate::Raw pitchedTrxCyControls(fna::TrxCyCandidate::Raw raw, const double ratio)
	{
		if(ratio == 1.0) return raw;
		raw.pidxA2 = fna::trxArith::shiftedPitchIndex(raw.pidxA2, ratio);
		raw.pidxB1 = fna::trxArith::shiftedPitchIndex(raw.pidxB1, ratio);
		raw.pidxB2 = fna::trxArith::shiftedPitchIndex(raw.pidxB2, ratio);
		return raw;
	}

	// A pooled voice's semitone offset moves TRX-MA's three resonant stages (A, B and C) along the pitch tables (the pole angle doubles every 205.5 steps).
	// Ratio 1 returns the controls untouched.
	inline fna::TrxMaCandidate::Raw pitchedTrxMaControls(fna::TrxMaCandidate::Raw raw, const double ratio)
	{
		if(ratio == 1.0) return raw;
		raw.pidxA = fna::trxArith::shiftedPitchIndex(raw.pidxA, ratio);
		raw.pidxB = fna::trxArith::shiftedPitchIndex(raw.pidxB, ratio);
		raw.pidxC = fna::trxArith::shiftedPitchIndex(raw.pidxC, ratio);
		return raw;
	}

	// A pooled voice's semitone offset scales TRX-CL's two oscillator steps and moves the resonator index along the pitch tables (the pole angle doubles
	// every 205.5 steps), as the PTCH law does. Ratio 1 returns the controls untouched.
	inline fna::TrxClCandidate::Raw pitchedTrxClControls(fna::TrxClCandidate::Raw raw, const double ratio)
	{
		if(ratio == 1.0) return raw;
		const auto scale = [ratio](int32_t word) { return int32_t(std::clamp(std::floor(double(word) * ratio + 0.5), 0.0, 8388607.0)); };
		raw.step1 = scale(raw.step1);
		raw.step2 = scale(raw.step2);
		raw.pidx = fna::trxArith::shiftedPitchIndex(raw.pidx, ratio);
		return raw;
	}
	// A pooled voice's semitone offset scales TRX-S2's two oscillator frequency words and moves both resonators along the pitch tables. Ratio 1 returns the controls untouched.
	inline fna::TrxS2Candidate::Raw pitchedTrxS2Controls(fna::TrxS2Candidate::Raw raw, const double ratio)
	{
		if(ratio == 1.0) return raw;
		const auto scale = [ratio](int32_t word) { return int32_t(std::clamp(std::floor(double(word) * ratio + 0.5), 0.0, 8388607.0)); };
		raw.step1 = scale(raw.step1);
		raw.step2 = scale(raw.step2);
		raw.pidx = fna::trxArith::shiftedPitchIndex(raw.pidx, ratio);
		raw.pidxB = fna::trxArith::shiftedPitchIndex(raw.pidxB, ratio);
		return raw;
	}
    // A pooled voice's semitone offset scales the pitch word (the exciter rate and the modal frequencies follow it).
    inline fna::PiBdCandidate::Raw pitchedPiBdControls(fna::PiBdCandidate::Raw raw, const double ratio)
    {
        if(ratio == 1.0) return raw;
        raw.ptch = int32_t(std::clamp(std::floor(double(raw.ptch) * ratio + 0.5), 0.0, 8388607.0));
        return raw;
    }

	// A pooled voice's semitone offset scales E12-BD's pitch word (the step is proportional to it, as the PTCH law is). Ratio 1 returns the controls untouched.
	inline fna::E12BdCandidate::Raw pitchedE12BdControls(fna::E12BdCandidate::Raw raw, const double ratio)
	{
		if(ratio == 1.0) return raw;
		raw.y[1] = int32_t(std::clamp(std::floor(double(raw.y[1]) * ratio + 0.5), 0.0, 8388607.0));
		return raw;
	}

	inline bool validE12SingleControls(const std::array<fna::E12SingleCandidate::Controls, fna::e12SingleSlotCount>& slots)
	{
		for(const auto& c : slots) if(!fna::E12SingleCandidate::validControls(c)) return false;
		return true;
	}

	// A pooled voice's semitone offset scales the single-sample E12 machines' pitch word, and the cut-off position with it by the writer's own pitch
	// tracking (about 0.025 index steps per step of the effective PTCH word, so an octave moves the cut-off by about 102 of its 205 steps per octave).
	inline fna::E12SingleCandidate::Raw pitchedE12SingleControls(fna::E12SingleCandidate::Raw raw, const double ratio)
	{
		if(ratio == 1.0) return raw;
		raw.y[1] = int32_t(std::clamp(std::floor(double(raw.y[1]) * ratio + 0.5), 0.0, 8388607.0));
		raw.y[5] = int32_t(std::clamp(std::floor(double(raw.y[5]) + std::log2(ratio) * 4096.0 * 52429.0 / 2097152.0 + 0.5), 0.0, 2047.0));
		return raw;
	}

	inline bool validE12PairControls(const std::array<fna::E12PairCandidate::Controls, fna::e12PairSlotCount>& slots)
	{
		for(const auto& c : slots) if(!fna::E12PairCandidate::validControls(c)) return false;
		return true;
	}

	// A pooled voice's semitone offset scales a pair machine's pitch word and the cut-off position (as the single-sample machines'; the pair writers
	// track the pitch the same way, about 102 index steps per octave).
	inline fna::E12PairCandidate::Raw pitchedE12PairControls(fna::E12PairCandidate::Raw raw, const double ratio)
	{
		if(ratio == 1.0) return raw;
		raw.y[1] = int32_t(std::clamp(std::floor(double(raw.y[1]) * ratio + 0.5), 0.0, 8388607.0));
		raw.y[5] = int32_t(std::clamp(std::floor(double(raw.y[5]) + std::log2(ratio) * 4096.0 * 52429.0 / 2097152.0 + 0.5), 0.0, 2047.0));
		return raw;
	}

}
