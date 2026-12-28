#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace fna
{
    // The Machinedrum OS 1.63 CTR machines: a track that sounds nothing and writes other parameters. Independent implementation of the
    // behaviour recovered from the firmware on the emulated CPU (docs/DSP-MD.md (MID and CTR machines (review record)), private evidence temp/md-ctr-gate).
    //   CTR-AL  the 24 knobs of the track are the 24 parameters of all other tracks of the group
    //   CTR-8P  eight assignable shortcuts: knob i (0..7) writes parameter PAi of track TRi (kit parameters 8 + 2i, 9 + 2i)
    //   CTR-RE / CTR-GB / CTR-EQ / CTR-DX  knobs 0..7 are the eight values of the Rhythm Echo, Gate Box, master EQ and Dynamix
    // The writes go through a sink (the engine's control path): read(track, param), eligible(track, param), write(track, param, value),
    // writeFx(fx, param, value). The model decides what is written and when in the machine's life; the engine decides the frame
    // (one sequencer tick before the trig plus 12 frames, a live knob at once).
    enum class CtrKind : uint8_t { All, EightP, Echo, GateBox, Eq, Dynamix };

    class MdCtrlTrack
    {
    public:
        static constexpr unsigned paramCount = 24, groupSize = 16;
        // The master effect numbering of the kit (mdSetMasterFx): 0 Gate Box, 1 Rhythm Echo, 2 EQ, 3 Dynamix.
        static constexpr unsigned fxOf(const CtrKind k) { return k == CtrKind::GateBox ? 0 : k == CtrKind::Echo ? 1 : k == CtrKind::Eq ? 2 : 3; }
        static constexpr bool isFx(const CtrKind k) { return k == CtrKind::Echo || k == CtrKind::GateBox || k == CtrKind::Eq || k == CtrKind::Dynamix; }

        void setup(const CtrKind kind, const unsigned selfTrack)
        {
            m_kind = kind; m_self = selfTrack; m_locked = m_lastLocked = m_dirty = 0;
        }
        [[nodiscard]] CtrKind kind() const { return m_kind; }
        [[nodiscard]] unsigned self() const { return m_self; }
        void setParam(const unsigned p, const unsigned v) { if(p < paramCount) m_param[p] = uint8_t(std::min(v, 127u)); }
        [[nodiscard]] unsigned param(const unsigned p) const { return p < paramCount ? m_param[p] : 0; }
        [[nodiscard]] unsigned effective(const unsigned p) const { return p >= paramCount ? 0 : (m_locked >> p & 1u) ? m_lock[p] : m_param[p]; }
        void clearLocks() { m_locked = 0; }
        void lock(const unsigned p, const unsigned v) { if(p < paramCount) { m_lock[p] = uint8_t(std::min(v, 127u)); m_locked |= 1u << p; } }

        // The sequencer started: every parameter that has a lock somewhere in the pattern is written with its kit value (the baseline the
        // locks are restored to).
        template<class Sink> void start(const uint32_t lockRows, Sink& sink)
        {
            m_lastLocked = 0; m_locked = 0; m_dirty = 0;
            writeSet(lockRows, sink);
        }

        // A trig: the locks of the step (set before) are written, and so is every parameter a lock released since the last trig and every
        // parameter turned live since (the value the track holds replaces the accumulated relative moves).
        template<class Sink> void trigger(Sink& sink)
        {
            const uint32_t set = m_locked | m_lastLocked | m_dirty;
            m_lastLocked = m_locked;
            m_dirty = 0;
            writeSet(set, sink);
        }

        // A live knob turn. CTR-AL moves the same parameter of every other track by the same amount (clamped 0..127) and remembers to write
        // the true value at the next trig; the others write the value itself.
        template<class Sink> void edit(const unsigned p, const unsigned v, Sink& sink)
        {
            if(p >= paramCount) return;
            const int delta = int(std::min(v, 127u)) - int(m_param[p]);
            setParam(p, v);
            if(m_kind == CtrKind::All)
            {
                for(const unsigned t : groupTracks())
                    if(t != m_self && sink.eligible(t, p))
                        sink.write(t, p, unsigned(std::clamp(int(sink.read(t, p)) + delta, 0, 127)));
                m_dirty |= 1u << p;
            }
            else writeOne(p, effective(p), sink);
        }

    private:
        struct Range
        {
            unsigned a, b;
            struct It { unsigned v; unsigned operator*() const { return v; } It& operator++() { ++v; return *this; } bool operator!=(const It& o) const { return v != o.v; } };
            It begin() const { return {a}; }
            It end() const { return {b}; }
        };
        [[nodiscard]] Range groupTracks() const { const unsigned first = m_self / groupSize * groupSize; return {first, first + groupSize}; }

        template<class Sink> void writeSet(const uint32_t set, Sink& sink)
        {
            for(unsigned p = 0; p < paramCount; ++p)
                if(set >> p & 1u) writeOne(p, effective(p), sink);
        }
        template<class Sink> void writeOne(const unsigned p, const unsigned v, Sink& sink)
        {
            switch(m_kind)
            {
            case CtrKind::All:
                for(const unsigned t : groupTracks())
                    if(t != m_self && sink.eligible(t, p)) sink.write(t, p, v);
                break;
            case CtrKind::EightP:
                if(p < 8)
                {
                    const unsigned track = groupTracks().a + std::min(effective(8 + 2 * p), 15u);
                    const unsigned target = std::min(effective(9 + 2 * p), 23u);
                    sink.write(track, target, v);
                }
                break;
            default:
                if(p < 8) sink.writeFx(fxOf(m_kind), p, v);
                break;
            }
        }

        CtrKind m_kind = CtrKind::All;
        unsigned m_self = 0;
        std::array<uint8_t, paramCount> m_param{}, m_lock{};
        uint32_t m_locked = 0, m_lastLocked = 0, m_dirty = 0;
    };
}
