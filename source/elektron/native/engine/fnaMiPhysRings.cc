// Rings side of the physical-model machines (fnaMiPhys.h): Emilie Gillet's rings::Part (MIT, vendored byte-identical in third_party/mutable).
// One Part per slot, polyphony 1, the internal exciter (a pulse for the modal model, the plucker for the strings, the internal envelope for the FM voice).
// The pitch comes through the tonic (the note filter sees a constant 0 offset, so a new note never glides). Rate 48 kHz, chunk kMaxBlockSize = 24.
#ifndef TEST
#define TEST 1   // stmlib's host-build switch (its dsp helpers are ARM inline assembly otherwise); set before every vendored include
#endif
#include "fnaMiPhys.h"

#include "rings/dsp/part.h"
#include "stmlib/utils/random.h"

#include <algorithm>
#include <cstring>

namespace fna::miphys
{
    namespace
    {
        struct RingsImpl
        {
            rings::Part part;
            uint16_t reverb[32768];
            float silence[rings::kMaxBlockSize];
            float outA[rings::kMaxBlockSize];
            float outB[rings::kMaxBlockSize];
        };
        static_assert(sizeof(RingsImpl) <= implBytes, "RingsImpl does not fit a slot: raise implBytes");
        static_assert(rings::kMaxBlockSize <= 32, "chunk fits the resampler fifo");

        RingsImpl& of(void* impl) { return *std::launder(reinterpret_cast<RingsImpl*>(impl)); }

        rings::ResonatorModel modelOf(const Kind kind)
        {
            switch(kind)
            {
                case Kind::RgString: return rings::RESONATOR_MODEL_STRING;
                case Kind::RgSymp: return rings::RESONATOR_MODEL_SYMPATHETIC_STRING;
                case Kind::RgFmv: return rings::RESONATOR_MODEL_FM_VOICE;
                default: return rings::RESONATOR_MODEL_MODAL;
            }
        }
    }

    size_t ringsBytes() { return sizeof(RingsImpl); }

    void ringsInit(void* impl, const Kind kind)
    {
        // Zero the Part and the fields behind the reverb buffer only. The 64 KB reverb buffer is cleared once, by Part::Init (the reverb's engine Init fills it), not by a
        // second memset here: a stolen slot used to cost a 200 KB memset plus two more passes over the buffer.
        {
            unsigned char* const base = static_cast<unsigned char*>(impl);
            unsigned char* const rev = reinterpret_cast<unsigned char*>(static_cast<RingsImpl*>(impl)->reverb);
            std::memset(base, 0, size_t(rev - base));
            std::memset(rev + sizeof(RingsImpl::reverb), 0, sizeof(RingsImpl) - size_t(rev + sizeof(RingsImpl::reverb) - base));
        }
        RingsImpl* r = ::new(impl) RingsImpl;
        stmlib::Random::Seed(0x21);   // the stmlib generator is one static word: every new voice starts it from the same state (deterministic renders)
        r->part.Init(r->reverb);
        r->part.set_polyphony(1);
        r->part.set_model(modelOf(kind));
        std::fill(r->silence, r->silence + rings::kMaxBlockSize, 0.0f);
    }

    size_t ringsChunk(void* impl, const Kind, Params& params, float* out)
    {
        RingsImpl& r = of(impl);
        constexpr size_t n = rings::kMaxBlockSize;
        rings::PerformanceState state{};
        state.strum = params.trigger;
        state.internal_exciter = true;
        state.internal_strum = true;
        state.internal_note = false;
        state.tonic = params.note;
        state.note = 0.0f;
        state.fm = 0.0f;
        state.chord = 0;
        rings::Patch patch;
        patch.structure = std::clamp(params.knob[1], 0.0f, 0.9995f);
        patch.brightness = std::clamp(params.knob[2], 0.0f, 1.0f);
        patch.damping = std::clamp(params.knob[3], 0.0f, 1.0f);
        patch.position = std::clamp(params.knob[4], 0.0f, 0.9995f);
        r.part.Process(state, patch, r.silence, r.outA, r.outB, n);
        for(size_t i = 0; i < n; ++i) out[i] = 0.5f * (r.outA[i] + r.outB[i]);
        return n;
    }
}
