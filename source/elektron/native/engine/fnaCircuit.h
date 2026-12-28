#pragma once
// CIRCUIT (machine id 113, key circuit, docs/machines/circuit.md): a small analog circuit solved at audio rate. "Every sound here is the voltage itself."
// Own work: a trapezoidal nodal (state-space) solver, no chowdsp_wdf, no table, no recovered DSP. A note excites the circuit (a battery step, a 1 ms pulse, a
// pulse train or noise through a source resistance), then the circuit rings by itself and the loss decides the decay.
//
//   board 0  Tank    step -> Rs -> node: C parallel with (L + R). The note sets L (C is fixed), f = 1 / (2 pi sqrt(LC)); the loss R sets the decay. Output: the node.
//   board 1  Ladder  seventh-order low-pass ladder, four capacitors and three coils (Chebyshev 0.5 dB element values), lightly terminated, fed by the
//                    excitation; the corner follows the note (CUT moves it +-4 octaves), the coil losses set the decay. BITE = the source resistance (tone).
//                    Output: the last capacitor (node 4).
//   board 2  Res     the ladder with a feedback path from its last node to its first: a gain set by BITE through a soft limiter (tanh) in the loop. The
//                    corner is where the loop phase is -180 degrees, so the circuit self-oscillates AT the corner (found on the control side by a complex
//                    transfer search, tabulated once); the loop is gated by the note (note length, then 20 ms) so the tail always ends. 2x oversampled.
//   board 3  Relax   a relaxation oscillator (a capacitor charged through R from the supply, discharged by a threshold switch, neon / UJT behaviour; the
//                    exact exponential segments with sub-sample switching) through the ladder for tone (CUT). BITE = how long the switch conducts (the
//                    fall share of the period, 1 % sawtooth ... 50 % triangle). 2x oversampled.
//   board 4  Clip    the tank into a diode clipper pair: a clipper node behind a link resistor and a pole at 6 f0, an anti-parallel diode pair on it, clipped at the
//                    knee both ways (BITE: 3 diodes in series ... one). The pair is solved exactly each sample (Lambert W, two Newton steps). Output: the
//                    clipper node. 2x oversampled.
//   board 5  Bridge  the tank into a diode bridge with a small smoothing capacitor and a load: full-wave rectified ring, octave up and gritty. BITE =
//                    the bridge asymmetry (one diode pair offset). Solved exactly each sample (Lambert W). Output: the load node. 2x oversampled.
//
// Control side (once per block and only when a coefficient changed): prewarped element values, the 2 x (N x N) discretisation by Gauss-Jordan (N <= 7).
// Audio side (per sample): x1 = Ad x0 + bu (u0 + u1) + bw (w0 + w1), N <= 7, no allocation, no virtual call. A-stable: any knob at any note stays finite.
// The oversampled boards run at twice the host rate and leave through a 47-tap half-band decimator.
// Knobs (positional, 14-bit words = 128 * knob): BORD PTCH DAMP DRIV EXC CUT BITE LVL. The laws are in docs/machines/circuit.md.
//
// The library (docs/PHYSICS-MACHINES.md P4): BORD (label Circuit) picks a row of contract/schema/circuits.json (engine/generated/fnaCircuitLibrary.h), its 128
// values spread over the rows in rung order. A builtin row plays one of the six boards above, unchanged (bit-identical until milestone P7 folds them into
// netlists); every other row is data, solved by engine/fnaNetlist.h: the note scales its `note` parts (prewarped at the internal rate, times the row's measured
// pitch correction), DAMP its loss parts, CUT and BITE its Tone and Bite parts by the row's laws, DRIV / EXC drive its excitation source exactly as on the
// boards (Step holds a quarter period of the note, or the note length on a `hold: note` row), a gated part follows the note length. A row with a nonlinear
// part runs at 2x through the same half-band; every row leaves through a DC block that follows the note (10 Hz at C4), its measured trim brings it to the boards' level.
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>

#include "fnaNetlist.h"
#include "generated/fnaCircuitLibrary.h"

namespace fna
{
    namespace circuit
    {
        constexpr size_t maxStates = 7;
        using Matrix = std::array<std::array<double, maxStates>, maxStates>;
        using Vector = std::array<double, maxStates>;

        // W(e^t) for any real t without forming e^t when it would overflow: the principal branch of Lambert's W of the exponential (Newton on w + ln w = t for t > 1, Halley below).
        inline double lambertWOfExp(const double t)
        {
            if(t > 1.0)
            {
                double w = t - std::log(t);
                for(int i = 0; i < 4; ++i) w -= (w + std::log(w) - t) / (1.0 + 1.0 / w);
                return w;
            }
            const double arg = std::exp(t);
            if(arg < 1.0e-12) return arg * (1.0 - arg);
            double w = arg / (1.0 + arg);
            for(int i = 0; i < 4; ++i)
            {
                const double e = std::exp(w), f = w * e - arg;
                w -= f / (e * (w + 1.0) - (w + 2.0) * f / (2.0 * w + 2.0));
            }
            return w;
        }

        // The library rows in index form (netlist::compile), once at start-up; a builtin row keeps a refused, unused entry.
        struct LibraryTable
        {
            std::array<netlist::Compiled, circuitlib::rowCount> k{};
            LibraryTable() { for(size_t i = 0; i < circuitlib::rowCount; ++i) if(circuitlib::rows[i].builtin < 0) k[i] = netlist::compile(circuitlib::rows[i].circuit); }
        };
        inline const LibraryTable libraryTable;
        // A row's Tone / Bite multiplier at a knob (0..127); 1 when the row has no such part.
        inline double lawAt(const circuitlib::Law& l, const double knob)
        {
            if(l.name == nullptr) return 1.0;
            const double x = std::clamp(knob, 0.0, 127.0) / 127.0;
            return l.exp ? l.lo * std::pow(l.hi / l.lo, x) : l.lo + (l.hi - l.lo) * x;
        }

        struct Disc
        {
            Matrix ad{};
            Vector bu{}, bw{};
        };

        // x' = F x + Gu u + Gw w by the trapezoidal rule: (I - hF/2) x1 = (I + hF/2) x0 + (h/2) (Gu (u0 + u1) + Gw (w0 + w1)). False if singular.
        inline bool discretize(const Matrix& F, const Vector& Gu, const Vector& Gw, const size_t n, const double h, Disc& out)
        {
            double a[maxStates][2 * maxStates + 2] = {};
            for(size_t i = 0; i < n; ++i)
            {
                for(size_t j = 0; j < n; ++j)
                {
                    a[i][j] = (i == j ? 1.0 : 0.0) - 0.5 * h * F[i][j];
                    a[i][n + j] = (i == j ? 1.0 : 0.0) + 0.5 * h * F[i][j];
                }
                a[i][2 * n] = 0.5 * h * Gu[i];
                a[i][2 * n + 1] = 0.5 * h * Gw[i];
            }
            const size_t width = 2 * n + 2;
            for(size_t c = 0; c < n; ++c)
            {
                size_t p = c;
                for(size_t r = c + 1; r < n; ++r) if(std::fabs(a[r][c]) > std::fabs(a[p][c])) p = r;
                if(!(std::fabs(a[p][c]) > 1.0e-300)) return false;
                if(p != c) for(size_t k = 0; k < width; ++k) std::swap(a[p][k], a[c][k]);
                const double inv = 1.0 / a[c][c];
                for(size_t k = 0; k < width; ++k) a[c][k] *= inv;
                for(size_t r = 0; r < n; ++r)
                {
                    if(r == c) continue;
                    const double m = a[r][c];
                    if(m != 0.0) for(size_t k = 0; k < width; ++k) a[r][k] -= m * a[c][k];
                }
            }
            for(size_t i = 0; i < n; ++i)
            {
                for(size_t j = 0; j < n; ++j) out.ad[i][j] = a[i][n + j];
                out.bu[i] = a[i][2 * n];
                out.bw[i] = a[i][2 * n + 1];
            }
            return true;
        }

        // ---- the ladder (boards 1, 2, 3) ----------------------------------------------------------------------------------------------------------------
        struct LadderModel
        {
            Matrix F{};                      // without the input branch
            double cs[4] = {}, ls[3] = {};
            double r0 = 1.0, rl = 1.0, sumC = 0.0;
            double gsOverC = 0.0;            // the input branch: node 0 gets gsOverC * (u - v0)
        };
        // Chebyshev 0.5 dB, N = 7, shunt C first. wa: the edge (rad/s); alpha: the coil loss rate (R = 2 alpha L); Cu: the capacitor unit. rinOverR0: the source resistance;
        // rlOverR0 > 0: the load resistance, else the load bleeds the step's DC charge at the coil loss rate.
        inline void ladderModel(const double wa, const double alpha, const double Cu, const double rinOverR0, const double rlOverR0, LadderModel& m)
        {
            static constexpr double g[7] = {1.7373, 1.2582, 2.6383, 1.3444, 2.6383, 1.2582, 1.7373};
            m = LadderModel{};
            m.r0 = 1.0 / (wa * Cu);
            for(size_t i = 0; i < 4; ++i) { m.cs[i] = g[2 * i] * Cu; m.sumC += m.cs[i]; }
            for(size_t i = 0; i < 3; ++i) m.ls[i] = g[2 * i + 1] * m.r0 / wa;
            m.rl = rlOverR0 > 0.0 ? rlOverR0 * m.r0 : 1.0 / (alpha * m.sumC);
            for(size_t i = 0; i < 3; ++i)
            {
                const size_t v = 2 * i, c = 2 * i + 1;     // node i voltage state, coil i current state
                m.F[v][c] -= 1.0 / m.cs[i];
                if(i > 0) m.F[v][c - 2] += 1.0 / m.cs[i];
                m.F[c][v] += 1.0 / m.ls[i]; m.F[c][v + 2] -= 1.0 / m.ls[i]; m.F[c][c] -= 2.0 * alpha;
            }
            m.F[6][5] += 1.0 / m.cs[3]; m.F[6][6] -= 1.0 / (m.rl * m.cs[3]);
            m.gsOverC = 1.0 / (rinOverR0 * m.r0 * m.cs[0]);
        }

        // v6 / u at s = j w for the model with its input branch (complex Gaussian elimination, partial pivoting).
        inline std::complex<double> ladderGain(const Matrix& Fc, const Vector& Gu, const double w)
        {
            using C = std::complex<double>;
            C a[maxStates][maxStates + 1];
            for(size_t i = 0; i < maxStates; ++i)
            {
                for(size_t j = 0; j < maxStates; ++j) a[i][j] = C(i == j ? 0.0 : 0.0, i == j ? w : 0.0) - Fc[i][j];
                a[i][maxStates] = Gu[i];
            }
            for(size_t c = 0; c < maxStates; ++c)
            {
                size_t p = c;
                for(size_t r = c + 1; r < maxStates; ++r) if(std::norm(a[r][c]) > std::norm(a[p][c])) p = r;
                if(p != c) for(size_t k = 0; k <= maxStates; ++k) std::swap(a[p][k], a[c][k]);
                const C inv = 1.0 / a[c][c];
                for(size_t r = c + 1; r < maxStates; ++r)
                {
                    const C m = a[r][c] * inv;
                    for(size_t k = c; k <= maxStates; ++k) a[r][k] -= m * a[c][k];
                }
            }
            C x[maxStates];
            for(size_t i = maxStates; i-- > 0;)
            {
                C acc = a[i][maxStates];
                for(size_t j = i + 1; j < maxStates; ++j) acc -= a[i][j] * x[j];
                x[i] = acc / a[i][i];
            }
            return x[6];
        }

        // The Res board: its loop is u = -g tanh(v6) into the first node through resRinOverR0 * r0. The loop turns unstable where the open-loop phase is -180 degrees
        // (rho * wa, wa the element scale) at g = gc = 1 / |G|. Both depend only on beta = alpha / wa (the circuit scales with wa), so they are tabulated once (static
        // initialisation, ~10 ms) and the control side only interpolates.
        constexpr double resRinOverR0 = 30.0;
        constexpr size_t resTableSize = 40;
        constexpr double resBetaMin = 1.0e-4, resBetaMax = 2.0;
        struct ResPoint { double rho = 0.5, lnGc = 4.0; };
        inline ResPoint resCrossover(const double beta)
        {
            LadderModel m;
            ladderModel(1.0, beta, 1.0, resRinOverR0, 0.0, m);
            Matrix Fc = m.F; Fc[0][0] -= m.gsOverC;
            Vector Gu{}; Gu[0] = m.gsOverC;
            double w0 = 0.03;
            auto g0 = ladderGain(Fc, Gu, w0);
            for(double w1 = w0 * 1.02; w1 < 1.6; w1 *= 1.02)
            {
                const auto g1 = ladderGain(Fc, Gu, w1);
                if(g0.imag() < 0.0 && g1.imag() >= 0.0)
                {
                    double lo = w0, hi = w1;
                    for(int i = 0; i < 40; ++i)
                    {
                        const double mid = 0.5 * (lo + hi);
                        if(ladderGain(Fc, Gu, mid).imag() < 0.0) lo = mid; else hi = mid;
                    }
                    const auto gm = ladderGain(Fc, Gu, 0.5 * (lo + hi));
                    if(gm.real() < 0.0) { ResPoint p; p.rho = 0.5 * (lo + hi); p.lnGc = -std::log(std::abs(gm)); return p; }
                }
                w0 = w1; g0 = g1;
            }
            return ResPoint{};
        }
        struct ResTable
        {
            std::array<ResPoint, resTableSize> p{};
            ResTable() { for(size_t i = 0; i < resTableSize; ++i) p[i] = resCrossover(std::exp(std::log(resBetaMin) + (std::log(resBetaMax) - std::log(resBetaMin)) * double(i) / double(resTableSize - 1))); }
            ResPoint at(const double beta) const
            {
                const double pos = (std::log(std::clamp(beta, resBetaMin, resBetaMax)) - std::log(resBetaMin)) / (std::log(resBetaMax) - std::log(resBetaMin)) * double(resTableSize - 1);
                const size_t i = std::min<size_t>(size_t(pos), resTableSize - 2);
                const double f = pos - double(i);
                ResPoint r;
                r.rho = p[i].rho + f * (p[i + 1].rho - p[i].rho);
                r.lnGc = p[i].lnGc + f * (p[i + 1].lnGc - p[i].lnGc);
                return r;
            }
        };
        inline const ResTable resTable;

        // ---- the 2x decimator -------------------------------------------------------------------------------------------------------------------------
        // A 47-tap half-band low-pass (Kaiser 7): the centre tap and the odd taps only, 13 multiplies per output sample; stop-band about -70 dB from 0.28 of the internal rate.
        struct HalfBand
        {
            std::array<double, 13> c{};          // c[0] the centre, c[j] the tap at +-(2 j - 1)
            std::array<double, 64> hist{};
            size_t pos = 0;
            static double bessel0(const double x) { double s = 1.0, t = 1.0; for(int k = 1; k < 30; ++k) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; } return s; }
            HalfBand()
            {
                const double beta = 7.0, M = 24.0;
                c[0] = 0.5;
                for(size_t j = 1; j <= 12; ++j)
                {
                    const double m = double(2 * j - 1);
                    const double w = bessel0(beta * std::sqrt(1.0 - (m / M) * (m / M))) / bessel0(beta);
                    c[j] = ((j % 2) == 1 ? 1.0 : -1.0) / (3.14159265358979323846 * m) * w;
                }
                double sum = c[0]; for(size_t j = 1; j <= 12; ++j) sum += 2.0 * c[j];
                for(auto& v : c) v /= sum;
            }
            void clear() { hist.fill(0.0); pos = 0; }
            double push(const double a, const double b)
            {
                hist[pos & 63] = a; hist[(pos + 1) & 63] = b; pos += 2;
                const size_t ctr = pos - 1 - 23;
                double y = c[0] * hist[ctr & 63];
                for(size_t j = 1; j <= 12; ++j) { const size_t m = 2 * j - 1; y += c[j] * (hist[(ctr + m) & 63] + hist[(ctr - m) & 63]); }
                return y;
            }
        };

        // The pair of anti-parallel diodes across a node: v1 + 2 q Is sinh(v1 / a) = kv (q = the node's response to a unit injected current); returns v1 and the injected current w1.
        inline void antiparallelDiodes(const double kv, const double q, const double a, const double Is, double& v1, double& w1)
        {
            const double sgn = kv < 0.0 ? -1.0 : 1.0, ka = std::fabs(kv) / a;
            const double c = q * Is / a;
            double y = ka - lambertWOfExp(std::log(c) + ka);     // one diode: y + c e^y = ka
            for(int i = 0; i < 2; ++i)                            // the pair: y + c (e^y - e^-y) = ka
            {
                const double e = std::exp(std::min(y, 600.0)), em = 1.0 / e;
                const double yn = y - (y + c * (e - em) - ka) / (1.0 + c * (e + em));
                if(std::isfinite(yn)) y = yn;
            }
            y = std::clamp(y, 0.0, ka);
            const double e = std::exp(std::min(y, 600.0));
            v1 = sgn * a * y;
            w1 = -sgn * Is * (e - 1.0 / e);
        }
    }

    class CircuitCandidate
    {
    public:
        static constexpr size_t blockLength = 32;
        static constexpr size_t parameterCount = 8;
        static constexpr size_t boardCount = 6;
        static constexpr size_t traceNodes = 3;                  // node voltages published per block (snapshot circuit trace): traceNodes x blockLength floats
        static constexpr size_t maxWord = 16383;
        using Block = std::array<float, blockLength>;
        using Trace = std::array<float, traceNodes * blockLength>;

        // The laws (docs/machines/circuit.md), one place. Knob = word / 128.
        static constexpr double baseHz = 261.6255653005986;      // PTCH 64 = C4; one knob step = one semitone
        static constexpr double decaySlowSeconds = 4.0;          // DAMP 0: time to -60 dB
        static constexpr double decayFastSeconds = 0.02;         // DAMP 127
        static constexpr double driveLowVolts = 0.5, driveHighVolts = 12.0;
        static constexpr double referenceVolts = 2.5;            // the DRIV default; the output follows the square root of the step voltage around it
        static constexpr double tankFarads = 1.0e-6;             // C of the tank boards, fixed: the note sets L
        static constexpr double ladderFarads = 1.0e-7;           // C unit of the ladder (C_k = g_k * unit)
        static constexpr double diodeSaturationAmps = 1.0e-9;
        static constexpr double bridgeSaturationAmps = 1.0e-5;
        static constexpr double thermalVolts = 0.025852;         // kT/q at 300 K
        static constexpr double sourceOverImpedance = 0.05;      // switch + battery resistance as a share of the tank's characteristic impedance
        static constexpr double ladderSourceOverR0 = 0.02;       // BITE 0; the source resistance grows 25x to BITE 127
        static constexpr double ladderCornerOverRing = 1.15;     // measured: the ladder's strongest ring lands at 0.87 of its corner; CUT 64 puts the ring on the note
        static constexpr double relaxToneOverNote = 4.0;         // the Relax tone ladder's passband edge at CUT 64, against the note
        static constexpr double relaxSupply = 1.0, relaxFire = 0.30, relaxHold = 0.03;   // volts, normalised: the switch fires at relaxFire and lets go at relaxHold
        static constexpr double trainDuty = 0.2;                 // the share of a period the train's switch is closed
        static constexpr double pulseSeconds = 1.0e-3;
        static constexpr double resLimiterOverDrive = 0.05;      // the soft limiter in the Res loop bends at this share of the step voltage (at node 4)
        static constexpr double bridgeLoadOverZ0 = 20.0;

        struct Raw
        {
            std::array<uint16_t, parameterCount> words{};
            bool operator==(const Raw& o) const { return words == o.words; }
        };
        static bool validControls(const Raw& raw) { for(const auto word : raw.words) if(word > maxWord) return false; return true; }
        static bool setWord(Raw& raw, const size_t index, const uint32_t word)
        {
            if(index >= parameterCount || word > maxWord) return false;
            raw.words[index] = uint16_t(word);
            return true;
        }
        static bool validKnob(const double knob) { return knob >= 0 && knob <= 127 && knob == double(uint32_t(knob)); }
        static bool fromKnobs(const std::array<double, parameterCount>& knobs, Raw& out)
        {
            Raw next;
            for(size_t i = 0; i < parameterCount; ++i)
            {
                if(!validKnob(knobs[i])) return false;
                next.words[i] = uint16_t(uint32_t(knobs[i]) * 128);
            }
            out = next;
            return true;
        }
        // BORD PTCH DAMP DRIV EXC CUT BITE LVL
        static std::array<double, parameterCount> defaultKnobs() { return {0, 64, 55, 64, 0, 64, 40, 100}; }
        static Raw defaultControls() { Raw raw; fromKnobs(defaultKnobs(), raw); return raw; }
        static constexpr const char* boardNames[boardCount] = {"Tank", "Ladder", "Res", "Relax", "Clip", "Bridge"};
        static constexpr const char* excNames[4] = {"Step", "Pulse", "Train", "Noise"};

        // The decoded knobs in physical units (control side, also the test's and the laws tool's single source).
        struct Plan
        {
            int row = 0;                 // the library row (BORD)
            bool netlist = false;        // a data row (solved by netlist::Solver), not a hand board
            double tone = 1.0;           // a data row's Tone and Bite multipliers (its laws at CUT and BITE)
            double biteScale = 1.0;
            double width = 0.0;          // P12c: a data row's stereo width (probe A left, B blended into the right); 0 = mono
            int board = 0;               // 0 Tank 1 Ladder 2 Res 3 Relax 4 Clip 5 Bridge; a data row: its picture (circuitlib::Row::art)
            int exc = 0;                 // 0 Step 1 Pulse 2 Train 3 Noise
            double hz = baseHz;          // the note's frequency (tank ring, ladder base, Relax rate, Train rate)
            double ringHz = baseHz;      // the frequency the board rings at: hz for the tanks, the corner for the ladders, the self-oscillation for Res
            double decayRate = 1.0;      // amplitude decay rate 1/s of the loss (T60 = ln(1000) / rate)
            double volts = referenceVolts;
            double bite = 0.0;           // BITE / 127
            double knee = thermalVolts;  // n Vt of the diodes (Clip: 3 series ... 1 by BITE; Bridge: fixed)
            double noteSeconds = 0.2;    // how long Train, Noise, the Relax supply and the Res loop last: half the decay time to -60 dB, 50 ms .. 1 s
            double level = 1.0;
        };
        static double decaySeconds(const double knob) { return decaySlowSeconds * std::pow(decayFastSeconds / decaySlowSeconds, std::clamp(knob, 0.0, 127.0) / 127.0); }
        static double driveVolts(const double knob) { return driveLowVolts * std::pow(driveHighVolts / driveLowVolts, std::clamp(knob, 0.0, 127.0) / 127.0); }
        static int boardOf(const double knob) { return std::clamp(int(knob * 6.0 / 128.0), 0, 5); }
        static int excOf(const double knob) { return std::clamp(int(knob * 4.0 / 128.0), 0, 3); }
        static double loopGain(const double bite) { return 1.3 * bite * bite; }   // Res: share of the critical gain; 1 at BITE 112
        static Plan decode(const Raw& raw, const double pitchRatio, const double sampleRate)
        {
            const auto k = [&raw](const size_t i) { return double(raw.words[i]) / 128.0; };
            Plan p;
            p.row = int(circuitlib::rowOf(int(k(0))));
            const circuitlib::Row& row = circuitlib::rows[size_t(p.row)];
            p.netlist = row.builtin < 0;
            p.board = p.netlist ? int(row.art) : int(row.builtin);
            if(referenceBoard() >= 0) { p.netlist = false; p.board = std::min(referenceBoard(), int(boardCount) - 1); }   // a test plays a hand board whatever BORD says
            p.exc = excOf(k(4));
            const double top = 0.45 * sampleRate;
            p.hz = std::clamp(baseHz * std::exp2((k(1) - 64.0) / 12.0) * pitchRatio, 4.0, top);
            const double cut = std::exp2((k(5) - 64.0) / 16.0);
            if(p.netlist)
            {
                p.tone = circuit::lawAt(row.tone, k(5)); p.biteScale = circuit::lawAt(row.bite, k(6));
                p.width = row.widthKnob >= 0 ? std::clamp(k(size_t(row.widthKnob)) / 127.0, 0.0, 1.0) : row.width;
            }
            if(p.netlist) p.ringHz = p.hz;
            else switch(p.board)
            {
                case 1: case 2: p.ringHz = std::clamp(p.hz * cut, 4.0, 0.4 * sampleRate); break;
                case 3: p.ringHz = std::clamp(relaxToneOverNote * p.hz * cut, 20.0, 0.4 * sampleRate); break;
                default: p.ringHz = p.hz; break;
            }
            const double t60 = decaySeconds(k(2));
            p.decayRate = std::log(1000.0) / t60;
            p.noteSeconds = std::clamp(0.5 * t60, 0.05, 1.0);
            p.volts = driveVolts(k(3));
            p.bite = std::clamp(k(6), 0.0, 127.0) / 127.0;
            p.knee = p.board == 4 ? thermalVolts * (2.5 - 2.0 * p.bite) : thermalVolts * 3.0;
            const double lv = k(7) / 100.0;
            p.level = lv * lv;
            return p;
        }
        // MIDI-style note of a plan (the snapshot's note): 60 = C4.
        static int noteOf(const Plan& p) { return std::clamp(int(std::lround(60.0 + 12.0 * std::log2(p.hz / baseHz))), 0, 127); }

        CircuitCandidate() = default;
        CircuitCandidate(const CircuitCandidate&) = delete;
        CircuitCandidate& operator=(const CircuitCandidate&) = delete;

        bool prepare(const double sampleRate)
        {
            if(!(sampleRate >= 8000.0) || sampleRate > 192000.0) return false;
            m_rate = sampleRate;
            m_controls = defaultControls();
            m_pitchRatio = 1.0;
            m_prepared = true;
            init();
            return true;
        }
        [[nodiscard]] bool prepared() const { return m_prepared; }

        // Machine-change initialisation: the circuit is discharged and the switch open; the controls stay.
        void init()
        {
            m_x.fill(0.0);
            m_w = 0.0; m_sPrev = 1; m_uPrev = 0.0; m_hpX = 0.0; m_hpY = 0.0;
            m_excLeft = 0; m_gateLeft = 0; m_gate = 0.0; m_phase = 0.0; m_pending = false;
            m_rng = 0x9e3779b9u;
            m_vc = relaxHold; m_discharging = false; m_oscRun = false; m_env = 0.0;
            m_dec.clear(); m_stash = 0.0;
            m_trace.fill(0.0f);
            m_envelope = 0.0f; m_blocksSinceTrigger = 0;
            m_built = false; m_inductance = 0.0;
            m_lib.forget(); m_libRow = -1; m_libKey = {}; m_lastRow = 0;
        }

        bool setControls(const Raw& raw, const double pitchRatio = 1.0)
        {
            if(!m_prepared || !validControls(raw) || !(pitchRatio > 0.0) || !std::isfinite(pitchRatio)) return false;
            m_controls = raw;
            m_pitchRatio = pitchRatio;
            return true;
        }
        [[nodiscard]] const Raw& controls() const { return m_controls; }

        // A note: the excitation starts in the next block. The circuit keeps its charge (a hit on a ringing circuit adds to it).
        void trigger(const float velocity)
        {
            if(!m_prepared) return;
            m_velocity = std::clamp(velocity, 0.0f, 1.0f);
            m_pending = true;
            m_holdRequest = false;
            m_blocksSinceTrigger = 0;
        }
        // P12b: the note just triggered is a played one (a NoteOff will come). A held data row (driven, sustaining, chaotic or note-held) keeps its gate,
        // and the source or supply its excitation, open until noteOff(); a struck row stays a one-shot. A hand board ignores it.
        void hold() { if(m_pending) m_holdRequest = true; }
        // The played note's NoteOff: a held row closes its gate (its own 20 ms release, a driven source's tail); true = a held row (it releases by itself, the
        // pool must not fade it), false = a struck row or a hand board (today's 10 ms pool fade).
        bool noteOff()
        {
            m_holdRequest = false;
            if(m_held)
            {   // P12b-fix: the release. The gate and the excitation stay open while the output falls 60 dB over the row's release (exponential, so no step);
                // then the gate closes and the circuit's own damping takes the last of it (closeHeld)
                m_held = false;
                m_releasing = true;
                m_relStep = std::exp(-6.907755278982137 / std::max(1.0, m_releaseSeconds * m_rate));
            }
            return m_libRow >= 0 && circuitlib::rows[size_t(m_libRow)].held;   // a struck row (and a hand board) keeps today's NoteOff: the pool's 10 ms fade
        }
        [[nodiscard]] bool held() const { return m_held; }
        [[nodiscard]] double releaseSeconds() const { return m_releaseSeconds; }
        // P12c: the voice's right channel this block (valid while stereo(); left is the block processBlock wrote)
        [[nodiscard]] bool stereo() const { return m_stereo; }
        // the controls make a stereo voice (a data row with a measured probe B and a width above 0)
        static bool stereoOf(const Raw& raw)
        {
            const Plan p = decode(raw, 1.0, 44100.0);
            return p.netlist && p.width > 0.0 && circuitlib::rows[size_t(p.row)].measured.bGain != 0.0;
        }
        [[nodiscard]] const Block& right() const { return m_right; }

        bool processBlock(Block& out)
        {
            if(!m_prepared) return false;
            const Plan plan = decode(m_controls, m_pitchRatio, m_rate);
            if(plan.netlist) return processLibrary(plan, out);
            m_stereo = false;   // a hand board is mono
            m_libRow = -1;   // a library row chosen again later starts at rest
            if(!build(plan)) { out.fill(0.0f); return false; }
            if(m_pending) startNote(plan);
            m_lastBoard = plan.board; m_lastExc = plan.exc; m_lastNote = noteOf(plan);
            const double gain = plan.level * boardGain(plan.board) / std::sqrt(plan.volts * referenceVolts);
            const double drive = plan.volts * double(m_velocity);
            m_hpCoef = 1.0 / (1.0 + 2.0 * 3.14159265358979323846 * 10.0 / m_osRate);
            switch(plan.board)
            {
                case 0: case 1: runLinear(plan, drive); break;
                case 2: runRes(plan, drive); break;
                case 3: runRelax(plan, drive); break;
                case 4: runClip(plan, drive); break;
                default: runBridge(plan, drive); break;
            }
            for(size_t s = 0; s < blockLength; ++s) out[s] = float(m_y[s] * gain);
            // a bounded, finite state: anything else is a bug caught here and answered with silence
            const size_t n = m_n;
            double energy = 0.0;
            for(size_t i = 0; i < n; ++i) energy += m_weight[i] * m_x[i] * m_x[i];
            if(!std::isfinite(energy) || !std::isfinite(m_hpY) || !std::isfinite(m_vc)) { clearState(); energy = 0.0; out.fill(0.0f); m_trace.fill(0.0f); }
            const double amplitude = std::sqrt(energy / m_capacitance) * std::fabs(gain);
            m_envelope = float(amplitude);
            if(m_excLeft == 0 && !m_oscRun && amplitude < 1.0e-8) clearState();
            if(m_blocksSinceTrigger != UINT32_MAX) ++m_blocksSinceTrigger;
            return true;
        }
        // False once the circuit is down below -100 dBFS and the note is older than a few blocks: the pool may end the voice.
        // A data row also sounds while its excitation or its note gate is on: a relaxation row charges silently before its first firing.
        [[nodiscard]] bool sounding() const { return m_blocksSinceTrigger < 4 || m_envelope > 1.0e-5f || (m_libRow >= 0 && (m_excLeft > 0 || m_gateLeft > 0)); }
        [[nodiscard]] float envelope() const { return m_envelope; }
        [[nodiscard]] double sampleRate() const { return m_rate; }
        // The snapshot's view (fna.snapshot/10 circuit): the board, the note, the excitation of the last block and its trace, traceNodes x blockLength raw volts, node-major.
        [[nodiscard]] int lastBoard() const { return m_lastBoard; }
        [[nodiscard]] int lastExc() const { return m_lastExc; }
        [[nodiscard]] int lastNote() const { return m_lastNote; }
        [[nodiscard]] const Trace& trace() const { return m_trace; }
        // The library solver of the voice (its miss and reset counters; meaningful while a data row plays) and the row of the last block.
        [[nodiscard]] const netlist::Solver& librarySolver() const { return m_lib; }
        [[nodiscard]] netlist::Solver& librarySolver() { return m_lib; }
        [[nodiscard]] int lastRow() const { return m_lastRow; }
        // Damping's reference: the decay rate of DAMP 55 (the knob default); a row's loss values are designed at it.
        static double referenceDecayRate() { return std::log(1000.0) / decaySeconds(55.0); }
        // The library guard (50 x a row's measured peak, docs/PHYSICS-MACHINES.md); off only while `fnaKnobLaws circuitlib` measures that peak.
        static bool& libraryGuard() { static bool on = true; return on; }
        // Tests only: play hand board N (0..5) whatever BORD says, the reference a folded data row is measured against (fnaCircuitLibraryTest fold); -1 off.
        static int& referenceBoard() { static int board = -1; return board; }
        // The library row these controls play, and what the engine reads from it: a `mono` row (measured over 20 us per 32-frame block) plays one voice per track
        // (the pool steals); the CPU meter weighs a data row's voice by its measured cost (ns per 128 frames; 0: a hand board, the family weight stays).
        static size_t rowOf(const Raw& raw) { return circuitlib::rowOf(int(raw.words[0] / 128)); }
        static bool monoOf(const Raw& raw) { return circuitlib::rows[rowOf(raw)].mono; }
        static uint32_t costWeightOf(const Raw& raw) { const auto& r = circuitlib::rows[rowOf(raw)]; return r.builtin < 0 ? uint32_t(r.measured.cost * 4000.0 + 0.5) : 0u; }

        // The per-board output constants (word scale: a default hit peaks around -24 dBFS), measured by fnaCircuitTest.
        static double boardGain(const int board) { static constexpr double g[boardCount] = {0.2918, 0.4938, 13.9, 1.867, 1.97, 0.33}; return g[std::clamp(board, 0, int(boardCount) - 1)]; }

    private:
        using Matrix = circuit::Matrix;
        using Vector = circuit::Vector;

        void clearState()
        {
            m_x.fill(0.0); m_w = 0.0; m_hpX = m_hpY = 0.0; m_vc = relaxHold; m_discharging = false; m_oscRun = false; m_env = 0.0; m_gate = 0.0; m_dec.clear(); m_stash = 0.0;
        }

        // Control side: element values for the plan, then the discretisations. Rebuilt only when the board, the ring frequency, the loss or the one board-specific knob moved.
        bool build(const Plan& plan)
        {
            const std::array<double, 4> key = {plan.ringHz, plan.decayRate, plan.board == 1 ? plan.bite : 0.0, double(plan.board)};
            if(m_built && key == m_key) return true;
            const int os = plan.board >= 2 ? 2 : 1;
            const double osRate = m_rate * os, h = 1.0 / osRate;
            const double pi = 3.14159265358979323846;
            Matrix F{}; Vector Gu{}, Gw{}, weight{};
            size_t n = 0; double inductance = 0.0, capacitance = 0.0;
            circuit::Disc closed{}, open{};
            std::array<circuit::Disc, 4> bridge{};
            double crit = 0.0;
            if(plan.board == 1 || plan.board == 2 || plan.board == 3)
            {
                circuit::LadderModel m;
                double wa, alpha;
                if(plan.board == 1)
                {
                    const double edge = std::min(plan.ringHz * ladderCornerOverRing, 0.45 * m_rate);   // the ladder's dominant ring sits at 0.87 of its corner
                    wa = (2.0 / h) * std::tan(pi * edge * h);                                        // prewarp: the digital ring lands exactly on ringHz
                    alpha = plan.decayRate * (1.0 + 0.25 * wa * wa * h * h);                         // the bilinear map shortens the decay by 1 / (1 + (w h / 2)^2)
                    circuit::ladderModel(wa, alpha, ladderFarads, ladderSourceOverR0 * std::pow(25.0, plan.bite), 0.0, m);
                }
                else if(plan.board == 2)
                {
                    const double target = (2.0 / h) * std::tan(pi * plan.ringHz * h);                // the analog frequency the loop must oscillate at
                    alpha = plan.decayRate * (1.0 + 0.25 * target * target * h * h);
                    wa = target;
                    circuit::ResPoint rp;
                    for(int i = 0; i < 3; ++i) { rp = circuit::resTable.at(alpha / wa); wa = target / rp.rho; }
                    crit = std::exp(rp.lnGc);
                    circuit::ladderModel(wa, alpha, ladderFarads, circuit::resRinOverR0, 0.0, m);
                }
                else
                {
                    wa = (2.0 / h) * std::tan(pi * std::min(plan.ringHz, 0.45 * osRate) * h);       // the tone ladder, properly terminated at both ends
                    alpha = plan.decayRate * (1.0 + 0.25 * wa * wa * h * h);
                    circuit::ladderModel(wa, alpha, ladderFarads, 1.0, 1.0, m);
                }
                n = 7; F = m.F;
                for(size_t i = 0; i < 3; ++i) { weight[2 * i] = m.cs[i]; weight[2 * i + 1] = m.ls[i]; }
                weight[6] = m.cs[3];
                inductance = m.ls[0]; capacitance = m.sumC;
                Matrix Fc = F; Gu = {};
                Fc[0][0] -= m.gsOverC; Gu[0] = m.gsOverC;
                if(!circuit::discretize(Fc, Gu, Gw, n, h, closed)) return false;
                if(plan.board == 1 && !circuit::discretize(F, Vector{}, Gw, n, h, open)) return false;
            }
            else
            {
                const double wa = (2.0 / h) * std::tan(pi * plan.ringHz * h);
                const double alpha = plan.decayRate * (1.0 + 0.25 * wa * wa * h * h);
                const double C = tankFarads, w0sq = wa * wa + alpha * alpha;
                const double L = 1.0 / (C * w0sq), R = 2.0 * alpha * L, z0 = std::sqrt(L / C);
                const double gs = 1.0 / (sourceOverImpedance * z0);
                n = plan.board == 0 ? 2 : 3; inductance = L; capacitance = C;
                F[0][1] = -1.0 / C; F[1][0] = 1.0 / L; F[1][1] = -R / L;
                weight[0] = C; weight[1] = L;
                m_gsOverC = gs / C; m_R = R; m_z0 = z0;
                Matrix Fc;
                if(plan.board == 5)
                {
                    const double RL = bridgeLoadOverZ0 * z0, C2 = 0.12 / (plan.ringHz * RL);
                    F[2][2] = -1.0 / (RL * C2);
                    weight[2] = C2;
                    Fc = F; Fc[0][0] -= m_gsOverC; Gu = {}; Gu[0] = m_gsOverC;
                    for(int sgn = 0; sgn < 2; ++sgn)
                    {
                        const double s = sgn == 0 ? 1.0 : -1.0;
                        Vector gw{}; gw[0] = -s / C; gw[2] = 1.0 / C2;
                        if(!circuit::discretize(F, Vector{}, gw, n, h, bridge[size_t(sgn)])) return false;
                        if(!circuit::discretize(Fc, Gu, gw, n, h, bridge[size_t(2 + sgn)])) return false;
                    }
                }
                else if(plan.board == 0)
                {
                    Fc = F; Fc[0][0] -= m_gsOverC; Gu = {}; Gu[0] = m_gsOverC;
                    if(!circuit::discretize(Fc, Gu, Gw, n, h, closed)) return false;
                    if(!circuit::discretize(F, Vector{}, Gw, n, h, open)) return false;
                }
                else
                {   // Clip: the tank node feeds the clipper node through Rc = 20 z0; the pair of diodes sits on that node behind a pole at 6 f0
                    const double Rc = 20.0 * z0, C3 = 1.0 / (2.0 * pi * 6.0 * plan.ringHz * Rc);
                    F[2][0] = 1.0 / (Rc * C3); F[2][2] = -1.0 / (Rc * C3); F[0][0] -= 1.0 / (Rc * C); F[0][2] += 1.0 / (Rc * C);   // the link loads the tank lightly
                    weight[2] = C3;
                    Gw[2] = 1.0 / C3;
                    Fc = F; Fc[0][0] -= m_gsOverC; Gu = {}; Gu[0] = m_gsOverC;
                    if(!circuit::discretize(Fc, Gu, Gw, n, h, closed)) return false;
                    if(!circuit::discretize(F, Vector{}, Gw, n, h, open)) return false;
                }
            }
            if(m_built && plan.board == m_board && m_inductance > 0.0 && inductance > 0.0)
            {   // a moved inductance keeps the magnetic energy: the coil currents scale by sqrt(Lold / Lnew), the capacitor voltages stay
                const double s = std::sqrt(m_inductance / inductance);
                if(n == 7) { m_x[1] *= s; m_x[3] *= s; m_x[5] *= s; } else m_x[1] *= s;
            }
            else if(!m_built || plan.board != m_board) { clearState(); m_trace.fill(0.0f); }
            m_closed = closed; m_open = open; m_bridge = bridge;
            m_n = n; m_board = plan.board; m_os = size_t(os); m_osRate = osRate; m_inductance = inductance; m_capacitance = capacitance;
            m_weight = weight; m_crit = crit; m_hp = plan.board == 1 || plan.board == 2 || plan.board == 3 || plan.board == 5;
            m_key = key; m_built = true;
            return true;
        }

        void startNote(const Plan& plan)
        {
            m_pending = false;
            m_excKind = plan.exc;
            m_phase = 0.0;
            size_t window = 0;
            switch(plan.exc)
            {
                case 0: window = std::max<size_t>(2, size_t(std::lround(0.25 / plan.ringHz * m_osRate))); break;   // a quarter period of the ring: a battery step
                case 1: window = std::max<size_t>(2, size_t(std::lround(pulseSeconds * m_osRate))); break;
                default: window = size_t(std::lround(plan.noteSeconds * m_osRate)); break;
            }
            if(plan.board == 3)
            {   // the Relax supply: the note length (Step, Train, Noise) or a 4 ms blip (Pulse); the oscillator restarts empty
                window = size_t(std::lround((plan.exc == 1 ? 0.004 : plan.noteSeconds) * m_osRate));
                m_vc = relaxHold; m_discharging = false; m_oscRun = true; m_env = 0.0;
            }
            m_excLeft = window;
            m_gateLeft = size_t(std::lround(plan.noteSeconds * m_osRate));
            m_driven = false;
            m_burst = 1.0; m_burstDecay = 1.0;
        }

        double noise()
        {
            m_rng ^= m_rng << 13; m_rng ^= m_rng >> 17; m_rng ^= m_rng << 5;
            return double(int32_t(m_rng)) * (1.0 / 2147483648.0);
        }
        // One sample of the excitation: the voltage and whether the switch is closed (Step and Pulse: closed for the window; Train: chopped at the note's frequency; Noise: closed, white).
        double excite(bool& closed, const double drive, const double trainStep)
        {
            closed = false;
            if(m_excLeft == 0) return 0.0;
            --m_excLeft;
            if(m_driven)
            {   // P12: a pitched source into the excite part while the gate is open (20 ms attack and release by the gate's own smoothing); PolyBLEP saw and square
                closed = true;
                const double t = m_phase, dt = m_genStep;
                const auto blep = [dt](double x) { if(x < dt) { x /= dt; return x + x - x * x - 1.0; } if(x > 1.0 - dt) { x = (x - 1.0) / dt; return x * x + x + x + 1.0; } return 0.0; };
                double w;
                switch(m_excKind)
                {
                    case 0: w = 2.0 * t - 1.0 - blep(t); break;
                    case 1: { double t2 = t + 0.5; if(t2 >= 1.0) t2 -= 1.0; w = (t < 0.5 ? 1.0 : -1.0) + blep(t) - blep(t2); break; }
                    case 2: w = std::sin(2.0 * 3.14159265358979323846 * t); break;
                    default: w = noise(); break;
                }
                m_phase += dt; if(m_phase >= 1.0) m_phase -= 1.0;
                return drive * w * m_gate;
            }
            switch(m_excKind)
            {
                case 2: { closed = m_phase < trainDuty; m_phase += trainStep; if(m_phase >= 1.0) m_phase -= 1.0; return closed ? drive : 0.0; }
                case 3: { closed = true; const double b = m_burst; m_burst *= m_burstDecay; return drive * noise() * b; }
                default: closed = true; return drive;
            }
        }
        // One output frame's worth of internal samples: the raw node voltage y, the high-pass for the boards with a DC path, the decimator, the trace.
        // P12c: probe B into the right channel's block (its own DC block and decimator), only while the plan is stereo
        void putRight(const size_t s, const size_t sub, double y)
        {
            if(m_hp) { const double hp = m_hpCoef * (m_hpYB + y - m_hpXB); m_hpXB = y; m_hpYB = hp; y = hp; }
            if(m_os == 1) m_yB[s] = y;
            else if(sub == 0) m_stashB = y;
            else m_yB[s] = m_decB.push(m_stashB, y);
        }
        void put(const size_t s, const size_t sub, double y, const double ta, const double tb, const double tc)
        {
            if(m_hp) { const double hp = m_hpCoef * (m_hpY + y - m_hpX); m_hpX = y; m_hpY = hp; y = hp; }
            if(m_os == 1) m_y[s] = y;
            else if(sub == 0) m_stash = y;
            else m_y[s] = m_dec.push(m_stash, y);
            if(sub + 1 == m_os) { m_trace[s] = float(ta); m_trace[blockLength + s] = float(tb); m_trace[2 * blockLength + s] = float(tc); }
        }

        // Boards 0 and 1: the linear circuits. x1 = Ad x0 + bu (u0 + u1), the switch's matrices.
        void runLinear(const Plan& plan, const double drive)
        {
            const bool ladder = m_board == 1;
            const size_t n = m_n;
            const double trainStep = plan.hz / m_osRate;
            for(size_t s = 0; s < blockLength; ++s)
            {
                bool closed;
                const double u1 = excite(closed, drive, trainStep);
                const circuit::Disc& d = closed ? m_closed : m_open;
                Vector x1{};
                for(size_t i = 0; i < n; ++i)
                {
                    double acc = d.bu[i] * (m_uPrev + u1);
                    for(size_t j = 0; j < n; ++j) acc += d.ad[i][j] * m_x[j];
                    x1[i] = acc;
                }
                m_x = x1; m_uPrev = u1;
                if(ladder) put(s, 0, m_x[6], m_x[0], m_x[2], m_x[6]);
                else put(s, 0, m_x[0], m_x[0], m_x[1] * m_R, m_x[0]);
            }
        }

        // Board 2: the ladder with the soft-limited feedback from node 4 to node 1. The feedback of this sample uses node 4 as x0 predicts it (the direct input -> node 4
        // term is of the order h^7, below rounding), so the loop has no extra delay and the self-oscillation sits on the corner.
        void runRes(const Plan& plan, const double drive)
        {
            const circuit::Disc& d = m_closed;
            const double trainStep = plan.hz / m_osRate;
            const double g = loopGain(plan.bite) * m_crit;
            const double vs = std::max(resLimiterOverDrive * drive, 1.0e-6);
            const double vo = 1.5 * vs, rel = 1.0 - std::exp(-1.0 / (0.02 * m_osRate));
            for(size_t s = 0; s < blockLength; ++s)
                for(size_t sub = 0; sub < m_os; ++sub)
                {
                    bool closed;
                    const double uE = excite(closed, drive, trainStep);
                    m_gate += ((m_gateLeft > 0 ? 1.0 : 0.0) - m_gate) * rel;
                    if(m_gateLeft > 0) --m_gateLeft; else if(m_gate < 1.0e-12) m_gate = 0.0;
                    double pred = d.bu[6] * m_uPrev;
                    for(size_t j = 0; j < 7; ++j) pred += d.ad[6][j] * m_x[j];
                    const double u1 = uE - g * m_gate * vs * std::tanh(pred / vs);
                    Vector x1{};
                    for(size_t i = 0; i < 7; ++i)
                    {
                        double acc = d.bu[i] * (m_uPrev + u1);
                        for(size_t j = 0; j < 7; ++j) acc += d.ad[i][j] * m_x[j];
                        x1[i] = acc;
                    }
                    m_x = x1; m_uPrev = u1;
                    put(s, sub, vo * std::tanh(m_x[6] / vo), m_x[0], m_x[2], m_x[6]);   // the output tap bends at 1.5 vs: a Train at the resonance does not run away
                }
        }

        // Board 3: the relaxation oscillator (exact exponentials, sub-sample switching) through the tone ladder.
        void runRelax(const Plan& plan, const double drive)
        {
            const circuit::Disc& d = m_closed;
            const double h = 1.0 / m_osRate, period = 1.0 / plan.hz;
            const double fall = 0.01 + 0.49 * plan.bite * plan.bite;         // the share of the period the switch conducts
            const double tauC = (1.0 - fall) * period / std::log((relaxSupply - relaxHold) / (relaxSupply - relaxFire));
            const double tauD = fall * period / std::log(relaxFire / relaxHold);
            const double aC = std::exp(-h / tauC), aD = std::exp(-h / tauD);
            const double mid = 0.5 * (relaxFire + relaxHold), amp = relaxFire - relaxHold;
            const double atk = 1.0 - std::exp(-1.0 / (0.002 * m_osRate)), decay = std::exp(-plan.decayRate * h);
            const double trainStep = plan.hz / m_osRate;
            for(size_t s = 0; s < blockLength; ++s)
                for(size_t sub = 0; sub < m_os; ++sub)
                {
                    double u = 0.0;
                    if(m_oscRun)
                    {
                        double rem = h;
                        for(int guard = 0; guard < 6 && rem > 0.0; ++guard)
                        {
                            if(!m_discharging)
                            {
                                const double vn = relaxSupply - (relaxSupply - m_vc) * (rem == h ? aC : std::exp(-rem / tauC));
                                if(vn < relaxFire) { m_vc = vn; rem = 0.0; }
                                else { rem -= std::min(rem, tauC * std::log((relaxSupply - m_vc) / (relaxSupply - relaxFire))); m_vc = relaxFire; m_discharging = true; }
                            }
                            else
                            {
                                const double vn = m_vc * (rem == h ? aD : std::exp(-rem / tauD));
                                if(vn > relaxHold) { m_vc = vn; rem = 0.0; }
                                else { rem -= std::min(rem, tauD * std::log(m_vc / relaxHold)); m_vc = relaxHold; m_discharging = false; }
                            }
                        }
                        const bool inWindow = m_excLeft > 0;
                        if(inWindow) { --m_excLeft; m_env += (1.0 - m_env) * atk; } else m_env *= decay;
                        double gate = 1.0;
                        if(m_excKind == 2) { gate = m_phase < 0.5 ? 1.0 : 0.0; m_phase += trainStep; if(m_phase >= 1.0) m_phase -= 1.0; }
                        u = drive * m_env * ((m_vc - mid) / relaxFire * gate + (m_excKind == 3 ? 0.5 * amp / relaxFire * noise() : 0.0));
                        if(!inWindow && m_env < 1.0e-9) m_oscRun = false;
                    }
                    Vector x1{};
                    for(size_t i = 0; i < 7; ++i)
                    {
                        double acc = d.bu[i] * (m_uPrev + u);
                        for(size_t j = 0; j < 7; ++j) acc += d.ad[i][j] * m_x[j];
                        x1[i] = acc;
                    }
                    m_x = x1; m_uPrev = u;
                    put(s, sub, m_x[6], m_vc, m_x[2], m_x[6]);
                }
        }

        // Board 4: the tank feeds a clipper node (through Rc, behind a pole) with an anti-parallel diode pair on it; the node's voltage and the pair's current come from one
        // scalar equation. The pair's current enters with the full step weight (2 bw w1): the trapezoid rings at Nyquist on a stiff diode.
        void runClip(const Plan& plan, const double drive)
        {
            const double trainStep = plan.hz / m_osRate;
            const double a = plan.knee, Is = diodeSaturationAmps;
            for(size_t s = 0; s < blockLength; ++s)
                for(size_t sub = 0; sub < m_os; ++sub)
                {
                    bool closed;
                    const double u1 = excite(closed, drive, trainStep);
                    const circuit::Disc& d = closed ? m_closed : m_open;
                    Vector k{};
                    for(size_t i = 0; i < 3; ++i)
                    {
                        double acc = d.bu[i] * (m_uPrev + u1);
                        for(size_t j = 0; j < 3; ++j) acc += d.ad[i][j] * m_x[j];
                        k[i] = acc;
                    }
                    double v1, w1;
                    circuit::antiparallelDiodes(k[2], 2.0 * d.bw[2], a, Is, v1, w1);
                    m_x[0] = k[0] + 2.0 * d.bw[0] * w1; m_x[1] = k[1] + 2.0 * d.bw[1] * w1; m_x[2] = v1; m_w = w1; m_uPrev = u1;
                    put(s, sub, v1, m_x[0], v1, -w1 * m_z0);
                }
        }

        // Board 5: the tank into a diode bridge with a smoothing capacitor and a load. The bridge current I = Is (exp(z / a) - 1), z = s v - vo - s delta (s the sign of the
        // tank voltage), flows out of the tank (s I) and into the load: one scalar equation per sample, solved by Lambert W.
        void runBridge(const Plan& plan, const double drive)
        {
            const double trainStep = plan.hz / m_osRate;
            const double a = plan.knee, Is = bridgeSaturationAmps, delta = 0.8 * plan.bite;
            for(size_t s = 0; s < blockLength; ++s)
                for(size_t sub = 0; sub < m_os; ++sub)
                {
                    bool closed;
                    const double u1 = excite(closed, drive, trainStep);
                    const size_t base = closed ? 2 : 0;
                    const circuit::Disc& d0 = m_bridge[base + (m_sPrev > 0 ? 0 : 1)];
                    Vector k{};
                    for(size_t i = 0; i < 3; ++i)
                    {
                        double acc = d0.bu[i] * (m_uPrev + u1);   // the bridge current enters with the full step weight (2 bw w1), not the trapezoid: the trapezoid rings at Nyquist on a stiff diode
                        for(size_t j = 0; j < 3; ++j) acc += d0.ad[i][j] * m_x[j];
                        k[i] = acc;
                    }
                    const int s1 = k[0] >= 0.0 ? 1 : -1;
                    const circuit::Disc& d1 = m_bridge[base + (s1 > 0 ? 0 : 1)];
                    const double sf = double(s1);
                    const double Q = 2.0 * (-sf * d1.bw[0] + d1.bw[2]);
                    const double zk = sf * (k[0] - delta) - k[2];
                    const double c = std::max(Q * Is / a, 1.0e-300), A = (zk + Q * Is) / a;
                    const double y = A - circuit::lambertWOfExp(std::log(c) + A);
                    const double w1 = std::max(0.0, Is * (std::exp(std::min(y, 600.0)) - 1.0));   // no reverse leakage (it would chatter the sign at rest)
                    // the injection of this step uses the matrices of the sign it chose
                    for(size_t i = 0; i < 3; ++i) m_x[i] = k[i] + 2.0 * d1.bw[i] * w1;
                    m_w = w1; m_sPrev = s1; m_uPrev = u1;
                    put(s, sub, m_x[2], m_x[0], m_x[2], w1 * m_z0);
                }
        }

        // ---- the library rows (data, engine/fnaNetlist.h) ---------------------------------------------------------------------------------------------
        void clearLibrary()
        {
            m_lib.clear(); m_hpX = m_hpY = 0.0; m_dec.clear(); m_stash = 0.0; m_gate = 0.0;
        }
        // Control side: the row's values for this plan, a rebuild only when the row, the note, DAMP, Tone, Bite or the rate moved (states carried within a row).
        bool buildLibrary(const Plan& plan, const circuitlib::Row& row, const netlist::Compiled& compiled)
        {
            const size_t os = compiled.M > 0 ? 2 : 1;
            const double osRate = m_rate * double(os), h = 1.0 / osRate, pi = 3.14159265358979323846;
            m_libTop = (os > 1 ? 0.05 : 0.2) * m_rate;   // the Train and the Step's quarter period stop there too
            const double f = std::min(row.driven ? plan.hz * row.corner : plan.hz * row.measured.pitch, m_libTop);   // a library circuit tunes at most to a tenth of the rate with a nonlinear part (4.4 kHz at 44.1, a fifth without): above it the pitch stops rising
            netlist::Scale scale;
            scale.note = std::tan(pi * f * h) / (pi * h) / circuitlib::fRef;   // prewarped: the discrete ring lands on f
            scale.damp = plan.decayRate / referenceDecayRate();
            scale.tone = plan.tone; scale.bite = plan.biteScale;
            const std::array<double, 6> key = {double(plan.row), scale.note, scale.damp, scale.tone, scale.bite, osRate};
            if(m_libRow == plan.row && key == m_libKey) return true;
            if(m_libRow != plan.row)
            {   // a new row starts at rest; the hand boards rebuild from scratch when they come back
                m_lib.forget(); clearLibrary(); m_trace.fill(0.0f); m_built = false;
            }
            if(!m_lib.build(row.circuit, compiled, scale, h)) { m_libRow = -1; return false; }
            m_libRow = plan.row; m_libKey = key;
            m_os = os; m_osRate = osRate; m_hp = true;
            return true;
        }
        void startLibraryNote(const Plan& plan, const circuitlib::Row& row)
        {
            m_pending = false;
            m_excKind = plan.exc;
            m_phase = 0.0;
            size_t window = 0;
            switch(plan.exc)
            {
                case 0: window = row.holdNote ? size_t(std::lround(plan.noteSeconds * m_osRate)) : std::max<size_t>(2, size_t(std::lround(row.contact / std::min(plan.hz, m_libTop) * m_osRate))); break;
                case 1: window = std::max<size_t>(2, size_t(std::lround(pulseSeconds * m_osRate))); break;
                default: window = size_t(std::lround(plan.noteSeconds * m_osRate)); break;
            }
            m_gateLeft = size_t(std::lround(plan.noteSeconds * m_osRate));
            m_driven = row.driven;
            m_held = m_holdRequest && row.held;
            m_releasing = false; m_relGain = 1.0;
            // the release of a held note: the row's own (data, by kind), shortened by a higher Damping and lengthened by a lower one (square root of the
            // decay-rate ratio, 0.25 .. 4 times)
            m_releaseSeconds = row.release * std::clamp(std::sqrt(referenceDecayRate() / std::max(plan.decayRate, 1.0e-9)), 0.25, 4.0);
            m_holdExc = row.driven || row.holdNote || plan.exc >= 2;   // the excitation that lasts as long as the gate (a source, a supply, a Train, Noise)
            m_holdRequest = false;
            const bool own = row.folds < 0;   // a fold keeps its hand board's flat Noise (P7's fold bar)
            m_burst = 1.0; m_burstDecay = own ? std::exp(-4.0 / double(std::max<size_t>(window, 1))) : 1.0;   // P12: a Noise strike falls like a capacitor discharging (tau = a quarter of the window)
            m_noiseScale = own ? std::sqrt(m_rate / 44100.0 * (row.noiseTracks ? circuitlib::fRef / std::max(plan.hz, 1.0) : 1.0)) : 1.0;   // the same noise density per hertz at every rate (white to the host's Nyquist)
            m_noiseLp = own ? std::exp(-2.0 * 3.14159265358979323846 * 16000.0 / m_rate) : 0.0; m_nz1 = m_nz2 = 0.0;   // and band-limited to 16 kHz (two one-pole stages)
            if(m_driven) window = m_gateLeft + size_t(std::lround(drivenTail * m_osRate));   // the source plays through the gate and its release
            m_excLeft = window;
        }
        bool processLibrary(const Plan& plan, Block& out)
        {
            const circuitlib::Row& row = circuitlib::rows[size_t(plan.row)];
            const netlist::Compiled& compiled = circuit::libraryTable.k[size_t(plan.row)];
            if(!buildLibrary(plan, row, compiled)) { out.fill(0.0f); return false; }
            if(m_pending) startLibraryNote(plan, row);
            if(m_held || m_releasing)
            {   // a held note (and its release): the gate (and a gate-long excitation) stays open through this block
                const size_t block = blockLength * m_os + 1;
                m_gateLeft = std::max(m_gateLeft, block);
                if(m_holdExc) m_excLeft = std::max(m_excLeft, block + (m_driven ? size_t(std::lround(drivenTail * m_osRate)) : 0));
            }
            m_lastBoard = plan.board; m_lastExc = plan.exc; m_lastNote = noteOf(plan); m_lastRow = plan.row;
            const double gain = plan.level * row.measured.trim / std::sqrt(plan.volts * referenceVolts);
            const bool stereo = plan.width > 0.0 && row.measured.bGain != 0.0;
            if(stereo != m_stereo) { m_hpXB = m_hpYB = 0.0; m_decB.clear(); m_stashB = 0.0; m_yB.fill(0.0); m_stereo = stereo; }
            const double drive = plan.volts * double(m_velocity);
            m_lib.setGuard(libraryGuard() && row.measured.peak > 0.0 ? 50.0 * row.measured.peak * std::max(1.0, plan.volts / referenceVolts) : 0.0);
            // the DC block follows the note (10 Hz at C4, 2..40 Hz): a row with a DC part (a rectifier) keeps its shape, and so its level, at every note
            const double dcHz = std::clamp(10.0 * plan.hz * row.measured.pitch / circuitlib::fRef, 2.0, 40.0);
            m_hpCoef = 1.0 / (1.0 + 2.0 * 3.14159265358979323846 * dcHz / m_osRate);
            const double trainStep = std::min(plan.hz, m_libTop) / m_osRate;
            m_genStep = std::min(plan.hz, 0.2 * m_osRate) / m_osRate;   // a driven row's source plays the note (to a fifth of the internal rate)
            const double rel = 1.0 - std::exp(-1.0 / (0.02 * m_osRate));
            std::array<double, netlist::probeCount> probe{};
            for(size_t s = 0; s < blockLength; ++s)
                for(size_t sub = 0; sub < m_os; ++sub)
                {
                    bool closed;
                    double u = excite(closed, drive, trainStep);
                    if(m_excKind == 3)
                    {   // noise is drawn at the host rate (held at 2x): white to the host's Nyquist, not beyond; a data row's noise has the same density at every rate
                        if(sub == 0)
                        {
                            if(m_noiseLp > 0.0) { u *= m_noiseScale; m_nz1 = u + m_noiseLp * (m_nz1 - u); m_nz2 = m_nz1 + m_noiseLp * (m_nz2 - m_nz1); u = m_nz2; }
                            m_stashU = u;
                        }
                        else u = m_stashU;
                    }
                    m_gate += ((m_gateLeft > 0 ? 1.0 : 0.0) - m_gate) * rel;
                    if(m_gateLeft > 0) --m_gateLeft; else if(m_gate < 1.0e-12) m_gate = 0.0;
                    m_lib.setKey(closed);
                    m_lib.step({u, 1.0}, m_gate, probe);
                    put(s, sub, probe[0], probe[0], probe[1], probe[0]);
                    if(stereo) putRight(s, sub, probe[1]);
                }
            double peak = 0.0;
            if(stereo)
            {   // right = A + width x (B' - A), B' = B x bGain (A's loudness and polarity); scaled like the output, the release gain applied below in step
                const double w = plan.width, bg = row.measured.bGain;
                for(size_t s = 0; s < blockLength; ++s) m_right[s] = float((m_y[s] + w * (bg * m_yB[s] - m_y[s])) * gain);
            }
            if(m_relGain != 1.0 || m_releasing)
            {   // a held note's release: the output falls exponentially; at -60 dB the gate closes and the gain stays where it is (no step back up)
                for(size_t s = 0; s < blockLength; ++s)
                {
                    if(m_releasing || m_relGain > 1.0e-5)
                    {   // at -60 dB the gate closes (closeHeld); the fade runs on to -100 dB, then the gain stays (no step back up)
                        if(m_relGain > 1.0e-5) m_relGain *= m_relStep;
                        if(m_releasing && m_relGain < 1.0e-3) closeHeld();
                    }
                    out[s] = float(m_y[s] * gain * m_relGain); peak = std::max(peak, std::fabs(double(out[s])));
                    if(stereo) m_right[s] = float(double(m_right[s]) * m_relGain);
                }
            }
            else for(size_t s = 0; s < blockLength; ++s) { out[s] = float(m_y[s] * gain); peak = std::max(peak, std::fabs(double(out[s]))); }
            if(!std::isfinite(peak) || !std::isfinite(m_hpY)) { clearLibrary(); out.fill(0.0f); m_trace.fill(0.0f); peak = 0.0; }
            // a peak hold with a 50 ms release: the voice ends once the circuit has rung out
            m_envelope = float(std::max(peak, double(m_envelope) * std::exp(-double(blockLength) / (0.05 * m_rate))));
            if(m_excLeft == 0 && m_gateLeft == 0 && m_gate == 0.0 && m_envelope < 1.0e-8f) { clearLibrary(); m_envelope = 0.0f; }
            if(m_blocksSinceTrigger != UINT32_MAX) ++m_blocksSinceTrigger;
            return true;
        }

        double m_rate = 44100.0, m_osRate = 44100.0;
        Raw m_controls;
        double m_pitchRatio = 1.0;
        circuit::Disc m_closed, m_open;
        std::array<circuit::Disc, 4> m_bridge{};   // [closed * 2 + (sign < 0)]
        circuit::HalfBand m_dec;
        Vector m_x{}, m_weight{};
        size_t m_n = 2, m_os = 1;
        int m_board = 0, m_lastBoard = 0, m_lastExc = 0, m_lastNote = 60, m_excKind = 0, m_sPrev = 1;
        double m_gsOverC = 0.0, m_R = 1.0, m_z0 = 1.0, m_crit = 0.0, m_hpCoef = 0.0;
        double m_inductance = 0.0, m_capacitance = 1.0;
        std::array<double, 4> m_key{};
        std::array<double, blockLength> m_y{};
        Trace m_trace{};
        double m_w = 0.0, m_uPrev = 0.0, m_hpX = 0.0, m_hpY = 0.0, m_stash = 0.0, m_phase = 0.0, m_gate = 0.0, m_vc = relaxHold, m_env = 0.0;
        size_t m_excLeft = 0, m_gateLeft = 0;
        uint32_t m_rng = 0x9e3779b9u;
        float m_velocity = 1.0f, m_envelope = 0.0f;
        uint32_t m_blocksSinceTrigger = 0;
        netlist::Solver m_lib;                     // the data rows' circuit
        std::array<double, 6> m_libKey{};
        int m_libRow = -1, m_lastRow = 0;
        double m_stashU = 0.0;
        double m_genStep = 0.0;                    // a driven row's source: phase step per internal sample
        bool m_driven = false;
        bool m_held = false, m_holdRequest = false, m_holdExc = false;   // P12b: a played note holds a held row's gate until its NoteOff
        bool m_releasing = false;                  // P12b-fix: the held note's release is running
        double m_relGain = 1.0, m_relStep = 1.0, m_releaseSeconds = 0.1;
        bool m_stereo = false;                      // P12c: the right channel is running
        std::array<double, blockLength> m_yB{};
        Block m_right{};
        double m_hpXB = 0.0, m_hpYB = 0.0, m_stashB = 0.0;
        circuit::HalfBand m_decB;
        void closeHeld()
        {
            m_releasing = false;
            m_gateLeft = 0;
            const size_t tail = size_t(std::lround(drivenTail * m_osRate));
            m_excLeft = m_driven ? std::min(m_excLeft, tail) : (m_holdExc ? 0 : m_excLeft);
        }
        double m_burst = 1.0, m_burstDecay = 1.0;
        double m_noiseScale = 1.0, m_noiseLp = 0.0, m_nz1 = 0.0, m_nz2 = 0.0;   // a data row's Noise: density per hertz and the 16 kHz band limit   // the Noise excitation's envelope (library rows: a discharging capacitor; hand boards: flat)
        static constexpr double drivenTail = 0.1;  // a driven row's source runs this long past the gate (its release)
        double m_libTop = 4410.0;                 // the highest frequency a library row tunes to at this rate
        bool m_pending = false, m_built = false, m_prepared = false, m_hp = false, m_discharging = false, m_oscRun = false;
    };
}
