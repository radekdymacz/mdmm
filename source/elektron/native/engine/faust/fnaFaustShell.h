#pragma once
// The shells the Faust-generated classes compile against (docs/MACHINES.md (Node interface: machines, effects, event processors and the engine itself (2026-10-28, rev. 1)) 2.2): our own `dsp`, `UI` and `Meta`, so no Faust architecture or
// runtime file is shipped or linked. They hold only what Faust's C++ backend calls (version 2.88, `-lang cpp -scal`): the generated class derives
// from `dsp`, reports its zones through `UI` and its metadata through `Meta`. The generated headers live in engine/generated/faust/ inside
// namespace fna::faust (engine/faust/fnaFaustArch.cpp puts them there) and are written by scripts/fna-faust.sh from engine/machines/<key>.dsp.
// The standard headers the generated code includes, included here first, outside the namespace: the generated `#include` lines then find their guards
// set and add nothing inside namespace fna::faust (a library-based machine includes them before any engine header did, 2026-11-08).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <math.h>

#ifndef FAUSTFLOAT
#define FAUSTFLOAT float
#endif

struct Soundfile;   // never used (no soundfile primitive in our machines); the UI shell needs the name

namespace fna::faust
{
    class Meta
    {
    public:
        virtual ~Meta() = default;
        virtual void declare(const char* key, const char* value) = 0;
    };

    class UI
    {
    public:
        virtual ~UI() = default;
        virtual void openTabBox(const char*) {}
        virtual void openHorizontalBox(const char*) {}
        virtual void openVerticalBox(const char*) {}
        virtual void closeBox() {}
        virtual void addButton(const char* label, FAUSTFLOAT* zone) = 0;
        virtual void addCheckButton(const char* label, FAUSTFLOAT* zone) = 0;
        virtual void addVerticalSlider(const char* label, FAUSTFLOAT* zone, FAUSTFLOAT init, FAUSTFLOAT min, FAUSTFLOAT max, FAUSTFLOAT step) = 0;
        virtual void addHorizontalSlider(const char* label, FAUSTFLOAT* zone, FAUSTFLOAT init, FAUSTFLOAT min, FAUSTFLOAT max, FAUSTFLOAT step) = 0;
        virtual void addNumEntry(const char* label, FAUSTFLOAT* zone, FAUSTFLOAT init, FAUSTFLOAT min, FAUSTFLOAT max, FAUSTFLOAT step) = 0;
        virtual void addHorizontalBargraph(const char*, FAUSTFLOAT*, FAUSTFLOAT, FAUSTFLOAT) {}
        virtual void addVerticalBargraph(const char*, FAUSTFLOAT*, FAUSTFLOAT, FAUSTFLOAT) {}
        virtual void addSoundfile(const char*, const char*, Soundfile**) {}
        virtual void declare(FAUSTFLOAT*, const char*, const char*) {}
    };

    class dsp
    {
    public:
        dsp() = default;
        virtual ~dsp() = default;
        virtual int getNumInputs() = 0;
        virtual int getNumOutputs() = 0;
        virtual void buildUserInterface(UI* ui) = 0;
        virtual int getSampleRate() = 0;
        virtual void init(int sampleRate) = 0;
        virtual void instanceInit(int sampleRate) = 0;
        virtual void instanceConstants(int sampleRate) = 0;
        virtual void instanceResetUserInterface() = 0;
        virtual void instanceClear() = 0;
        virtual dsp* clone() = 0;
        virtual void metadata(Meta* m) = 0;
        virtual void compute(int count, FAUSTFLOAT** inputs, FAUSTFLOAT** outputs) = 0;
        virtual void compute(double /*date*/, int count, FAUSTFLOAT** inputs, FAUSTFLOAT** outputs) { compute(count, inputs, outputs); }
    };
}
