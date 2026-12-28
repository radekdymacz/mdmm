// Refactor 4 (2026-10-28), review finding 11 (2026-10-31): one knob setter for every machine, read from the machine row. The eight positional knobs
// reach the machine's own typed setter (Session::setTrxBdKnobs ...) through MachineHooks::setKnobs (fnaMachineAdapters.cpp); the typed setters stay for
// the hosts that call them by name. A new machine adds its knob hook to its adapter row, nothing here.
#include "fnaSession.h"

namespace fna
{
    bool Session::setMachineKnobs(const size_t track, const std::array<double, 8>& k)
    {
        if(track >= trackCount()) return false;
        const auto set = Engine::machineHooks(trackParameters(track).machine).setKnobs;
        return set != nullptr && set(*this, track, k);   // GND-NS, GND-IM, GND-EMPTY: no positional knob page (their raw controls are set elsewhere)
    }
}
