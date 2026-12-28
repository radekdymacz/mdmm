#include "fnaOriginalSamples.h"

#include <atomic>

#if FNA_ORIGINAL_SAMPLES
namespace fna::originalData { const OriginalSamples& samples(); }   // originalSamples/originalSamples.cpp
#endif

namespace fna
{
    namespace { std::atomic<const OriginalSamples*> g_test{nullptr}; }

    const OriginalSamples& originalSamples()
    {
        if(const auto* const test = g_test.load()) return *test;
#if FNA_ORIGINAL_SAMPLES
        return originalData::samples();
#else
        static const OriginalSamples none{};
        return none;
#endif
    }

    void setOriginalSamplesForTest(const OriginalSamples* const _samples) { g_test = _samples; }
}
