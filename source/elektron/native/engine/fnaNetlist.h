#pragma once
// The netlist solver of the circuit library (docs/PHYSICS-MACHINES.md "Circuit solver: bounded design", milestone P3). Own work from textbook circuit theory:
// modified nodal analysis (Ho, Ruehli, Brennan 1975), trapezoidal companion models for every capacitor and inductor, the nonlinear parts pulled out as ports and
// the whole circuit reduced to a state-space form per sample (the nodal DK method: Yeh 2009; Holters and Zolzer 2011), Newton on the port voltages with the
// junction-voltage limiting of SPICE (Nagel 1975). No third-party source, no table, no recovered DSP.
//
// A circuit is data (`Circuit`: parts, nodes, two probes, the source the excitation drives). Three stages, each bounded:
//   compile (static, once per row)        node merging for wires, the order of states, ports and sources, the caps checked; no maths
//   build   (control side, on a change)   the part values for the note / Damping / Tone / Bite, the MNA matrix stamped and LU-solved once, the per-sample
//                                         matrices A..F, Dy..Fy formed (N <= 24: about 25k flops); the reactive states keep their voltages and currents
//   step    (per sample, audio thread)    p = D x + E u; Newton on v = p + F f(v) from the last two solutions extrapolated (<= 4 iterations, 8 after a reset
//                                         or a rebuild; done when the relative change, or the next one estimated from the quadratic convergence, is under 1e-9);
//                                         probes y = Dy x + Ey u + Fy i;
//                                         x' = A x + B u + C i. No allocation, no lock, no branch on the part list.
// Conventions: node 0 is ground. A part's current flows from a to b through it. A source drives node a against b; a current source pushes its current into a.
// A controlled source (Vccs, TanhAmp) senses c - d and drives a - b. Probes: a node pair's voltage, or one part's current (resistor, voltage source, capacitor,
// inductor, nonlinear part).
// Non-convergence: the last iterate is kept (the limiting keeps it finite) and counted as a miss. A non-finite value or a probe beyond the guard resets the
// circuit to rest, counts a reset and fades the probes to zero over 32 samples.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fna
{
    namespace netlist
    {
        // The caps (docs/PHYSICS-MACHINES.md): a circuit beyond one is refused by compile() (and by scripts/fna-circuits.mjs before it reaches the engine).
        constexpr size_t maxParts = 40, maxNodes = 24, maxStates = 16, maxPorts = 8, maxSources = 2, probeCount = 2;
        constexpr size_t maxDim = maxNodes + maxSources;              // MNA unknowns: node voltages and voltage-source currents
        constexpr int newtonCap = 4, newtonCapFirst = 8;               // iterations per sample; after a reset or a rebuild
        constexpr double newtonTolerance = 1.0e-9;                     // relative change of every port voltage (floor 1 mV)
        constexpr double thermalVolts = 0.025852;                      // kT/q at 300 K
        constexpr double gmin = 1.0e-12;                               // every node to ground: a floating node stays solvable
        constexpr double expLimit = 80.0;                              // exp() argument cap; beyond it the device law continues linearly (finite, monotone)
        constexpr size_t fadeSamples = 32;

        // P5 parts with memory (their state lives in the solver, updated after each sample): Neon (a glow lamp: on above the strike voltage, off below the
        // extinguish voltage), Lamp (a filament: its resistance rises with the power it has been heated by), SatCoil (an iron-core coil whose current is a
        // cubic of its flux), NoiseDiode (a Zener: forward diode, breakdown at Vz, shot noise from a fixed-seed generator), Chua (the piecewise-linear negative
        // resistor of Chua's circuit). Switch (P7): a resistance in series with the excitation's key, open (1 GOhm) while the key is up, as the hand boards' battery switch.
        enum class Kind : uint8_t { Wire, Resistor, Capacitor, Inductor, VoltageSource, CurrentSource, Diode, DiodePair, NegResistor, TanhAmp, Vccs, Neon, Lamp, SatCoil, NoiseDiode, Chua, Switch };
        // How a part's value follows the knobs. r = the note's scale, d = the Damping factor (the decay rate against the row's default), t / b = the Tone / Bite multipliers.
        //   Loss  R * d / r  (series loss: the decay rate in seconds follows Damping at any note)   LossQ  R * d  (the Q follows Damping, the same at any note)
        //   Leak  R * r / d  (parallel leak)                                                        LeakQ  R / d
        //   Tone  value * t^power                                                                   Bite   value * b^power
        //   Track R * r (a resistance that rises with the note, as a bias current that must fall with it)
        enum class Follow : uint8_t { Fixed, Loss, LossQ, Leak, LeakQ, Tone, Bite, Track };

        struct Part
        {
            Kind kind = Kind::Resistor;
            uint8_t a = 0, b = 0, c = 0, d = 0;   // nodes; c, d: the sensing pair of a controlled source
            double value = 0.0;                   // ohm, farad, henry; a source: volts (amps) per unit of its input; Diode / DiodePair: Is; NegResistor: g; TanhAmp / Vccs: gm (siemens)
            double p2 = 0.0;                      // Diode / DiodePair: the emission coefficient n; NegResistor / TanhAmp: Vs (volts)
            bool note = false;                    // a capacitor or inductor that follows the note: value / r
            bool gate = false;                    // a NegResistor or TanhAmp whose strength follows the note gate, per sample
            Follow follow = Follow::Fixed;
            double power = 1.0;
            // the third and fourth device numbers: NegResistor p3 = asymmetry (an N that is not symmetric); Neon p2 strike, p3 extinguish (volts), p4 the
            // switching time (s); Lamp p2 = 1/W of resistance rise, p3 the heating time (s); SatCoil p2 = the saturation current (A); NoiseDiode p2 n,
            // p3 the breakdown Vz, p4 the noise (A per sqrt(A)); Chua value Ga, p2 Gb (siemens), p3 the breakpoint E, p4 the saturation E2 (volts; 0: 10 E)
            double p3 = 0.0, p4 = 0.0;
        };
        enum class ProbeKind : uint8_t { Voltage, Current };
        struct Probe { ProbeKind kind = ProbeKind::Voltage; uint8_t a = 0, b = 0, part = 0; };

        struct Circuit
        {
            const Part* parts = nullptr;
            size_t count = 0;
            std::array<Probe, probeCount> probe{};
            uint8_t excite = 0;                   // the part index of the source the excitation drives (the other source, if any, is a fixed supply: input 1)
        };

        struct Scale { double note = 1.0, damp = 1.0, tone = 1.0, bite = 1.0; };

        // ---- compile: index form, caps ------------------------------------------------------------------------------------------------------------------
        enum class Refusal : uint8_t { None, Parts, Nodes, States, Ports, Sources, NodeId, Excite, Probe, Value };
        struct Compiled
        {
            Refusal refusal = Refusal::Parts;
            uint8_t nodes = 0, dim = 0, S = 0, M = 0, U = 0;
            std::array<uint8_t, maxNodes + 1> node{};       // data node -> 1 + MNA index, 0 = ground (wires merged)
            std::array<uint8_t, maxStates> state{};         // part index of each reactive state
            std::array<uint8_t, maxPorts> port{};           // part index of each nonlinear port
            std::array<uint8_t, maxSources> source{};       // part index of each source; source[0] is the excitation
            std::array<uint8_t, maxSources> vsRow{};        // the MNA row of a voltage source (0 for a current source)
            [[nodiscard]] bool ok() const { return refusal == Refusal::None; }
        };
        constexpr bool reactive(const Kind k) { return k == Kind::Capacitor || k == Kind::Inductor; }
        constexpr bool nonlinear(const Kind k) { return k == Kind::Diode || k == Kind::DiodePair || k == Kind::NegResistor || k == Kind::TanhAmp || k == Kind::Neon || k == Kind::Lamp || k == Kind::SatCoil || k == Kind::NoiseDiode || k == Kind::Chua || k == Kind::Switch; }
        constexpr bool junction(const Kind k) { return k == Kind::Diode || k == Kind::DiodePair; }
        constexpr bool isSource(const Kind k) { return k == Kind::VoltageSource || k == Kind::CurrentSource; }

        inline Compiled compile(const Circuit& c)
        {
            Compiled k;
            if(c.parts == nullptr || c.count == 0 || c.count > maxParts) { k.refusal = Refusal::Parts; return k; }
            std::array<uint8_t, maxNodes + 1> root{};
            for(size_t i = 0; i <= maxNodes; ++i) root[i] = uint8_t(i);
            const auto find = [&root](uint8_t x) { while(root[x] != x) x = root[x] = root[root[x]]; return x; };
            for(size_t i = 0; i < c.count; ++i)
            {
                const Part& p = c.parts[i];
                if(p.a > maxNodes || p.b > maxNodes || p.c > maxNodes || p.d > maxNodes) { k.refusal = Refusal::NodeId; return k; }
                if(!(std::isfinite(p.value) && std::isfinite(p.p2) && std::isfinite(p.power))) { k.refusal = Refusal::Value; return k; }
                if(p.kind == Kind::Wire) { const uint8_t ra = find(p.a), rb = find(p.b); if(ra != rb) { if(ra < rb) root[rb] = ra; else root[ra] = rb; } }
            }
            size_t nodes = 0;
            std::array<bool, maxNodes + 1> used{};
            for(size_t i = 0; i < c.count; ++i)
            {
                const Part& p = c.parts[i];
                if(p.kind == Kind::Wire) continue;
                used[p.a] = used[p.b] = true;
                if(p.kind == Kind::TanhAmp || p.kind == Kind::Vccs) used[p.c] = used[p.d] = true;
            }
            std::array<uint8_t, maxNodes + 1> index{};
            for(size_t n = 1; n <= maxNodes; ++n)
            {
                const uint8_t r = find(uint8_t(n));
                if(r == 0 || !used[n]) continue;
                if(index[r] == 0) { if(nodes == maxNodes) { k.refusal = Refusal::Nodes; return k; } index[r] = uint8_t(++nodes); }
            }
            for(size_t n = 1; n <= maxNodes; ++n) { const uint8_t r = find(uint8_t(n)); k.node[n] = r == 0 ? 0 : index[r]; }
            k.node[0] = 0;
            size_t S = 0, M = 0, U = 0, V = 0;
            // the excitation source first, then the others in part order
            if(c.excite >= c.count || !isSource(c.parts[c.excite].kind)) { k.refusal = Refusal::Excite; return k; }
            const auto addSource = [&](const size_t i) { k.source[U] = uint8_t(i); k.vsRow[U] = c.parts[i].kind == Kind::VoltageSource ? uint8_t(nodes + V++) : uint8_t(0); ++U; };
            addSource(c.excite);
            for(size_t i = 0; i < c.count; ++i)
            {
                const Kind kind = c.parts[i].kind;
                if(reactive(kind)) { if(S == maxStates) { k.refusal = Refusal::States; return k; } k.state[S++] = uint8_t(i); }
                else if(nonlinear(kind)) { if(M == maxPorts) { k.refusal = Refusal::Ports; return k; } k.port[M++] = uint8_t(i); }
                else if(isSource(kind) && i != c.excite) { if(U == maxSources) { k.refusal = Refusal::Sources; return k; } addSource(i); }
            }
            for(const Probe& pr : c.probe)
            {
                if(pr.kind == ProbeKind::Voltage) { if(pr.a > maxNodes || pr.b > maxNodes) { k.refusal = Refusal::Probe; return k; } continue; }
                if(pr.part >= c.count) { k.refusal = Refusal::Probe; return k; }
                const Kind kind = c.parts[pr.part].kind;
                if(!(kind == Kind::Resistor || kind == Kind::VoltageSource || reactive(kind) || nonlinear(kind))) { k.refusal = Refusal::Probe; return k; }
            }
            k.nodes = uint8_t(nodes); k.dim = uint8_t(nodes + V); k.S = uint8_t(S); k.M = uint8_t(M); k.U = uint8_t(U);
            k.refusal = Refusal::None;
            return k;
        }

        inline double valueOf(const Part& p, const Scale& s)
        {
            double v = p.value;
            if(p.note && (reactive(p.kind) || p.kind == Kind::SatCoil)) v /= s.note;
            switch(p.follow)
            {
                case Follow::Loss: v *= s.damp / s.note; break;
                case Follow::LossQ: v *= s.damp; break;
                case Follow::Leak: v *= s.note / s.damp; break;
                case Follow::LeakQ: v /= s.damp; break;
                case Follow::Track: v *= s.note; break;
                case Follow::Tone: v *= std::pow(s.tone, p.power); break;
                case Follow::Bite: v *= std::pow(s.bite, p.power); break;
                default: break;
            }
            return v;
        }

        // ---- the per-voice solver ----------------------------------------------------------------------------------------------------------------------
        class Solver
        {
        public:
            using Inputs = std::array<double, maxSources>;

            // Control side: the matrices for these values at the step h (seconds). False (and the solver unchanged) when the circuit is refused or a value
            // is not physical (a resistor, capacitor or inductor <= 0) or the MNA matrix is singular. Keeps the reactive states' voltages and currents.
            bool build(const Circuit& c, const Compiled& k, const Scale& s, const double h)
            {
                if(!k.ok() || !(h > 0.0)) return false;
                const size_t N = k.nodes, n = k.dim, S = k.S, M = k.M, U = k.U;
                double G[maxDim][maxDim] = {};
                std::array<double, maxStates> gk{};
                std::array<double, maxPorts> pa{}, pb{}, pc{}, pd{};
                std::array<double, maxSources> sv{};
                const auto at = [&k](const uint8_t node) { return int(k.node[node]) - 1; };
                const auto stamp = [&G](const int a, const int b, const double g)
                {
                    if(a >= 0) G[a][a] += g;
                    if(b >= 0) G[b][b] += g;
                    if(a >= 0 && b >= 0) { G[a][b] -= g; G[b][a] -= g; }
                };
                for(size_t i = 0; i < N; ++i) G[i][i] += gmin;
                size_t si = 0;
                for(size_t i = 0; i < c.count; ++i)
                {
                    const Part& p = c.parts[i];
                    const double v = valueOf(p, s);
                    if(!std::isfinite(v)) return false;
                    const int a = at(p.a), b = at(p.b);
                    switch(p.kind)
                    {
                        case Kind::Resistor: if(!(v > 0.0)) return false; stamp(a, b, 1.0 / v); break;
                        case Kind::Capacitor: if(!(v > 0.0)) return false; gk[si] = 2.0 * v / h; stamp(a, b, gk[si]); ++si; break;
                        case Kind::Inductor: if(!(v > 0.0)) return false; gk[si] = h / (2.0 * v); stamp(a, b, gk[si]); ++si; break;
                        case Kind::Vccs:
                        {
                            const int cc = at(p.c), dd = at(p.d);
                            if(a >= 0 && cc >= 0) G[a][cc] -= v;
                            if(a >= 0 && dd >= 0) G[a][dd] += v;
                            if(b >= 0 && cc >= 0) G[b][cc] += v;
                            if(b >= 0 && dd >= 0) G[b][dd] -= v;
                            break;
                        }
                        default: break;
                    }
                }
                for(size_t q = 0; q < U; ++q)
                {
                    const Part& p = c.parts[k.source[q]];
                    sv[q] = valueOf(p, s);
                    if(p.kind != Kind::VoltageSource) continue;
                    const int a = at(p.a), b = at(p.b), row = int(k.vsRow[q]);
                    if(a >= 0) { G[a][row] += 1.0; G[row][a] += 1.0; }
                    if(b >= 0) { G[b][row] -= 1.0; G[row][b] -= 1.0; }
                }
                for(size_t m = 0; m < M; ++m)
                {
                    const Part& p = c.parts[k.port[m]];
                    const double v = valueOf(p, s);
                    switch(p.kind)
                    {
                        case Kind::Diode: case Kind::DiodePair:
                        {
                            if(!(v > 0.0) || !(p.p2 > 0.0)) return false;
                            const double nvt = p.p2 * thermalVolts;
                            pa[m] = v; pb[m] = nvt;
                            break;
                        }
                        case Kind::NoiseDiode:
                            if(!(v > 0.0) || !(p.p2 > 0.0) || !(p.p3 > 0.0) || !(p.p4 >= 0.0)) return false;
                            pa[m] = v; pb[m] = p.p2 * thermalVolts; pc[m] = p.p3; pd[m] = p.p4;
                            break;
                        case Kind::Neon: if(!(v > 0.0) || !(p.p2 > p.p3) || !(p.p3 > 0.0) || !(p.p4 > 0.0)) return false; pa[m] = v; pb[m] = p.p2; pc[m] = p.p3; pd[m] = 1.0 - std::exp(-h / p.p4); break;
                        case Kind::Lamp: if(!(v > 0.0) || !(p.p2 >= 0.0) || !(p.p3 > 0.0)) return false; pa[m] = v; pb[m] = p.p2; pc[m] = 1.0 - std::exp(-h / p.p3); break;
                        case Kind::SatCoil: if(!(v > 0.0) || !(p.p2 > 0.0)) return false; pa[m] = v; pb[m] = p.p2; pc[m] = 0.5 * h; break;
                        case Kind::Switch: if(!(v > 0.0)) return false; pa[m] = v; break;
                        case Kind::Chua: if(!(p.p3 > 0.0)) return false; pa[m] = v; pb[m] = p.p2; pc[m] = p.p3; pd[m] = p.p4 > p.p3 ? p.p4 : 10.0 * p.p3; break;
                        default: if(!(p.p2 > 0.0)) return false; pa[m] = v; pb[m] = p.p2; pc[m] = p.p3; break;
                    }
                }
                // LU with partial pivoting
                std::array<uint8_t, maxDim> perm{};
                for(size_t i = 0; i < n; ++i) perm[i] = uint8_t(i);
                for(size_t col = 0; col < n; ++col)
                {
                    size_t pv = col;
                    for(size_t r = col + 1; r < n; ++r) if(std::fabs(G[r][col]) > std::fabs(G[pv][col])) pv = r;
                    if(!(std::fabs(G[pv][col]) > 1.0e-300)) return false;
                    if(pv != col) { for(size_t j = 0; j < n; ++j) std::swap(G[pv][j], G[col][j]); std::swap(perm[pv], perm[col]); }
                    const double inv = 1.0 / G[col][col];
                    for(size_t r = col + 1; r < n; ++r)
                    {
                        const double f = G[r][col] * inv;
                        if(f == 0.0) continue;
                        G[r][col] = f;
                        for(size_t j = col + 1; j < n; ++j) G[r][j] -= f * G[col][j];
                    }
                }
                // the reactive states' voltage and current of the last sample, to carry across the rebuild
                std::array<double, maxStates> vLast{}, iLast{};
                const bool carry = m_built && m_S == S && m_sameCircuit == &c;
                if(carry)
                    for(size_t j = 0; j < S; ++j)
                    {
                        const double g = std::fabs(m_g[j]);
                        vLast[j] = m_g[j] > 0.0 ? (m_x[j] + m_xPrev[j]) / (2.0 * g) : (m_xPrev[j] - m_x[j]) / (2.0 * g);
                        iLast[j] = g * vLast[j] - m_xPrev[j];
                    }
                // every column of Minv [Nx | Nu | Nn], then the rows that read it
                Matrices next{};
                const size_t cols = S + U + M;
                for(size_t col = 0; col < cols; ++col)
                {
                    double rhs[maxDim] = {};
                    if(col < S) { const Part& p = c.parts[k.state[col]]; add(rhs, at(p.a), 1.0); add(rhs, at(p.b), -1.0); }
                    else if(col < S + U)
                    {
                        const size_t q = col - S;
                        const Part& p = c.parts[k.source[q]];
                        if(p.kind == Kind::VoltageSource) rhs[k.vsRow[q]] = sv[q];
                        else { add(rhs, at(p.a), sv[q]); add(rhs, at(p.b), -sv[q]); }
                    }
                    else { const Part& p = c.parts[k.port[col - S - U]]; add(rhs, at(p.a), -1.0); add(rhs, at(p.b), 1.0); }
                    double w[maxDim];
                    for(size_t i = 0; i < n; ++i) w[i] = rhs[perm[i]];
                    for(size_t i = 0; i < n; ++i) for(size_t j = 0; j < i; ++j) w[i] -= G[i][j] * w[j];
                    for(size_t i = n; i-- > 0;) { for(size_t j = i + 1; j < n; ++j) w[i] -= G[i][j] * w[j]; w[i] /= G[i][i]; }
                    const auto volt = [&](const uint8_t a, const uint8_t b) { const int ia = at(a), ib = at(b); return (ia >= 0 ? w[ia] : 0.0) - (ib >= 0 ? w[ib] : 0.0); };
                    for(size_t j = 0; j < S; ++j)
                    {
                        const Part& p = c.parts[k.state[j]];
                        const double sg = p.kind == Kind::Capacitor ? 1.0 : -1.0;
                        double e = 2.0 * sg * gk[j] * volt(p.a, p.b);
                        if(col == j) e += p.kind == Kind::Capacitor ? -1.0 : 1.0;
                        if(col < S) next.A[j][col] = e; else if(col < S + U) next.B[j][col - S] = e; else next.C[j][col - S - U] = e;
                    }
                    for(size_t m = 0; m < M; ++m)
                    {
                        const Part& p = c.parts[k.port[m]];
                        const double e = p.kind == Kind::TanhAmp ? volt(p.c, p.d) : volt(p.a, p.b);
                        if(col < S) next.D[m][col] = e; else if(col < S + U) next.E[m][col - S] = e; else next.F[m][col - S - U] = e;
                    }
                    for(size_t r = 0; r < probeCount; ++r)
                    {
                        const Probe& pr = c.probe[r];
                        double e = 0.0;
                        if(pr.kind == ProbeKind::Voltage) e = volt(pr.a, pr.b);
                        else
                        {
                            const Part& p = c.parts[pr.part];
                            if(p.kind == Kind::Resistor) e = volt(p.a, p.b) / valueOf(p, s);
                            else if(p.kind == Kind::VoltageSource) { for(size_t q = 0; q < U; ++q) if(k.source[q] == pr.part) e = w[k.vsRow[q]]; }
                            else if(reactive(p.kind))
                            {
                                for(size_t j = 0; j < S; ++j) if(k.state[j] == pr.part) { e = gk[j] * volt(p.a, p.b); if(col == j) e -= 1.0; }
                            }
                            else for(size_t m = 0; m < M; ++m) if(k.port[m] == pr.part && col == S + U + m) e = 1.0;
                        }
                        if(col < S) next.Dy[r][col] = float(e); else if(col < S + U) next.Ey[r][col - S] = float(e); else next.Fy[r][col - S - U] = float(e);
                    }
                }
                m_mat = next;
                if(carry)
                    for(size_t j = 0; j < S; ++j)
                    {
                        const double sg = c.parts[k.state[j]].kind == Kind::Capacitor ? 1.0 : -1.0;
                        m_x[j] = sg * (gk[j] * vLast[j] + iLast[j]); m_xPrev[j] = float(gk[j] * vLast[j] - iLast[j]);   // xPrev: what makes the next carry read the same v, i
                    }
                else { m_x.fill(0.0); m_xPrev.fill(0.0f); m_v.fill(0.0); m_vPrev.fill(0.0f); m_i.fill(0.0); m_s.fill(0.0); m_s2.fill(0.0); m_rng = rngSeed; }
                for(size_t j = 0; j < S; ++j) m_g[j] = c.parts[k.state[j]].kind == Kind::Capacitor ? gk[j] : -gk[j];   // signed: + a capacitor, - a coil
                for(size_t m = 0; m < M; ++m)
                {
                    const Part& p = c.parts[k.port[m]];
                    m_kind[m] = p.kind; m_gated[m] = p.gate; m_pa[m] = pa[m]; m_pb[m] = pb[m]; m_pc[m] = float(pc[m]); m_pd[m] = float(pd[m]);
                    bool open = true;
                    for(size_t l = 0; l < M; ++l) open = open && m_mat.F[m][l] == 0.0;
                    m_open[m] = open;
                }
                if(carry)
                {   // a rebuilt state keeps its voltages; the port at the carried voltage
                    for(size_t m = 0; m < M; ++m) { double g; law(m, m_v[m], m_gateNow, m_i[m], g); m_vPrev[m] = float(m_v[m]); }
                }
                m_S = uint8_t(S); m_M = uint8_t(M); m_U = uint8_t(U); m_built = true; m_sameCircuit = &c;
                m_first = true;
                return true;
            }

            // The circuit at rest: every capacitor empty, every coil without current. The matrices stay.
            void clear() { m_x.fill(0.0); m_xPrev.fill(0.0f); m_v.fill(0.0); m_vPrev.fill(0.0f); m_i.fill(0.0); m_s.fill(0.0); m_s2.fill(0.0); m_rng = rngSeed; m_first = true; m_fade = 0; m_lastOut = {}; }
            // Forget the circuit (the next build does not carry states).
            void forget() { clear(); m_built = false; m_sameCircuit = nullptr; }
            // Probe A beyond this many volts (amps) resets the circuit; 0: only non-finite values do.
            void setGuard(const double limit) { m_guard = limit > 0.0 ? limit : 0.0; }
            // The excitation's key (closed while the excitation drives): what a Switch part follows.
            void setKey(const bool closed) { m_key = closed; }

            // One sample. u: the inputs of the sources (u[0] the excitation, u[1] the supply: 1); gate: 0..1, the note gate for the gated devices.
            void step(const Inputs& u, const double gate, std::array<double, probeCount>& out)
            {
                const size_t S = m_S, M = m_M, U = m_U;
                const Matrices& z = m_mat;
                m_gateNow = gate;
                if(M > 0)
                {
                    std::array<double, maxPorts> p{};
                    for(size_t m = 0; m < M; ++m)
                    {
                        double acc = 0.0;
                        for(size_t j = 0; j < S; ++j) acc += z.D[m][j] * m_x[j];
                        for(size_t q = 0; q < U; ++q) acc += z.E[m][q] * u[q];
                        p[m] = acc;
                    }
                    drawNoise();
                    solvePorts(p, gate);
                    remember();
                }
                for(size_t r = 0; r < probeCount; ++r)
                {
                    double acc = 0.0;
                    for(size_t j = 0; j < S; ++j) acc += z.Dy[r][j] * m_x[j];
                    for(size_t q = 0; q < U; ++q) acc += z.Ey[r][q] * u[q];
                    for(size_t m = 0; m < M; ++m) acc += z.Fy[r][m] * m_i[m];
                    out[r] = acc;
                }
                std::array<double, maxStates> next{};
                double sum = 0.0;
                for(size_t j = 0; j < S; ++j)
                {
                    double acc = 0.0;
                    for(size_t l = 0; l < S; ++l) acc += z.A[j][l] * m_x[l];
                    for(size_t q = 0; q < U; ++q) acc += z.B[j][q] * u[q];
                    for(size_t m = 0; m < M; ++m) acc += z.C[j][m] * m_i[m];
                    next[j] = acc; sum += acc;
                }
                for(size_t j = 0; j < S; ++j) m_xPrev[j] = float(m_x[j]);
                m_x = next;
                ++m_samples;
                if(!std::isfinite(sum) || !std::isfinite(out[0]) || !std::isfinite(out[1]) || (m_guard > 0.0 && std::fabs(out[0]) > m_guard))
                {
                    ++m_resets;
                    for(auto& v : m_lastOut) if(!std::isfinite(v)) v = 0.0;   // the fade starts from the last good output (kept while it fades)
                    m_fade = fadeSamples;
                    m_x.fill(0.0); m_xPrev.fill(0.0f); m_v.fill(0.0); m_vPrev.fill(0.0f); m_i.fill(0.0); m_s.fill(0.0); m_s2.fill(0.0); m_first = true;
                    out = {};
                }
                if(m_fade > 0)
                {
                    const double g = double(m_fade) / double(fadeSamples);
                    for(size_t r = 0; r < probeCount; ++r) out[r] = m_lastOut[r] * g;
                    if(--m_fade == 0) m_lastOut = {};
                }
                else m_lastOut = out;
            }

            [[nodiscard]] uint32_t misses() const { return m_misses; }
            [[nodiscard]] uint32_t resets() const { return m_resets; }
            [[nodiscard]] uint32_t solves() const { return m_solves; }
            [[nodiscard]] uint32_t samples() const { return m_samples; }
            void clearCounters() { m_misses = m_resets = m_solves = m_samples = 0; }
            [[nodiscard]] size_t states() const { return m_S; }
            [[nodiscard]] size_t ports() const { return m_M; }
            [[nodiscard]] bool built() const { return m_built; }
            // The state energy proxy (sum of squares of the companion states): zero exactly at rest.
            [[nodiscard]] double stateSquares() const { double e = 0.0; for(size_t j = 0; j < m_S; ++j) e += m_x[j] * m_x[j]; return e; }

        private:
            struct Matrices
            {
                double A[maxStates][maxStates], B[maxStates][maxSources], C[maxStates][maxPorts];
                double D[maxPorts][maxStates], E[maxPorts][maxSources], F[maxPorts][maxPorts];
                float Dy[probeCount][maxStates], Ey[probeCount][maxSources], Fy[probeCount][maxPorts];   // the probes feed nothing back: float is enough
            };
            static void add(double* rhs, const int i, const double v) { if(i >= 0) rhs[i] += v; }

            // The device law of port m at the voltage v: the current f (from a to b through it) and its slope g.
            void law(const size_t m, const double v, const double gate, double& f, double& g) const
            {
                const double a = m_pa[m], b = m_pb[m];
                switch(m_kind[m])
                {
                    case Kind::Diode:
                    {
                        const double x = v / b;
                        if(x > expLimit) { const double e = std::exp(expLimit); f = a * (e * (1.0 + x - expLimit) - 1.0); g = a * e / b; }
                        else { const double e = std::exp(x); f = a * (e - 1.0); g = a * e / b; }
                        f += gmin * v; g += gmin;
                        return;
                    }
                    case Kind::DiodePair:
                    {
                        const double x = std::fabs(v) / b, sg = v < 0.0 ? -1.0 : 1.0;
                        double e, sh;
                        if(x > expLimit) { e = std::exp(expLimit); sh = e * (1.0 + x - expLimit); }
                        else { e = std::exp(x); sh = e; }
                        f = sg * a * (sh - 1.0 / e); g = a * (e + 1.0 / e) / b;
                        f += gmin * v; g += gmin;
                        return;
                    }
                    case Kind::NegResistor:
                    {
                        const double k = m_gated[m] ? a * gate : a, r = v / b, asym = double(m_pc[m]);
                        f = k * v * (r * r / 3.0 - 1.0 + asym * r); g = k * (r * r - 1.0 + 2.0 * asym * r);
                        return;
                    }
                    case Kind::Neon:
                    {   // on: the glow's conductance, scaled by how far the discharge has struck (the state, 0..1); off: a leak
                        const double gg = 1.0e-9 + a * m_s[m];
                        f = gg * v; g = gg;
                        return;
                    }
                    case Kind::Lamp:
                    {   // a resistance R0 (1 + beta P), P the power it has been heated by (the state)
                        const double gg = 1.0 / (a * (1.0 + b * m_s[m]));
                        f = gg * v; g = gg;
                        return;
                    }
                    case Kind::SatCoil:
                    {   // the flux this sample (trapezoid from the last one) and the current of the cubic: i = phi / L0 + (phi / L0)^3 / Isat^2
                        const double hh = double(m_pc[m]), phi = m_s[m] + hh * (v + m_s2[m]), x = phi / a, q = 1.0 / (b * b);
                        f = x + x * x * x * q; g = hh * (1.0 + 3.0 * x * x * q) / a;
                        return;
                    }
                    case Kind::NoiseDiode:
                    {   // forward Shockley, reverse breakdown at Vz, and this sample's shot noise (drawn before the solve, constant inside it)
                        const double vz = double(m_pc[m]);
                        const double xf = std::min(v / b, expLimit), xr = std::min(-(v + vz) / b, expLimit);
                        const double ef = std::exp(xf), er = std::exp(xr);
                        f = a * (ef - 1.0) - a * er + m_s2[m] + gmin * v; g = a * (ef + er) / b + gmin;
                        return;
                    }
                    case Kind::Switch:
                    {   // closed: the resistance; open: 1 GOhm (the key of the excitation, set per sample)
                        const double gg = m_key ? 1.0 / a : 1.0e-9;
                        f = gg * v; g = gg;
                        return;
                    }
                    case Kind::Chua:
                    {   // five segments: Ga inside E, Gb out to E2, then Gc = 4 |Gb| (positive: the saturation of an op-amp realization, which keeps any start
                        // bounded): Gc v + (Ga - Gb) / 2 (|v + E| - |v - E|) + (Gb - Gc) / 2 (|v + E2| - |v - E2|); the note gate fades it to nothing
                        const double k = m_gated[m] ? (gate > 0.5 ? 1.0 : 0.0) : 1.0, E = double(m_pc[m]), E2 = double(m_pd[m]), c = 4.0 * std::fabs(b), av = std::fabs(v);   // all or nothing: half a Chua diode is another circuit (it finds the big outer cycle)
                        f = k * (c * v + 0.5 * (a - b) * (std::fabs(v + E) - std::fabs(v - E)) + 0.5 * (b - c) * (std::fabs(v + E2) - std::fabs(v - E2)));
                        g = k * (av < E ? a : av < E2 ? b : c);
                        return;
                    }
                    case Kind::TanhAmp:
                    {
                        const double k = m_gated[m] ? a * gate : a, t = std::tanh(v / b);
                        f = -k * b * t; g = -k * (1.0 - t * t);
                        return;
                    }
                    default: f = 0.0; g = 0.0; return;
                }
            }
            // The Newton step of one port, made safe. A conducting diode or diode pair coming down (less conduction) takes the step in its current: the current
            // the linearised law gives at the new voltage, then the voltage that carries it (a voltage step from deep conduction creeps down by about n Vt per
            // iteration; the current step lands). Going up, or off, the voltage step with the junction limiting below; a cubic and a tanh as below.
            double refine(const size_t m, const double vNew, const double vOld, const double fOld, const double gOld) const
            {
                const Kind kind = m_kind[m];
                if(kind == Kind::Diode || kind == Kind::DiodePair)
                {
                    const double is = m_pa[m], nvt = m_pb[m];
                    const bool pair = kind == Kind::DiodePair;
                    const double on = pair ? std::fabs(vOld) : vOld;
                    const bool down = pair ? (std::fabs(vNew) < on || (vNew < 0.0) != (vOld < 0.0)) : vNew < vOld;
                    if(on > 10.0 * nvt && down)
                    {
                        const double iLin = fOld + gOld * (vNew - vOld);
                        if((iLin > 0.0) == (fOld > 0.0))   // still conducting the same way; a current that crosses zero takes the voltage step (else it ping-pongs)
                        {
                            const double vn = pair ? nvt * std::asinh(iLin / (2.0 * is)) : nvt * std::log1p(iLin / is);
                            if(std::isfinite(vn)) return vn;
                        }
                    }
                }
                return limit(m, vNew, vOld);
            }
            // SPICE's junction limiting (pnjlim): an exponential device's voltage moves at most about one n Vt per e-fold of its current. A cubic negative resistor
            // at most 2 Vs plus its present voltage per iteration (its slope vanishes at the knee, where a Newton step can fly off; the cubic then explodes).
            double limit(const size_t m, const double vNew, const double vOld) const
            {
                const Kind kind = m_kind[m];
                if(kind == Kind::NegResistor)
                {
                    const double most = 2.0 * m_pb[m] + std::fabs(vOld);
                    return std::clamp(vNew, vOld - most, vOld + most);
                }
                if(kind != Kind::Diode && kind != Kind::DiodePair) return vNew;
                const double nvt = m_pb[m];
                double sg = 1.0, vn = vNew, vo = vOld;
                if(kind == Kind::DiodePair)
                {
                    sg = vNew < 0.0 ? -1.0 : 1.0;
                    vn = std::fabs(vNew); vo = (vOld < 0.0) == (vNew < 0.0) ? std::fabs(vOld) : 0.0;
                }
                if(!(std::fabs(vn - vo) > 2.0 * nvt)) return vNew;
                const double vcrit = nvt * std::log(nvt / (std::sqrt(2.0) * m_pa[m]));
                if(vn > vcrit)
                {
                    if(vo > 0.0) { const double arg = 1.0 + (vn - vo) / nvt; vn = arg > 0.0 ? vo + nvt * std::log(arg) : vcrit; }
                    else vn = nvt * std::log(vn / nvt);
                }
                return sg * vn;
            }
            void solvePorts(const std::array<double, maxPorts>& p, const double gate)
            {
                const size_t M = m_M;
                const Matrices& z = m_mat;
                const int cap = m_first ? newtonCapFirst : newtonCap;
                m_first = false;
                // the start: the last two solutions extrapolated (a smooth signal lands within h^2 v'' of the answer), the last one after a reset or a rebuild
                std::array<double, maxPorts> v = m_v, f{}, g{}, moved{};
                if(cap == newtonCap)
                    for(size_t m = 0; m < M; ++m)
                    {   // limited; and a conducting junction never starts deeper than it was (Newton climbs a knee fast and comes down from one slowly)
                        const double e = limit(m, 2.0 * m_v[m] - m_vPrev[m], m_v[m]);
                        const bool junction = netlist::junction(m_kind[m]);
                        const bool deeper = m_kind[m] == Kind::DiodePair ? std::fabs(e) > std::fabs(m_v[m]) : e > m_v[m];
                        v[m] = junction && deeper && std::fabs(m_v[m]) > 10.0 * m_pb[m] ? m_v[m] : e;
                    }
                // a port no port current reaches (its row of F is zero: an open-loop amplifier's input) is p itself, exactly: start it there, so the first
                // iteration already sees its current (else every port behind it loses an iteration)
                for(size_t m = 0; m < M; ++m) if(m_open[m]) v[m] = p[m];
                // every port starts from its own scalar equation (the rest of the circuit frozen); a junction at its exact answer, v + R f(v) = p_eff (R = -F_mm, the rest of the circuit frozen: the open ports'
                // currents at their exact voltages, every other port's last current), solved in closed form by Lambert's W: Newton then refines from close by
                // (a stiff junction behind a large resistance otherwise needs five or six iterations when its drive jumps, as noise or a flipping amp makes it)
                // Coupled junctions (a ring, two pairs on one node) take a second pass that sees the first pass's currents (block Gauss-Seidel).
                size_t coupled = 0;
                for(size_t m = 0; m < M; ++m) if(!m_open[m] && (netlist::junction(m_kind[m]) || m_kind[m] == Kind::NoiseDiode)) ++coupled;
                for(int pass = 0; pass < (coupled > 1 ? 2 : 1); ++pass)
                for(size_t m = 0; m < M; ++m)
                {
                    if(m_open[m]) continue;
                    const double R = -z.F[m][m];
                    const bool junction = netlist::junction(m_kind[m]) || m_kind[m] == Kind::NoiseDiode;
                    if(junction && !(R > 0.0)) continue;
                    double pe = p[m];
                    for(size_t l = 0; l < M; ++l)
                    {
                        if(l == m || z.F[m][l] == 0.0) continue;
                        double fl = m_i[l], gl;
                        if(m_open[l] || pass > 0) law(l, v[l], gate, fl, gl);
                        pe += z.F[m][l] * fl;
                    }
                    if(junction) { v[m] = junctionStart(m, pe, R); continue; }
                    if(pass > 0) continue;
                    // any other part: one scalar Newton step on v + R f(v) = p_eff from the last answer (a noisy or jumping drive makes the extrapolation
                    // overshoot); where the part nearly cancels its load (|1 + R g| small) the extrapolation stays
                    double fm, gm;
                    law(m, double(m_v[m]), gate, fm, gm);
                    const double den = 1.0 + R * gm;
                    if(std::fabs(den) > 0.1) v[m] = limit(m, m_v[m] - (m_v[m] + R * fm - pe) / den, m_v[m]);
                }
                bool converged = false;
                double previous = 0.0;
                for(int it = 0; it < cap && !converged; ++it)
                {
                    for(size_t m = 0; m < M; ++m) law(m, v[m], gate, f[m], g[m]);
                    double J[maxPorts][maxPorts + 1];
                    for(size_t m = 0; m < M; ++m)
                    {
                        double h = p[m] - v[m];
                        for(size_t l = 0; l < M; ++l) { h += z.F[m][l] * f[l]; J[m][l] = z.F[m][l] * g[l] - (m == l ? 1.0 : 0.0); }
                        J[m][M] = -h;
                    }
                    std::array<double, maxPorts> dv{};
                    if(!solveSmall(J, M, dv)) break;
                    double worst = 0.0;
                    for(size_t m = 0; m < M; ++m)
                    {
                        const double vn = refine(m, v[m] + dv[m], v[m], f[m], g[m]);
                        moved[m] = vn - v[m];
                        worst = std::max(worst, std::fabs(moved[m]) / std::max(std::fabs(vn), 1.0e-3));
                        v[m] = vn;
                    }
                    if(!(worst == worst)) break;
                    // converged: this change, or the change the next iteration would make (quadratic convergence: d_k^3 / d_(k-1)^2), under the tolerance
                    converged = worst < newtonTolerance || (it > 0 && worst < previous && worst * worst * worst < newtonTolerance * previous * previous);
                    previous = worst;
                }
                ++m_solves;
                if(converged)
                {   // the currents at the answer to first order from the last evaluation (the last move is below the tolerance's square root: exact to rounding)
                    for(size_t m = 0; m < M; ++m) { m_i[m] = f[m] + g[m] * moved[m]; m_vPrev[m] = float(m_v[m]); m_v[m] = v[m]; }
                    return;
                }
                ++m_misses; m_first = true;   // the next sample starts from this one with the long cap
                for(size_t m = 0; m < M; ++m) { if(!std::isfinite(v[m])) v[m] = 0.0; double gg; law(m, v[m], gate, m_i[m], gg); m_vPrev[m] = float(m_v[m]); m_v[m] = v[m]; }
            }
            // W(e^t) for any real t without forming e^t when it would overflow (Newton on w + ln w = t above 1, Halley below).
            // Two iterations: a start for Newton, not the answer (relative error about 1e-6 above t = 1).
            static double lambertWOfExp(const double t)
            {
                if(t > 1.0)
                {
                    double w = t - std::log(t);
                    for(int i = 0; i < 2; ++i) w -= (w + std::log(w) - t) / (1.0 + 1.0 / w);
                    return w;
                }
                const double arg = std::exp(t);
                if(arg < 1.0e-12) return arg * (1.0 - arg);
                double w = arg / (1.0 + arg);
                for(int i = 0; i < 2; ++i)
                {
                    const double e = std::exp(w), f = w * e - arg;
                    w -= f / (e * (w + 1.0) - (w + 2.0) * f / (2.0 * w + 2.0));
                }
                return w;
            }
            // The voltage of junction port m on a resistance R from the voltage pe: a single diode (Is, n Vt) in its conducting direction, exactly (the pair: the
            // diode that conducts; the other one's current is below Is there, so this is the pair's answer to a few 1e-9).
            double junctionStart(const size_t m, const double pe, const double R) const
            {
                const double is = m_pa[m], nvt = m_pb[m];
                if(m_kind[m] == Kind::NoiseDiode && pe < 0.0)
                {   // reverse: off above -Vz; below it the breakdown is a diode turned round, Vz further on
                    const double vz = double(m_pc[m]), q = -pe - vz;
                    if(q <= 0.0) return pe;
                    const double c = R * is / nvt, A = (q + R * is) / nvt, x = A - lambertWOfExp(std::log(c) + A);
                    return std::isfinite(x) ? -(vz + nvt * x) : pe;
                }
                const bool pair = m_kind[m] == Kind::DiodePair;
                const double sg = pair && pe < 0.0 ? -1.0 : 1.0, q = pair ? std::fabs(pe) : pe;
                if(!pair && q < 0.0) return q;   // reverse: no current, the voltage is the drive's
                // x + c e^x = A with x = v / n Vt, c = R Is / n Vt, A = (q + R Is) / n Vt
                const double c = R * is / nvt, A = (q + R * is) / nvt;
                const double x = A - lambertWOfExp(std::log(c) + A);
                const double vs = std::isfinite(x) ? sg * nvt * x : pe;
                return vs;
            }
            // Before a solve: the shot noise of every noise diode, from its last current (sqrt of it, times the device's noise, times a uniform draw scaled to
            // unit variance; our own xorshift32 with a fixed seed: the same render every time).
            void drawNoise()
            {
                for(size_t m = 0; m < m_M; ++m)
                {
                    if(m_kind[m] != Kind::NoiseDiode) continue;
                    m_rng ^= m_rng << 13; m_rng ^= m_rng >> 17; m_rng ^= m_rng << 5;
                    const double u = double(int32_t(m_rng)) * (1.7320508075688772 / 2147483648.0);
                    m_s2[m] = double(m_pd[m]) * std::sqrt(std::fabs(m_i[m] - m_s2[m]) + 1.0e-12) * u;
                }
            }
            // After a solve: the parts with memory move on (the glow strikes or goes out, the filament heats, the coil keeps its flux).
            void remember()
            {
                for(size_t m = 0; m < m_M; ++m)
                {
                    const double v = m_v[m];
                    switch(m_kind[m])
                    {
                        case Kind::Neon:
                        {
                            const double a = std::fabs(v);
                            const double target = a > m_pb[m] ? 1.0 : a < double(m_pc[m]) ? 0.0 : (m_s[m] > 0.5 ? 1.0 : 0.0);
                            m_s[m] += (target - m_s[m]) * double(m_pd[m]);
                            break;
                        }
                        case Kind::Lamp: { const double power = v * m_i[m]; m_s[m] += (power - m_s[m]) * double(m_pc[m]); break; }
                        case Kind::SatCoil: { m_s[m] += double(m_pc[m]) * (v + m_s2[m]); m_s2[m] = v; break; }
                        default: break;
                    }
                }
            }
            static bool solveSmall(double (&J)[maxPorts][maxPorts + 1], const size_t M, std::array<double, maxPorts>& x)
            {
                for(size_t col = 0; col < M; ++col)
                {
                    size_t pv = col;
                    for(size_t r = col + 1; r < M; ++r) if(std::fabs(J[r][col]) > std::fabs(J[pv][col])) pv = r;
                    if(!(std::fabs(J[pv][col]) > 1.0e-300)) return false;
                    if(pv != col) for(size_t j = col; j <= M; ++j) std::swap(J[pv][j], J[col][j]);
                    const double inv = 1.0 / J[col][col];
                    for(size_t r = col + 1; r < M; ++r)
                    {
                        const double fct = J[r][col] * inv;
                        if(fct == 0.0) continue;
                        for(size_t j = col; j <= M; ++j) J[r][j] -= fct * J[col][j];
                    }
                }
                for(size_t i = M; i-- > 0;)
                {
                    double acc = J[i][M];
                    for(size_t j = i + 1; j < M; ++j) acc -= J[i][j] * x[j];
                    x[i] = acc / J[i][i];
                }
                return true;
            }

            Matrices m_mat{};
            static constexpr uint32_t rngSeed = 0x2545f491u;
            std::array<double, maxStates> m_x{}, m_g{};                    // m_g: the companion conductance, + a capacitor, - a coil
            std::array<float, maxStates> m_xPrev{};                        // the state before (only a rebuild reads it: float is enough)
            std::array<double, maxPorts> m_v{}, m_i{}, m_pa{}, m_pb{};
            std::array<double, maxPorts> m_s{}, m_s2{};                    // a part's memory: glow 0..1 / heat (W) / flux; the coil's last voltage / the noise current
            std::array<float, maxPorts> m_vPrev{}, m_pc{}, m_pd{};
            std::array<double, probeCount> m_lastOut{};
            std::array<Kind, maxPorts> m_kind{};
            std::array<bool, maxPorts> m_gated{}, m_open{};
            const Circuit* m_sameCircuit = nullptr;
            double m_guard = 0.0, m_gateNow = 1.0;
            uint32_t m_rng = rngSeed;
            uint32_t m_misses = 0, m_resets = 0, m_solves = 0, m_samples = 0;
            uint8_t m_S = 0, m_M = 0, m_U = 0, m_fade = 0;
            bool m_built = false, m_first = true, m_key = false;
        };
    }
}
