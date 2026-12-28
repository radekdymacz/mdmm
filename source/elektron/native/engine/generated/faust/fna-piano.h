/* ------------------------------------------------------------
author: "Future Native Audio"
copyright: "Future Native Audio 2026"
license: "Future Native Audio, all rights reserved (own work; no Faust library used)"
name: "Felt piano"
Code generated with Faust 2.88.0 (https://faust.grame.fr)
Compilation options: -a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaPianoDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1
------------------------------------------------------------ */

#ifndef  __FnaPianoDsp_H__
#define  __FnaPianoDsp_H__

// The architecture file scripts/fna-faust.sh hands to `faust -a` (docs/MACHINES.md (Node interface: machines, effects, event processors and the engine itself (2026-10-28, rev. 1)) 2.2): the generated class goes into namespace fna::faust on
// top of our own shells (engine/faust/fnaFaustShell.h). Nothing of Faust's own architecture or runtime files is included.
#include "../../faust/fnaFaustShell.h"
namespace fna::faust
{
#ifndef FAUSTFLOAT
#define FAUSTFLOAT float
#endif 

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <math.h>
#ifndef FAUST_INT_WRAP
#define FAUST_INT_WRAP
inline int faust_wrap_add(int a, int b) { return int((unsigned int)a + (unsigned int)b); }
inline int faust_wrap_sub(int a, int b) { return int((unsigned int)a - (unsigned int)b); }
inline int faust_wrap_mul(int a, int b) { return int((unsigned int)a * (unsigned int)b); }
#endif


#ifndef FAUSTCLASS 
#define FAUSTCLASS FnaPianoDsp
#endif

#ifdef __APPLE__ 
#define exp10f __exp10f
#define exp10 __exp10
#endif

#if defined(_WIN32)
#define RESTRICT __restrict
#else
#define RESTRICT __restrict__
#endif

static float FnaPianoDsp_faustpower2_f(float value) {
	return value * value;
}

class FnaPianoDsp : public dsp {
	
 private:
	
	FAUSTFLOAT fHslider0;
	FAUSTFLOAT fHslider1;
	FAUSTFLOAT fHslider2;
	int fSampleRate;
	float fConst0;
	float fConst1;
	float fConst2;
	float fConst3;
	float fConst4;
	float fConst5;
	float fConst6;
	float fConst7;
	FAUSTFLOAT fHslider3;
	int iVec0[2];
	float fRec2[2];
	float fRec1[3];
	float fConst8;
	float fConst9;
	float fConst10;
	float fConst11;
	float fRec3[3];
	float fConst12;
	FAUSTFLOAT fHslider4;
	int iRec5[2];
	float fConst13;
	float fRec6[2];
	float fRec4[2];
	float fConst14;
	float fConst15;
	float fConst16;
	float fConst17;
	float fConst18;
	float fRec8[2];
	float fRec7[3];
	float fConst19;
	float fConst20;
	float fConst21;
	float fConst22;
	float fRec9[3];
	float fConst23;
	float fConst24;
	float fConst25;
	float fConst26;
	float fRec10[3];
	FAUSTFLOAT fHslider5;
	FAUSTFLOAT fHslider6;
	float fConst27;
	float fConst28;
	float fConst29;
	float fConst30;
	FAUSTFLOAT fHslider7;
	int IOTA0;
	float fConst31;
	FAUSTFLOAT fHslider8;
	float fConst32;
	float fConst33;
	float fConst34;
	FAUSTFLOAT fHslider9;
	float fVec1[2];
	float fConst35;
	float fRec12[2];
	float fRec13[2];
	float fRec14[2];
	float fRec15[2];
	float fRec16[2];
	float fRec17[2];
	float fRec18[2];
	float fRec19[2];
	float fConst36;
	float fConst37;
	float fRec23[2];
	float fRec24[2];
	float fRec22[2];
	float fRec21[2];
	float fVec2[1024];
	float fConst38;
	float fRec20[4096];
	float fVec3[2];
	float fRec25[2];
	float fRec26[2];
	float fRec27[2];
	float fRec28[2];
	float fRec29[2];
	float fRec30[2];
	float fRec31[2];
	float fRec32[2];
	float fRec33[4096];
	float fVec4[2];
	float fRec34[2];
	float fRec35[2];
	float fRec36[2];
	float fRec37[2];
	float fRec38[2];
	float fRec39[2];
	float fRec40[2];
	float fRec41[2];
	float fRec42[4096];
	float fConst39;
	float fConst40;
	float fConst41;
	float fConst42;
	float fConst43;
	float fConst44;
	float fConst45;
	float fRec44[2];
	float fRec43[3];
	float fConst46;
	float fConst47;
	float fConst48;
	float fConst49;
	float fConst50;
	float fRec45[3];
	float fConst51;
	float fConst52;
	float fConst53;
	float fConst54;
	float fConst55;
	float fRec46[3];
	float fConst56;
	float fConst57;
	float fConst58;
	float fConst59;
	float fRec48[2];
	float fRec47[2];
	float fRec11[3];
	float fConst60;
	float fConst61;
	float fConst62;
	float fConst63;
	float fConst64;
	float fRec49[3];
	float fConst65;
	float fConst66;
	float fConst67;
	float fConst68;
	float fRec50[3];
	float fConst69;
	float fConst70;
	float fConst71;
	float fConst72;
	float fConst73;
	float fRec51[3];
	float fConst74;
	float fConst75;
	float fConst76;
	float fConst77;
	float fRec52[3];
	float fConst78;
	float fConst79;
	float fConst80;
	float fConst81;
	float fConst82;
	float fRec53[3];
	float fVec5[2];
	float fRec0[2];
	float fConst83;
	float fRec54[2];
	
 public:
	FnaPianoDsp() {
	}
	
	FnaPianoDsp(const FnaPianoDsp&) = default;
	
	virtual ~FnaPianoDsp() = default;
	
	FnaPianoDsp& operator=(const FnaPianoDsp&) = default;
	
	void metadata(Meta* m) { 
		m->declare("author", "Future Native Audio");
		m->declare("compile_options", "-a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaPianoDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1");
		m->declare("copyright", "Future Native Audio 2026");
		m->declare("description", "an intimate felt upright: a felt hammer on three detuned waveguide strings with stiffness, a soundboard and the action's mechanical noise, with damped strings and bolt, rubber and paper preparations.");
		m->declare("filename", "fna-piano.dsp");
		m->declare("fna_note_step", "1");
		m->declare("fna_pool_sustains", "1");
		m->declare("license", "Future Native Audio, all rights reserved (own work; no Faust library used)");
		m->declare("name", "Felt piano");
	}

	virtual int getNumInputs() {
		return 0;
	}
	virtual int getNumOutputs() {
		return 2;
	}
	
	static void classInit(int sample_rate) {
	}
	
	virtual void instanceConstants(int sample_rate) {
		fSampleRate = sample_rate;
		fConst0 = static_cast<float>(fSampleRate);
		fConst1 = std::exp(-(138.1551f / fConst0));
		fConst2 = 0.45f * fConst0;
		fConst3 = 6.2831855f * (std::min<float>(72.0f, fConst2) / fConst0);
		fConst4 = 2.0f * std::cos(fConst3);
		fConst5 = 4.0f * std::sin(fConst3);
		fConst6 = std::exp(-(6.2831855f * (std::min<float>(1.8e+02f, fConst2) / fConst0)));
		fConst7 = 1.0f - fConst6;
		fConst8 = std::exp(-(197.36443f / fConst0));
		fConst9 = 6.2831855f * (std::min<float>(1.4e+02f, fConst2) / fConst0);
		fConst10 = 2.0f * std::cos(fConst9);
		fConst11 = 4.0f * std::sin(fConst9);
		fConst12 = 6.2831855f / fConst0;
		fConst13 = std::exp(-(575.64624f / fConst0));
		fConst14 = std::exp(-(230.2585f / fConst0));
		fConst15 = 6.2831855f * (std::min<float>(9.5e+02f, fConst2) / fConst0);
		fConst16 = 2.0f * std::cos(fConst15);
		fConst17 = 4.656613e-10f * std::sin(fConst15);
		fConst18 = std::exp(-(1381.551f / fConst0));
		fConst19 = std::exp(-(276.3102f / fConst0));
		fConst20 = 6.2831855f * (std::min<float>(1.75e+03f, fConst2) / fConst0);
		fConst21 = 2.0f * std::cos(fConst20);
		fConst22 = 4.656613e-10f * std::sin(fConst20);
		fConst23 = std::exp(-(345.38776f / fConst0));
		fConst24 = 6.2831855f * (std::min<float>(2.65e+03f, fConst2) / fConst0);
		fConst25 = 2.0f * std::cos(fConst24);
		fConst26 = 4.656613e-10f * std::sin(fConst24);
		fConst27 = 1.0f - fConst19;
		fConst28 = 6.2831855f * (std::min<float>(1.1e+02f, fConst2) / fConst0);
		fConst29 = 2.0f * std::cos(fConst28);
		fConst30 = std::sin(fConst28);
		fConst31 = 2764.6016f / fConst0;
		fConst32 = 0.00022727273f * fConst0;
		fConst33 = 8293.805f / fConst0;
		fConst34 = 0.0003409091f * fConst0;
		fConst35 = 1382.3008f / fConst0;
		fConst36 = std::min<float>(fConst2, 3312.3052f);
		fConst37 = 5e+03f / fConst0;
		fConst38 = 0.0002840909f * fConst0;
		fConst39 = std::exp(-(31.398886f / fConst0));
		fConst40 = 6.0f * (1.0f - fConst39);
		fConst41 = 6.2831855f * (std::min<float>(1.87e+03f, fConst2) / fConst0);
		fConst42 = 2.0f * std::cos(fConst41);
		fConst43 = std::sin(fConst41);
		fConst44 = std::exp(-(6.2831855f * (std::min<float>(1.5e+03f, fConst2) / fConst0)));
		fConst45 = 1.0f - fConst44;
		fConst46 = std::exp(-(43.17347f / fConst0));
		fConst47 = 5.0f * (1.0f - fConst46);
		fConst48 = 6.2831855f * (std::min<float>(3.13e+03f, fConst2) / fConst0);
		fConst49 = 2.0f * std::cos(fConst48);
		fConst50 = std::sin(fConst48);
		fConst51 = std::exp(-(57.564625f / fConst0));
		fConst52 = 4.0f * (1.0f - fConst51);
		fConst53 = 6.2831855f * (std::min<float>(4.41e+03f, fConst2) / fConst0);
		fConst54 = 2.0f * std::cos(fConst53);
		fConst55 = std::sin(fConst53);
		fConst56 = std::exp(-(6.2831855f * (std::min<float>(5e+03f, fConst2) / fConst0)));
		fConst57 = 1.0f - fConst56;
		fConst58 = std::exp(-(6.2831855f * (std::min<float>(1.8e+03f, fConst2) / fConst0)));
		fConst59 = 1.0f - fConst58;
		fConst60 = std::exp(-(313.98886f / fConst0));
		fConst61 = 1.2f * (1.0f - fConst60);
		fConst62 = 6.2831855f * (std::min<float>(1.9e+02f, fConst2) / fConst0);
		fConst63 = 2.0f * std::cos(fConst62);
		fConst64 = std::sin(fConst62);
		fConst65 = 1.0f - fConst23;
		fConst66 = 6.2831855f * (std::min<float>(3e+02f, fConst2) / fConst0);
		fConst67 = 2.0f * std::cos(fConst66);
		fConst68 = std::sin(fConst66);
		fConst69 = std::exp(-(460.517f / fConst0));
		fConst70 = 0.8f * (1.0f - fConst69);
		fConst71 = 6.2831855f * (std::min<float>(4.5e+02f, fConst2) / fConst0);
		fConst72 = 2.0f * std::cos(fConst71);
		fConst73 = std::sin(fConst71);
		fConst74 = 0.6f * (1.0f - fConst13);
		fConst75 = 6.2831855f * (std::min<float>(7.2e+02f, fConst2) / fConst0);
		fConst76 = 2.0f * std::cos(fConst75);
		fConst77 = std::sin(fConst75);
		fConst78 = std::exp(-(690.7755f / fConst0));
		fConst79 = 0.4f * (1.0f - fConst78);
		fConst80 = 6.2831855f * (std::min<float>(1.1e+03f, fConst2) / fConst0);
		fConst81 = 2.0f * std::cos(fConst80);
		fConst82 = std::sin(fConst80);
		fConst83 = 6.907755f / fConst0;
	}
	
	virtual void instanceResetUserInterface() {
		fHslider0 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider1 = static_cast<FAUSTFLOAT>(24.0f);
		fHslider2 = static_cast<FAUSTFLOAT>(48.0f);
		fHslider3 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider4 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider5 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider6 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider7 = static_cast<FAUSTFLOAT>(6e+01f);
		fHslider8 = static_cast<FAUSTFLOAT>(28.0f);
		fHslider9 = static_cast<FAUSTFLOAT>(4e+01f);
	}
	
	virtual void instanceClear() {
		for (int l0 = 0; l0 < 2; l0 = faust_wrap_add(l0, 1)) {
			iVec0[l0] = 0;
		}
		for (int l1 = 0; l1 < 2; l1 = faust_wrap_add(l1, 1)) {
			fRec2[l1] = 0.0f;
		}
		for (int l2 = 0; l2 < 3; l2 = faust_wrap_add(l2, 1)) {
			fRec1[l2] = 0.0f;
		}
		for (int l3 = 0; l3 < 3; l3 = faust_wrap_add(l3, 1)) {
			fRec3[l3] = 0.0f;
		}
		for (int l4 = 0; l4 < 2; l4 = faust_wrap_add(l4, 1)) {
			iRec5[l4] = 0;
		}
		for (int l5 = 0; l5 < 2; l5 = faust_wrap_add(l5, 1)) {
			fRec6[l5] = 0.0f;
		}
		for (int l6 = 0; l6 < 2; l6 = faust_wrap_add(l6, 1)) {
			fRec4[l6] = 0.0f;
		}
		for (int l7 = 0; l7 < 2; l7 = faust_wrap_add(l7, 1)) {
			fRec8[l7] = 0.0f;
		}
		for (int l8 = 0; l8 < 3; l8 = faust_wrap_add(l8, 1)) {
			fRec7[l8] = 0.0f;
		}
		for (int l9 = 0; l9 < 3; l9 = faust_wrap_add(l9, 1)) {
			fRec9[l9] = 0.0f;
		}
		for (int l10 = 0; l10 < 3; l10 = faust_wrap_add(l10, 1)) {
			fRec10[l10] = 0.0f;
		}
		IOTA0 = 0;
		for (int l11 = 0; l11 < 2; l11 = faust_wrap_add(l11, 1)) {
			fVec1[l11] = 0.0f;
		}
		for (int l12 = 0; l12 < 2; l12 = faust_wrap_add(l12, 1)) {
			fRec12[l12] = 0.0f;
		}
		for (int l13 = 0; l13 < 2; l13 = faust_wrap_add(l13, 1)) {
			fRec13[l13] = 0.0f;
		}
		for (int l14 = 0; l14 < 2; l14 = faust_wrap_add(l14, 1)) {
			fRec14[l14] = 0.0f;
		}
		for (int l15 = 0; l15 < 2; l15 = faust_wrap_add(l15, 1)) {
			fRec15[l15] = 0.0f;
		}
		for (int l16 = 0; l16 < 2; l16 = faust_wrap_add(l16, 1)) {
			fRec16[l16] = 0.0f;
		}
		for (int l17 = 0; l17 < 2; l17 = faust_wrap_add(l17, 1)) {
			fRec17[l17] = 0.0f;
		}
		for (int l18 = 0; l18 < 2; l18 = faust_wrap_add(l18, 1)) {
			fRec18[l18] = 0.0f;
		}
		for (int l19 = 0; l19 < 2; l19 = faust_wrap_add(l19, 1)) {
			fRec19[l19] = 0.0f;
		}
		for (int l20 = 0; l20 < 2; l20 = faust_wrap_add(l20, 1)) {
			fRec23[l20] = 0.0f;
		}
		for (int l21 = 0; l21 < 2; l21 = faust_wrap_add(l21, 1)) {
			fRec24[l21] = 0.0f;
		}
		for (int l22 = 0; l22 < 2; l22 = faust_wrap_add(l22, 1)) {
			fRec22[l22] = 0.0f;
		}
		for (int l23 = 0; l23 < 2; l23 = faust_wrap_add(l23, 1)) {
			fRec21[l23] = 0.0f;
		}
		for (int l24 = 0; l24 < 1024; l24 = faust_wrap_add(l24, 1)) {
			fVec2[l24] = 0.0f;
		}
		for (int l25 = 0; l25 < 4096; l25 = faust_wrap_add(l25, 1)) {
			fRec20[l25] = 0.0f;
		}
		for (int l26 = 0; l26 < 2; l26 = faust_wrap_add(l26, 1)) {
			fVec3[l26] = 0.0f;
		}
		for (int l27 = 0; l27 < 2; l27 = faust_wrap_add(l27, 1)) {
			fRec25[l27] = 0.0f;
		}
		for (int l28 = 0; l28 < 2; l28 = faust_wrap_add(l28, 1)) {
			fRec26[l28] = 0.0f;
		}
		for (int l29 = 0; l29 < 2; l29 = faust_wrap_add(l29, 1)) {
			fRec27[l29] = 0.0f;
		}
		for (int l30 = 0; l30 < 2; l30 = faust_wrap_add(l30, 1)) {
			fRec28[l30] = 0.0f;
		}
		for (int l31 = 0; l31 < 2; l31 = faust_wrap_add(l31, 1)) {
			fRec29[l31] = 0.0f;
		}
		for (int l32 = 0; l32 < 2; l32 = faust_wrap_add(l32, 1)) {
			fRec30[l32] = 0.0f;
		}
		for (int l33 = 0; l33 < 2; l33 = faust_wrap_add(l33, 1)) {
			fRec31[l33] = 0.0f;
		}
		for (int l34 = 0; l34 < 2; l34 = faust_wrap_add(l34, 1)) {
			fRec32[l34] = 0.0f;
		}
		for (int l35 = 0; l35 < 4096; l35 = faust_wrap_add(l35, 1)) {
			fRec33[l35] = 0.0f;
		}
		for (int l36 = 0; l36 < 2; l36 = faust_wrap_add(l36, 1)) {
			fVec4[l36] = 0.0f;
		}
		for (int l37 = 0; l37 < 2; l37 = faust_wrap_add(l37, 1)) {
			fRec34[l37] = 0.0f;
		}
		for (int l38 = 0; l38 < 2; l38 = faust_wrap_add(l38, 1)) {
			fRec35[l38] = 0.0f;
		}
		for (int l39 = 0; l39 < 2; l39 = faust_wrap_add(l39, 1)) {
			fRec36[l39] = 0.0f;
		}
		for (int l40 = 0; l40 < 2; l40 = faust_wrap_add(l40, 1)) {
			fRec37[l40] = 0.0f;
		}
		for (int l41 = 0; l41 < 2; l41 = faust_wrap_add(l41, 1)) {
			fRec38[l41] = 0.0f;
		}
		for (int l42 = 0; l42 < 2; l42 = faust_wrap_add(l42, 1)) {
			fRec39[l42] = 0.0f;
		}
		for (int l43 = 0; l43 < 2; l43 = faust_wrap_add(l43, 1)) {
			fRec40[l43] = 0.0f;
		}
		for (int l44 = 0; l44 < 2; l44 = faust_wrap_add(l44, 1)) {
			fRec41[l44] = 0.0f;
		}
		for (int l45 = 0; l45 < 4096; l45 = faust_wrap_add(l45, 1)) {
			fRec42[l45] = 0.0f;
		}
		for (int l46 = 0; l46 < 2; l46 = faust_wrap_add(l46, 1)) {
			fRec44[l46] = 0.0f;
		}
		for (int l47 = 0; l47 < 3; l47 = faust_wrap_add(l47, 1)) {
			fRec43[l47] = 0.0f;
		}
		for (int l48 = 0; l48 < 3; l48 = faust_wrap_add(l48, 1)) {
			fRec45[l48] = 0.0f;
		}
		for (int l49 = 0; l49 < 3; l49 = faust_wrap_add(l49, 1)) {
			fRec46[l49] = 0.0f;
		}
		for (int l50 = 0; l50 < 2; l50 = faust_wrap_add(l50, 1)) {
			fRec48[l50] = 0.0f;
		}
		for (int l51 = 0; l51 < 2; l51 = faust_wrap_add(l51, 1)) {
			fRec47[l51] = 0.0f;
		}
		for (int l52 = 0; l52 < 3; l52 = faust_wrap_add(l52, 1)) {
			fRec11[l52] = 0.0f;
		}
		for (int l53 = 0; l53 < 3; l53 = faust_wrap_add(l53, 1)) {
			fRec49[l53] = 0.0f;
		}
		for (int l54 = 0; l54 < 3; l54 = faust_wrap_add(l54, 1)) {
			fRec50[l54] = 0.0f;
		}
		for (int l55 = 0; l55 < 3; l55 = faust_wrap_add(l55, 1)) {
			fRec51[l55] = 0.0f;
		}
		for (int l56 = 0; l56 < 3; l56 = faust_wrap_add(l56, 1)) {
			fRec52[l56] = 0.0f;
		}
		for (int l57 = 0; l57 < 3; l57 = faust_wrap_add(l57, 1)) {
			fRec53[l57] = 0.0f;
		}
		for (int l58 = 0; l58 < 2; l58 = faust_wrap_add(l58, 1)) {
			fVec5[l58] = 0.0f;
		}
		for (int l59 = 0; l59 < 2; l59 = faust_wrap_add(l59, 1)) {
			fRec0[l59] = 0.0f;
		}
		for (int l60 = 0; l60 < 2; l60 = faust_wrap_add(l60, 1)) {
			fRec54[l60] = 0.0f;
		}
	}
	
	virtual void init(int sample_rate) {
		classInit(sample_rate);
		instanceInit(sample_rate);
	}
	
	virtual void instanceInit(int sample_rate) {
		instanceConstants(sample_rate);
		instanceResetUserInterface();
		instanceClear();
	}
	
	virtual FnaPianoDsp* clone() {
		return new FnaPianoDsp(*this);
	}
	
	virtual int getSampleRate() {
		return fSampleRate;
	}
	
	virtual void buildUserInterface(UI* ui_interface) {
		ui_interface->openVerticalBox("Felt piano");
		ui_interface->declare(&fHslider9, "group", "Amp");
		ui_interface->addHorizontalSlider("damp", &fHslider9, FAUSTFLOAT(4e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("dtun", &fHslider8, FAUSTFLOAT(28.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("felt", &fHslider1, FAUSTFLOAT(24.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("hard", &fHslider4, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("mic", &fHslider2, FAUSTFLOAT(48.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("prep", &fHslider5, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("ptch", &fHslider7, FAUSTFLOAT(6e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("ptyp", &fHslider6, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("trig", &fHslider3, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("vel", &fHslider0, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->closeBox();
	}
	
	virtual void compute(int count, FAUSTFLOAT** RESTRICT inputs, FAUSTFLOAT** RESTRICT outputs) {
		FAUSTFLOAT* output0 = outputs[0];
		FAUSTFLOAT* output1 = outputs[1];
		float fSlow0 = static_cast<float>(fHslider0);
		float fSlow1 = static_cast<float>(fHslider1);
		float fSlow2 = 0.0047244094f * fSlow1;
		float fSlow3 = static_cast<float>(fHslider2);
		float fSlow4 = 0.0015748031f * fSlow0 * (fSlow2 + 0.00018600037f * FnaPianoDsp_faustpower2_f(fSlow3) + 0.15f);
		int iSlow5 = static_cast<float>(fHslider3) > 0.0f;
		float fSlow6 = fSlow2 + 0.15f;
		float fSlow7 = static_cast<float>(fHslider4);
		float fSlow8 = std::exp(-(fConst12 * std::min<float>(7.086614f * fSlow7 + 5e+02f, fConst2)));
		float fSlow9 = 4.656613e-10f * (1.0f - fSlow8);
		float fSlow10 = static_cast<float>(fHslider5);
		float fSlow11 = 0.015748031f * static_cast<float>(fHslider6);
		float fSlow12 = fSlow11 + -1.0f;
		float fSlow13 = std::max<float>(0.0f, 1.0f - std::fabs(fSlow12));
		float fSlow14 = 0.015748031f * fSlow10 * fSlow13 + (1.4f - 0.007874016f * fSlow3);
		float fSlow15 = std::max<float>(21.0f, std::min<float>(108.0f, static_cast<float>(fHslider7)));
		float fSlow16 = fSlow15 + -21.0f;
		float fSlow17 = fSlow15 + -6e+01f;
		float fSlow18 = 0.33333334f * std::pow(1e+01f, 0.05f * (0.087f * fSlow16 + 0.08f * std::max<float>(0.0f, fSlow17) + 0.2f * std::max<float>(0.0f, fSlow15 + -72.0f) + (-3.4f - 0.167f * std::max<float>(0.0f, fSlow15 + -96.0f))));
		float fSlow19 = std::pow(2.0f, 0.083333336f * (fSlow15 + -69.0f));
		float fSlow20 = 0.033333335f * FnaPianoDsp_faustpower2_f(0.007874016f * static_cast<float>(fHslider8));
		float fSlow21 = std::pow(2.0f, -fSlow20);
		float fSlow22 = fSlow19 * fSlow21;
		float fSlow23 = fConst31 * fSlow22;
		float fSlow24 = std::sin(fSlow23);
		float fSlow25 = fConst32 / fSlow19;
		float fSlow26 = std::min<float>(0.0f, std::max<float>(std::max<float>(fConst12 * std::min<float>(405.0f * std::pow(2.0f, 0.0723f * fSlow16), 2.86e+03f * std::pow(2.0f, 0.039f * fSlow17)) + -1.0f, -0.97f), (1.0f - fSlow25) / (fSlow25 + 1.0f)));
		float fSlow27 = std::cos(fSlow23);
		float fSlow28 = std::max<float>(0.0f, 1.0f - fSlow11);
		float fSlow29 = fConst34 / fSlow19;
		float fSlow30 = std::min<float>(0.0f, std::max<float>(std::pow(fConst33 * fSlow19, fSlow10 * (0.003937008f * fSlow13 + 0.007874016f * fSlow28)) + -1.0f, (1.0f - fSlow29) / (fSlow29 + 1.0f)));
		float fSlow31 = std::pow(0.007874016f * static_cast<float>(fHslider9), 1.6f);
		float fSlow32 = std::max<float>(0.0f, fSlow12);
		float fSlow33 = std::max<float>(0.0f, std::min<float>(0.8f, (0.45f * fSlow31 + 0.00047244094f * fSlow1 + fSlow10 * (0.0031496063f * fSlow13 + 0.0011811024f * fSlow32) + 0.06f) * std::min<float>(1.0f, std::sqrt(0.29545453f / fSlow19))));
		float fSlow34 = std::max<float>(0.5f, std::min<float>(4.09e+03f, fConst0 * ((0.0022727272f - 0.0014468632f * (std::atan2(fSlow24, fSlow26 + fSlow27) - std::atan2(fSlow24 * fSlow26, fSlow26 * fSlow27 + 1.0f)) - 0.0007234316f * (std::atan2(fSlow24, fSlow27 + fSlow30) - std::atan2(fSlow24 * fSlow30, fSlow27 * fSlow30 + 1.0f)) - 0.0003617158f * std::atan2(fSlow33 * fSlow24, 1.0f - fSlow33 * fSlow27)) / fSlow22) + -1.0f));
		int iSlow35 = static_cast<int>(fSlow34 + -0.5f);
		int iSlow36 = faust_wrap_add(iSlow35, 1);
		float fSlow37 = static_cast<float>(iSlow35);
		float fSlow38 = std::sin(fConst35 * fSlow22 * (fSlow37 + (1.0f - fSlow34))) / std::sin(fConst35 * fSlow22 * (fSlow34 + (1.0f - fSlow37)));
		float fSlow39 = 1.0f - fSlow33;
		float fSlow40 = std::exp(std::log(2.0f * std::max<float>(1.2f, std::min<float>(2e+01f, 6.3f * std::pow(2.0f, 0.05f * (48.0f - fSlow15))))) * (1.0f - fSlow31) - 1.89712f * fSlow31);
		float fSlow41 = std::pow(2.0f, -(fSlow10 * (0.03937008f * fSlow13 + 0.015748031f * fSlow32 + 0.003937008f * fSlow28)));
		float fSlow42 = fSlow19 * fSlow40 * fSlow41;
		float fSlow43 = std::exp(-(0.015699442f / (fSlow42 * fSlow21)));
		float fSlow44 = std::pow(0.5945455f / fSlow19, 0.35f);
		float fSlow45 = fSlow19 * fSlow44;
		float fSlow46 = 6.6e+02f * fSlow19;
		float fSlow47 = fSlow19 / std::max<float>(fSlow46, fConst36);
		float fSlow48 = 1.6f - 0.007874016f * fSlow7;
		float fSlow49 = 1.3f - 0.003937008f * fSlow0;
		float fSlow50 = FnaPianoDsp_faustpower2_f(fSlow1);
		float fSlow51 = 0.00012400025f * fSlow50 + 1.0f;
		float fSlow52 = fSlow44 * fSlow48 * fSlow49 * fSlow51;
		float fSlow53 = fSlow45 * fSlow48 * fSlow49 * fSlow51;
		float fSlow54 = std::max<float>(fSlow46, std::min<float>(fConst2, 9e+02f * std::pow(2.0f, 0.035433073f * fSlow7) * (0.7f * std::pow(0.007874016f * fSlow0, 1.3f) + 0.3f) * std::pow(2.0f, -(0.0001550003f * fSlow50))));
		float fSlow55 = fSlow19 / fSlow54;
		float fSlow56 = 0.007874016f * fSlow0 * std::max<float>(0.25f, std::min<float>(4.0f, std::sqrt(FnaPianoDsp_faustpower2_f(0.0002128622f * (fSlow44 / ((FnaPianoDsp_faustpower2_f(0.58847916f * fSlow45) + 1.0f) * (FnaPianoDsp_faustpower2_f(4.4e+02f * fSlow47) + 1.0f)))) + FnaPianoDsp_faustpower2_f(0.0002128622f * (fSlow44 / ((FnaPianoDsp_faustpower2_f(1.1769583f * fSlow45) + 1.0f) * (FnaPianoDsp_faustpower2_f(8.8e+02f * fSlow47) + 1.0f)))) + FnaPianoDsp_faustpower2_f(0.0002128622f * (fSlow44 / ((FnaPianoDsp_faustpower2_f(1.7654375f * fSlow45) + 1.0f) * (FnaPianoDsp_faustpower2_f(1.32e+03f * fSlow47) + 1.0f)))) + FnaPianoDsp_faustpower2_f(0.0002128622f * (fSlow44 / ((FnaPianoDsp_faustpower2_f(2.3539166f * fSlow45) + 1.0f) * (FnaPianoDsp_faustpower2_f(1.76e+03f * fSlow47) + 1.0f))))) / std::sqrt(FnaPianoDsp_faustpower2_f(0.0002f * (fSlow52 / ((FnaPianoDsp_faustpower2_f(0.5529203f * fSlow53) + 1.0f) * (FnaPianoDsp_faustpower2_f(4.4e+02f * fSlow55) + 1.0f)))) + FnaPianoDsp_faustpower2_f(0.0002f * (fSlow52 / ((FnaPianoDsp_faustpower2_f(1.1058406f * fSlow53) + 1.0f) * (FnaPianoDsp_faustpower2_f(8.8e+02f * fSlow55) + 1.0f)))) + FnaPianoDsp_faustpower2_f(0.0002f * (fSlow52 / ((FnaPianoDsp_faustpower2_f(1.6587609f * fSlow53) + 1.0f) * (FnaPianoDsp_faustpower2_f(1.32e+03f * fSlow55) + 1.0f)))) + FnaPianoDsp_faustpower2_f(0.0002f * (fSlow52 / ((FnaPianoDsp_faustpower2_f(2.2116811f * fSlow53) + 1.0f) * (FnaPianoDsp_faustpower2_f(1.76e+03f * fSlow55) + 1.0f)))))));
		float fSlow57 = std::exp(-(fConst12 * std::min<float>(fSlow54, fConst2)));
		float fSlow58 = 1.0f - fSlow57;
		float fSlow59 = fConst37 * (fSlow58 / fSlow52);
		float fSlow60 = fConst37 / fSlow52;
		int iSlow61 = static_cast<int>(std::max<float>(1.0f, std::min<float>(6e+02f, fConst38 / fSlow19)));
		float fSlow62 = fConst31 * fSlow19;
		float fSlow63 = std::sin(fSlow62);
		float fSlow64 = std::cos(fSlow62);
		float fSlow65 = std::max<float>(0.5f, std::min<float>(4.09e+03f, fConst0 * ((0.0022727272f - 0.0014468632f * (std::atan2(fSlow63, fSlow26 + fSlow64) - std::atan2(fSlow26 * fSlow63, fSlow26 * fSlow64 + 1.0f)) - 0.0007234316f * (std::atan2(fSlow63, fSlow30 + fSlow64) - std::atan2(fSlow30 * fSlow63, fSlow30 * fSlow64 + 1.0f)) - 0.0003617158f * std::atan2(fSlow33 * fSlow63, 1.0f - fSlow33 * fSlow64)) / fSlow19) + -1.0f));
		int iSlow66 = static_cast<int>(fSlow65 + -0.5f);
		int iSlow67 = faust_wrap_add(iSlow66, 1);
		float fSlow68 = static_cast<float>(iSlow66);
		float fSlow69 = std::sin(fConst35 * fSlow19 * (fSlow68 + (1.0f - fSlow65))) / std::sin(fConst35 * fSlow19 * (fSlow65 + (1.0f - fSlow68)));
		float fSlow70 = std::exp(-(0.015699442f / fSlow42));
		float fSlow71 = std::pow(2.0f, fSlow20);
		float fSlow72 = fSlow19 * fSlow71;
		float fSlow73 = fConst31 * fSlow72;
		float fSlow74 = std::sin(fSlow73);
		float fSlow75 = std::cos(fSlow73);
		float fSlow76 = std::max<float>(0.5f, std::min<float>(4.09e+03f, fConst0 * ((0.0022727272f - 0.0014468632f * (std::atan2(fSlow74, fSlow26 + fSlow75) - std::atan2(fSlow26 * fSlow74, fSlow26 * fSlow75 + 1.0f)) - 0.0007234316f * (std::atan2(fSlow74, fSlow30 + fSlow75) - std::atan2(fSlow30 * fSlow74, fSlow30 * fSlow75 + 1.0f)) - 0.0003617158f * std::atan2(fSlow33 * fSlow74, 1.0f - fSlow33 * fSlow75)) / fSlow72) + -1.0f));
		int iSlow77 = static_cast<int>(fSlow76 + -0.5f);
		int iSlow78 = faust_wrap_add(iSlow77, 1);
		float fSlow79 = static_cast<float>(iSlow77);
		float fSlow80 = std::sin(fConst35 * fSlow72 * (fSlow79 + (1.0f - fSlow76))) / std::sin(fConst35 * fSlow72 * (fSlow76 + (1.0f - fSlow79)));
		float fSlow81 = std::exp(-(0.015699442f / (fSlow42 * fSlow71)));
		float fSlow82 = 0.031496063f * fSlow28;
		float fSlow83 = 0.0047244094f * fSlow32;
		float fSlow84 = std::exp(-(fConst83 / (fSlow40 * fSlow41 + 0.3f)));
		for (int i0 = 0; i0 < count; i0 = faust_wrap_add(i0, 1)) {
			iVec0[0] = iSlow5;
			int iTemp0 = (faust_wrap_sub(iSlow5, iVec0[1])) > 0;
			float fTemp1 = static_cast<float>(iTemp0);
			float fTemp2 = fConst7 * fTemp1 + fConst6 * fRec2[1];
			fRec2[0] = ((std::fabs(fTemp2) > 1.1754944e-38f) ? fTemp2 : 0.0f);
			float fTemp3 = fConst1 * (fConst4 * fRec1[1] - fConst1 * fRec1[2]) + fConst5 * fRec2[0];
			fRec1[0] = ((std::fabs(fTemp3) > 1.1754944e-38f) ? fTemp3 : 0.0f);
			float fTemp4 = fConst8 * (fConst10 * fRec3[1] - fConst8 * fRec3[2]) + fConst11 * fRec2[0];
			fRec3[0] = ((std::fabs(fTemp4) > 1.1754944e-38f) ? fTemp4 : 0.0f);
			iRec5[0] = faust_wrap_add(12345, faust_wrap_mul(1103515245, iRec5[1]));
			float fTemp5 = static_cast<float>(iRec5[0]);
			float fTemp6 = ((iTemp0) ? 1.0f : fConst13 * fRec6[1]);
			fRec6[0] = ((std::fabs(fTemp6) > 1.1754944e-38f) ? fTemp6 : 0.0f);
			float fTemp7 = fSlow8 * fRec4[1] + fSlow9 * fTemp5 * fRec6[0];
			fRec4[0] = ((std::fabs(fTemp7) > 1.1754944e-38f) ? fTemp7 : 0.0f);
			float fTemp8 = ((iTemp0) ? 1.0f : fConst18 * fRec8[1]);
			fRec8[0] = ((std::fabs(fTemp8) > 1.1754944e-38f) ? fTemp8 : 0.0f);
			float fTemp9 = fTemp5 * fRec8[0];
			float fTemp10 = fConst14 * (fConst16 * fRec7[1] - fConst14 * fRec7[2]) + fConst17 * fTemp9;
			fRec7[0] = ((std::fabs(fTemp10) > 1.1754944e-38f) ? fTemp10 : 0.0f);
			float fTemp11 = fConst19 * (fConst21 * fRec9[1] - fConst19 * fRec9[2]) + fConst22 * fTemp9;
			fRec9[0] = ((std::fabs(fTemp11) > 1.1754944e-38f) ? fTemp11 : 0.0f);
			float fTemp12 = fConst23 * (fConst25 * fRec10[1] - fConst23 * fRec10[2]) + fConst26 * fTemp9;
			fRec10[0] = ((std::fabs(fTemp12) > 1.1754944e-38f) ? fTemp12 : 0.0f);
			float fTemp13 = fSlow4 * (0.15f * (fRec1[0] + fRec3[0]) + fSlow6 * fRec4[0] + 0.25f * (fRec7[0] + fRec9[0] + fRec10[0]));
			float fTemp14 = fRec20[(faust_wrap_sub(IOTA0, iSlow36)) & 4095];
			fVec1[0] = fTemp14;
			float fTemp15 = fVec1[1] - fSlow38 * (fRec12[1] - fTemp14);
			fRec12[0] = ((std::fabs(fTemp15) > 1.1754944e-38f) ? fTemp15 : 0.0f);
			float fTemp16 = fRec12[1] - fSlow26 * (fRec13[1] - fRec12[0]);
			fRec13[0] = ((std::fabs(fTemp16) > 1.1754944e-38f) ? fTemp16 : 0.0f);
			float fTemp17 = fRec13[1] - fSlow26 * (fRec14[1] - fRec13[0]);
			fRec14[0] = ((std::fabs(fTemp17) > 1.1754944e-38f) ? fTemp17 : 0.0f);
			float fTemp18 = fRec14[1] - fSlow26 * (fRec15[1] - fRec14[0]);
			fRec15[0] = ((std::fabs(fTemp18) > 1.1754944e-38f) ? fTemp18 : 0.0f);
			float fTemp19 = fRec15[1] - fSlow26 * (fRec16[1] - fRec15[0]);
			fRec16[0] = ((std::fabs(fTemp19) > 1.1754944e-38f) ? fTemp19 : 0.0f);
			float fTemp20 = fRec16[1] - fSlow30 * (fRec17[1] - fRec16[0]);
			fRec17[0] = ((std::fabs(fTemp20) > 1.1754944e-38f) ? fTemp20 : 0.0f);
			float fTemp21 = fRec17[1] - fSlow30 * (fRec18[1] - fRec17[0]);
			fRec18[0] = ((std::fabs(fTemp21) > 1.1754944e-38f) ? fTemp21 : 0.0f);
			float fTemp22 = fSlow33 * fRec19[1] + fSlow39 * fRec18[0];
			fRec19[0] = ((std::fabs(fTemp22) > 1.1754944e-38f) ? fTemp22 : 0.0f);
			float fTemp23 = 1.0f + fRec23[1] * (1.0f - fTemp1);
			fRec23[0] = ((std::fabs(fTemp23) > 1.1754944e-38f) ? fTemp23 : 0.0f);
			float fTemp24 = std::max<float>(fRec24[1], fTemp1);
			fRec24[0] = ((std::fabs(fTemp24) > 1.1754944e-38f) ? fTemp24 : 0.0f);
			float fTemp25 = fSlow57 * fRec22[1] + fSlow59 * fRec23[0] * std::exp(1.0f - fSlow60 * fRec23[0]) * fRec24[0];
			fRec22[0] = ((std::fabs(fTemp25) > 1.1754944e-38f) ? fTemp25 : 0.0f);
			float fTemp26 = fSlow57 * fRec21[1] + fSlow58 * fRec22[0];
			fRec21[0] = ((std::fabs(fTemp26) > 1.1754944e-38f) ? fTemp26 : 0.0f);
			float fTemp27 = fSlow56 * fRec21[0];
			fVec2[IOTA0 & 1023] = fTemp27;
			float fTemp28 = fVec2[(faust_wrap_sub(IOTA0, iSlow61)) & 1023];
			float fTemp29 = fSlow43 * fRec19[0] + fTemp27 - fTemp28;
			fRec20[IOTA0 & 4095] = ((std::fabs(fTemp29) > 1.1754944e-38f) ? fTemp29 : 0.0f);
			float fTemp30 = fRec33[(faust_wrap_sub(IOTA0, iSlow67)) & 4095];
			fVec3[0] = fTemp30;
			float fTemp31 = fVec3[1] - fSlow69 * (fRec25[1] - fTemp30);
			fRec25[0] = ((std::fabs(fTemp31) > 1.1754944e-38f) ? fTemp31 : 0.0f);
			float fTemp32 = fRec25[1] - fSlow26 * (fRec26[1] - fRec25[0]);
			fRec26[0] = ((std::fabs(fTemp32) > 1.1754944e-38f) ? fTemp32 : 0.0f);
			float fTemp33 = fRec26[1] - fSlow26 * (fRec27[1] - fRec26[0]);
			fRec27[0] = ((std::fabs(fTemp33) > 1.1754944e-38f) ? fTemp33 : 0.0f);
			float fTemp34 = fRec27[1] - fSlow26 * (fRec28[1] - fRec27[0]);
			fRec28[0] = ((std::fabs(fTemp34) > 1.1754944e-38f) ? fTemp34 : 0.0f);
			float fTemp35 = fRec28[1] - fSlow26 * (fRec29[1] - fRec28[0]);
			fRec29[0] = ((std::fabs(fTemp35) > 1.1754944e-38f) ? fTemp35 : 0.0f);
			float fTemp36 = fRec29[1] - fSlow30 * (fRec30[1] - fRec29[0]);
			fRec30[0] = ((std::fabs(fTemp36) > 1.1754944e-38f) ? fTemp36 : 0.0f);
			float fTemp37 = fRec30[1] - fSlow30 * (fRec31[1] - fRec30[0]);
			fRec31[0] = ((std::fabs(fTemp37) > 1.1754944e-38f) ? fTemp37 : 0.0f);
			float fTemp38 = fSlow33 * fRec32[1] + fSlow39 * fRec31[0];
			fRec32[0] = ((std::fabs(fTemp38) > 1.1754944e-38f) ? fTemp38 : 0.0f);
			float fTemp39 = fTemp27 + fSlow70 * fRec32[0] - fTemp28;
			fRec33[IOTA0 & 4095] = ((std::fabs(fTemp39) > 1.1754944e-38f) ? fTemp39 : 0.0f);
			float fTemp40 = fRec42[(faust_wrap_sub(IOTA0, iSlow78)) & 4095];
			fVec4[0] = fTemp40;
			float fTemp41 = fVec4[1] - fSlow80 * (fRec34[1] - fTemp40);
			fRec34[0] = ((std::fabs(fTemp41) > 1.1754944e-38f) ? fTemp41 : 0.0f);
			float fTemp42 = fRec34[1] - fSlow26 * (fRec35[1] - fRec34[0]);
			fRec35[0] = ((std::fabs(fTemp42) > 1.1754944e-38f) ? fTemp42 : 0.0f);
			float fTemp43 = fRec35[1] - fSlow26 * (fRec36[1] - fRec35[0]);
			fRec36[0] = ((std::fabs(fTemp43) > 1.1754944e-38f) ? fTemp43 : 0.0f);
			float fTemp44 = fRec36[1] - fSlow26 * (fRec37[1] - fRec36[0]);
			fRec37[0] = ((std::fabs(fTemp44) > 1.1754944e-38f) ? fTemp44 : 0.0f);
			float fTemp45 = fRec37[1] - fSlow26 * (fRec38[1] - fRec37[0]);
			fRec38[0] = ((std::fabs(fTemp45) > 1.1754944e-38f) ? fTemp45 : 0.0f);
			float fTemp46 = fRec38[1] - fSlow30 * (fRec39[1] - fRec38[0]);
			fRec39[0] = ((std::fabs(fTemp46) > 1.1754944e-38f) ? fTemp46 : 0.0f);
			float fTemp47 = fRec39[1] - fSlow30 * (fRec40[1] - fRec39[0]);
			fRec40[0] = ((std::fabs(fTemp47) > 1.1754944e-38f) ? fTemp47 : 0.0f);
			float fTemp48 = fSlow33 * fRec41[1] + fSlow39 * fRec40[0];
			fRec41[0] = ((std::fabs(fTemp48) > 1.1754944e-38f) ? fTemp48 : 0.0f);
			float fTemp49 = fTemp27 + fSlow81 * fRec41[0] - fTemp28;
			fRec42[IOTA0 & 4095] = ((std::fabs(fTemp49) > 1.1754944e-38f) ? fTemp49 : 0.0f);
			float fTemp50 = fSlow18 * (fRec20[IOTA0 & 4095] + fRec33[IOTA0 & 4095] + fRec42[IOTA0 & 4095]);
			float fTemp51 = std::max<float>(0.0f, -0.25f + fTemp50);
			float fTemp52 = std::max<float>(0.0f, -0.25f - fTemp50);
			float fTemp53 = fConst44 * fRec44[1] + fConst45 * (fTemp51 - fTemp52);
			fRec44[0] = ((std::fabs(fTemp53) > 1.1754944e-38f) ? fTemp53 : 0.0f);
			float fTemp54 = fTemp51 - (fTemp52 + fRec44[0]);
			float fTemp55 = fConst39 * (fConst42 * fRec43[1] - fConst39 * fRec43[2]) + fConst43 * fTemp54;
			fRec43[0] = ((std::fabs(fTemp55) > 1.1754944e-38f) ? fTemp55 : 0.0f);
			float fTemp56 = fConst46 * (fConst49 * fRec45[1] - fConst46 * fRec45[2]) + fConst50 * fTemp54;
			fRec45[0] = ((std::fabs(fTemp56) > 1.1754944e-38f) ? fTemp56 : 0.0f);
			float fTemp57 = fConst51 * (fConst54 * fRec46[1] - fConst51 * fRec46[2]) + fConst55 * fTemp54;
			fRec46[0] = ((std::fabs(fTemp57) > 1.1754944e-38f) ? fTemp57 : 0.0f);
			float fTemp58 = (std::max<float>(0.0f, -0.1f + fTemp50) - std::max<float>(0.0f, -0.1f - fTemp50)) * (0.6f + 1.8626452e-10f * fTemp5);
			float fTemp59 = fConst58 * fRec48[1] + fConst59 * fTemp58;
			fRec48[0] = ((std::fabs(fTemp59) > 1.1754944e-38f) ? fTemp59 : 0.0f);
			float fTemp60 = fConst56 * fRec47[1] + fConst57 * (fTemp58 - fRec48[0]);
			fRec47[0] = ((std::fabs(fTemp60) > 1.1754944e-38f) ? fTemp60 : 0.0f);
			float fTemp61 = fSlow10 * (fSlow82 * (fConst40 * fRec43[0] + fConst47 * fRec45[0] + fConst52 * fRec46[0]) + fSlow83 * fRec47[0]);
			float fTemp62 = fTemp50 + fTemp61;
			float fTemp63 = fConst19 * (fConst29 * fRec11[1] - fConst19 * fRec11[2]) + fConst30 * fTemp62;
			fRec11[0] = ((std::fabs(fTemp63) > 1.1754944e-38f) ? fTemp63 : 0.0f);
			float fTemp64 = fConst60 * (fConst63 * fRec49[1] - fConst60 * fRec49[2]) + fConst64 * fTemp62;
			fRec49[0] = ((std::fabs(fTemp64) > 1.1754944e-38f) ? fTemp64 : 0.0f);
			float fTemp65 = fConst23 * (fConst67 * fRec50[1] - fConst23 * fRec50[2]) + fConst68 * fTemp62;
			fRec50[0] = ((std::fabs(fTemp65) > 1.1754944e-38f) ? fTemp65 : 0.0f);
			float fTemp66 = fConst69 * (fConst72 * fRec51[1] - fConst69 * fRec51[2]) + fConst73 * fTemp62;
			fRec51[0] = ((std::fabs(fTemp66) > 1.1754944e-38f) ? fTemp66 : 0.0f);
			float fTemp67 = fConst13 * (fConst76 * fRec52[1] - fConst13 * fRec52[2]) + fConst77 * fTemp62;
			fRec52[0] = ((std::fabs(fTemp67) > 1.1754944e-38f) ? fTemp67 : 0.0f);
			float fTemp68 = fConst78 * (fConst81 * fRec53[1] - fConst78 * fRec53[2]) + fConst82 * fTemp62;
			fRec53[0] = ((std::fabs(fTemp68) > 1.1754944e-38f) ? fTemp68 : 0.0f);
			float fTemp69 = fSlow14 * (fConst27 * fRec11[0] + fConst61 * fRec49[0] + fConst65 * fRec50[0] + fConst70 * fRec51[0] + fConst74 * fRec52[0] + fConst79 * fRec53[0]);
			fVec5[0] = fTemp62 + fTemp69 + fTemp13;
			float fTemp70 = fTemp13 + fTemp69 + fTemp61 + 0.9995f * fRec0[1] + fTemp50 - fVec5[1];
			fRec0[0] = ((std::fabs(fTemp70) > 1.1754944e-38f) ? fTemp70 : 0.0f);
			output0[i0] = static_cast<FAUSTFLOAT>(0.407f * fRec0[0]);
			float fTemp71 = ((iTemp0) ? 1.0f : fSlow84 * fRec54[1]);
			fRec54[0] = ((std::fabs(fTemp71) > 1.1754944e-38f) ? fTemp71 : 0.0f);
			output1[i0] = static_cast<FAUSTFLOAT>(fRec54[0]);
			iVec0[1] = iVec0[0];
			fRec2[1] = fRec2[0];
			fRec1[2] = fRec1[1];
			fRec1[1] = fRec1[0];
			fRec3[2] = fRec3[1];
			fRec3[1] = fRec3[0];
			iRec5[1] = iRec5[0];
			fRec6[1] = fRec6[0];
			fRec4[1] = fRec4[0];
			fRec8[1] = fRec8[0];
			fRec7[2] = fRec7[1];
			fRec7[1] = fRec7[0];
			fRec9[2] = fRec9[1];
			fRec9[1] = fRec9[0];
			fRec10[2] = fRec10[1];
			fRec10[1] = fRec10[0];
			IOTA0 = faust_wrap_add(IOTA0, 1);
			fVec1[1] = fVec1[0];
			fRec12[1] = fRec12[0];
			fRec13[1] = fRec13[0];
			fRec14[1] = fRec14[0];
			fRec15[1] = fRec15[0];
			fRec16[1] = fRec16[0];
			fRec17[1] = fRec17[0];
			fRec18[1] = fRec18[0];
			fRec19[1] = fRec19[0];
			fRec23[1] = fRec23[0];
			fRec24[1] = fRec24[0];
			fRec22[1] = fRec22[0];
			fRec21[1] = fRec21[0];
			fVec3[1] = fVec3[0];
			fRec25[1] = fRec25[0];
			fRec26[1] = fRec26[0];
			fRec27[1] = fRec27[0];
			fRec28[1] = fRec28[0];
			fRec29[1] = fRec29[0];
			fRec30[1] = fRec30[0];
			fRec31[1] = fRec31[0];
			fRec32[1] = fRec32[0];
			fVec4[1] = fVec4[0];
			fRec34[1] = fRec34[0];
			fRec35[1] = fRec35[0];
			fRec36[1] = fRec36[0];
			fRec37[1] = fRec37[0];
			fRec38[1] = fRec38[0];
			fRec39[1] = fRec39[0];
			fRec40[1] = fRec40[0];
			fRec41[1] = fRec41[0];
			fRec44[1] = fRec44[0];
			fRec43[2] = fRec43[1];
			fRec43[1] = fRec43[0];
			fRec45[2] = fRec45[1];
			fRec45[1] = fRec45[0];
			fRec46[2] = fRec46[1];
			fRec46[1] = fRec46[0];
			fRec48[1] = fRec48[0];
			fRec47[1] = fRec47[0];
			fRec11[2] = fRec11[1];
			fRec11[1] = fRec11[0];
			fRec49[2] = fRec49[1];
			fRec49[1] = fRec49[0];
			fRec50[2] = fRec50[1];
			fRec50[1] = fRec50[0];
			fRec51[2] = fRec51[1];
			fRec51[1] = fRec51[0];
			fRec52[2] = fRec52[1];
			fRec52[1] = fRec52[0];
			fRec53[2] = fRec53[1];
			fRec53[1] = fRec53[0];
			fVec5[1] = fVec5[0];
			fRec0[1] = fRec0[0];
			fRec54[1] = fRec54[0];
		}
	}

};
}

#endif
