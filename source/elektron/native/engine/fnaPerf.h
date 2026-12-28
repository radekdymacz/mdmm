#pragma once
// Performance features (docs/MIXER.md (Performance: scenes + crossfader, macros, beat repeat)): scenes with a crossfader, performance macros, and the master beat repeat.
// Everything here is an FNA extension. With nothing assigned, nothing is read and nothing is written: the render is bit for bit
// what it was without these classes. No allocation or lock after prepare; every container has a fixed bound.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fna::perf
{
    constexpr size_t sceneCount = 16;        // scenes per kit
    constexpr size_t slotCount = 64;         // assignable parameters per kit (shared by the scenes and the macros)
    constexpr size_t macroCount = 8;         // performance macros per kit
    constexpr size_t macroDestCount = 8;     // parameters one macro drives
    constexpr int noScene = -1;

    // What a slot points at. Word: a track's kit parameter 0..32 (machine knobs, filter, EQ, AM, mixer, LFOs) on the control clock.
    // TrackFx: a track's extension effect knob, lock code 64..71. Returns: a master returns knob (Echo, Gate Box, EQ, Dynamix) 0..31.
    // MmPage: a Monomachine track's page value (docs/MACHINES.md (Monomachine page locks) index 0..47: AMP, FLT, EFX 0..23, LFO speed / interlace / depth 24..47; the
    // LFO enumerations PAGE DEST TRIG WAVE MULT are not assignable).
    // Mixer (M17): a mixer parameter on the 0..127 knob grid, `id` indexes mixerTargets, `track` is the strip's track or the bus (the master ignores it).
    enum class Kind : uint8_t { None = 0, Word = 1, TrackFx = 2, Returns = 3, MmPage = 4, Mixer = 5 };

    constexpr size_t wordCount = 33;         // kit parameters 0..32 (0..23 and the nine extra LFO knobs)
    constexpr size_t returnsKnobCount = 32;
    constexpr uint8_t firstFxCode = 64, lastFxCode = 71;
    constexpr size_t mmPageCount = 48;
    // The LFO fields PAGE DEST TRIG WAVE MULT (0..4 of each eight) are enumerations: a morph between them would hop through values.
    constexpr bool mmPageMorphable(const size_t id) { return id < mmPageCount && (id < 24 || (id - 24) % 8 >= 5); }

    // The mixer parameters a slot may point at. domain 0 = a master id (fna_mixer_master), 1 = a channel strip id of the track (fna_mixer_strip), 2 = a bus
    // parameter (0 level, 1 pan). The slot's 0..127 knob spans lo..hi in real units; def is the value of a never-set parameter. The numbers repeat the rows of
    // fnaMixMasterFront.h / fnaMixStrip.h (the Session checks the ranges against them where it applies a write).
    // Performance FX (domain 3 and 4): the parameters of the effect that sits in a bus insert slot (domain 3: `track` = the bus, `slot` = the insert slot, `param` =
    // the registry id of the parameter in the kind's row, 0..7) or in a send-FX return (domain 4: `track` = the return, `param` = the registry id). The slot's 0..127 knob spans
    // the registry row's own min..max (linear), read from the kind that is in the slot when the write happens; a slot or id the kind does not have is ignored.
    // lo, hi and def are unused there.
    struct MixerTarget { uint8_t domain, param; float lo, hi, def; uint8_t slot = 0; };
    constexpr size_t busInsertSlots = 6, insertParamTargets = 8, returnParamTargets = 8, baseMixerTargets = 20, spaceTargets = 2;
    constexpr size_t mixerTargetCount = baseMixerTargets + busInsertSlots * insertParamTargets + returnParamTargets + spaceTargets;
    constexpr std::array<MixerTarget, baseMixerTargets> baseTargets{{
        {0, 1, -12.0f, 12.0f, 0.0f},    // 0  Volume dB
        {0, 3, -3.0f, 3.0f, 0.0f},      // 1  Foundation tilt dB
        {0, 6, -4.0f, 4.0f, 0.0f},      // 2  Tone bass
        {0, 7, -6.0f, 6.0f, 0.0f},      // 3  Tone mid
        {0, 8, -4.0f, 4.0f, 0.0f},      // 4  Tone treble
        {0, 9, -4.0f, 4.0f, 0.0f},      // 5  Tone presence
        {0, 18, 0.0f, 100.0f, 0.0f},    // 6  THD amount %
        {0, 23, 0.0f, 100.0f, 90.0f},   // 7  Comp Mix %
        {0, 34, 0.0f, 100.0f, 0.0f},    // 8  Stereo Enhance %
        {0, 36, 0.0f, 100.0f, 0.0f},    // 9  De-ess %
        {0, 40, -12.0f, 0.0f, 0.0f},    // 10 Output Trim dB
        {1, 0, -24.0f, 12.0f, 0.0f},    // 11 strip Trim dB
        {1, 2, -15.0f, 15.0f, 0.0f},    // 12 strip Low dB
        {1, 3, -15.0f, 15.0f, 0.0f},    // 13 strip Mid dB
        {1, 5, -15.0f, 15.0f, 0.0f},    // 14 strip High dB
        {1, 4, 300.0f, 5000.0f, 1000.0f},   // 15 strip Mid Hz
        {1, 6, 0.0f, 100.0f, 0.0f},     // 16 strip Comp %
        {1, 7, 0.0f, 100.0f, 100.0f},   // 17 strip Comp Mix %
        {2, 0, 0.0f, 127.0f, 100.0f},   // 18 bus level
        {2, 1, 0.0f, 127.0f, 64.0f},    // 19 bus pan
    }};
    constexpr std::array<MixerTarget, mixerTargetCount> buildMixerTargets()
    {
        std::array<MixerTarget, mixerTargetCount> all{};
        size_t n = 0;
        for(const auto& t : baseTargets) all[n++] = t;
        for(size_t slot = 0; slot < busInsertSlots; ++slot)   // 20..67: bus insert slot s, parameter id k = 20 + 8 s + k
            for(size_t k = 0; k < insertParamTargets; ++k) all[n++] = MixerTarget{3, uint8_t(k), 0.0f, 127.0f, 0.0f, uint8_t(slot)};
        for(size_t k = 0; k < returnParamTargets; ++k) all[n++] = MixerTarget{4, uint8_t(k), 0.0f, 127.0f, 0.0f, 0};   // 68..75: return parameter id k
        all[n++] = MixerTarget{1, 9, 0.0f, 100.0f, 0.0f};        // 76 strip Distance % (spatial depth, appended so the ids above stay)
        all[n++] = MixerTarget{1, 10, -100.0f, 100.0f, 0.0f};    // 77 strip Height %
        return all;
    }
    inline constexpr std::array<MixerTarget, mixerTargetCount> mixerTargets = buildMixerTargets();
    constexpr size_t busSlotLimit = 16;
    constexpr float mixerKnobOf(const MixerTarget& t, const float real)
    { return real <= t.lo ? 0.0f : real >= t.hi ? 127.0f : (real - t.lo) / (t.hi - t.lo) * 127.0f; }
    constexpr float mixerRealOf(const MixerTarget& t, const float knob) { return t.lo + (t.hi - t.lo) * (knob / 127.0f); }

    constexpr bool validTarget(const Kind kind, const size_t track, const size_t id, const size_t trackCount)
    {
        if(kind == Kind::Mixer)
            return id < mixerTargets.size() && (mixerTargets[id].domain == 0 ? track == 0 : mixerTargets[id].domain == 1 ? track < trackCount : track < busSlotLimit);   // domains 2, 3 (a bus) and 4 (a return, 16 of them)
        if(track >= trackCount && kind != Kind::Returns) return false;
        switch(kind)
        {
        case Kind::Word: return id < wordCount;
        case Kind::TrackFx: return id >= firstFxCode && id <= lastFxCode;
        case Kind::Returns: return id < returnsKnobCount;
        case Kind::MmPage: return mmPageMorphable(id);
        default: return false;
        }
    }

    struct Slot { Kind kind = Kind::None; uint8_t track = 0, id = 0; };

    // One change the host applies this block: the slot's parameter takes `value` (a whole knob 0..127). value == base releases it.
    struct Write { Kind kind = Kind::None; uint8_t track = 0, id = 0; float value = 0; };

    class Scenes
    {
    public:
        static constexpr uint8_t unset = 255;

        void reset() { *this = Scenes{}; }

        bool setSlot(const size_t slot, const Kind kind, const size_t track, const size_t id, const size_t trackCount)
        {
            if(slot >= slotCount) return false;
            if(kind == Kind::None) { clearSlot(slot); return true; }
            if(!validTarget(kind, track, id, trackCount)) return false;
            if(m_overriding[slot]) { m_release[slot] = m_slotAtOverride[slot]; m_overriding[slot] = false; }
            m_slots[slot] = {kind, uint8_t(kind == Kind::Returns ? 0 : track), uint8_t(id)};   // a master target has track 0 (validTarget)
            return true;
        }
        void clearSlot(const size_t slot)
        {
            if(slot >= slotCount) return;
            // A slot that was overriding is released by the next service (its value is kept for that).
            m_slots[slot].kind = Kind::None;
            if(m_overriding[slot]) m_release[slot] = m_slotAtOverride[slot];
            for(auto& scene : m_scene) scene[slot] = unset;
            for(auto& macro : m_dest) for(auto& d : macro) if(d.slot == slot) d.slot = unset;
        }
        // value 0..127, or a negative value to remove the scene's value for the slot (the slot then follows its base there).
        bool setSceneValue(const size_t scene, const size_t slot, const int value)
        {
            if(scene >= sceneCount || slot >= slotCount || value > 127) return false;
            m_scene[scene][slot] = value < 0 ? unset : uint8_t(value);
            return true;
        }
        // slot < 0 empties the destination. depth -127..127 knob steps at full macro.
        bool setMacroDest(const size_t macro, const size_t dest, const int slot, const int depth)
        {
            if(macro >= macroCount || dest >= macroDestCount || slot >= int(slotCount) || depth < -127 || depth > 127) return false;
            m_dest[macro][dest] = {slot < 0 ? unset : uint8_t(slot), int16_t(depth)};
            return true;
        }
        // Scenes A and B on the two ends of the crossfader; noScene (-1) leaves the end on the base values.
        bool setScenes(const int a, const int b)
        {
            if(a < -1 || b < -1 || a >= int(sceneCount) || b >= int(sceneCount)) return false;
            m_sceneA = a; m_sceneB = b;
            return true;
        }
        // E3: the XY pad. Scenes C and D are the two lower corners (A top-left, B top-right, C bottom-left, D bottom-right); noScene
        // leaves a corner on the base values. The crossfader is the x axis; y = 0 (the default) is the top edge, which is exactly the
        // A/B crossfade, so a project without corners renders as before.
        bool setCorners(const int a, const int b, const int c, const int d)
        {
            for(const int v : {a, b, c, d}) if(v < -1 || v >= int(sceneCount)) return false;
            m_sceneA = a; m_sceneB = b; m_sceneC = c; m_sceneD = d;
            return true;
        }
        bool setScenesLower(const int c, const int d)
        {
            if(c < -1 || d < -1 || c >= int(sceneCount) || d >= int(sceneCount)) return false;
            m_sceneC = c; m_sceneD = d;
            return true;
        }
        void setY(const unsigned value) { m_yTarget = std::min(value, 127u) / 127.0f; }
        [[nodiscard]] float y() const { return m_y; }
        [[nodiscard]] int sceneC() const { return m_sceneC; }
        [[nodiscard]] int sceneD() const { return m_sceneD; }
        void setCrossfader(const unsigned value) { m_crossUser = std::min(value, 127u) / 127.0f; retarget(); }
        // A p-lock of the crossfader (lock code 127) holds the position for the step; a negative value gives it back to the performer.
        void setCrossfaderLock(const int value) { m_crossLock = value < 0 ? -1.0f : std::min(value, 127) / 127.0f; retarget(); }
        bool setMacro(const size_t macro, const unsigned value)
        {
            if(macro >= macroCount) return false;
            m_macroTarget[macro] = std::min(value, 127u) / 127.0f;
            return true;
        }
        [[nodiscard]] float crossfader() const { return m_cross; }
        [[nodiscard]] float macro(const size_t i) const { return i < macroCount ? m_macro[i] : 0.0f; }
        [[nodiscard]] int sceneA() const { return m_sceneA; }
        [[nodiscard]] int sceneB() const { return m_sceneB; }
        [[nodiscard]] const Slot& slot(const size_t i) const { return m_slots[i]; }
        [[nodiscard]] int sceneValue(const size_t scene, const size_t slot) const
        { return scene < sceneCount && slot < slotCount && m_scene[scene][slot] != unset ? int(m_scene[scene][slot]) : -1; }

        // True when this block has anything to do: a managed slot, a slot to release, or a control still moving. When false the
        // caller does nothing at all.
        [[nodiscard]] bool busy() const   // any slot assigned or one to release
        {
            for(size_t i = 0; i < slotCount; ++i) if(m_slots[i].kind != Kind::None || m_release[i].kind != Kind::None) return true;
            return false;
        }

        // Called at the start of each 32-frame block (the control clock). `base(kind, track, id)` returns the base value of the
        // slot (the kit's own value, 0..127). Fills `out` with the writes of this block and returns their count. The crossfader
        // and the macros glide toward their targets (about 6 ms) so that a jump of a control is never a jump of a parameter.
        template<class Base>
        size_t service(Base&& base, std::array<Write, slotCount * 2>& out)
        {
            size_t count = 0;
            glide(m_cross, m_crossTarget);
            glide(m_y, m_yTarget);
            for(size_t m = 0; m < macroCount; ++m) glide(m_macro[m], m_macroTarget[m]);
            for(size_t i = 0; i < slotCount; ++i)
            {
                if(m_release[i].kind != Kind::None)
                {   // a slot removed while it overrode: put its base back once
                    const auto s = m_release[i];
                    m_release[i] = {};
                    const float b = base(s.kind, size_t(s.track), size_t(s.id));
                    out[count++] = {s.kind, s.track, s.id, std::round(std::clamp(b, 0.0f, 127.0f))};
                }
                const Slot s = m_slots[i];
                if(s.kind == Kind::None) { m_overriding[i] = false; continue; }
                const float b = std::round(std::clamp(float(base(s.kind, size_t(s.track), size_t(s.id))), 0.0f, 127.0f));
                const bool inA = m_sceneA >= 0 && m_scene[size_t(m_sceneA)][i] != unset;
                const bool inB = m_sceneB >= 0 && m_scene[size_t(m_sceneB)][i] != unset;
                float macroSum = 0; bool macroUsed = false;
                for(size_t m = 0; m < macroCount; ++m)
                    for(const auto& d : m_dest[m])
                        if(d.slot == i) { macroUsed = true; macroSum += float(d.depth) * m_macro[m]; }
                const bool inC = m_sceneC >= 0 && m_scene[size_t(m_sceneC)][i] != unset;
                const bool inD = m_sceneD >= 0 && m_scene[size_t(m_sceneD)][i] != unset;
                const bool managed = inA || inB || inC || inD || macroUsed;
                float value = b;
                if(managed)
                {
                    const float a = inA ? float(m_scene[size_t(m_sceneA)][i]) : b;
                    const float c = inB ? float(m_scene[size_t(m_sceneB)][i]) : b;
                    float top = a + (c - a) * m_cross;
                    if(m_y > 0.0f)
                    {   // the lower edge is C to D; y blends the two edges
                        const float lc = inC ? float(m_scene[size_t(m_sceneC)][i]) : b;
                        const float ld = inD ? float(m_scene[size_t(m_sceneD)][i]) : b;
                        top += ((lc + (ld - lc) * m_cross) - top) * m_y;
                    }
                    value = top + macroSum;
                    value = std::round(std::clamp(value, 0.0f, 127.0f));
                }
                const bool moved = managed && value != b;
                if(moved || m_overriding[i])
                {
                    out[count++] = {s.kind, s.track, s.id, moved ? value : b};
                    m_slotAtOverride[i] = s;
                }
                m_overriding[i] = moved;
            }
            return count;
        }

    private:
        static void glide(float& value, const float target)
        {
            const float d = target - value;
            value = std::fabs(d) < (1.0f / 512.0f) ? target : value + d * 0.25f;
        }
        struct Dest { uint8_t slot = unset; int16_t depth = 0; };
        std::array<Slot, slotCount> m_slots{};
        std::array<Slot, slotCount> m_slotAtOverride{}, m_release{};
        std::array<bool, slotCount> m_overriding{};
        std::array<std::array<uint8_t, slotCount>, sceneCount> m_scene = []
        { std::array<std::array<uint8_t, slotCount>, sceneCount> s{}; for(auto& a : s) a.fill(unset); return s; }();
        std::array<std::array<Dest, macroDestCount>, macroCount> m_dest{};
        int m_sceneA = noScene, m_sceneB = noScene, m_sceneC = noScene, m_sceneD = noScene;
        float m_y = 0, m_yTarget = 0;
        void retarget() { m_crossTarget = m_crossLock >= 0.0f ? m_crossLock : m_crossUser; }
        float m_cross = 0, m_crossTarget = 0, m_crossUser = 0, m_crossLock = -1.0f;
        std::array<float, macroCount> m_macro{}, m_macroTarget{};
    };

    // ---- Beat repeat and stutter on the master, synced to the sequencer ------------------------------------------------------
    // Records the master output continuously (internal 44.1 kHz grid, after Width). A key held down loops the last slice of
    // 1/4, 1/8, 1/16 or 1/32 of a beat; it starts on the next step of the sequencer that falls on the slice grid (at once when
    // the sequencer is stopped). STUTTER repeats the slice with a gate: only the first part of every repeat sounds. Short fades
    // at the loop seam and on entry and exit keep it free of clicks. Off, it only records.
    class BeatRepeat
    {
    public:
        static constexpr size_t capacity = size_t(1) << 18;       // 5.9 s at 44.1 kHz: a quarter note down to 40 BPM
        static constexpr size_t fade = 48;                         // frames of crossfade at entry, exit and the loop seam
        static constexpr int divisions = 4;                        // 1/4 1/8 1/16 1/32

        void prepare()
        {
            m_left.assign(capacity, 0.0f);
            m_right.assign(capacity, 0.0f);
            reset();
        }
        void reset()
        {
            // The recorded audio is not cleared (a reset may run on the audio thread): m_write counts frames since the reset and a
            // slice never reaches back past it.
            m_write = 0; m_state = State::Off; m_division = -1; m_gate = 127; m_stutter = false; m_wet = 0;
            m_lastStep = ~uint64_t(0); m_lastPlaying = false;
        }

        // division: 0..3 (1/4 .. 1/32) while the key is held, -1 off. gate 0..127 (127 = open); stutter gates the repeat.
        void set(const int division, const unsigned gate, const bool stutter)
        {
            m_gate = std::min(gate, 127u); m_stutter = stutter;
            if(division < 0 || division >= divisions) { m_division = -1; if(m_state != State::Off) m_state = State::Leaving; return; }
            if(division == m_division && m_state != State::Off && m_state != State::Leaving) return;
            m_division = division;
            m_state = State::Armed;
        }
        [[nodiscard]] bool active() const { return m_state != State::Off; }
        [[nodiscard]] bool repeating() const { return m_state == State::Repeating || m_state == State::Entering; }
        [[nodiscard]] static double sliceBeats(const int division) { return 1.0 / double(1 << division); }   // 1, 1/2, 1/4, 1/8

        // One 32-frame block of the master (in place). `step` is the sequencer's absolute step counter, `playing` its transport,
        // `stepFrames` the length of one step on this grid (the tempo and multiplier it runs at).
        void process(float* left, float* right, const size_t frames, const bool playing, const uint64_t step, const double stepFrames)
        {
            const bool stepNow = playing && (!m_lastPlaying || step != m_lastStep);
            m_lastPlaying = playing; m_lastStep = step;
            if(m_state == State::Armed)
            {
                const unsigned stepsPerSlice = unsigned(std::max(1.0, sliceBeats(m_division) * 4.0));
                if(!playing || (stepNow && step % stepsPerSlice == 0)) begin(stepFrames);
            }
            const size_t mask = capacity - 1;
            if(m_state == State::Off)
            {
                for(size_t n = 0; n < frames; ++n) { m_left[m_write & mask] = left[n]; m_right[m_write & mask] = right[n]; ++m_write; }
                return;
            }
            for(size_t n = 0; n < frames; ++n)
            {
                const float liveL = left[n], liveR = right[n];
                if(m_state == State::Entering || m_state == State::Repeating || m_state == State::Leaving)
                {
                    float rl = 0, rr = 0;
                    slice(rl, rr);
                    if(m_state == State::Entering) { m_wet += 1.0f / float(fade); if(m_wet >= 1.0f) { m_wet = 1.0f; m_state = State::Repeating; } }
                    else if(m_state == State::Leaving) { m_wet -= 1.0f / float(fade); if(m_wet <= 0.0f) { m_wet = 0.0f; m_state = State::Off; } }
                    left[n] = liveL + (rl - liveL) * m_wet;
                    right[n] = liveR + (rr - liveR) * m_wet;
                }
                m_left[m_write & mask] = liveL; m_right[m_write & mask] = liveR; ++m_write;
            }
        }

    private:
        enum class State : uint8_t { Off, Armed, Entering, Repeating, Leaving };

        // The slice is the last `length` frames before the engage point.
        void begin(const double stepFrames)
        {
            const double frames = std::max(stepFrames * 4.0 * sliceBeats(m_division), 64.0);
            m_length = size_t(std::min<double>(std::llround(frames), double(capacity - 2)));
            if(m_write < m_length) m_length = m_write;   // nothing recorded before the reset
            if(m_length < 64) { m_state = State::Off; return; }
            m_start = m_write - m_length;
            m_pos = 0;
            m_wet = 0;
            m_state = State::Entering;
        }
        // One output frame of the loop: faded at the seam, gated in STUTTER.
        void slice(float& l, float& r)
        {
            const size_t mask = capacity - 1;
            const size_t pos = m_pos;
            l = m_left[(m_start + pos) & mask];
            r = m_right[(m_start + pos) & mask];
            float gain = 1.0f;
            const size_t open = m_stutter ? std::max<size_t>(fade * 2, size_t(std::llround(double(m_length) * (0.06 + 0.94 * double(m_gate) / 127.0)))) : m_length;
            if(pos >= std::min(open, m_length)) gain = 0.0f;
            else
            {
                const size_t edge = std::min<size_t>(fade, std::min(open, m_length) / 2);
                if(pos < edge) gain = float(pos) / float(edge);
                else if(pos + edge >= std::min(open, m_length)) gain = float(std::min(open, m_length) - pos) / float(edge);
            }
            l *= gain; r *= gain;
            if(++m_pos >= m_length) m_pos = 0;
        }

        std::vector<float> m_left, m_right;
        size_t m_write = 0, m_start = 0, m_length = 1, m_pos = 0;
        State m_state = State::Off;
        int m_division = -1;
        unsigned m_gate = 127;
        bool m_stutter = false;
        float m_wet = 0;
        uint64_t m_lastStep = ~uint64_t(0);
        bool m_lastPlaying = false;
    };
}
