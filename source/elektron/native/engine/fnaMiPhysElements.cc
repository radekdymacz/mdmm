// Elements side of the physical-model machines (fnaMiPhys.h): Emilie Gillet's elements::Part (MIT, vendored byte-identical in third_party/mutable).
// Elements exciters: bow, blow (the noise flow) and the strike with mallet, plectrum and particles only. The strike meta is kept above 0.42 so the upstream
// sample-player model (recordings not cleared for use, MACHINES.md 1.3) is never selected; the replacement data is in fnaMiPhysElementsData.cc.
// Rate 32 kHz, chunk kMaxBlockSize = 16. The Part's reverb is left at the dry end of SPACE (0.1: no reverb amount, no stereo spread).
#ifndef TEST
#define TEST 1   // stmlib's host-build switch (its dsp helpers are ARM inline assembly otherwise); set before every vendored include
#endif
#include "fnaMiPhys.h"

#include "elements/dsp/part.h"
#include "stmlib/utils/random.h"

#include <algorithm>
#include <cstring>

namespace fna::miphys
{
    namespace
    {
        struct ElementsImpl
        {
            elements::Part part;
            uint16_t reverb[32768];
            float silence[elements::kMaxBlockSize];
            float outA[elements::kMaxBlockSize];
            float outB[elements::kMaxBlockSize];
            bool gate;
            bool pending;
            float strength;
            uint64_t gateSamples;      // samples (32 kHz) the gate has been high
            uint64_t gateLimit;        // the gate length of the current note
        };
        static_assert(sizeof(ElementsImpl) <= implBytes, "ElementsImpl does not fit a slot: raise implBytes");
        static_assert(elements::kMaxBlockSize <= 32, "chunk fits the resampler fifo");

        ElementsImpl& of(void* impl) { return *std::launder(reinterpret_cast<ElementsImpl*>(impl)); }
    }

    size_t elementsBytes() { return sizeof(ElementsImpl); }

    void elementsInit(void* impl, const Kind kind)
    {
        // Zero the Part and the fields behind the reverb buffer only. The 64 KB reverb buffer is cleared once, by Part::Init (the reverb's engine Init fills it), not by a
        // second memset here: a stolen slot used to cost a 200 KB memset plus two more passes over the buffer.
        {
            unsigned char* const base = static_cast<unsigned char*>(impl);
            unsigned char* const rev = reinterpret_cast<unsigned char*>(static_cast<ElementsImpl*>(impl)->reverb);
            std::memset(base, 0, size_t(rev - base));
            std::memset(rev + sizeof(ElementsImpl::reverb), 0, sizeof(ElementsImpl) - size_t(rev + sizeof(ElementsImpl::reverb) - base));
        }
        ElementsImpl* e = ::new(impl) ElementsImpl;
        stmlib::Random::Seed(0x21);   // the stmlib generator is one static word: every new voice starts it from the same state (deterministic renders)
        e->part.Init(e->reverb);
        e->part.set_resonator_model(kind == Kind::ElBowed ? elements::RESONATOR_MODEL_STRING : elements::RESONATOR_MODEL_MODAL);
        e->part.set_easter_egg(false);
        e->part.set_bypass(false);
        std::fill(e->silence, e->silence + elements::kMaxBlockSize, 0.0f);
        e->gate = false;
        e->pending = false;
    }

    size_t elementsChunk(void* impl, const Kind kind, Params& params, float* out)
    {
        ElementsImpl& e = *std::launder(reinterpret_cast<ElementsImpl*>(impl));
        constexpr size_t n = elements::kMaxBlockSize;
        if(params.trigger)
        {
            e.pending = true;
            e.strength = std::clamp(params.velocity, 0.0f, 1.0f);
            e.gateLimit = params.gateSamples;
        }
        // A new note needs a rising edge: a held gate is dropped for one chunk first.
        bool gate;
        if(e.pending)
        {
            if(e.gate) gate = false;
            else { gate = true; e.pending = false; e.gateSamples = 0; }
        }
        else gate = e.gate && e.gateSamples < e.gateLimit;
        if(gate) e.gateSamples += n;
        e.gate = gate;

        elements::Patch* patch = e.part.mutable_patch();
        const float* k = params.knob;
        patch->exciter_blow_meta = 0.5f;
        patch->exciter_blow_timbre = 0.5f;
        patch->exciter_signature = 0.0f;
        patch->exciter_strike_timbre = 0.5f;
        patch->resonator_position = 0.3f;
        patch->space = 0.1f;
        if(kind == Kind::ElModal)
        {   // PTCH STRK MALL BLOW GEOM BRIG DAMP POSN
            patch->exciter_envelope_shape = 0.35f;
            patch->exciter_bow_level = 0.0f;
            patch->exciter_strike_level = k[1];
            patch->exciter_strike_meta = 0.42f + 0.58f * k[2];
            patch->exciter_blow_level = k[3];
            patch->resonator_geometry = k[4];
            patch->resonator_brightness = k[5];
            patch->resonator_damping = k[6];
            patch->resonator_position = k[7];
        }
        else
        {   // PTCH BOW BTMB STRK GEOM BRIG DAMP HOLD
            patch->exciter_envelope_shape = 0.8f;
            patch->exciter_bow_level = k[1];
            patch->exciter_bow_timbre = k[2];
            patch->exciter_strike_level = k[3];
            patch->exciter_strike_meta = 0.6f;
            patch->exciter_blow_level = 0.0f;
            patch->resonator_geometry = k[4];
            patch->resonator_brightness = k[5];
            patch->resonator_damping = k[6];
        }
        elements::PerformanceState state{};
        state.gate = gate;
        state.note = params.note;
        state.modulation = 0.0f;
        state.strength = e.strength;
        e.part.Process(state, e.silence, e.silence, e.outA, e.outB, n);
        for(size_t i = 0; i < n; ++i) out[i] = 0.5f * (e.outA[i] + e.outB[i]);
        return n;
    }
}
