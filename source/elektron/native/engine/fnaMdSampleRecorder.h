#pragma once

#include "fnaMdSamplePlayer.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // Where a recorder writes: the same flat bank of packed words the player reads. startWord == 0 means "no RAM allocated"
    // (the recorder then releases its claim and does nothing). The recorder updates length and rate for the player's descriptor.
    struct MdSampleRecordTarget
    {
        uint32_t* bank = nullptr;
        uint64_t bankWords = 0;
        int64_t startWord = 0;
        int64_t capacity = 0;     // codes the host can give this recording (a capability limit, not a constant)
        int64_t length = 0;       // result: recorded codes, valid once published
        int32_t rate = 0;         // result: rate word w3 of the recording
    };

    // The RAM recorder RAM-R1..4, written from the recovered behaviour (docs/DSP-MD.md (MD sample player (ROM-nn, RAM-Pn) and RAM recorder (RAM-Rn): review record), "Recorder"). Every block it
    // mixes two stereo sources (the external input window and the internal mix window), filters, resamples to the recording rate,
    // companders to 12-bit codes, packs two codes per word and, while it owns the recording, appends them to the target. It
    // always produces a monitor block (the filtered signal times the cue levels). Integer words, 56-bit accumulators in int64.
    class MdSampleRecorder
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t windowLength = 64;    // one stereo block, interleaved
        using WordBlock = std::array<int32_t, blockLength>;
        using Window = std::array<int32_t, windowLength>;
        static constexpr size_t parameterCount = 8;   // MLEV MBAL ILEV IBAL CUE1 CUE2 LEN RATE
        using EffectiveWords = std::array<uint32_t, parameterCount>;
        static constexpr int64_t stagingBase = 0x135206, stagingWords = 0x500;

        struct Raw
        {
            int32_t mixLevel = 0, mixBalance = 0, inputLevel = 0, inputBalance = 0, cue1 = 0, cue2 = 0, length = 0, rate = 0x40000;
            int64_t limitFrames = -1;   // FNA extension: record length in frames (-1 = the LEN knob rules)
        };

        struct State
        {
            int64_t count = 0;          // y0b codes written
            int32_t done = 0;           // y0c
            int32_t cueDecay = 0x800000 - 0x1000000;   // y0d
            int32_t cueEnv = 0;         // y0e
            int64_t capacity = 0;       // y10
            int64_t pointer = 0;        // y19 staging or RAM word address of word 0
            int64_t limit = 0;          // y12
            int32_t rateWord = 0;       // y13
            int32_t filterHi = 0, filterLo = 0;     // y14:y15
            int32_t phaseHi = 0, phaseLo = 0;       // y16:y17
            int32_t carry = 0;          // y18
            int32_t ring = 0;           // y1c input ring pointer (kept for the host adapter)
            int64_t copyAddress = 0, copyCount = 0; // y1a, y1b
        };

        // ---- control law (the CPU writer of RAM-R1..4) ----
        static bool setControls(const EffectiveWords& w, Raw& raw)
        {
            for(const auto v : w) if(v > 16383) return false;
            const int64_t holdBase = ((int64_t(0x10266000) / 3000) * 60) >> 12;
            Raw r;
            r.mixLevel = int32_t((int64_t(w[0]) * w[0]) >> 5); r.mixBalance = int32_t(w[1]);
            r.inputLevel = int32_t((int64_t(w[2]) * w[2]) >> 5); r.inputBalance = int32_t(w[3]);
            r.cue1 = int32_t((int64_t(w[4]) * w[4]) >> 5); r.cue2 = int32_t((int64_t(w[5]) * w[5]) >> 5);
            r.length = int32_t((holdBase * w[6]) >> 7);
            if(w[7] > 0x3f00) r.rate = 0x40000;
            else
            {
                const int64_t q = (int64_t(w[7]) + 0x80) >> 5;
                r.rate = int32_t(int64_t(trxArith::pitchCoefficient(uint32_t(q & 127))) << ((q >> 7) + 3));
            }
            raw = r;
            return true;
        }

        bool prepare() { m_state = {}; m_staging.fill(0); m_prepared = true; return true; }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        void setRaw(const Raw& raw) { m_raw = raw; }
        [[nodiscard]] const Raw& raw() const { return m_raw; }
        [[nodiscard]] const State& state() const { return m_state; }
        State& mutableState() { return m_state; }
        [[nodiscard]] uint32_t stagingWord(int64_t address) const { return (address >= stagingBase && address < stagingBase + stagingWords) ? m_staging[size_t(address - stagingBase)] : 0u; }
        void setStagingWord(int64_t address, uint32_t v) { if(address >= stagingBase && address < stagingBase + stagingWords) m_staging[size_t(address - stagingBase)] = v & 0xffffff; }

        void setRingStart(int32_t v) { m_ringStart = v; }
        // The carried monitor word (X record word 0).
        [[nodiscard]] int32_t monitorCarry() const { return m_carryWord; }
        void setMonitorCarry(int32_t v) { m_carryWord = v; }
        // Machine change.
        void init() { m_state.ring = 0; m_state.filterHi = m_state.filterLo = 0; }

        // Trigger: starts a recording for recorder slot j. `track` identifies the claiming track.
        void trigger(MdSampleRecordTarget& target, int slot, int32_t ringStart)
        {
            using namespace trxArith;
            auto& s = m_state;
            const Raw& c = m_raw;
            s.pointer = stagingBase + 0x80 * slot;
            s.count = 0; s.phaseHi = s.phaseLo = 0; s.done = 0; s.carry = 0;
            target.length = 0;                     // the descriptor's length restarts at zero
            s.capacity = target.capacity;
            s.cueEnv = 0x7fffff; s.cueDecay = wrap24(0x800000);
            if(s.ring == 0) s.ring = ringStart;
            int64_t A = asl(mpy(c.length, c.rate), 5);
            int64_t B = int64_t(c.rate) * 16777216;
            if(c.limitFrames >= 0) A = c.limitFrames * 16777216;     // FNA extension: record length in frames, not the LEN knob
            const bool wide = s.capacity > 0x7fffff || (A >> 24) > 0x7fffff;
            if(wide)
            {
                // Beyond the 24-bit words of the original: the same rescale in exact integers (limit = capacity, rate scaled to fit).
                int64_t limit = A >> 24, rate = c.rate;
                if(limit > s.capacity && limit > 0) { rate = (rate * s.capacity) / limit; limit = s.capacity; }
                s.limit = limit; s.rateWord = int32_t(std::min<int64_t>(rate, 0x7fffff));
                return;
            }
            if(A - int64_t(s.capacity) * 16777216 > 0)
            {
                B = asl(int64_t(c.length) * 16777216, 3);
                const int32_t divisor = lim(B);
                B = int64_t(s.capacity) * 16777216 >> 5;
                bool carryFlag = false;
                for(int i = 0; i < 0x18; ++i) B = divStep(B, divisor, carryFlag);
                B = int64_t(sext24(int32_t(B & 0xffffff))) * 16777216;
                B = asl(B, 3);
                const int32_t x0 = lim(B);
                A = asl(mpy(c.length, x0), 5);
            }
            s.limit = lim(A); s.rateWord = lim(B);
        }

        // One block. `owner`: this recorder holds the recording claim. Returns false when no RAM was allocated (nothing written).
        bool render(const MdSampleTables& tables, MdSampleRecordTarget& target, bool owner, const Window& external, const Window& mix, WordBlock& out)
        {
            return renderImpl(tables, target, owner, external, mix, out);
        }

    private:
        static int64_t s56(int64_t v) { const uint64_t u = uint64_t(v) & ((uint64_t(1) << 56) - 1); return (u >> 55) ? int64_t(u) - (int64_t(1) << 56) : int64_t(u); }
        static int64_t asl(int64_t v, int n) { return s56(int64_t(uint64_t(v) << n)); }
        static int64_t mpy(int64_t a, int64_t b) { return 2 * a * b; }
        static int32_t lim(int64_t acc) { return trxArith::lim(acc); }
        static int32_t wrap24(int64_t v) { return trxArith::wrap24(v); }
        static int32_t a1(int64_t acc) { return trxArith::wrap24(acc >> 24); }
        static int32_t a0(int64_t acc) { return int32_t(acc & 0xffffff); }
        static int64_t at1(int64_t w) { return w * 16777216; }
        static int64_t sext24(int32_t w) { return w; }
        static int64_t pairOf(int64_t hi, int64_t lo) { return s56(hi * 16777216 + (lo & 0xffffff)); }
        static int64_t divStep(int64_t d, int32_t s, bool& carry)
        {
            const bool msbOld = (d >> 55) & 1;
            const bool c = msbOld != (((s >> 23) & 1) != 0);
            uint64_t shifted = (uint64_t(d) << 1) | (carry ? 1u : 0u); shifted &= ((uint64_t(1) << 56) - 1);
            const int64_t div = s; const uint64_t aligned = uint64_t(div) << 24;
            const uint64_t r = (c ? shifted + aligned : shifted - aligned) & ((uint64_t(1) << 56) - 1);
            carry = !((r >> 55) & 1);
            return s56(int64_t(r));
        }
        static int64_t clbOf(int64_t acc)
        {
            if(acc == 0) return 0;
            const uint64_t sh = uint64_t(acc) << 8;
            uint64_t val = (int64_t(sh) < 0) ? ~sh : sh; val |= 0xff;
            int bsr = 63; while(!(val & (uint64_t(1) << bsr))) --bsr;
            return at1(bsr - 54);
        }
        static int64_t normf(int64_t acc, uint32_t s)
        {
            s &= 0xffffff;
            if(!(s & 0x800000)) return acc >> int(s);
            const int neg = int((-int32_t(s | 0xff000000u)) & 0xffffff);
            return s56(int64_t(uint64_t(acc) << neg));
        }
        static int64_t mpysu(int64_t sgn, int64_t uns) { return 2 * sgn * (uns & 0xffffff); }

        struct Agu
        {
            uint32_t r = 0, m = 0xffffff;
            uint32_t step(int32_t delta)
            {
                const uint32_t old = r;
                if(m == 0xffffff) { r = (old + uint32_t(delta)) & 0xffffff; return old; }
                const uint32_t M = m + 1; uint32_t p2 = 1; while(p2 < M) p2 <<= 1;
                const int64_t base = old & ~(p2 - 1); int64_t nx = int64_t(old) + delta;
                if(nx > base + M - 1) nx -= M; else if(nx < base) nx += M;
                r = uint32_t(nx) & 0xffffff; return old;
            }
        };

        void putWord(MdSampleRecordTarget& target, int64_t address, uint32_t v)
        {
            if(address >= stagingBase && address < stagingBase + stagingWords) m_staging[size_t(address - stagingBase)] = v & 0xffffff;
            else if(target.bank && address >= 0 && uint64_t(address) < target.bankWords) target.bank[address] = v & 0xffffff;
        }
        uint32_t getWord(const MdSampleRecordTarget& target, int64_t address) const
        {
            if(address >= stagingBase && address < stagingBase + stagingWords) return m_staging[size_t(address - stagingBase)];
            return (target.bank && address >= 0 && uint64_t(address) < target.bankWords) ? target.bank[address] : 0u;
        }

        bool renderImpl(const MdSampleTables& t, MdSampleRecordTarget& target, bool owner, const Window& external, const Window& mixWin, WordBlock& out)
        {
            using namespace trxArith;
            auto& s = m_state;
            const Raw& c = m_raw;
            std::array<int32_t, 0x200> xs{};
            std::array<int32_t, 0x200> ys{};
            int64_t A = 0, B = 0, nA, nB;
            int32_t x0, x1, y0, y1;

            if(target.startWord == 0)
            {
                // no RAM allocated: the claim is released and the input ring restarts
                s.ring = m_ringStart;
                return false;
            }
            if(owner)
            {
                // the input ring pointer advances by one block (the host adapter supplies the windows)
                {
                    int64_t a = at1(s.ring) + at1(0x40);
                    if(a == at1(0x200)) a -= at1(0x100);
                    s.ring = lim(a);
                }
                // mix of the external window and the internal mix window into 32 words
                {
                    Agu r5{0x80, 3};
                    y1 = c.inputBalance; B = asl(mpy(0x408102, y1), 10);
                    A = at1(0x7fffff); int32_t ny1 = lim(B); A = s56(A - B); y1 = ny1;
                    y0 = lim(A); x0 = c.inputLevel; A = mpy(y0, x0); B = mpy(x0, y1);
                    y0 = lim(A); y1 = lim(B);
                    ys[r5.step(1)] = y0; ys[r5.step(1)] = y1;
                    y1 = c.mixBalance; B = asl(mpy(0x408102, y1), 10);
                    A = at1(0x7fffff); ny1 = lim(B); A = s56(A - B); y1 = ny1;
                    y0 = lim(A); x0 = c.mixLevel; A = -mpy(y0, x0); B = -mpy(x0, y1);
                    y1 = lim(A); y0 = lim(B);
                    ys[r5.step(1)] = y0; ys[r5.step(1)] = y1;
                    size_t e = 0, m = 0;
                    auto ext = [&]() { return e < windowLength ? external[e++] : 0; };
                    x0 = ext(); y0 = ys[r5.step(1)];
                    uint32_t r4 = 1;
                    for(int it = 0; it < 0x20; ++it)
                    {
                        nA = mpy(y0, x0); x0 = ext(); y0 = ys[r5.step(1)]; A = nA;
                        nA = s56(A + mpy(y0, x0)); x0 = mixWin[m++]; y0 = ys[r5.step(1)]; A = nA;
                        A = A >> 2;
                        nA = s56(A + mpy(y0, x0)); x0 = mixWin[m++]; y0 = ys[r5.step(1)]; A = nA;
                        nA = s56(A + mpy(y0, x0)); x0 = ext(); y0 = ys[r5.step(1)]; A = nA;
                        A = asl(A, 4);
                        ys[r4++] = lim(A);
                    }
                }
                // one-pole low-pass at the recording rate
                {
                    A = asl(at1(s.rateWord), 5);
                    B = pairOf(s.filterHi, s.filterLo);
                    x1 = lim(A); uint32_t r4 = 1, r5 = 1; x0 = ys[r4++];
                    for(int it = 0; it < 0x20; ++it)
                    {
                        nB = s56(B + mpy(x1, x0)); int32_t nx0 = lim(B); ys[r5++] = lim(B); B = nB; x0 = nx0;
                        nB = s56(B - mpy(x1, x0)); x0 = ys[r4++]; B = nB;
                    }
                    s.filterHi = a1(B); s.filterLo = a0(B);
                }
                // monitor carry: the last filtered sample of the previous block leads this block
                ys[0] = m_carryWord; m_carryWord = ys[0x20];
                // resampler phase list: increment 0x2000 / rate word per recorded sample
                {
                    B = at1(0x2000); bool cf = false;
                    for(int i = 0; i < 0x18; ++i) B = divStep(B, s.rateWord, cf);
                    B = at1(sext24(a0(B)));
                    B = B >> 0x12;
                    x1 = a1(B); x0 = wrap24(a0(B));
                    A = pairOf(s.phaseHi, s.phaseLo); B = 0;
                    uint32_t r0 = 0x80;
                    for(;;)
                    {
                        if(A - at1(0x20) >= 0) break;
                        xs[r0] = a1(A); ys[r0] = a0(A); ++r0;
                        A = s56(A + ((int64_t(x1) << 24) | (uint32_t(x0) & 0xffffff)));
                        B = s56(B + at1(1));
                        if(r0 >= 0x100) break;
                    }
                    A = s56(A - at1(0x20));
                    s.phaseHi = a1(A); s.phaseLo = a0(A);
                    const int64_t count = a1(B);
                    uint32_t r5 = 0xa0;
                    A = B; A = s56(A + at1(1)); A = A >> 1;
                    if(s.count & 1) ys[r5++] = s.carry;
                    xs[0xff] = a1(A); ys[0xff] = int32_t(count);
                    for(int64_t i = 0; i < count; ++i)
                    {
                        uint32_t r4 = uint32_t(xs[0x80 + i]) & 0xffffff; y0 = ys[0x80 + i];
                        y1 = ys[r4++];
                        A = mpysu(-int64_t(y1), y0);
                        A = s56(A + at1(y1));
                        A = s56(A + at1(y1)); y1 = ys[r4++];
                        A = s56(A + mpysu(y1, y0));
                        A = A >> 1;
                        ys[r5++] = lim(A);
                    }
                    ys[r5++] = 0;
                    s.carry = lim(A);
                }
                // compand to 12-bit codes
                {
                    uint32_t r4 = 0xa0, r0 = 0;
                    B = at1(ys[r4++]); B = s56(B < 0 ? -B : B); A = at1(ys[r4++]);
                    for(int it = 0; it < 0x10; ++it)
                    {
                        nA = s56(A < 0 ? -A : A); xs[r0++] = lim(B); A = nA;
                        B = at1(ys[r4++]);
                        nB = s56(B < 0 ? -B : B); xs[r0++] = lim(A); B = nB;
                        A = at1(ys[r4++]);
                    }
                    uint32_t r1 = 0x20; r4 = 0xa0; r0 = 0;
                    x1 = 0x1bc8a0; y0 = 0x49b65e;
                    for(int it = 0; it < 0x20; ++it)
                    {
                        x0 = xs[r0++]; A = mpy(y0, x0);
                        B = clbOf(A);
                        A = normf(A, uint32_t(a1(B)) & 0xffffff);
                        y1 = 0x400; x0 = lim(A); A = mpy(x0, y1);
                        const uint32_t n3 = uint32_t(lim(A)) & 0xffffff;
                        A = at1(n3 < 0x400 ? t.expand[0xe00 + n3] : 0);
                        A = A >> 0x17; A = s56(A + B); A = asl(A, 0x14);
                        A = s56(A + at1(0x600000));
                        y1 = 0x58b90c; x0 = lim(A); B = mpy(x0, y1);
                        A = at1(x1); x0 = lim(B); B = mpy(x1, x0); B = asl(B, 3);
                        A = s56(A + B); B = at1(ys[r4++]);
                        if(B < 0) A = s56(-A);
                        A = A >> 0xc;
                        xs[r1++] = a1(A);
                    }
                    r4 = 0xa0; uint32_t r5 = 0x9f; r0 = 0; r1 = 0x20; x1 = 0x37914; y1 = 0x4000;
                    y0 = ys[r4++];
                    for(int it = 0; it < 0x20; ++it)
                    {
                        nB = mpy(y1, y0); A = at1(xs[r0++]); ys[r5++] = lim(B); B = nB;
                        x0 = xs[r1++];
                        if(A - at1(x1) >= 0) B = at1(x0);
                        B = s56(B + at1(0x800));
                        y0 = ys[r4++];
                    }
                    ys[r5++] = lim(B);
                }
                // append to the recording
                {
                    int64_t r0 = s.pointer + (s.count >> 1);
                    bool finish = s.done != 0;
                    if(!finish)
                    {
                        const int64_t total = s.count + ys[0xff];
                        if(total >= s.limit) finish = true;
                        else s.count = total;
                    }
                    if(finish)
                    {
                        s.done = 0x010000; s.cueDecay = wrap24(0x866666);
                    }
                    else
                    {
                        uint32_t r4 = 0xa0;
                        s.copyAddress = r0; s.copyCount = xs[0xff];
                        for(int64_t i = 0; i < xs[0xff]; ++i)
                        {
                            const int32_t hi = ys[r4++]; const int32_t lo = ys[r4++];
                            putWord(target, r0++, (uint32_t(hi & 0xfff) << 12) | uint32_t(lo & 0xfff));
                        }
                    }
                }
                // publish: the player's descriptor, and (once) the staged words move to the RAM area
                {
                    const int64_t need = int64_t(s.rateWord) * 0x1000 + at1(9);
                    if(!(at1(s.count) - need < 0))
                    {
                        target.length = s.count; target.rate = s.rateWord;
                        if(s.pointer >= stagingBase && !(s.pointer > 0x135406))	// still staged: a recording in place moves no more
                        {
                            const int64_t from = s.pointer, to = target.startWord;
                            s.pointer = to;
                            const int64_t words = (s.count >> 1) + 1;
                            for(int64_t i = 0; i < words; ++i) putWord(target, to + i, getWord(target, from + i));
                        }
                    }
                }
            }
            // monitor / cue
            {
                x0 = c.cue1; x1 = c.cue2; y1 = s.cueEnv;
                A = mpy(y1, x1); y0 = s.cueDecay; B = -mpy(y1, y0);
                x1 = lim(A); s.cueEnv = lim(B);
                uint32_t r4 = 0;
                y0 = ys[r4++];
                for(size_t it = 0; it < blockLength; ++it)
                {
                    A = mpy(y0, x0);
                    nA = s56(A + mpy(x1, y0)); y0 = ys[r4++]; A = nA;
                    out[it] = lim(A);
                }
            }
            return true;
        }

        Raw m_raw{};
        State m_state{};
        std::array<uint32_t, stagingWords> m_staging{};
        int32_t m_ringStart = 0x100, m_carryWord = 0;
        bool m_wide = false;
        bool m_prepared = false;
    };
}
