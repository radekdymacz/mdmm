#pragma once
// Flush-to-zero for the render (RC 2026-11-02, Phase 1 "nan-denormal"). A scoped guard sets the FPU to flush denormal results to zero and to read
// denormal inputs as zero for the length of a render call, then gives the caller's state back: x86 MXCSR FTZ (bit 15) + DAZ (bit 6), ARM64 FPCR FZ
// (bit 24; it also covers inputs). On WebAssembly (and any other target) it is a no-op: WASM has no FP mode control. RT-safe: two register moves.
//
// Thirteen processors have no explicit denormal flush of their own and rely on this guard on native builds (on WASM their tails decay through
// denormals, which costs CPU, not sound): ClapRoom, ClipDrive, Compressor, DeEsser, DjFilter, Duck, Grain, Repeat, Shimmer, Stereo, TapeStop,
// Vinyl, DubEcho.

#include <cstdint>

#if defined(__x86_64__) || defined(_M_X64) || ((defined(__i386__) || defined(_M_IX86)) && defined(__SSE__))
#include <xmmintrin.h>
#define FNA_DENORMAL_X86 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#define FNA_DENORMAL_ARM64 1
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif
#endif

namespace fna
{
    class DenormalGuard
    {
    public:
        DenormalGuard()
        {
#if defined(FNA_DENORMAL_X86)
            m_saved = _mm_getcsr();
            _mm_setcsr(m_saved | ftzDaz);
#elif defined(FNA_DENORMAL_ARM64)
            m_saved = readFpcr();
            writeFpcr(m_saved | fz);
#endif
        }
        ~DenormalGuard()
        {
#if defined(FNA_DENORMAL_X86)
            _mm_setcsr(m_saved);
#elif defined(FNA_DENORMAL_ARM64)
            writeFpcr(m_saved);
#endif
        }
        DenormalGuard(const DenormalGuard&) = delete;
        DenormalGuard& operator=(const DenormalGuard&) = delete;

        // True when this target can flush (a native x86 / ARM64 build); false on WASM.
        static constexpr bool supported()
        {
#if defined(FNA_DENORMAL_X86) || defined(FNA_DENORMAL_ARM64)
            return true;
#else
            return false;
#endif
        }
        // Whether the calling thread flushes right now (a test reads it).
        static bool active()
        {
#if defined(FNA_DENORMAL_X86)
            return (_mm_getcsr() & ftzDaz) == ftzDaz;
#elif defined(FNA_DENORMAL_ARM64)
            return (readFpcr() & fz) != 0;
#else
            return false;
#endif
        }

    private:
#if defined(FNA_DENORMAL_X86)
        static constexpr unsigned int ftzDaz = 0x8040u;
        unsigned int m_saved = 0;
#elif defined(FNA_DENORMAL_ARM64)
        static constexpr uint64_t fz = uint64_t(1) << 24;
        uint64_t m_saved = 0;
        static uint64_t readFpcr()
        {
#if defined(_MSC_VER) && !defined(__clang__)
            return uint64_t(_ReadStatusReg(ARM64_FPCR));
#else
            uint64_t v = 0;
            __asm__ __volatile__("mrs %0, fpcr" : "=r"(v));
            return v;
#endif
        }
        static void writeFpcr(const uint64_t v)
        {
#if defined(_MSC_VER) && !defined(__clang__)
            _WriteStatusReg(ARM64_FPCR, __int64(v));
#else
            __asm__ __volatile__("msr fpcr, %0" : : "r"(v));
#endif
        }
#endif
    };
}
