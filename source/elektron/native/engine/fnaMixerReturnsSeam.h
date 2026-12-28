#pragma once

#include <cstddef>

#include "fnaMixerCandidate.h"
#include "fnaReturnsMasterCandidate.h"
#include <array>

namespace fna
{
    // The one place that connects mixer buses to returns inputs.
    //
    // Original routing (OS 1.63, proven in the bus-label check): the DEL send feeds mixer
    // bus X:$0600 -> Echo; the REV send feeds X:$01c0 -> direct Reverb; main is X:$0180.
    //   MixerCandidate::Bus : MainL, MainR, ReverbL (X:$01c0), ReverbR, DelayL (X:$0600), DelayR
    //   Returns input order : DryL,  DryR,  EchoL   (X:$0600), EchoR,   ReverbL (X:$01c0), ReverbR
    // The two enums list the send pairs in opposite order, so the index is NOT the identity:
    // mixer bus i feeds returns input kMixerBusToReturnsInput[i]. Do not index the two by the same value.
    inline constexpr std::array<size_t, MixerCandidate::BusCount> kMixerBusToReturnsInput{0, 1, 4, 5, 2, 3};

    static_assert(kMixerBusToReturnsInput[MixerCandidate::ReverbLeft] == 4 &&
                  kMixerBusToReturnsInput[MixerCandidate::DelayLeft] == 2, "send pairs cross");

    // Copies one frame of mixer buses into returns input, applying the mapping above.
    inline void mixerBusToReturnsInput(size_t bus, float value, ReturnsMasterCandidate::Input& input)
    {
        input[kMixerBusToReturnsInput[bus]] = value;
    }
}
