#pragma once
// FX-THRU (descriptor 12, P:$14764b init and trigger = rts, render P:$14764c..$14765f): the effect machine that passes the input block through.
// Recovered from the Monomachine OS 1.32B routine in the DSP56300 interpreter; independent code. See docs/MACHINES.md (Monomachine FX machines and the bus model (review record)).
//
// Render: g = limit(v^2) with v = Y(+0xb) (the eighth knob, TUNE) as a fraction; each of the 32 input words w is written as limit(4 w g), a gain
// of 4 v^2: unity at the default TUNE 64 (v = 0.5), a quarter at 32, 3.9 at 127. Then the original burns 1600 loop iterations (timing only).
#include "fnaMmFx.h"

namespace fna::mm
{
    struct FxThru
    {
        static void init(Record&, int = 0) {}
        static void trigger(Record&) {}
        static void render(Record& r, const FxContext&, const int32_t* in, int32_t* out)
        {
            r.x(-0x19) = 0;
            const int32_t v = r.y(0xb);
            const int32_t g = limitWord(mpy(v, v));
            for(size_t i = 0; i < 32; ++i) out[i] = limitWord(asl(mpy(in[i], g), 2));
        }
    };
}
