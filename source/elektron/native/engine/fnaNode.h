#pragma once
// The node vocabulary (docs/MACHINES.md (Node interface: machines, effects, event processors and the engine itself (2026-10-28, rev. 1)), 2026-10-28): what every processor of the engine is described with, whether it is a voice machine, an
// effect, an event processor or the engine itself. Step (a) uses the identity part (kind, family, provenance) in the machine registry rows; the port
// and parameter rows are the contract the later steps (the test kit, the effect table, the event FX, the generated UI) fill in. Plain data, no
// behaviour: nothing here runs on the audio thread by itself.
#include <cstddef>
#include <cstdint>

namespace fna::node
{
    // What a node does in a chain. A Generator makes audio from events (a voice machine); an AudioFx works on audio in place (an insert, a
    // return, a Monomachine FX machine); an EventFx rewrites events (arpeggiator, chord, repeat); an Analyser only observes (meters, tuner);
    // a Graph holds a chain of nodes (a group, a nested engine); a Control writes other nodes' parameters (the MID / CTR machines).
    enum class Kind : uint8_t { Generator, AudioFx, EventFx, Analyser, Graph, Control };

    // Where a node comes from: the recovered Machinedrum / Monomachine families, the Mutable Instruments pilot, our own code (C++ or Faust), a
    // separately compiled WebAssembly module, a sample instrument, a hosted plug-in.
    enum class Family : uint8_t { Md, Mm, Mi, Own, Faust, Wasm, Sample, Hosted, Graph };

    // The provenance class the review record and the release provenance check go by (docs/PROVENANCE.md).
    enum class Provenance : uint8_t { RecoveredMd, RecoveredMm, Own, Faust, Wasm, Sample, ThirdPartyMit, Hosted };

    enum class PortKind : uint8_t { AudioIn, AudioOut, EventIn, EventOut, ControlIn, ControlOut };

    struct Port
    {
        PortKind kind;
        uint8_t channels;    // audio: 1 or 2; events and controls: 1
        const char* name;
        bool optional;
    };

    // One parameter row (section 1.3): the value domain, the smoothing, and the UI fields the generated pages read.
    struct ParamSpec
    {
        enum class Taper : uint8_t { Lin, Log, Db, Step };
        enum class Control : uint8_t { Slider, SignedSlider, List, Toggle, Note, Time, Xy };
        enum class Picture : uint8_t { None, ResponseCurve, Envelope, Waveform, Pan, Spectrum };
        enum Flags : uint8_t { Lockable = 1, SignedDisplay = 2, Stepped = 4, Hidden = 8, MacroTarget = 16 };
        uint16_t id;
        const char* key;      // the stable internal key ("PTCH")
        const char* label;    // plain words ("Pitch")
        float min, max, def;
        float smoothMs;
        Taper taper;
        const char* unit;     // "" for a plain 0..127 knob
        uint8_t flags;
        const char* group;    // the page / card: "synth", "amp", "eq", "filter", "colour", "env", "lfo", "mix", "fx" or the node's own
        Control control;
        Picture picture;
    };

    // The static identity of a node kind (section 1.4). The voice machines carry the first fields in fnaMachineTable.h's rows today; the full
    // descriptor is what the registry generator will emit for every node once the effect table joins (docs/MACHINES.md (Node interface: machines, effects, event processors and the engine itself (2026-10-28, rev. 1)) section 9, N1).
    struct Descriptor
    {
        uint32_t id;
        const char* key;
        const char* name;             // plain user-facing name; no brand, no hardware code
        Kind kind;
        Family family;
        Provenance provenance;
        const Port* ports; uint8_t portCount;
        const ParamSpec* params; uint8_t paramCount;   // positional knobs first (the lock slots)
        uint8_t voices;               // voices the node renders itself (1 = the pool handles polyphony)
        uint8_t editions;             // bits: 1 phone, 2 web, 4 desktop, 8 plugin
        bool mayFreeze;               // its silent state is down to nothing after a second (a review fact; the rest below hearing does not read it)
        uint32_t latencyFrames, tailFrames;
        const char* reviewRecord;     // docs path
    };
}
