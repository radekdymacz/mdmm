// Instrument preparation core (docs/CONTENT.md (Instrument packs: load ready instruments, not just samples (design, 2026-10-25)) section 5, milestone IP1). Host-neutral, allocation-friendly C++17 for the pack pipeline,
// the CLI `fnaInstrumentPrep`, and later the browser prep Worker and the JUCE prep thread. NEVER called from an audio callback.
//
//   * yin / detectRoot : the pitch of a pitched one-shot (YIN, de Cheveigne and Kawahara 2002), median of up to three windows after the attack.
//   * findLoop / bakeCrossfade : a sustain loop on a whole number of pitch periods (or a matched noise window) with the crossfade baked into the
//     buffer, so the voice only wraps. The loop plays buffer[start..end); after baking, buffer[end - xfade..end) fades into buffer[start - xfade..start).
//   * buildKeyMap : key zones from the roots of a set, split halfway between neighbours, never wider than the spread table of section 4.1;
//     velocity layers and round robins from hints or from measured loudness.
//
// Independently written. No MD/MM DSP, no ROM data.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fna::prep
{
    // ---- pitch -------------------------------------------------------------------------------------------------------------------------
    struct Pitch { double hz = 0.0; double clarity = 0.0; };

    // YIN over one window `x[0..n)`. clarity = 1 - d'(tau) at the chosen lag (1 is a perfect period). hz = 0 when nothing below the threshold.
    inline Pitch yin(const float* x, const size_t n, const double rate, const double minHz = 27.5, const double maxHz = 4500.0)
    {
        Pitch out;
        if(n < 64 || !(rate > 0.0)) return out;
        const size_t tauMax = std::min<size_t>(n / 2, static_cast<size_t>(rate / minHz) + 1);
        const size_t tauMin = std::max<size_t>(2, static_cast<size_t>(rate / maxHz));
        if(tauMax <= tauMin + 2) return out;
        const size_t w = n - tauMax;   // integration window
        std::vector<double> d(tauMax + 1, 0.0), cm(tauMax + 1, 1.0);
        for(size_t tau = 1; tau <= tauMax; ++tau)
        {
            double s = 0.0;
            for(size_t j = 0; j < w; ++j) { const double t = double(x[j]) - double(x[j + tau]); s += t * t; }
            d[tau] = s;
        }
        double run = 0.0;
        for(size_t tau = 1; tau <= tauMax; ++tau)
        {
            run += d[tau];
            cm[tau] = run > 0.0 ? d[tau] * double(tau) / run : 1.0;
        }
        const double threshold = 0.15;
        size_t pick = 0;
        for(size_t tau = tauMin; tau < tauMax; ++tau)
        {
            if(cm[tau] < threshold)
            {
                while(tau + 1 < tauMax && cm[tau + 1] < cm[tau]) ++tau;
                pick = tau;
                break;
            }
        }
        if(pick == 0)
        {
            // no lag under the threshold: take the global minimum, with the clarity it earns
            double best = 1e30;
            for(size_t tau = tauMin; tau < tauMax; ++tau) if(cm[tau] < best) { best = cm[tau]; pick = tau; }
            if(pick == 0 || best > 0.5) return out;
        }
        // parabolic interpolation around the minimum
        double tauF = double(pick);
        if(pick > 1 && pick + 1 <= tauMax)
        {
            const double a = cm[pick - 1], b = cm[pick], c = cm[pick + 1], den = a - 2.0 * b + c;
            if(std::abs(den) > 1e-12) tauF += 0.5 * (a - c) / den;
        }
        out.hz = rate / tauF;
        out.clarity = std::clamp(1.0 - cm[pick], 0.0, 1.0);
        return out;
    }

    inline double hzToMidi(const double hz) { return hz > 0.0 ? 69.0 + 12.0 * std::log2(hz / 440.0) : 0.0; }
    inline double midiToHz(const double midi) { return 440.0 * std::pow(2.0, (midi - 69.0) / 12.0); }

    struct Root
    {
        bool ok = false;
        double midi = 0.0;     // fractional MIDI note (C4 = 60)
        int note = 0;          // nearest note
        int cents = 0;         // midi - note, in cents (-50..50)
        double hz = 0.0;
        double confidence = 0.0;
    };

    // Up to three windows (4096 frames) after the attack (the envelope peak), median pitch. A sample too short for one window uses what there is.
    inline Root detectRoot(const std::vector<float>& mono, const double rate)
    {
        Root r;
        const size_t n = mono.size();
        if(n < 512) return r;
        size_t peakAt = 0; float peak = 0.0f;
        for(size_t i = 0; i < n; ++i) { const float a = std::abs(mono[i]); if(a > peak) { peak = a; peakAt = i; } }
        if(!(peak > 1e-4f)) return r;
        const size_t win = std::min<size_t>(4096, n);
        std::vector<Pitch> found;
        const size_t base = std::min(peakAt + size_t(0.02 * rate), n - win);
        for(int k = 0; k < 3; ++k)
        {
            const size_t at = std::min(base + size_t(k) * (win / 2), n - win);
            const Pitch p = yin(mono.data() + at, win, rate);
            if(p.hz > 0.0 && p.clarity > 0.5) found.push_back(p);
        }
        if(found.empty()) return r;
        std::sort(found.begin(), found.end(), [](const Pitch& a, const Pitch& b) { return a.hz < b.hz; });
        const Pitch m = found[found.size() / 2];
        r.hz = m.hz; r.midi = hzToMidi(m.hz);
        r.note = int(std::lround(r.midi)); r.cents = int(std::lround((r.midi - double(r.note)) * 100.0));
        r.confidence = m.clarity; r.ok = true;
        return r;
    }

    // ---- loops -------------------------------------------------------------------------------------------------------------------------
    struct Loop
    {
        bool ok = false;
        size_t start = 0, end = 0;   // the loop plays [start, end)
        size_t xfade = 0;            // frames of baked crossfade ending at `end`
        double score = 1.0;          // relative RMS mismatch of the windows before start and before end (0 = identical)
        bool periodic = false;
    };

    // Looks for the sustain loop after the attack and before 90 % of the sample. `f0Hz` > 0 means a pitched, periodic source.
    inline Loop findLoop(const std::vector<float>& x, const double rate, const double f0Hz, const double minLoopSeconds = 0.1)
    {
        Loop best;
        const size_t n = x.size();
        if(n < size_t(rate * 0.3)) return best;
        size_t peakAt = 0; float peak = 0.0f;
        for(size_t i = 0; i < n; ++i) { const float a = std::abs(x[i]); if(a > peak) { peak = a; peakAt = i; } }
        if(!(peak > 1e-4f)) return best;
        const bool periodic = f0Hz > 0.0;
        const double period = periodic ? rate / f0Hz : 0.0;
        const size_t W = periodic ? std::clamp<size_t>(size_t(period * 2.0), 128, 1024) : 1024;
        const size_t X = periodic ? std::clamp<size_t>(size_t(period * 4.0), 64, size_t(rate * 0.05)) : size_t(rate * 0.05);
        const size_t minLen = size_t(rate * minLoopSeconds);
        const size_t regionEnd = size_t(double(n) * 0.9);
        const size_t from = std::max({peakAt + size_t(rate * 0.05), n / 8, W + X});
        if(regionEnd < from + minLen + W) return best;
        // start candidates: the first rising zero crossings after `from` (any sample when the source is noise)
        std::vector<size_t> starts;
        for(size_t i = from; i + 1 < regionEnd && starts.size() < 3; ++i)
        {
            const bool zc = x[i - 1] <= 0.0f && x[i] > 0.0f;
            if(periodic ? zc : (i - from) % size_t(rate * 0.02 + 1) == 0) { starts.push_back(i); i += size_t(periodic ? period : rate * 0.02); }
        }
        if(starts.empty()) starts.push_back(from);
        auto energy = [&](size_t at)
        {
            double s = 0.0;
            for(size_t j = 0; j < W; ++j) s += double(x[at - W + j]) * double(x[at - W + j]);
            return s;
        };
        for(const size_t s : starts)
        {
            const double eB = energy(s);
            if(!(eB > 1e-10)) continue;
            for(size_t e = s + minLen; e <= regionEnd; ++e)
            {
                double diff = 0.0;
                for(size_t j = 0; j < W; ++j) { const double t = double(x[e - W + j]) - double(x[s - W + j]); diff += t * t; }
                const double score = std::sqrt(diff / eB) + 0.08 * (1.0 - double(e - s) / double(regionEnd - from));   // a little preference for the longer loop
                if(score < best.score || !best.ok)
                {
                    best.ok = true; best.score = score; best.start = s; best.end = e; best.xfade = std::min<size_t>(X, std::min(s, (e - s) / 2));
                    best.periodic = periodic;
                }
            }
        }
        if(best.ok) best.score = std::max(0.0, best.score);
        return best;
    }

    // Bakes the crossfade into the buffer: buffer[end - xfade .. end) becomes a fade from the original into buffer[start - xfade .. start), so the wrap
    // end -> start is continuous. Equal power for noise, linear for periodic sources.
    inline void bakeCrossfade(std::vector<float>& x, const Loop& l)
    {
        if(!l.ok || l.xfade == 0 || l.start < l.xfade || l.end > x.size()) return;
        const size_t X = l.xfade;
        for(size_t i = 0; i < X; ++i)
        {
            const double w = (double(i) + 0.5) / double(X);
            const double a = l.periodic ? 1.0 - w : std::cos(w * 1.5707963267948966);
            const double b = l.periodic ? w : std::sin(w * 1.5707963267948966);
            x[l.end - X + i] = float(double(x[l.end - X + i]) * a + double(x[l.start - X + i]) * b);
        }
    }

    // ---- key maps ----------------------------------------------------------------------------------------------------------------------
    enum class SourceClass { Acoustic, Mallet, Synth, Single, Drum };

    // Maximum distance (semitones) a zone may repitch its root, section 4.1.
    inline int maxSpreadDown(const SourceClass c) { switch(c) { case SourceClass::Acoustic: return 4; case SourceClass::Mallet: return 6; case SourceClass::Synth: return 12; case SourceClass::Single: return 24; default: return 0; } }
    inline int maxSpreadUp(const SourceClass c) { switch(c) { case SourceClass::Acoustic: return 4; case SourceClass::Mallet: return 6; case SourceClass::Synth: return 7; case SourceClass::Single: return 24; default: return 0; } }

    struct KeySample
    {
        int id = 0;            // caller's index
        double midi = 60.0;    // fractional root
        double peakDb = 0.0;   // loudness measure for layering
        int layer = -1;        // hint from the name (0-based), -1 unknown
        int rr = -1;           // round-robin hint (0-based), -1 unknown
    };

    struct Zone
    {
        int sample = 0;        // KeySample::id
        int root = 60, cents = 0;
        int lo = 0, hi = 127;  // key range
        int vlo = 1, vhi = 127;
        int rr = 0;            // round-robin index within (root, layer)
        int layer = 0, layers = 1;
    };

    struct KeyMap
    {
        std::vector<Zone> zones;
        std::vector<std::pair<int, int>> gaps;   // key ranges inside [keyLo, keyHi] no zone answers
        int maxSpreadUsed = 0;                    // largest |key - root| of any covered key
    };

    // Several samples at one root are velocity layers when their peaks differ by 6 dB or more (ordered quiet to loud), takes (round robin) otherwise.
    inline KeyMap buildKeyMap(std::vector<KeySample> samples, const SourceClass cls, const int keyLo = 0, const int keyHi = 127)
    {
        KeyMap map;
        if(samples.empty()) return map;
        struct Item { KeySample s; int note; int cents; int layer; int rr; };
        std::vector<Item> items;
        for(const auto& s : samples)
        {
            const int note = int(std::lround(s.midi));
            items.push_back({s, note, int(std::lround((s.midi - note) * 100.0)), s.layer, s.rr});
        }
        std::vector<int> notes;
        for(const auto& it : items) notes.push_back(it.note);
        std::sort(notes.begin(), notes.end());
        notes.erase(std::unique(notes.begin(), notes.end()), notes.end());
        struct Group { int note; std::vector<size_t> idx; int layers = 1; };
        std::vector<Group> groups;
        for(const int note : notes)
        {
            Group g; g.note = note;
            for(size_t i = 0; i < items.size(); ++i) if(items[i].note == note) g.idx.push_back(i);
            bool hinted = true;
            for(const size_t i : g.idx) if(items[i].layer < 0) hinted = false;
            std::sort(g.idx.begin(), g.idx.end(), [&](size_t a, size_t b) { return items[a].s.peakDb < items[b].s.peakDb; });
            if(hinted)
            {
                int top = 0; for(const size_t i : g.idx) top = std::max(top, items[i].layer);
                g.layers = top + 1;
                std::vector<int> seen(size_t(g.layers), 0);
                for(const size_t i : g.idx) if(items[i].rr < 0) items[i].rr = seen[size_t(items[i].layer)]++;
            }
            else if(g.idx.size() > 1)
            {
                const double spread = items[g.idx.back()].s.peakDb - items[g.idx.front()].s.peakDb;
                if(spread >= 6.0)
                {
                    // cluster by gaps of 3 dB or more between neighbours in loudness order
                    int layer = 0;
                    for(size_t k = 0; k < g.idx.size(); ++k)
                    {
                        if(k > 0 && items[g.idx[k]].s.peakDb - items[g.idx[k - 1]].s.peakDb >= 3.0) ++layer;
                        items[g.idx[k]].layer = layer;
                    }
                    g.layers = layer + 1;
                    std::vector<int> seen(size_t(g.layers), 0);
                    for(const size_t i : g.idx) items[i].rr = seen[size_t(items[i].layer)]++;
                }
                else
                {
                    int rr = 0;
                    for(const size_t i : g.idx) { items[i].layer = 0; items[i].rr = rr++; }
                    g.layers = 1;
                }
            }
            else { items[g.idx[0]].layer = 0; items[g.idx[0]].rr = 0; g.layers = 1; }
            groups.push_back(g);
        }
        // key ranges: halfway between neighbouring roots, clipped by the spread table
        const int down = maxSpreadDown(cls), up = maxSpreadUp(cls);
        std::vector<int> lo(groups.size()), hi(groups.size());
        for(size_t g = 0; g < groups.size(); ++g)
        {
            const int r = groups[g].note;
            int l = g == 0 ? keyLo : (groups[g - 1].note + r) / 2 + 1;   // keys at or below the midpoint belong to the lower root
            int h = g + 1 == groups.size() ? keyHi : (r + groups[g + 1].note) / 2;
            if(cls == SourceClass::Drum) { l = keyLo; h = keyHi; }
            else { l = std::max({l, keyLo, r - down}); h = std::min({h, keyHi, r + up}); }
            lo[g] = l; hi[g] = h;
        }
        for(size_t g = 0; g < groups.size(); ++g)
        {
            if(lo[g] > hi[g]) continue;
            const int L = groups[g].layers;
            for(const size_t i : groups[g].idx)
            {
                Zone z;
                z.sample = items[i].s.id; z.root = items[i].note; z.cents = items[i].cents;
                z.lo = lo[g]; z.hi = hi[g];
                z.layer = items[i].layer; z.layers = L; z.rr = std::max(0, items[i].rr);
                z.vlo = z.layer == 0 ? 1 : 1 + (127 * z.layer) / L;
                z.vhi = z.layer + 1 == L ? 127 : (127 * (z.layer + 1)) / L;
                map.zones.push_back(z);
                map.maxSpreadUsed = std::max({map.maxSpreadUsed, z.root - z.lo, z.hi - z.root});
            }
        }
        // gaps
        int runStart = -1;
        for(int k = keyLo; k <= keyHi + 1; ++k)
        {
            bool covered = false;
            if(k <= keyHi) for(size_t g = 0; g < groups.size(); ++g) if(lo[g] <= k && k <= hi[g]) { covered = true; break; }
            if(!covered && k <= keyHi && runStart < 0) runStart = k;
            if((covered || k > keyHi) && runStart >= 0) { map.gaps.push_back({runStart, k - 1}); runStart = -1; }
        }
        return map;
    }
}
