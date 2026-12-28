#pragma once

#include "fnaTrxArith.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace fna
{
    // The data of the sample player (docs/DSP-MD.md (MD sample player (ROM-nn, RAM-Pn) and RAM recorder (RAM-Rn): review record)). Borrowed; one set serves every track.
    //   law      T: unsigned 16-bit PCM -> 12-bit code (65536 entries; used by the import conversion only)
    //   expand   E: 12-bit code -> signed 24-bit sample (4096 entries)
    //   interp   7 taps x 224 phases, word [224 * tap + phase] (1568 entries)
    //   brr      CPU table of the bit-reduction knob (128 entries)
    //   filters  7 half-band FIR words, the extra FIR tap, the two all-pass coefficients (10 entries)
    struct MdSampleTables
    {
        const uint16_t* law = nullptr;
        const int32_t* expand = nullptr;
        const int32_t* interp = nullptr;
        const int32_t* brr = nullptr;
        const int32_t* filters = nullptr;
        [[nodiscard]] bool valid() const { return law && expand && interp && brr && filters; }
    };

    // Where a sample lives. The packed bank is a flat array of 24-bit words, two 12-bit codes per word (first sample
    // in the high half). Lengths, positions and loop points are 64-bit: the original's 24-bit limits are not
    // constants of this player (see "Width" in docs/DSP-MD.md (MD sample player (ROM-nn, RAM-Pn) and RAM recorder (RAM-Rn): review record)). startWord == 0 means "no sample".
    // The streamed form of a sample's words (docs/STREAMING.md S3, fnaMdStream.h): the player asks for a run of word addresses before it reads them and reads them through `word`.
    // `window` is called once per run (forward: `count` words from `first`; reverse: `count` words ending at `first + count - 1`), `beginBlock` / `endBlock` bracket a render.
    // All three run on the render thread and must not allocate, lock or read a file.
    struct MdWordProvider
    {
        virtual ~MdWordProvider() = default;
        virtual void beginBlock() = 0;
        virtual void window(int64_t first, int64_t count, bool reverse) = 0;
        virtual uint32_t word(int64_t address) const = 0;
        virtual void endBlock(int32_t* block32) = 0;   // may fade a starved block (live)
    };

    struct MdSampleSource
    {
        MdWordProvider* provider = nullptr;   // a streamed sample: bank / bankWords are unused
        int32_t streamId = -1; int64_t streamWords = 0;   // set by the bank for a streamed slot; the engine attaches the provider

        const uint32_t* bank = nullptr;
        uint64_t bankWords = 0;
        int64_t startWord = 0;
        int64_t length = 0;      // samples
        int64_t loop = -1;       // loop start in samples, negative = no loop
        int32_t rate = 0;        // rate scale w3 = 2^18 * fs / 44100, at most 2^18 (4x faster than native is the widest ring)
    };

    // The shared sample player of ROM-01..48 and RAM-P1..4, written from the recovered behaviour. Integer words of
    // 24 bits, 56-bit accumulators in int64. The arithmetic of every sample is the original's; positions, lengths and
    // loop points are wide. While every length is within 24 bits the saturations and wraps of the original words are
    // reproduced (so states that the original could reach behave identically); longer samples use the same formulas
    // without those narrow words.
    class MdSamplePlayer
    {
    public:
        static constexpr size_t blockLength = 32;
        using WordBlock = std::array<int32_t, blockLength>;
        static constexpr int64_t narrowLimit = 0x7fffff;

        enum class Variant { Rom1To24, Rom25To48AndRam };   // the two CPU control writers

        // The CPU control words y1..y9 (signed 24-bit) plus the optional fine position extension (FNA, not in the original).
        struct Raw
        {
            int32_t pitch = 0, decay = 0x800000 - 0x1000000, start = 0, hold = 0, end = 0x400000, brr6 = 0, brr7 = 0, retrigCount = 0, retrigTime = 0x44;
            int64_t startFrame = -1, endFrame = -1;   // fine position in sample frames, -1 = off (the original START/END words rule)
        };
        static constexpr size_t parameterCount = 8;     // PTCH DEC HOLD BRR STRT END RTRG RTIM
        using EffectiveWords = std::array<uint32_t, parameterCount>;

        // The player's state (the voice record). Words are signed 24-bit unless 64-bit.
        struct State
        {
            int32_t index = 0;                 // y0f descriptor index
            int64_t posInt = 0; int32_t posFrac = 0;     // y10, y11
            int64_t start = 0;                 // y12 start word address, 0 = inactive
            int64_t lastLength = 0;            // y13
            int64_t loop = -1;                 // y14
            int32_t peak = 0, decayNow = 0;    // y15 (peak reload), y17 (decay coefficient installed)
            int32_t rate = 0;                  // y16
            int32_t hold = 0;                  // y18
            int64_t endPos = 0;                // y19
            int32_t retrigTimer = 0, retrigDone = 0;    // y1a, y1b
            int64_t workLength = 0;            // y1c
            std::array<int32_t, 4> lattice{};  // y1d..y20
            int32_t direction = 0;             // y21
            int32_t stopped = 0x010000;        // y22
            int64_t startPos = 0;              // y24
            int32_t endLatched = 0;            // y25
            int32_t triggerPending = 0;        // y26
            int32_t retrigInterval = 0;        // y27
            int32_t flags = 0;                 // y28
            int32_t stoppedAtTrigger = 0;      // y29
            int32_t peakB = 0, decayB = 0;     // y2a, y2b
            int32_t reload = 0;                // y2c
            std::array<int32_t, 4> env{};      // y2d..y30
            int32_t retrigLatched = 0;         // y0e
            std::array<int32_t, 27> history{}; // X record words 0..0x1a
        };

        // ---- CPU control laws (docs/DSP-MD.md (MD sample player (ROM-nn, RAM-Pn) and RAM recorder (RAM-Rn): review record), "Control laws") ----
        static bool setControls(Variant variant, const EffectiveWords& w, const MdSampleTables& tables, Raw& raw)
        {
            using namespace trxArith;
            if(!tables.brr) return false;
            for(const auto v : w) if(v > 16383) return false;
            const int64_t w0 = w[0], w1 = w[1], w2 = w[2], w3 = w[3], w4 = w[4], w5 = w[5], w6 = w[6], w7 = w[7];
            Raw r = raw;
            // PTCH
            int64_t p;
            if(w0 <= 0xdff) p = int64_t(pitchCoefficient(uint32_t((w0 / 28) & 127))) << 8;
            else if(w0 <= 0x31ff) p = int64_t(pitchCoefficient(uint32_t(((w0 * 128 - 0x70000) / 0x1200) & 127))) << ((w0 - 0xe00) / 0x1200 + 9);
            else p = int64_t(pitchCoefficient(uint32_t(((w0 * 128 - 0x190000) / 0xe00) & 127))) << ((w0 - 0x3200) / 0xe00 + 11);
            r.pitch = wrap24(p);
            // DEC
            r.decay = w1 > 0x3f40 ? wrap24(0x800000) : -int32_t(decayCoefficient(uint32_t(((w1 * 4) / 3 >> 6) + 100)));
            // HOLD (K = 3000)
            const int64_t holdBase = ((int64_t(0x10266000) / 3000) * 60) >> 12;
            r.hold = wrap24((holdBase * w2) >> (variant == Variant::Rom1To24 ? 8 : 7));
            // STRT, END
            r.start = wrap24(variant == Variant::Rom1To24 ? (w4 * w4) >> 5 : (w4 << 9) & 0x1fffe00);
            r.end = w5 > 0x3f40 ? 0x400000 : wrap24(variant == Variant::Rom1To24 ? (w5 * w5) >> 6 : w5 << 8);
            // BRR
            const int64_t t = tables.brr[w3 >> 7];
            const int64_t e0 = ((t * 128) / 0x2281) & 127, e1 = t / 0x2281;
            const int64_t y7 = (int64_t(pitchCoefficient(uint32_t(e0))) << e1) >> 6;
            r.brr7 = wrap24(y7);
            r.brr6 = y7 != 0 ? wrap24(int64_t(0x4000000) / y7) : 0;
            // RTRG
            r.retrigCount = w6 > 0x3f40 ? 0x7f0000 : w6 <= 0x1fff ? int32_t((w6 + 0x40) >> 7) : int32_t(((w6 * w6) >> 21) + 0x20);
            // RTIM
            int64_t y9;
            if(w7 <= 0x1fff) y9 = (holdBase * w7) >> 11;
            else
            {
                const int64_t d = ((w7 * 128) / 127) >> 5;
                const int64_t v = int64_t(pitchCoefficient(uint32_t(d & 127))) >> (5 - (d >> 7));
                const int64_t q = (63 * 15 * 7 * (v * 160)) / 3000;
                y9 = (60 * q) >> 10;
            }
            r.retrigTime = int32_t(y9 > 0x43 ? y9 : 0x44);
            r.retrigTime = wrap24(r.retrigTime);
            raw = r;
            return true;
        }
        static bool fromKnobs(Variant variant, const std::array<double, parameterCount>& knobs, const MdSampleTables& tables, Raw& raw)
        {
            EffectiveWords w{};
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!(knobs[i] >= 0 && knobs[i] <= 127 && knobs[i] == double(uint32_t(knobs[i])))) return false;
                w[i] = uint32_t(knobs[i]) * 128;
            }
            return setControls(variant, w, tables, raw);
        }
        // FNA defaults: PTCH 64 (native speed region), DEC 127 (no decay), HOLD 0, BRR 0, START 0, END 127, RTRG 0, RTIM 0.
        static constexpr std::array<double, parameterCount> defaultKnobs() { return {64, 127, 0, 0, 0, 127, 0, 0}; }

        // ---- lifecycle ----
        bool prepare() { m_state = {}; m_prepared = true; return true; }
        [[nodiscard]] bool prepared() const { return m_prepared; }
        void setRaw(const Raw& raw) { m_raw = raw; }
        [[nodiscard]] const Raw& raw() const { return m_raw; }
        [[nodiscard]] const State& state() const { return m_state; }
        State& mutableState() { return m_state; }
        void setForceWide(bool on) { m_forceWide = on; }

        // Machine-change initialisation for descriptor index k.
        void init(int32_t index)
        {
            auto& s = m_state;
            s.index = index; s.stopped = 0x010000;
            s.posInt = 0; s.posFrac = 0;
            s.env = {}; s.history = {}; s.lattice = {};
        }

        // Trigger: returns true when the sample is empty (the player retries every block and renders silence).
        bool trigger(const MdSampleSource& src) { int32_t x0 = 0; return doTrigger(src, x0); }

        // One 32-sample block.
        void render(const MdSampleTables& tables, const MdSampleSource& src, WordBlock& out)
        {
            m_wide = m_forceWide || src.length > narrowLimit || m_state.workLength > narrowLimit;
            Work w;
            if(src.provider) src.provider->beginBlock();
            if(control(src, w)) { out.fill(0); if(src.provider) src.provider->endBlock(out.data()); return; }
            synthesise(tables, src, w, out);
            if(src.provider) src.provider->endBlock(out.data());
        }

        // the 12-bit code expansion used by the renderer and by tests
        static int32_t expandCode(const MdSampleTables& t, uint32_t code) { return t.expand[code & 0xfff]; }

    private:
        struct Work
        {
            std::array<int32_t, 0x100> x{};   // address / sample ring and scratch
            int64_t frac0 = 0;                // fraction of the block-start position (of -position when reversed)
            int64_t step = 0;                 // 24.24 step per interpolation point
        };

        // 56-bit accumulator vocabulary
        static int64_t s56(int64_t v) { const uint64_t u = uint64_t(v) & ((uint64_t(1) << 56) - 1); return (u >> 55) ? int64_t(u) - (int64_t(1) << 56) : int64_t(u); }
        static int64_t asl(int64_t v, int n) { return s56(int64_t(uint64_t(v) << n)); }
        static int32_t a1(int64_t acc) { return trxArith::wrap24(acc >> 24); }
        static int32_t a0(int64_t acc) { return int32_t(acc & 0xffffff); }
        static int64_t at1(int64_t w) { return w * 16777216; }
        static int64_t pairOf(int64_t hi, int64_t lo) { return s56(hi * 16777216 + (lo & 0xffffff)); }
        static int64_t rnd(int64_t acc)
        {
            const int64_t lo = acc & 0xffffff;
            int64_t r = (acc + 0x800000) & ~int64_t(0xffffff);
            if(lo == 0x800000) r &= ~(int64_t(1) << 24);
            return s56(r);
        }
        static int64_t mpy(int64_t a, int64_t b) { return 2 * a * b; }
        static int32_t lim(int64_t acc) { return trxArith::lim(acc); }
        static int64_t clamp48(int64_t v) { const int64_t hi = (int64_t(1) << 47) - 1, lo = -(int64_t(1) << 47); return v > hi ? hi : v < lo ? lo : v; }

        // Word stores: the original saturates (lim) or wraps (a1) to 24 bits; lengths beyond 24 bits are stored whole.
        int64_t sat(int64_t v) const { return m_wide ? v : (v > 0x7fffff ? 0x7fffff : v < -0x800000 ? -0x800000 : v); }
        int64_t wrp(int64_t v) const { return m_wide ? v : trxArith::wrap24(v); }
        int64_t pairClamp(int64_t v) const { return m_wide ? v : clamp48(v); }
        int32_t word(int32_t v) const { return v; }

        bool doTrigger(const MdSampleSource& src, int32_t& x0)
        {
            auto& s = m_state;
            s.start = src.startWord;
            x0 = trxArith::wrap24(src.startWord);
            s.rate = src.rate;
            const bool empty = src.length == 0;
            if(!empty)
            {
                s.workLength = sat(src.length); s.triggerPending = 1;
                x0 = s.stopped; s.stoppedAtTrigger = s.stopped;
                s.hold = 0; s.stopped = 0;
            }
            s.reload = empty ? 1 : 0;
            return empty;
        }

        uint32_t bankWord(const MdSampleSource& src, int64_t a) const
        {
            if(src.provider) return src.provider->word(a) & 0xffffff;
            return (a >= 0 && uint64_t(a) < src.bankWords && src.bank) ? (src.bank[a] & 0xffffff) : 0x7ff7ffu;
        }

        // 12-bit code addresses, written to the address ring as 0x146000 + code
        static constexpr int32_t codeBase = 0x146000;
        struct Ring
        {
            std::array<int32_t, 0x100>& x;
            void put(int64_t& at, int32_t v) { if(at >= 0 && at < 0x100) x[size_t(at)] = v; ++at; }
            int32_t get(int64_t at) const { return (at >= 0 && at < 0x100) ? x[size_t(at)] : 0; }
        };
        void unpackForward(const MdSampleSource& src, Ring& ring, int64_t& at, int64_t wordAddr, bool odd, int64_t pairs) const
        {
            if(src.provider) src.provider->window(wordAddr, pairs + 3, false);
            if(odd) ring.put(at, codeBase | int32_t(bankWord(src, wordAddr++) & 0xfff));
            uint32_t w = bankWord(src, wordAddr++);
            for(int64_t i = 0; i < pairs; ++i)
            {
                ring.put(at, codeBase | int32_t((w >> 12) & 0xfff));
                ring.put(at, codeBase | int32_t(w & 0xfff));
                w = bankWord(src, wordAddr++);
            }
        }
        void unpackReverse(const MdSampleSource& src, Ring& ring, int64_t& at, int64_t wordAddr, bool odd, int64_t pairs) const
        {
            if(src.provider) src.provider->window(wordAddr - pairs - 2, pairs + 3, true);
            if(!odd) ring.put(at, codeBase | int32_t((bankWord(src, wordAddr--) >> 12) & 0xfff));
            uint32_t w = bankWord(src, wordAddr--);
            for(int64_t i = 0; i < pairs; ++i)
            {
                ring.put(at, codeBase | int32_t(w & 0xfff));
                const uint32_t hiWord = w;
                w = bankWord(src, wordAddr--);
                ring.put(at, codeBase | int32_t((hiWord >> 12) & 0xfff));
            }
        }

        // Part 1 of a block: control words, position, direction, retrigger, address ring. Returns true for a silent block.
        bool control(const MdSampleSource& src, Work& work)
        {
            using namespace trxArith;
            auto& s = m_state;
            const Raw& c = m_raw;
            int32_t x0 = 0x20;   // the dispatcher's x0 at the call
            if(s.reload != 0)
            {
                if(doTrigger(src, x0)) return true;
            }
            if(s.stopped == 0)
            {
                const int64_t len = src.length;
                s.lastLength = sat(len);
                const int64_t previous = s.workLength;
                s.workLength = sat(len >= previous ? len : previous);
                if(s.workLength != len)
                {
                    const int64_t pos = s56(at1(s.posInt) + s.posFrac);
                    if(pos - at1(len) < 0) { s.stopped = 0x010000; s.start = 0; return true; }
                }
                if(s.triggerPending != 0)
                {
                    s.retrigInterval = c.retrigTime; s.retrigDone = 0; s.retrigTimer = 0; s.triggerPending = 0;
                    s.flags = x0;
                    s.decayNow = wrap24(0x800000); s.decayB = wrap24(0x800000);
                    s.peak = 0x7fffff; s.peakB = 0x7fffff;
                    s.endLatched = c.end;
                    s.loop = src.loop < 0 ? -1 : src.loop;
                    s.rate = src.rate;
                    s.retrigLatched = c.retrigCount;
                    int64_t first = sat(mpy(c.start, s.workLength) >> 24);
                    if(c.startFrame >= 0) first = std::min<int64_t>(c.startFrame, std::max<int64_t>(s.workLength - 1, 0));
                    s.posInt = wrp(first);
                }
            }
            if(s.start == 0) return true;

            const int64_t L = s.workLength;
            const int64_t startAcc = mpy(c.start, L);
            const int64_t endAcc = asl(mpy(L, s.endLatched), 1);
            s.startPos = sat(startAcc >> 24);
            s.endPos = sat(endAcc >> 24);
            const int64_t diff = s56(endAcc - startAcc);
            const int64_t diffWord = sat(diff >> 24);
            const int64_t dirAcc = s56(asl(at1(c.end), 1) - at1(c.start));
            s.direction = lim(dirAcc);
            const bool forward = dirAcc >= 0;
            int64_t endPos = s.endPos;
            if(forward) { if(diffWord < 0) endPos = L - 1; }
            else if(diffWord >= 0) endPos = 0;
            s.endPos = sat(endPos);
            if(c.startFrame >= 0 || c.endFrame >= 0)
            {
                const int64_t top = std::max<int64_t>(L - 1, 0);
                const int64_t sp = c.startFrame >= 0 ? std::min(c.startFrame, top) : s.startPos;
                const int64_t ep = c.endFrame >= 0 ? std::min(c.endFrame, top) : s.endPos;
                s.startPos = sp; s.endPos = ep; s.direction = ep < sp ? -1 : 1;
            }

            // hold, then the decay coefficient is installed
            {
                const int64_t t = int64_t(s.hold) + 0x20;
                if(t >= 0)
                {
                    s.hold = int32_t(lim(at1(t)));
                    if(t - c.hold >= 0) s.decayNow = c.decay;
                }
            }

            // step per interpolation point and per block
            const int64_t stepFull = mpy(s.rate, c.pitch);
            const int64_t stepAcc = stepFull >> 18;
            const int64_t step48 = clamp48(stepAcc);
            const int64_t blk = pairClamp(asl(stepAcc, 7));
            work.step = step48;
            int64_t pos = s56(at1(s.posInt) + s.posFrac);
            int64_t ffInt = s.posInt;
            const int64_t ffFrac = s.posFrac;
            int64_t fc = -1;       // first-pass length when a retrigger splits the block
            int64_t f8 = 0x93;
            (void)pos;

            // retrigger timer (unit 0x80 per block)
            {
                int64_t t = int64_t(s.retrigTimer) + 0x80;
                const int64_t u = t - s.retrigInterval;
                bool retrigger = false, count = false;
                int64_t uWord;
                if(u > 0)
                {
                    s.retrigTimer = lim(at1(u));
                    const int64_t n = int64_t(s.retrigDone) + 1;
                    uWord = lim(at1(u));
                    if(n < s.retrigLatched)
                    {
                        s.retrigDone = int32_t(n); s.endLatched = c.end; s.decayB = wrap24(0x800000); s.peakB = 0x7fffff;
                        retrigger = true;
                    }
                    (void)count;
                }
                else
                {
                    s.retrigTimer = lim(at1(t));
                    uWord = lim(at1(u));
                    const int64_t n = int64_t(s.retrigDone) + 1;
                    if(n < s.retrigLatched) retrigger = true;
                }
                if(retrigger)
                {
                    int64_t d = 0x80 - uWord;
                    if(d < 0) d = 0;
                    const int64_t hi = a1(stepFull), lo = a0(stepFull);
                    int64_t b = ((2 * d * lo) >> 24) + 2 * d * hi;
                    b = asl(s56(b), 5);
                    const int64_t dist = a1(b);
                    if(b - at1(0x93) < 0)
                    {
                        f8 = fc = dist;
                        if(blk - at1(dist) >= 0)
                        {
                            s.posInt = wrp(s.startPos - dist); s.posFrac = 0;
                            s.retrigInterval = c.retrigTime;
                        }
                        else goto positionUpdate;
                    }
                    else s.retrigInterval = c.retrigTime;
                }
            }
        positionUpdate:
            {
                int64_t b = blk;
                if(s.direction < 0) b = s56(-b);
                int64_t p = pairOf(s.posInt, s.posFrac);
                p = s56(p + b);
                const int64_t endAt = at1(s.endPos);
                bool store = true;
                bool stop = false;
                if(b < 0)
                {
                    if(!(p - endAt > 0)) { if(p < 0) p = 0; stop = true; }
                }
                else
                {
                    if(p - endAt < 0) { }
                    else if(s.endPos >= L && s.loop >= 0) p = s56(p + at1(s.loop) - at1(L));
                    else
                    {
                        if(p - at1(L) >= 0) p = at1(L - 1);
                        stop = true;
                    }
                }
                (void)store;
                if(stop) { s.decayB = wrap24(0x810625); s.stopped = wrap24(0x810625); }
                s.posInt = wrp(p >> 24); s.posFrac = a0(p);
            }

            // address ring: the 148 packed-code addresses between the block-start position and the end, in playing direction
            Ring ring{work.x};
            const int64_t base = s.start;
            int64_t fa = 0;
            if(s.direction >= 0)
            {
                for(;;)
                {
                    const int64_t avail = f8 - fa;
                    const int64_t remaining = L - ffInt;
                    const int64_t count = remaining > avail ? avail : remaining;
                    const int64_t pairs = (count >> 1) + 1;
                    int64_t at = fa;
                    unpackForward(src, ring, at, (ffInt >> 1) + base, (ffInt & 1) != 0, pairs);
                    at = fa + count;
                    const int64_t pairs2 = ((f8 - at) >> 1) + 1;
                    // a streamed sample reads the loop-start run only when the ring still has room for it (the words past the ring's end are never read)
                    if(s.loop >= 0 && (!src.provider || at < f8)) unpackForward(src, ring, at, (s.loop >> 1) + base, (s.loop & 1) != 0, pairs2);
                    else
                    {
                        const int32_t pad = ring.get(at - 1);
                        for(int64_t i = 0; i < pairs2; ++i) { ring.put(at, pad); ring.put(at, pad); }
                    }
                    if(fc < 0) break;
                    f8 = 0x94; fa = fc; ffInt = s.startPos; fc = -1;
                }
                work.frac0 = ffFrac;
            }
            else
            {
                int64_t pairInt = ffInt;
                for(;;)
                {
                    const int64_t availAcc = at1(f8 - fa);
                    const int64_t posPair = pairOf(pairInt, ffFrac);
                    const int64_t minAcc = availAcc - posPair > 0 ? posPair : availAcc;
                    const int64_t countR = a1(minAcc);
                    const int64_t pairs = a1(s56((minAcc >> 1) + at1(1)));
                    const int64_t up = s56(posPair + 0xffffff);
                    const int64_t ceilPos = a1(up);
                    const int64_t wordAddr = a1(s56((up >> 1) + at1(base)));
                    int64_t at = fa;
                    unpackReverse(src, ring, at, wordAddr, (ceilPos & 1) != 0, pairs);
                    at = fa + countR;
                    const int64_t rest = ((f8 - at) >> 1);
                    for(int64_t i = 0; i < rest; ++i) { ring.put(at, 0x146800); ring.put(at, 0x146800); }
                    if(fc < 0) break;
                    fa = fc; pairInt = s.startPos; fc = -1; f8 = 0x94;
                }
                work.frac0 = (-ffFrac) & 0xffffff;
            }
            return false;
        }

        // Part 2: gather, interpolate, half-band decimate, bit-reduce, envelope.
        void synthesise(const MdSampleTables& t, const MdSampleSource&, Work& work, WordBlock& out)
        {
            using namespace trxArith;
            auto& s = m_state;
            const Raw& c = m_raw;
            auto& xs = work.x;
            std::array<int32_t, 0x100> ys{};

            // gather: address -> sample (the last two ring words come from stale registers and are never read by the interpolator)
            for(size_t k = 0; k < 0x94; ++k)
            {
                const int32_t a = xs[k] - codeBase;
                xs[k] = (k < 0x92 && a >= 0 && a < 4096) ? t.expand[a] : 0;
            }

            // polyphase interpolation: 128 points, 7 taps, 224 phases
            {
                int64_t P = work.frac0;
                const int64_t step = work.step;
                for(int j = 0; j < 128; ++j)
                {
                    const int64_t phase = 0x1d3 + ((2 * 0x70 * int64_t(wrap24(P & 0xffffff))) >> 24);
                    const int64_t index = (P >> 24) & 0xffffff;
                    int64_t acc = 0;
                    for(int tap = 0; tap < 7; ++tap)
                    {
                        const int64_t ci = phase - 0x163 + 224 * tap;
                        const int64_t xi = index + tap;
                        const int32_t sample = xi < 0x100 ? xs[size_t(xi)] : 0;
                        acc += mpy(sample, t.interp[size_t(ci)]);
                    }
                    ys[size_t(j)] = lim(acc);
                    P = s56(P + step);
                }
            }

            // all-pass lattice on the 128 points (state: lattice[0..3]); the ring over y:0x80/0x81 followed by the points
            int64_t A, B;
            int32_t x0, x1, y0, y1;
            {
                struct Agu
                {
                    uint32_t r, m;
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
                Agu a4{0x80, 0x81};
                uint32_t r5 = 0, r0 = 0;
                ys[a4.step(1)] = s.lattice[0];
                ys[a4.step(-1)] = s.lattice[1];
                const int32_t apX = t.filters[8], apY = t.filters[9];
                x0 = apX; y1 = apY; x1 = s.lattice[2]; B = at1(s.lattice[3]);
                y0 = ys[r5++]; A = at1(ys[a4.step(1)]);
                for(int it = 0; it < 0x40; ++it)
                {
                    int64_t nA = s56(A + mpy(y0, x0)); xs[r0++] = x1; int32_t ny0 = ys[r5++]; A = nA; y0 = ny0;
                    nA = s56(A - mpy(x1, x0)); int32_t nx1 = lim(B); B = at1(ys[a4.step(1)]); A = nA; x1 = nx1;
                    int64_t nB = s56(B + mpy(y1, y0)); xs[r0++] = x1; ny0 = ys[r5++]; B = nB; y0 = ny0;
                    nB = s56(B - mpy(y1, x1)); nx1 = lim(A); A = at1(ys[a4.step(1)]); B = nB; x1 = nx1;
                }
                xs[r0++] = x1; xs[r0++] = lim(B);
                a4.m = 0xffffff;
                s.lattice[2] = x1; s.lattice[3] = lim(B);
                r0 = 2; s.lattice[0] = lim(A);
                x0 = ys[a4.step(1)]; s.lattice[1] = x0;
                // pair average of the two all-pass paths
                uint32_t r4 = 0xd; r5 = 0x3a; y0 = 0x400000;
                x0 = xs[r0++];
                for(int it = 0; it < 0x20; ++it)
                {
                    int64_t nA = mpy(y0, x0); x0 = xs[r0++]; A = nA;
                    nA = s56(A + mpy(y0, x0)); ys[r5++] = lim(B); x0 = xs[r0++]; A = nA;
                    int64_t nB = mpy(y0, x0); x0 = xs[r0++]; B = nB;
                    nB = s56(B + mpy(y0, x0)); ys[r4++] = lim(A); x0 = xs[r0++]; B = nB;
                }
                ys[r5] = lim(B);
                // swap the decimator histories with the record
                auto& h = s.history;
                r0 = 0; r5 = 0x20; uint32_t r1 = 0; r4 = 0;
                A = at1(h[r0++]); B = at1(ys[r5++]);
                for(int it = 0; it < 13; ++it) { ys[r4++] = lim(A); A = at1(h[r0++]); h[r1++] = lim(B); B = at1(ys[r5++]); }
                r5 = 0x53; r4 = 0x33; B = at1(ys[r5++]);
                for(int it = 0; it < 8; ++it) { ys[r4++] = lim(A); A = at1(h[r0++]); h[r1++] = lim(B); B = at1(ys[r5++]); }
            }

            // half-band FIR: 13 symmetric taps plus the extra tap, two phases
            {
                const int32_t* fir = t.filters;
                auto coef = [&](int i) -> int32_t { return (i >= 0 && i < 7) ? fir[i] : 0; };
                int r0 = 0; uint32_t r4 = 0, r5 = 0x34, r1 = 0;
                const int32_t n4 = -12;
                x1 = fir[7];
                x0 = coef(r0++); y0 = ys[r4++];
                for(int it = 0; it < 0x10; ++it)
                {
                    int64_t nA = mpy(y0, x0); x0 = coef(r0++); y0 = ys[r4++]; A = nA;
                    for(int j = 0; j < 4; ++j) { nA = s56(A + mpy(y0, x0)); x0 = coef(r0++); y0 = ys[r4++]; A = nA; }
                    nA = s56(A + mpy(y0, x0)); x0 = coef(r0--); y0 = ys[r4++]; A = nA;
                    nA = s56(A + mpy(y0, x0)); xs[r1++] = lim(B); y0 = ys[r4++]; A = nA;
                    for(int j = 0; j < 5; ++j) { nA = s56(A + mpy(y0, x0)); x0 = coef(r0--); y0 = ys[r4++]; A = nA; }
                    nA = s56(A + mpy(y0, x0)); x0 = coef(r0); y0 = ys[r4]; r4 = uint32_t(int32_t(r4) + n4); A = nA;
                    nA = s56(A + mpy(y0, x0)); x0 = coef(r0++); y0 = ys[r5++]; A = nA;
                    nA = s56(A + mpy(x1, y0)); y0 = ys[r4++]; A = nA;
                    int64_t nB = mpy(y0, x0); x0 = coef(r0++); y0 = ys[r4++]; B = nB;
                    for(int j = 0; j < 4; ++j) { nB = s56(B + mpy(y0, x0)); x0 = coef(r0++); y0 = ys[r4++]; B = nB; }
                    nB = s56(B + mpy(y0, x0)); x0 = coef(r0--); y0 = ys[r4++]; B = nB;
                    nB = s56(B + mpy(y0, x0)); xs[r1++] = lim(A); y0 = ys[r4++]; B = nB;
                    for(int j = 0; j < 5; ++j) { nB = s56(B + mpy(y0, x0)); x0 = coef(r0--); y0 = ys[r4++]; B = nB; }
                    nB = s56(B + mpy(y0, x0)); x0 = coef(r0); y0 = ys[r4]; r4 = uint32_t(int32_t(r4) + n4); B = nB;
                    nB = s56(B + mpy(y0, x0)); x0 = coef(r0++); y0 = ys[r5++]; B = nB;
                    nB = s56(B + mpy(x1, y0)); y0 = ys[r4++]; B = nB;
                }
                xs[r1++] = lim(B);
            }

            // bit reduction (requantiser), two words of pipeline latency
            {
                uint32_t r0 = 1;
                x1 = c.brr6; y1 = c.brr7;
                for(int it = 0; it < 0x22; ++it)
                {
                    int64_t nA = rnd(mpy(x1, x0)); int32_t ny0 = lim(A); x0 = xs[r0]; y0 = ny0; A = nA;
                    int64_t nB = mpy(y1, y0); xs[r0++] = lim(B); B = nB;
                    B = asl(B, 0x14);
                }
                xs[r0++] = lim(B);

                // envelope 1: eight samples with the states env[0], env[1]
                uint32_t r1 = 4;
                y1 = s.env[0]; y0 = s.env[1];
                B = -mpy(y0, y0);
                A = -mpy(y1, y0); x0 = xs[r1++];
                int32_t ny0 = lim(B); B = mpy(x0, y1); y0 = ny0;
                for(int it = 0; it < 8; ++it)
                {
                    int64_t nA = -mpy(y1, y0); x0 = xs[r1]; int32_t ny1 = lim(A); A = nA; y1 = ny1;
                    int64_t nB = mpy(x0, y1); xs[r1++] = lim(B); B = nB;
                }
                B = at1(s.peak);
                if(A >= B) B = A;
                y0 = s.decayNow;
                int32_t ny1 = lim(B); B = -mpy(y0, y0); y1 = ny1;
                A = -mpy(y1, y0);
                s.env[1] = y0;
                ny0 = lim(B); B = mpy(x0, y1); y0 = ny0;
                for(int it = 0; it < 0x18; ++it)
                {
                    int64_t nA = -mpy(y1, y0); x0 = xs[r1]; ny1 = lim(A); A = nA; y1 = ny1;
                    int64_t nB = mpy(x0, y1); xs[r1++] = lim(B); B = nB;
                }
                s.env[0] = lim(A);
                A = 0;
                s.peak = lim(A);

                // output: the one-shot ramp-in on the first block of a fresh voice, else envelope 2
                size_t o = 0;
                r0 = 5;
                const bool wasSet = (s.flags & 1) != 0;
                A = at1(s.flags) | (int64_t(1) << 24);
                bool normal = wasSet;
                if(!wasSet)
                {
                    s.flags = a1(A);
                    B = at1(s.env[0]);
                    if(!(B - at1(0x8000) > 0) && s.stoppedAtTrigger == 0)
                    {
                        for(int it = 0; it < 6; ++it) out[o++] = xs[r0++];
                        x0 = 0x055555;
                        B = at1(x0); y0 = xs[r0++];
                        int64_t nB = s56(B + at1(x0)); y1 = x0; B = nB;
                        A = at1(y0); x1 = xs[r0++];
                        for(int it = 0; it < 0x19; ++it)
                        {
                            out[o++] = lim(A); A = at1(y0);
                            A = s56(A + mpy(y1, x1));
                            A = s56(A - mpy(y1, y0));
                            nB = s56(B + at1(x0)); x1 = xs[r0++]; ny1 = lim(B); B = nB; y1 = ny1;
                        }
                        out[o++] = lim(A);
                        return;
                    }
                    normal = true;
                }
                (void)normal;
                y1 = s.env[2]; y0 = s.env[3];
                B = -mpy(y0, y0);
                A = -mpy(y1, y0); x0 = xs[r0++];
                ny0 = lim(B); B = mpy(x0, y1); y0 = ny0;
                for(int it = 0; it < 8; ++it)
                {
                    int64_t nA = -mpy(y1, y0); x0 = xs[r0++]; ny1 = lim(A); A = nA; y1 = ny1;
                    int64_t nB = mpy(x0, y1); out[o++] = lim(B); B = nB;
                }
                B = at1(s.peakB);
                if(A >= B) B = A;
                y0 = s.decayB;
                ny1 = lim(B); B = -mpy(y0, y0); y1 = ny1;
                A = -mpy(y1, y0);
                s.env[3] = y0;
                ny0 = lim(B); B = mpy(x0, y1); y0 = ny0;
                for(int it = 0; it < 0x18; ++it)
                {
                    int64_t nA = -mpy(y1, y0); x0 = xs[r0++]; ny1 = lim(A); A = nA; y1 = ny1;
                    int64_t nB = mpy(x0, y1); out[o++] = lim(B); B = nB;
                }
                s.env[2] = lim(A);
                s.peakB = 0;
            }
        }

        MdSampleTables m_noTables{};
        Raw m_raw{};
        State m_state{};
        bool m_prepared = false;
        bool m_forceWide = false;
        bool m_wide = false;
    };
}
