#pragma once
// The DigiPRO waves of a build without the original machines' data: designed here from what each wave is called on the Monomachine's
// display (SINE, SQR, ORG1, STR1, MALA ...) and from what such a sound is made of. No word of the original waves is in this file. Measured on
// the original and followed here, so that a kit keeps its balance: how loud each wave is (the root mean square, rounded to 50), and of the
// unnamed S01 to S32 the octave and the rough character (dull or bright, hollow or full).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna::mm::dproWaves
{
    // One cycle as harmonics: sine and cosine parts.
    struct Spectrum
    {
        static constexpr int top = 511;
        std::array<double, top + 1> sine{}, cosine{};
        void add(const int h, const double a, const double turn = 0.0)   // turn: the phase in cycles
        {
            if(h < 1 || h > top) return;
            sine[size_t(h)] += a * std::cos(6.283185307179586 * turn);
            cosine[size_t(h)] += a * std::sin(6.283185307179586 * turn);
        }
        [[nodiscard]] double rms() const
        {
            double e = 0.0;
            for(int h = 1; h <= top; ++h) e += sine[size_t(h)] * sine[size_t(h)] + cosine[size_t(h)] * cosine[size_t(h)];
            return std::sqrt(e / 2.0);
        }
        void scale(const double by)
        {
            for(auto& v : sine) v *= by;
            for(auto& v : cosine) v *= by;
        }
    };

    // sin(c x + index sin(m x)), its harmonics by their Bessel weights
    inline void fm(Spectrum& s, const int c, const int m, const double index, const double a)
    {
        const auto bessel = [index](const int n) {
            double v = 0.0;
            for(int i = 0; i < 64; ++i) v += std::cos(double(n) * (i + 0.5) * 3.14159265358979 / 64 - index * std::sin((i + 0.5) * 3.14159265358979 / 64));
            return v / 64;
        };
        for(int n = -12; n <= 12; ++n)
        {
            const double w = a * (n < 0 && (n & 1) ? -1.0 : 1.0) * bessel(n < 0 ? -n : n);
            const int h = c + n * m;
            if(h > 0) s.add(h, w); else if(h < 0) s.add(-h, -w);
        }
    }

    // D01 to D64, _w from 0
    inline Spectrum digiPro(const uint32_t w)
    {
        Spectrum s;
        // drawbars of a tone wheel organ: 16' 5 1/3' 8' 4' 2 2/3' 2' 1 3/5' 1 1/3' 1'
        const auto organ = [&s](const char* const bars) {
            constexpr int harmonic[9]{1, 3, 2, 4, 6, 8, 10, 12, 16};
            for(int i = 0; i < 9; ++i) if(bars[i] > '0') s.add(harmonic[i], std::pow(2.0, (bars[i] - '8') / 2.0), 0.13 * i * i);
        };
        // a string or a reed: 1 / h^slope through the body's resonances (centre in harmonics, gain)
        struct Peak { double at, gain; };
        const auto body = [&s](const double slope, const bool odd, const std::array<Peak, 3>& peaks, const double floor) {
            for(int h = 1; h <= 90; ++h)
            {
                double g = floor;
                for(const auto& p : peaks) g += p.gain * std::exp(-std::pow((h - p.at) / (0.45 + 0.16 * p.at), 2.0));
                s.add(h, g * std::pow(h, -slope) * (odd && h % 2 == 0 ? 0.12 : 1.0), 0.11 * h * (h % 3));
            }
        };
        // a sung vowel: the glottis' falling tone through three formants (Hz)
        const auto vowel = [&s](const double f0, const double f1, const double f2, const double f3) {
            for(int h = 1; h <= 40; ++h)
            {
                const double f = f0 * h;
                const auto peak = [f](const double at, const double width) { return 1.0 / (1.0 + std::pow((f - at) / width, 2.0)); };
                s.add(h, std::pow(h, -0.45) * (0.05 + peak(f1, 75) + 0.6 * peak(f2, 95) + 0.35 * peak(f3, 140)), f < f1 ? 0.0 : f < f2 ? 0.4 : f < f3 ? 0.8 : 1.2);
            }
        };
        // a sawtooth started again inside the cycle: energy around harmonic r
        const auto sync = [&s](const double r, const double low) {
            s.add(1, low);
            for(int h = 1; h <= 120; ++h) s.add(h, 1.0 / (1.0 + std::fabs(h - r) * 0.55) * std::pow(h / r, h < r ? 0.9 : -1.1), h % 2 ? 0.0 : 0.5);
        };
        switch(w)
        {
        case 0: s.add(1, 1); break;                                                                                            // SINE
        case 1: for(int h = 1; h <= Spectrum::top; ++h) s.add(h, 1.0 / (4.0 * h * h - 1), 0.75); break;                        // HSIN: half a sine a cycle
        case 2: for(int h = 1; h <= Spectrum::top; h += 2) s.add(h, 1.0 / (double(h) * h), h % 4 == 3 ? 0.5 : 0); break;        // TRI
        case 3: for(int h = 1; h <= Spectrum::top; h += 2) s.add(h, 1.0 / (double(h) * h)); break;                             // 2OID
        case 4: for(int h = 1; h <= Spectrum::top; h += 2) s.add(h, 1.0 / h); break;                                           // SQR
        case 5: for(int h = 1; h <= Spectrum::top; ++h) s.add(h, 1.0 / h, 0.5); break;                                         // SAW
        case 6: for(int h = 1; h <= Spectrum::top; ++h) s.add(h, 1.0 / h); break;                                              // ISAW
        case 7:                                                                                                              // RND
        {
            uint32_t n = 0x5ca1ab1eu;
            const auto next = [&n] { n = n * 1664525u + 1013904223u; return double(n >> 8) / 16777216.0; };
            for(int h = 1; h <= Spectrum::top; ++h) { const double a = 0.3 + next(); s.add(h, a, next()); }
            break;
        }
        case 8: for(int h = 1; h <= 60; ++h) { s.add(h, 0.6 / h); s.add(h * 4, 0.55 / h); } break;                              // SYN1: two saws, two octaves apart
        case 9: for(int h = 1; h <= 99; h += 2) s.add(h, std::pow(h, -1.25)); break;                                         // SYN2: a soft square
        case 10: for(int h = 1; h <= 60; ++h) s.add(h, h == 1 ? 1 : 0.3 / h); break;                                         // SYN3: a sine with an edge
        case 11: s.add(1, 1); for(int h = 2; h <= 60; ++h) s.add(h, 0.5 / h, 0.13 * h * (h % 4)); break;                    // SYN4
        case 12: fm(s, 1, 7, 0.9, 1); fm(s, 1, 31, 0.5, 0.5); break;                                                         // SYN5: a bell over the note
        case 13: sync(6.5, 0.9); break;                                                                                      // SYN6 to SYN8: sync, higher and higher
        case 14: sync(15, 0.8); break;
        case 15: sync(23, 0.8); break;
        case 16: organ("707800500"); break;                                                                                   // ORG1 to ORG9, ORGA to ORGD
        case 17: organ("507800700"); break;
        case 18: organ("808700060"); break;
        case 19: organ("808600008"); break;
        case 20: organ("005567800"); break;
        case 21: organ("608050800"); break;
        case 22: organ("678000000"); break;
        case 23: organ("468020000"); break;
        case 24: organ("508240000"); break;
        case 25: organ("738540000"); break;
        case 26: organ("378060000"); break;
        case 27: organ("076678765"); break;
        case 28: organ("840006530"); break;
        case 29: fm(s, 2, 1, 0.8, 1); fm(s, 1, 14, 0.25, 0.2); break;                                                       // ELP1: a tine piano
        case 30: fm(s, 2, 3, 0.55, 1); s.add(3, 0.3); break;                                                                // ELP2: a reed piano
        case 31: fm(s, 3, 1, 0.7, 1); fm(s, 1, 10, 0.6, 0.35); break;                                                       // ELP3: with the hammer's bell
        case 32: body(0.8, false, {{{2, 0.9}, {3.5, 1}, {9, 0.5}}}, 0.25); break;                                            // STR1 to STR8: bowed, each another body
        case 33: body(1.1, false, {{{2, 0.9}, {5, 0.6}, {12, 0.5}}}, 0.35); break;
        case 34: body(0.8, false, {{{3, 1.3}, {8, 0.5}, {17, 0.5}}}, 0.18); break;
        case 35: body(0.9, false, {{{3, 1.3}, {5, 0.5}, {14, 0.6}}}, 0.18); break;
        case 36: body(0.9, false, {{{1.5, 0.9}, {9, 1.6}, {20, 0.5}}}, 0.25); break;
        case 37: body(0.7, false, {{{3, 1}, {5, 0.9}, {12, 0.5}}}, 0.12); break;
        case 38: body(1.0, false, {{{1, 0.7}, {3, 0.9}, {7, 0.9}}}, 0.12); break;
        case 39: body(1.0, false, {{{1, 0.7}, {5, 1.8}, {11, 0.4}}}, 0.15); break;
        case 40: body(0.6, true, {{{1, 0.8}, {3, 0.6}, {7, 0.3}}}, 0.08); break;                                              // WND1: a closed pipe
        case 41: body(0.5, false, {{{2, 0.9}, {4, 0.9}, {6, 0.3}}}, 0.05); break;                                            // WND2 to WND8: reeds and horns
        case 42: body(0.7, false, {{{2, 1}, {3.5, 0.9}, {8, 0.2}}}, 0.08); break;
        case 43: body(0.4, false, {{{4.5, 1}, {2.5, 0.4}, {9, 0.3}}}, 0.05); break;
        case 44: s.add(1, 0.8); body(0.3, false, {{{19, 1}, {23, 0.5}, {4, 0.2}}}, 0.02); break;
        case 45: body(0.25, false, {{{1, 0.5}, {7, 1}, {15, 0.5}}}, 0.05); break;
        case 46: body(0.6, false, {{{1.5, 0.9}, {5, 1}, {9, 0.9}}}, 0.05); break;
        case 47: body(0.8, false, {{{2, 1.1}, {4, 0.7}, {7, 0.3}}}, 0.05); break;
        // MALA MALO MALU MALÄ MALE MALI MALÅ MALÖ, then the same of a woman: the long Swedish vowels
        case 48: vowel(110, 600, 940, 2500); break;
        case 49: vowel(110, 310, 730, 2250); break;
        case 50: vowel(110, 300, 1650, 2250); break;
        case 51: vowel(110, 480, 1800, 2500); break;
        case 52: vowel(110, 360, 2100, 2600); break;
        case 53: vowel(110, 260, 2200, 3100); break;
        case 54: vowel(110, 400, 710, 2450); break;
        case 55: vowel(110, 390, 1690, 2250); break;
        case 56: vowel(190, 690, 1080, 2850); break;
        case 57: vowel(190, 350, 800, 2600); break;
        case 58: vowel(190, 340, 1850, 2600); break;
        case 59: vowel(190, 550, 2100, 2900); break;
        case 60: vowel(190, 400, 2450, 3000); break;
        case 61: vowel(190, 290, 2550, 3500); break;
        case 62: vowel(190, 460, 820, 2800); break;
        default: vowel(190, 450, 1950, 2600); break;
        }
        // how loud each is, in the wave memory's 16-bit steps
        constexpr int level[64]{2200, 1500, 1800, 2550, 2450, 1400, 1400, 1850, 1500, 1700, 2200, 2650, 2100, 1450, 750, 600,
            1400, 900, 1400, 1200, 1100, 1450, 1700, 1800, 1450, 1500, 1450, 1000, 1000, 1600, 1900, 1150,
            1400, 1650, 1350, 1350, 1450, 1250, 1200, 1350, 1600, 1000, 1200, 900, 1050, 750, 1000, 1100,
            950, 1100, 1250, 1050, 700, 1000, 850, 650, 1050, 1850, 1550, 1500, 1200, 1400, 1300, 1600};
        s.scale(level[w < 64 ? w : 0] / std::max(1e-9, s.rms()));
        return s;
    }

    // S01 to S32 and the one that S32 moves into, _w from 0: DPRO-WAVE's raw waves, 512 steps of 12 bits
    inline Spectrum raw(const uint32_t w)
    {
        enum Kind { Saw, Square, Sine, Fm };
        struct Recipe
        {
            Kind kind;
            int cycles;             // 2: an octave up
            double slope;           // how fast the harmonics fall; Fm: the index
            double at, gain;        // a resonance at this harmonic; Fm: the modulator's ratio (at)
            int level;              // root mean square, as above
        };
        constexpr Recipe recipes[33]{
            {Saw, 1, 0.35, 10, 0.3, 450}, {Square, 2, 1.0, 14, 0.9, 900}, {Saw, 2, 0.9, 0, 0, 500}, {Fm, 3, 1.1, 15, 0, 1100}, {Saw, 2, 0.8, 8, 0.8, 1050},
            {Sine, 2, 0, 18, 0.03, 1450}, {Sine, 2, 0, 18, 0.7, 1000}, {Saw, 1, 0.7, 15, 1.0, 400}, {Saw, 2, 1.1, 4, 0.9, 1150}, {Saw, 2, 1.1, 4, 1.2, 1050},
            {Square, 2, 1.1, 0, 0, 900}, {Sine, 2, 0, 20, 0.09, 1150}, {Sine, 2, 0, 9, 0.18, 1100}, {Saw, 2, 1.0, 12, 0.5, 950}, {Square, 2, 0.5, 13, 0.7, 650},
            {Sine, 2, 0, 11, 1.1, 900}, {Square, 2, 1.0, 13, 0.3, 700}, {Saw, 2, 1.15, 0, 0, 650}, {Saw, 2, 0.9, 19, 0.3, 750}, {Saw, 2, 1.0, 12, 0.6, 800},
            {Saw, 2, 1.0, 20, 0.05, 950}, {Fm, 2, 0.8, 2, 0, 1050}, {Saw, 1, 1.3, 0, 0, 1100}, {Saw, 1, 0.9, 13, 1.0, 650}, {Fm, 1, 2.6, 5, 0, 650},
            {Fm, 1, 0.9, 16, 0, 1000}, {Fm, 1, 1.4, 8, 0, 700}, {Saw, 1, 1.0, 4, 0.5, 950}, {Square, 1, 1.0, 4, 0.5, 1250}, {Square, 1, 1.0, 2, 0.7, 1100},
            {Sine, 8, 0, 7, 0.5, 1300}, {Saw, 1, 1.7, 0, 0, 1350}, {Sine, 1, 0, 0, 0, 750}};
        const auto& r = recipes[w < 33 ? w : 32];
        Spectrum s;
        if(r.kind == Fm) fm(s, r.cycles, int(r.at) * (r.cycles == 2 ? 2 : 1), r.slope, 1);
        else for(int n = 1; n * r.cycles <= 180; ++n)
            if(!(r.kind == Square && n % 2 == 0) && !(r.kind == Sine && n > 1)) s.add(n * r.cycles, std::pow(n, -r.slope));
        if(r.kind != Fm && r.gain > 0)
            for(int h = r.cycles; h <= 180; h += r.cycles == 8 ? 1 : r.cycles)
                s.add(h, r.gain * std::exp(-std::pow((h - r.at) / (1.2 + 0.1 * r.at), 2.0)), 0.25);
        s.scale(r.level / std::max(1e-9, s.rms()));
        return s;
    }
}
