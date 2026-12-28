#pragma once

// Modulation targets of the modular chain's free nodes (docs/MODULAR-CHAIN.md sections 5 and 8, milestone C4).
//
// A node parameter is addressed like a kit word: destParam 40 + 8 * slot + knob (slot 0..5 = the track's insert slot, knob = the position in the
// kind's knob rows of contract/schema/effect-kinds.json, display order, at most 8). Its value in the control pass is the knob grid value g (0..127)
// as a 14-bit word, 128 * g, so the overlay law, the depth and the clamp are the ones every other word has. The engine turns the effective word
// back into the kind's real value with the kind's own law (`mix::kinds::real`, here without the display rounding for the continuous laws) and sets
// it on the slot's processor at the pass rate; the processor smooths. The base (what the project stores) is kept as the real value the project
// sent; its grid value is recovered with `gridOf`, the inverse of the law (closed form; the rounding of the display law makes it approximate by
// at most the rounding step, which only matters for the position of the modulation around the base, never for the base itself).
#include "fnaMixKindTable.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fna::nodemod
{
    constexpr unsigned firstParam = 40, slotCount = 6, paramsPerSlot = 8, wordCount = slotCount * paramsPerSlot, destParamCount = firstParam + wordCount;
    constexpr bool isNodeParam(const unsigned param) { return param >= firstParam && param < destParamCount; }
    constexpr unsigned slotOf(const unsigned param) { return (param - firstParam) / paramsPerSlot; }
    constexpr unsigned knobOf(const unsigned param) { return (param - firstParam) % paramsPerSlot; }
    constexpr unsigned wordOf(const unsigned slot, const unsigned knob) { return slot * paramsPerSlot + knob; }
    constexpr double gridScale = 128.0;   // one grid step in the 14-bit word
    constexpr double wordMax = 127.0 * gridScale;

    using mix::kinds::Law;
    using mix::kinds::LawType;

    // The grid value g (0..127, fractional) a real value of the law sits at.
    inline double gridOf(const Law& l, const double v)
    {
        double x = 0;
        switch(l.type)
        {
        case LawType::Lin: x = l.max != l.min ? (v - l.min) / (l.max - l.min) : 0; break;
        case LawType::Exp: x = l.min > 0 && l.max > l.min && v > 0 ? std::log(v / l.min) / std::log(l.max / l.min) : 0; break;
        case LawType::Pow: x = l.max != l.min && l.exp > 0 ? std::pow(std::max(0.0, (v - l.min) / (l.max - l.min)), 1.0 / l.exp) : 0; break;
        case LawType::Bipolar:
            return std::clamp(v == 0 ? 64.0 : v < 0 ? (l.min < 0 ? 64.0 * (v - l.min) / (0 - l.min) : 0.0) : (l.max > 0 ? 64.0 + 63.0 * v / l.max : 64.0), 0.0, 127.0);
        case LawType::Step: { const double n = l.span != 0 ? l.span : l.count; return std::clamp((std::floor(v) + 0.5) / n * 127.0, 0.0, 127.0); }
        case LawType::Ge: return v != 0 ? std::max(l.at, 64.0) : 0.0;
        case LawType::Raw: return std::clamp(v, 0.0, 127.0);
        }
        return std::clamp(x * 127.0, 0.0, 127.0);
    }

    // The value a modulated word plays: the continuous laws without the display rounding (a sweep, not a staircase), the switching laws as they are.
    inline double realOf(const Law& l, const double g)
    {
        const double x = std::clamp(g, 0.0, 127.0) / 127.0;
        switch(l.type)
        {
        case LawType::Lin: return l.min + (l.max - l.min) * x;
        case LawType::Exp: return l.min * std::pow(l.max / l.min, x);
        case LawType::Pow: return l.min + (l.max - l.min) * std::pow(x, l.exp);
        case LawType::Bipolar: return g <= 64 ? l.min + (0 - l.min) * (g / 64) : (l.max - 0) * ((g - 64) / 63);
        default: return mix::kinds::real(l, g);
        }
    }

    // The knob row `knob` of an insert kind, or null.
    inline const mix::kinds::Param* knobRow(const uint16_t kind, const unsigned knob)
    {
        const auto* r = mix::kinds::find(kind);
        return r != nullptr && r->role == mix::kinds::Role::Insert && r->knobs != nullptr && knob < r->knobCount && knob < paramsPerSlot ? &r->knobs[knob] : nullptr;
    }
    // The position of the knob whose engine parameter id is `id`, or -1.
    inline int knobOfId(const uint16_t kind, const unsigned id)
    {
        const auto* r = mix::kinds::find(kind);
        if(r == nullptr || r->knobs == nullptr) return -1;
        for(unsigned k = 0; k < r->knobCount && k < paramsPerSlot; ++k) if(r->knobs[k].id == id) return int(k);
        return -1;
    }
}
