#pragma once

#include <cstddef>
// Monomachine machine registry and the per-track voice lifecycle.
//
// Machine ids are the Monomachine OS 1.32B descriptor indices (0 GND-GND, 1 GND-SIN, 2 GND-NOIS, 3 SID-6581, 4 SWAVE-SAW, 5 SWAVE-PULS,
// 14 SWAVE-ENS, 6 DPRO-WAVE, 7 DPRO-BBOX, 32 DPRO-DDRW, 33 DPRO-DENS, 8 FM+-STAT, 9 FM+-PAR, 10 FM+-DYN, 11 VO-6, 12 FX-THRU, 13 FX-REVERB, 15 FX-CHORUS, 16 FX-DYNAMIX, 18 FX-PHASER, 19 FX-FLANGER). Each family appends its case to machineOps() when it merges. An id that no family has registered
// yet renders as GND-GND (silence), like the original's null machine entries. Every machine is three functions over the per-track record
// (init on a machine change, trigger, render of one 16-frame block = 32 words); the tables a machine reads come in the VoiceContext.
#include "fnaMmDproBbox.h"
#include "fnaMmDproDdrw.h"
#include "fnaMmDproDens.h"
#include "fnaMmDproWave.h"
#include "fnaMmFmDyn.h"
#include "fnaMmFmFloat.h"
#include "fnaMmFx.h"
#include "fnaMmFxChorus.h"
#include "fnaMmFxDynamix.h"
#include "fnaMmFxFlanger.h"
#include "fnaMmFxFloat.h"
#include "fnaMmFxPhaser.h"
#include "fnaMmFxRingmod.h"
#include "fnaMmFxReverb.h"
#include "fnaMmFxThru.h"
#include "fnaMmFmPar.h"
#include "fnaMmFmStat.h"
#include "fnaMmFmTables.h"
#include "fnaMmGnd.h"
#include "fnaMmGndFloat.h"
#include "fnaMmSid.h"
#include "fnaMmSidFloat.h"
#include "fnaMmRec.h"
#include "fnaMmSwaveEns.h"
#include "fnaMmSwavePuls.h"
#include "fnaMmSwaveRom.h"
#include "fnaMmSwaveSaw.h"
#include "fnaMmVo6.h"
#include "fnaMmVo6Rom.h"
#include "fnaMmVoice.h"
#include <array>
#include <cstdint>

namespace fna::mm
{
    // Everything a machine reads and does not own: the pitch stage, the sine and the machine families' tables. Immutable after preparation.
    struct VoiceContext
    {
        const SineTable* sine = nullptr;
        const PitchStage* pitch = nullptr;
        const SwaveRom* swave = nullptr;
        const Vo6Rom* vo6 = nullptr;
        FmTables fm{};
        SidTables sid{};
        const GndNois::Taps* noiseTaps = nullptr;   // GND-NOIS filter taps (null: the build variant's default source)
        DproTables dpro{};
        FxContext fx{};   // the FX machines' delay memory (fnaMmFx.h)
    };

    using InitFn = void (*)(Record&);
    using TriggerFn = void (*)(Record&, const VoiceContext&);   // the context: VO-6's setup reads its phoneme table
    using RenderFn = void (*)(Record&, int64_t, const VoiceContext&, int32_t*);
    // An FX machine (descriptors 12..19) has an input block: `renderFx` is set and `render` is not used (fnaMmFx.h, docs/MACHINES.md (Monomachine FX machines and the bus model (review record))).
    using RenderFxFn = void (*)(Record&, const FxContext&, const int32_t* in, int32_t* out);   // the context carries the increment of this block
    using InitSlotFn = void (*)(Record&, int slot);   // FX machines place their delay memory by the track's slot on the processor
    struct MachineOps { InitFn init; TriggerFn trigger; RenderFn render; RenderFxFn renderFx = nullptr; InitSlotFn initSlot = nullptr; };

    namespace ops
    {
        template<class M> void recordInit(Record& r) { M::init(r); }
        template<class M> void recordTrigger(Record& r, const VoiceContext&) { M::trigger(r); }
        // SWAVE-ENS: the delay line of its ensemble stage sits at slot 0 of the processor (y(0x36) points into it; the ring itself is the adapter's)
        inline void ensInit(Record& r) { swave::EnsVoice::init(r, 0); }
        template<class M> void dproRender(Record& r, int64_t inc, const VoiceContext& c, int32_t* out) { M::render(r, inc, c.dpro, out); }
        template<class M> void dproRenderFloat(Record& r, int64_t inc, const VoiceContext& c, int32_t* out) { M::render(r, inc, c.dpro, out, true); }
        inline void dproBboxTrigger(Record& r, const VoiceContext& c) { DproBbox::trigger(r, *c.dpro.audio); }
        // DPRO-DENS and DPRO-DDRW write the left words of the block only (the original is a mono machine: the chain skips the right channel); the right words
        // are given the left ones here (an FNA choice: the chain runs both channels; the original sets the mono flag, docs/MACHINES.md (Monomachine DSP audit (evidence audit, 2026-10-20))).
        inline void duplicateLeft(int32_t* out) { for(size_t i = 0; i < 16; ++i) out[2 * i + 1] = out[2 * i]; }
        template<bool Float> void densRender(Record& r, int64_t inc, const VoiceContext& c, int32_t* out)
        {
            const DensTables tables{c.dpro.increment, &c.swave->ensTable(), &c.dpro.kernel->low(), c.dpro.rows, &c.dpro.kernel->floatKernel(), c.dpro.waves};
            DproDens::render(r, inc, tables, [&](const uint32_t a) { return c.dpro.waves->y(a); }, out, Float);
            duplicateLeft(out);
        }
        template<bool Float> void ddrwRender(Record& r, int64_t inc, const VoiceContext& c, int32_t* out)
        {
            const DdrwProductEnv env{c.dpro};
            DproDdrw::render(r, inc, env, c.dpro.kernel->low(), out, Float);
            duplicateLeft(out);
        }
        // DPRO-DENS: the delay line of its ensemble stage sits at slot 0 of the processor (as for SWAVE-ENS)
        inline void densInit(Record& r) { DproDens::init(r, 0); }
        template<class M> void gndRender(Record& r, int64_t inc, const VoiceContext& c, int32_t* out) { M::render(r, inc, *c.sine, out); }
        inline void recRender(Record& r, int64_t, const VoiceContext&, int32_t* out) { RecPlay::render(r, out); }
        template<class M> void sidRender(Record& r, int64_t inc, const VoiceContext& c, int32_t* out) { M::render(r, inc, c.sid, out); }
        inline void noisRender(Record& r, int64_t inc, const VoiceContext& c, int32_t* out)
        {
            if(c.noiseTaps != nullptr) GndNois::render(r, inc, *c.sine, *c.noiseTaps, out); else GndNois::render(r, inc, *c.sine, out);
        }
        inline void noisRenderFloat(Record& r, int64_t inc, const VoiceContext& c, int32_t* out)
        {
            static const GndNois::Taps standard = GndNois::taps(defaultTableSource());
            GndNoisFloat::render(r, inc, *c.sine, c.noiseTaps != nullptr ? *c.noiseTaps : standard, out);
        }
        template<class M, bool Float = false> void swaveRender(Record& r, int64_t, const VoiceContext& c, int32_t* out)
        {
            WordBlock block{};
            M::template render<Float>(r, *c.swave, block);
            for(size_t i = 0; i < blockWords; ++i) out[i] = block[i];
        }

        // VO-6: the init leaves the register the original stores in y(0x23) at 0 (a stale value there only matters until the first note); the trigger and
        // the render read the phoneme and formant tables of the context.
        inline void voInit(Record& r) { vo::Vo6Voice::init(r, 0); }
        inline void voTrigger(Record& r, const VoiceContext& c) { vo::Vo6Voice::trigger(r, *c.vo6); }
        template<bool Float = false> void voRender(Record& r, int64_t, const VoiceContext& c, int32_t* out)
        {
            WordBlock block{};
            vo::Vo6Voice::render<Float>(r, *c.vo6, block);
            for(size_t i = 0; i < blockWords; ++i) out[i] = block[i];
        }

        template<class M> void fxInit(Record& r, int slot) { M::init(r, slot); }
        template<class M> void fxRender(Record& r, const FxContext& fx, const int32_t* in, int32_t* out) { M::render(r, fx, in, out); }

        // FM+ keeps its state in a Y-word record; the shared record's Y words r6-0x28..r6+0x3f are copied in and back (X words are unused).
        // The machine object is a block-local value: its scratch is not voice state (every location read is written first in the block).
        template<class M> void toY(const Record& r, M& m)
        {
            for(int o = YRecord::first; o <= YRecord::last; ++o) m.record()[o] = r.y(o);
        }
        template<class M> void fromY(const M& m, Record& r)
        {
            for(int o = YRecord::first; o <= YRecord::last; ++o) r.y(o) = m.record()[o];
        }
        template<class M> void fmInit(Record& r) { M m; toY(r, m); m.init(); fromY(m, r); }
        template<class M> void fmTrigger(Record& r, const VoiceContext&) { M m; toY(r, m); m.trigger(); fromY(m, r); }
        template<class M> void fmRender(Record& r, int64_t inc, const VoiceContext& c, int32_t* out)
        {
            M m;
            toY(r, m);
            typename M::WordBlock block{};
            m.render(c.fm, Pitch{hiWord(inc), int32_t(loWord(inc))}, block);
            fromY(m, r);
            for(size_t i = 0; i < block.size(); ++i) out[i] = block[i];
        }
        // The float FM+ voices (fnaMmFmFloat.h) on the shared record; a table set without the float sine renders the integer voice.
        template<class F, class M> void fmFloatRender(Record& r, int64_t inc, const VoiceContext& c, int32_t* out)
        {
            if(c.fm.sineF == nullptr) { fmRender<M>(r, inc, c, out); return; }
            F::render(r, inc, c.fm, out);
        }
    }

    inline const MachineOps* machineOps(int32_t _id)
    {
        static constexpr MachineOps gnd{&ops::recordInit<GndGnd>, &ops::recordTrigger<GndGnd>, &ops::gndRender<GndGnd>};
        static constexpr MachineOps sin{&ops::recordInit<GndSin>, &ops::recordTrigger<GndSin>, &ops::gndRender<GndSin>};
        static constexpr MachineOps nois{&ops::recordInit<GndNois>, &ops::recordTrigger<GndNois>, &ops::noisRender};
        static constexpr MachineOps rec{&ops::recordInit<RecPlay>, &ops::recordTrigger<RecPlay>, &ops::recRender};
        static constexpr MachineOps sid{&ops::recordInit<Sid6581>, &ops::recordTrigger<Sid6581>, &ops::sidRender<Sid6581>};
        static constexpr MachineOps saw{&ops::recordInit<swave::SawVoice>, &ops::recordTrigger<swave::SawVoice>, &ops::swaveRender<swave::SawVoice>};
        static constexpr MachineOps puls{&ops::recordInit<swave::PulsVoice>, &ops::recordTrigger<swave::PulsVoice>, &ops::swaveRender<swave::PulsVoice>};
        static constexpr MachineOps ens{&ops::ensInit, &ops::recordTrigger<swave::EnsVoice>, &ops::swaveRender<swave::EnsVoice>};
        static constexpr MachineOps dproWave{&ops::recordInit<DproWave>, &ops::recordTrigger<DproWave>, &ops::dproRender<DproWave>};
        static constexpr MachineOps dproBbox{&ops::recordInit<DproBbox>, &ops::dproBboxTrigger, &ops::dproRender<DproBbox>};
        static constexpr MachineOps dproDdrw{&ops::recordInit<DproDdrw>, &ops::recordTrigger<DproDdrw>, &ops::ddrwRender<false>};
        static constexpr MachineOps dproDens{&ops::densInit, &ops::recordTrigger<DproDens>, &ops::densRender<false>};
        static constexpr MachineOps vo6{&ops::voInit, &ops::voTrigger, &ops::voRender<false>};
        static constexpr MachineOps fmStat{&ops::fmInit<FmStat>, &ops::fmTrigger<FmStat>, &ops::fmRender<FmStat>};
        static constexpr MachineOps fmPar{&ops::fmInit<FmPar>, &ops::fmTrigger<FmPar>, &ops::fmRender<FmPar>};
        static constexpr MachineOps fmDyn{&ops::fmInit<FmDyn>, &ops::fmTrigger<FmDyn>, &ops::fmRender<FmDyn>};
        static constexpr MachineOps fxChorus{&ops::recordInit<FxChorus>, &ops::recordTrigger<FxChorus>, nullptr, &ops::fxRender<FxChorus>, &ops::fxInit<FxChorus>};
        static constexpr MachineOps fxDynamix{&ops::recordInit<FxDynamix>, &ops::recordTrigger<FxDynamix>, nullptr, &ops::fxRender<FxDynamix>, &ops::fxInit<FxDynamix>};
        static constexpr MachineOps fxFlanger{&ops::recordInit<FxFlanger>, &ops::recordTrigger<FxFlanger>, nullptr, &ops::fxRender<FxFlanger>, &ops::fxInit<FxFlanger>};
        static constexpr MachineOps fxRingmod{&ops::recordInit<FxRingmod>, &ops::recordTrigger<FxRingmod>, nullptr, &ops::fxRender<FxRingmod>, &ops::fxInit<FxRingmod>};
        static constexpr MachineOps fxPhaser{&ops::recordInit<FxPhaser>, &ops::recordTrigger<FxPhaser>, nullptr, &ops::fxRender<FxPhaser>, &ops::fxInit<FxPhaser>};
        static constexpr MachineOps fxReverb{&ops::recordInit<FxReverb>, &ops::recordTrigger<FxReverb>, nullptr, &ops::fxRender<FxReverb>, &ops::fxInit<FxReverb>};
        static constexpr MachineOps fxThru{&ops::recordInit<FxThru>, &ops::recordTrigger<FxThru>, nullptr, &ops::fxRender<FxThru>, &ops::fxInit<FxThru>};
        switch(_id)
        {
        case 0: return &gnd;
        case 1: return &sin;
        case 2: return &nois;
        case 3: return &sid;
        case 4: return &saw;
        case 5: return &puls;
        case 14: return &ens;
        case 11: return &vo6;
        case 6: return &dproWave;
        case 7: return &dproBbox;
        case 32: return &dproDdrw;
        case 33: return &dproDens;
        case 40: return &rec;
        case 8: return &fmStat;
        case 9: return &fmPar;
        case 10: return &fmDyn;
        case 12: return &fxThru;
        case 13: return &fxReverb;
        case 15: return &fxChorus;
        case 16: return &fxDynamix;
        case 17: return &fxRingmod;
        case 18: return &fxPhaser;
        case 19: return &fxFlanger;
        default: return &gnd; // not yet recovered / null: silence
        }
    }

    // The voices' audio path (owner decision 2026-10-31, "as long as it sounds the same"): Float renders the machines rewritten in float (fnaMm*Float.h) and
    // falls back to the integer transliteration for a machine not yet rewritten; Exact is the transliteration everywhere (the test oracle).
    enum class VoicePath : uint8_t { Exact, Float };
    inline VoicePath& defaultVoicePath() { static VoicePath path = VoicePath::Float; return path; }

    // The float voices (same record, same init / trigger contract; fnaMm*Float.h); null when the machine has no float form yet.
    inline const MachineOps* machineOpsFloat(int32_t _id)
    {
        static constexpr MachineOps sid{&ops::recordInit<Sid6581Float>, &ops::recordTrigger<Sid6581Float>, &ops::sidRender<Sid6581Float>};
        static constexpr MachineOps dproWave{&ops::recordInit<DproWave>, &ops::recordTrigger<DproWave>, &ops::dproRenderFloat<DproWave>};
        static constexpr MachineOps dproBbox{&ops::recordInit<DproBbox>, &ops::dproBboxTrigger, &ops::dproRenderFloat<DproBbox>};
        static constexpr MachineOps dproDdrw{&ops::recordInit<DproDdrw>, &ops::recordTrigger<DproDdrw>, &ops::ddrwRender<true>};
        static constexpr MachineOps dproDens{&ops::densInit, &ops::recordTrigger<DproDens>, &ops::densRender<true>};
        static constexpr MachineOps sin{&ops::recordInit<GndSinFloat>, &ops::recordTrigger<GndSinFloat>, &ops::gndRender<GndSinFloat>};
        static constexpr MachineOps nois{&ops::recordInit<GndNoisFloat>, &ops::recordTrigger<GndNoisFloat>, &ops::noisRenderFloat};
        static constexpr MachineOps vo6{&ops::voInit, &ops::voTrigger, &ops::voRender<true>};
        static constexpr MachineOps saw{&ops::recordInit<swave::SawVoice>, &ops::recordTrigger<swave::SawVoice>, &ops::swaveRender<swave::SawVoice, true>};
        static constexpr MachineOps puls{&ops::recordInit<swave::PulsVoice>, &ops::recordTrigger<swave::PulsVoice>, &ops::swaveRender<swave::PulsVoice, true>};
        static constexpr MachineOps ens{&ops::ensInit, &ops::recordTrigger<swave::EnsVoice>, &ops::swaveRender<swave::EnsVoice, true>};
        static constexpr MachineOps fmStat{&ops::recordInit<FmStatFloat>, &ops::recordTrigger<FmStatFloat>, &ops::fmFloatRender<FmStatFloat, FmStat>};
        static constexpr MachineOps fmPar{&ops::recordInit<FmParFloat>, &ops::recordTrigger<FmParFloat>, &ops::fmFloatRender<FmParFloat, FmPar>};
        static constexpr MachineOps fmDyn{&ops::recordInit<FmDynFloat>, &ops::recordTrigger<FmDynFloat>, &ops::fmFloatRender<FmDynFloat, FmDyn>};
        static constexpr MachineOps fxThru{&ops::recordInit<FxThruFloat>, &ops::recordTrigger<FxThruFloat>, nullptr, &ops::fxRender<FxThruFloat>, &ops::fxInit<FxThruFloat>};
        static constexpr MachineOps fxReverb{&ops::recordInit<FxReverbFloat>, &ops::recordTrigger<FxReverbFloat>, nullptr, &ops::fxRender<FxReverbFloat>, &ops::fxInit<FxReverbFloat>};
        static constexpr MachineOps fxChorus{&ops::recordInit<FxChorusFloat>, &ops::recordTrigger<FxChorusFloat>, nullptr, &ops::fxRender<FxChorusFloat>, &ops::fxInit<FxChorusFloat>};
        static constexpr MachineOps fxDynamix{&ops::recordInit<FxDynamixFloat>, &ops::recordTrigger<FxDynamixFloat>, nullptr, &ops::fxRender<FxDynamixFloat>, &ops::fxInit<FxDynamixFloat>};
        static constexpr MachineOps fxRingmod{&ops::recordInit<FxRingmodFloat>, &ops::recordTrigger<FxRingmodFloat>, nullptr, &ops::fxRender<FxRingmodFloat>, &ops::fxInit<FxRingmodFloat>};
        static constexpr MachineOps fxPhaser{&ops::recordInit<FxPhaserFloat>, &ops::recordTrigger<FxPhaserFloat>, nullptr, &ops::fxRender<FxPhaserFloat>, &ops::fxInit<FxPhaserFloat>};
        static constexpr MachineOps fxFlanger{&ops::recordInit<FxFlangerFloat>, &ops::recordTrigger<FxFlangerFloat>, nullptr, &ops::fxRender<FxFlangerFloat>, &ops::fxInit<FxFlangerFloat>};
        switch(_id)
        {
        case 12: return &fxThru;
        case 13: return &fxReverb;
        case 15: return &fxChorus;
        case 16: return &fxDynamix;
        case 17: return &fxRingmod;
        case 18: return &fxPhaser;
        case 19: return &fxFlanger;
        case 8: return &fmStat;
        case 9: return &fmPar;
        case 10: return &fmDyn;
        case 1: return &sin;
        case 2: return &nois;
        case 11: return &vo6;
        case 4: return &saw;
        case 5: return &puls;
        case 14: return &ens;
        case 3: return &sid;
        case 6: return &dproWave;
        case 7: return &dproBbox;
        case 32: return &dproDdrw;
        case 33: return &dproDens;
        default: return nullptr;
        }
    }
    inline const MachineOps* machineOps(int32_t _id, const VoicePath _path)
    {
        if(_path == VoicePath::Float) if(const MachineOps* f = machineOpsFloat(_id)) return f;
        return machineOps(_id);
    }

    // One track's voice: the record plus the cached machine id (the original remembers which machine a track last ran, and
    // initialises only when the id changes).
    class Voice
    {
    public:
        Record rec;
        int32_t cachedMachine = 0;
        // Group position of the track on its processor (0..2): tracks 0 and 1 hand their total pitch to the next track.
        int trackInGroup = 0;
        // The increment handed to the machine on the last block (diagnostic; a 56-bit accumulator value).
        int64_t lastIncrement = 0;
        int64_t lastTotal = 0;
        // The audio path of the machine renders (Float in the product; tests select Exact, the oracle).
        VoicePath path = defaultVoicePath();

        struct Result { int32_t sharedPitch; bool sharedValid; };

        // One 16-frame block (32 words): pending trigger / machine change, pitch stage, machine render.
        // `_in` is the input block of an FX machine (the bus or tap the routing word selects, fnaMmBus.h); other machines ignore it.
        Result renderBlock(const VoiceContext& _ctx, int32_t* _out, const int32_t* _in = nullptr, const FxContext* _fx = nullptr)
        {
            Record& r = rec;
            r.x(-0x1c) = 0;
            const int32_t flags = r.y(rec::kFlags);
            const int32_t pend = r.y(rec::kPending);
            r.y(rec::kPending) = sext24(uint32_t(pend) & ~0x80u);
            if((pend & 0x80) != 0)
            {
                const int32_t id = r.y(rec::kMachine);
                if(id != cachedMachine)
                {
                    cachedMachine = id;
                    r.x(-0x1d) = 0x200000; // short immediate 0x20, left-justified
                    r.x(-0x19) = 1;
                    r.x(-0x20) = r.y(rec::kPitch); // the glide starts at the pitch the machine was assigned with
                    if(const MachineOps* o = machineOps(cachedMachine, path); o->initSlot != nullptr) o->initSlot(r, trackInGroup); else o->init(r);
                }
                machineOps(cachedMachine, path)->trigger(r, _ctx);
            }
            const MachineOps* const ops = machineOps(cachedMachine, path);
            const int32_t tune = (flags & 0x18) != 0 ? 0x400000 : r.y(rec::kTune);
            const PitchStageResult p = _ctx.pitch->run(r, tune);
            lastIncrement = p.increment;
            lastTotal = p.total;
            if(ops->renderFx != nullptr)
            {
                const std::array<int32_t, 32> silence{};
                FxContext fx = _fx != nullptr ? *_fx : _ctx.fx;   // the track's own memory and external ring, or the shared context
                fx.increment = p.increment;
                if(fx.sine == nullptr && _ctx.sine != nullptr) fx.sine = _ctx.sine->data();
                ops->renderFx(r, fx, _in != nullptr ? _in : silence.data(), _out);
            }
            else ops->render(r, p.increment, _ctx, _out);
            return {p.sharedPitch, trackInGroup != 2};
        }
    };
}
