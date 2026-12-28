/* ------------------------------------------------------------
author: "Future Native Audio"
copyright: "Future Native Audio 2026"
license: "Future Native Audio, all rights reserved (own work; no Faust library used)"
name: "Clap and shaker"
Code generated with Faust 2.88.0 (https://faust.grame.fr)
Compilation options: -a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaClapDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1
------------------------------------------------------------ */

#ifndef  __FnaClapDsp_H__
#define  __FnaClapDsp_H__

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
#define FAUSTCLASS FnaClapDsp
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

static float FnaClapDsp_faustpower2_f(float value) {
	return value * value;
}

class FnaClapDsp : public dsp {
	
 private:
	
	int fSampleRate;
	float fConst0;
	float fConst1;
	FAUSTFLOAT fHslider0;
	float fConst2;
	FAUSTFLOAT fHslider1;
	FAUSTFLOAT fHslider2;
	FAUSTFLOAT fHslider3;
	FAUSTFLOAT fHslider4;
	float fConst3;
	FAUSTFLOAT fHslider5;
	int iRec2[2];
	FAUSTFLOAT fHslider6;
	int iVec0[2];
	int iRec4[2];
	float fRec5[2];
	float fConst4;
	FAUSTFLOAT fHslider7;
	float fRec3[2];
	float fRec1[3];
	float fConst5;
	float fRec6[3];
	float fConst6;
	FAUSTFLOAT fHslider8;
	float fRec8[2];
	float fRec7[3];
	float fRec9[3];
	float fConst7;
	float fRec11[2];
	float fRec10[3];
	float fRec12[3];
	float fConst8;
	float fRec14[2];
	float fRec13[3];
	float fRec15[3];
	float fConst9;
	float fRec17[2];
	float fRec16[3];
	float fRec18[3];
	int iRec19[2];
	float fRec20[2];
	float fConst10;
	float fConst11;
	float fRec21[2];
	float fConst12;
	float fConst13;
	FAUSTFLOAT fHslider9;
	float fRec23[2];
	float fRec22[3];
	float fConst14;
	float fConst15;
	float fRec24[3];
	float fConst16;
	float fRec25[3];
	float fRec26[2];
	float fRec27[2];
	float fConst17;
	float fRec28[2];
	float fRec29[2];
	float fConst18;
	float fConst19;
	float fRec31[2];
	float fConst20;
	float fConst21;
	float fRec32[2];
	float fRec30[3];
	float fConst22;
	float fRec33[3];
	float fConst23;
	float fRec34[3];
	float fConst24;
	float fRec35[3];
	float fConst25;
	float fRec36[3];
	float fConst26;
	float fRec37[3];
	float fConst27;
	float fRec38[3];
	float fConst28;
	float fRec39[3];
	float fConst29;
	float fRec40[3];
	float fConst30;
	float fRec41[3];
	float fConst31;
	float fRec42[3];
	float fConst32;
	float fRec43[3];
	float fConst33;
	float fRec44[3];
	float fConst34;
	float fRec45[3];
	float fConst35;
	float fRec46[2];
	float fConst36;
	float fConst37;
	float fRec48[2];
	float fRec47[2];
	float fConst38;
	float fRec49[2];
	float fRec0[2];
	float fRec50[2];
	
 public:
	FnaClapDsp() {
	}
	
	FnaClapDsp(const FnaClapDsp&) = default;
	
	virtual ~FnaClapDsp() = default;
	
	FnaClapDsp& operator=(const FnaClapDsp&) = default;
	
	void metadata(Meta* m) { 
		m->declare("author", "Future Native Audio");
		m->declare("compile_options", "-a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaClapDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1");
		m->declare("copyright", "Future Native Audio 2026");
		m->declare("description", "hand percussion from noise: a hand clap built of several short bursts through the hand's cavity, a shaker made of a cloud of grains under a swell, and a tambourine of detuned jingles, blended by TYPE.");
		m->declare("filename", "fna-clap.dsp");
		m->declare("fna_note_step", "0.25");
		m->declare("fna_pool_sustains", "0");
		m->declare("license", "Future Native Audio, all rights reserved (own work; no Faust library used)");
		m->declare("name", "Clap and shaker");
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
		fConst1 = 6.2831855f / fConst0;
		fConst2 = 0.45f * fConst0;
		fConst3 = std::exp(-(1726.9387f / fConst0));
		fConst4 = 6.907755f / fConst0;
		fConst5 = std::exp(-(3453.8774f / fConst0));
		fConst6 = 0.011f * fConst0;
		fConst7 = 0.021f * fConst0;
		fConst8 = 0.034f * fConst0;
		fConst9 = 0.047f * fConst0;
		fConst10 = std::exp(-(6.2831855f * (std::min<float>(3e+03f, fConst2) / fConst0)));
		fConst11 = 4.656613e-10f * (1.0f - fConst10);
		fConst12 = std::exp(-(1151.2925f / fConst0));
		fConst13 = 43.17347f / fConst0;
		fConst14 = std::exp(-(5756.4624f / fConst0));
		fConst15 = 2.0f / fConst0;
		fConst16 = std::exp(-(8634.693f / fConst0));
		fConst17 = 8.634694f / fConst0;
		fConst18 = 20.316927f / fConst0;
		fConst19 = std::exp(-(2302.585f / fConst0));
		fConst20 = std::exp(-(6.2831855f * (std::min<float>(1.2e+03f, fConst2) / fConst0)));
		fConst21 = 4.656613e-10f * (1.0f - fConst20);
		fConst22 = 18.469933f / fConst0;
		fConst23 = 23.02585f / fConst0;
		fConst24 = 20.93259f / fConst0;
		fConst25 = 26.568289f / fConst0;
		fConst26 = 24.15299f / fConst0;
		fConst27 = 31.398886f / fConst0;
		fConst28 = 28.544441f / fConst0;
		fConst29 = 38.376415f / fConst0;
		fConst30 = 34.887653f / fConst0;
		fConst31 = 46.0517f / fConst0;
		fConst32 = 41.86518f / fConst0;
		fConst33 = 57.564625f / fConst0;
		fConst34 = 52.33148f / fConst0;
		fConst35 = 115.12925f / fConst0;
		fConst36 = 3e+02f / fConst0;
		fConst37 = std::exp(-(345.38776f / fConst0));
		fConst38 = std::exp(-(138.1551f / fConst0));
	}
	
	virtual void instanceResetUserInterface() {
		fHslider0 = static_cast<FAUSTFLOAT>(1.1e+02f);
		fHslider1 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider2 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider3 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider4 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider5 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider6 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider7 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider8 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider9 = static_cast<FAUSTFLOAT>(64.0f);
	}
	
	virtual void instanceClear() {
		for (int l0 = 0; l0 < 2; l0 = faust_wrap_add(l0, 1)) {
			iRec2[l0] = 0;
		}
		for (int l1 = 0; l1 < 2; l1 = faust_wrap_add(l1, 1)) {
			iVec0[l1] = 0;
		}
		for (int l2 = 0; l2 < 2; l2 = faust_wrap_add(l2, 1)) {
			iRec4[l2] = 0;
		}
		for (int l3 = 0; l3 < 2; l3 = faust_wrap_add(l3, 1)) {
			fRec5[l3] = 0.0f;
		}
		for (int l4 = 0; l4 < 2; l4 = faust_wrap_add(l4, 1)) {
			fRec3[l4] = 0.0f;
		}
		for (int l5 = 0; l5 < 3; l5 = faust_wrap_add(l5, 1)) {
			fRec1[l5] = 0.0f;
		}
		for (int l6 = 0; l6 < 3; l6 = faust_wrap_add(l6, 1)) {
			fRec6[l6] = 0.0f;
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
		for (int l10 = 0; l10 < 2; l10 = faust_wrap_add(l10, 1)) {
			fRec11[l10] = 0.0f;
		}
		for (int l11 = 0; l11 < 3; l11 = faust_wrap_add(l11, 1)) {
			fRec10[l11] = 0.0f;
		}
		for (int l12 = 0; l12 < 3; l12 = faust_wrap_add(l12, 1)) {
			fRec12[l12] = 0.0f;
		}
		for (int l13 = 0; l13 < 2; l13 = faust_wrap_add(l13, 1)) {
			fRec14[l13] = 0.0f;
		}
		for (int l14 = 0; l14 < 3; l14 = faust_wrap_add(l14, 1)) {
			fRec13[l14] = 0.0f;
		}
		for (int l15 = 0; l15 < 3; l15 = faust_wrap_add(l15, 1)) {
			fRec15[l15] = 0.0f;
		}
		for (int l16 = 0; l16 < 2; l16 = faust_wrap_add(l16, 1)) {
			fRec17[l16] = 0.0f;
		}
		for (int l17 = 0; l17 < 3; l17 = faust_wrap_add(l17, 1)) {
			fRec16[l17] = 0.0f;
		}
		for (int l18 = 0; l18 < 3; l18 = faust_wrap_add(l18, 1)) {
			fRec18[l18] = 0.0f;
		}
		for (int l19 = 0; l19 < 2; l19 = faust_wrap_add(l19, 1)) {
			iRec19[l19] = 0;
		}
		for (int l20 = 0; l20 < 2; l20 = faust_wrap_add(l20, 1)) {
			fRec20[l20] = 0.0f;
		}
		for (int l21 = 0; l21 < 2; l21 = faust_wrap_add(l21, 1)) {
			fRec21[l21] = 0.0f;
		}
		for (int l22 = 0; l22 < 2; l22 = faust_wrap_add(l22, 1)) {
			fRec23[l22] = 0.0f;
		}
		for (int l23 = 0; l23 < 3; l23 = faust_wrap_add(l23, 1)) {
			fRec22[l23] = 0.0f;
		}
		for (int l24 = 0; l24 < 3; l24 = faust_wrap_add(l24, 1)) {
			fRec24[l24] = 0.0f;
		}
		for (int l25 = 0; l25 < 3; l25 = faust_wrap_add(l25, 1)) {
			fRec25[l25] = 0.0f;
		}
		for (int l26 = 0; l26 < 2; l26 = faust_wrap_add(l26, 1)) {
			fRec26[l26] = 0.0f;
		}
		for (int l27 = 0; l27 < 2; l27 = faust_wrap_add(l27, 1)) {
			fRec27[l27] = 0.0f;
		}
		for (int l28 = 0; l28 < 2; l28 = faust_wrap_add(l28, 1)) {
			fRec28[l28] = 0.0f;
		}
		for (int l29 = 0; l29 < 2; l29 = faust_wrap_add(l29, 1)) {
			fRec29[l29] = 0.0f;
		}
		for (int l30 = 0; l30 < 2; l30 = faust_wrap_add(l30, 1)) {
			fRec31[l30] = 0.0f;
		}
		for (int l31 = 0; l31 < 2; l31 = faust_wrap_add(l31, 1)) {
			fRec32[l31] = 0.0f;
		}
		for (int l32 = 0; l32 < 3; l32 = faust_wrap_add(l32, 1)) {
			fRec30[l32] = 0.0f;
		}
		for (int l33 = 0; l33 < 3; l33 = faust_wrap_add(l33, 1)) {
			fRec33[l33] = 0.0f;
		}
		for (int l34 = 0; l34 < 3; l34 = faust_wrap_add(l34, 1)) {
			fRec34[l34] = 0.0f;
		}
		for (int l35 = 0; l35 < 3; l35 = faust_wrap_add(l35, 1)) {
			fRec35[l35] = 0.0f;
		}
		for (int l36 = 0; l36 < 3; l36 = faust_wrap_add(l36, 1)) {
			fRec36[l36] = 0.0f;
		}
		for (int l37 = 0; l37 < 3; l37 = faust_wrap_add(l37, 1)) {
			fRec37[l37] = 0.0f;
		}
		for (int l38 = 0; l38 < 3; l38 = faust_wrap_add(l38, 1)) {
			fRec38[l38] = 0.0f;
		}
		for (int l39 = 0; l39 < 3; l39 = faust_wrap_add(l39, 1)) {
			fRec39[l39] = 0.0f;
		}
		for (int l40 = 0; l40 < 3; l40 = faust_wrap_add(l40, 1)) {
			fRec40[l40] = 0.0f;
		}
		for (int l41 = 0; l41 < 3; l41 = faust_wrap_add(l41, 1)) {
			fRec41[l41] = 0.0f;
		}
		for (int l42 = 0; l42 < 3; l42 = faust_wrap_add(l42, 1)) {
			fRec42[l42] = 0.0f;
		}
		for (int l43 = 0; l43 < 3; l43 = faust_wrap_add(l43, 1)) {
			fRec43[l43] = 0.0f;
		}
		for (int l44 = 0; l44 < 3; l44 = faust_wrap_add(l44, 1)) {
			fRec44[l44] = 0.0f;
		}
		for (int l45 = 0; l45 < 3; l45 = faust_wrap_add(l45, 1)) {
			fRec45[l45] = 0.0f;
		}
		for (int l46 = 0; l46 < 2; l46 = faust_wrap_add(l46, 1)) {
			fRec46[l46] = 0.0f;
		}
		for (int l47 = 0; l47 < 2; l47 = faust_wrap_add(l47, 1)) {
			fRec48[l47] = 0.0f;
		}
		for (int l48 = 0; l48 < 2; l48 = faust_wrap_add(l48, 1)) {
			fRec47[l48] = 0.0f;
		}
		for (int l49 = 0; l49 < 2; l49 = faust_wrap_add(l49, 1)) {
			fRec49[l49] = 0.0f;
		}
		for (int l50 = 0; l50 < 2; l50 = faust_wrap_add(l50, 1)) {
			fRec0[l50] = 0.0f;
		}
		for (int l51 = 0; l51 < 2; l51 = faust_wrap_add(l51, 1)) {
			fRec50[l51] = 0.0f;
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
	
	virtual FnaClapDsp* clone() {
		return new FnaClapDsp(*this);
	}
	
	virtual int getSampleRate() {
		return fSampleRate;
	}
	
	virtual void buildUserInterface(UI* ui_interface) {
		ui_interface->openVerticalBox("Clap and shaker");
		ui_interface->declare(&fHslider9, "group", "Amp");
		ui_interface->addHorizontalSlider("dec", &fHslider9, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("dens", &fHslider4, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider2, "group", "Amp");
		ui_interface->addHorizontalSlider("lvl", &fHslider2, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("ptch", &fHslider5, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("snap", &fHslider7, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("sprd", &fHslider8, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("tone", &fHslider0, FAUSTFLOAT(1.1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("trig", &fHslider6, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("type", &fHslider3, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("vel", &fHslider1, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->closeBox();
	}
	
	virtual void compute(int count, FAUSTFLOAT** RESTRICT inputs, FAUSTFLOAT** RESTRICT outputs) {
		FAUSTFLOAT* output0 = outputs[0];
		FAUSTFLOAT* output1 = outputs[1];
		float fSlow0 = std::exp(-(fConst1 * std::min<float>(2e+02f * std::pow(2.0f, 0.051968504f * static_cast<float>(fHslider0)), fConst2)));
		float fSlow1 = 0.0018858268f * static_cast<float>(fHslider1) * (1.0f - fSlow0) * std::pow(0.007874016f * static_cast<float>(fHslider2), 1.5f);
		float fSlow2 = 0.015748031f * static_cast<float>(fHslider3);
		float fSlow3 = std::sqrt(std::max<float>(1.0f - fSlow2, 0.0f));
		float fSlow4 = 0.5f * fSlow3;
		float fSlow5 = static_cast<float>(fHslider4);
		float fSlow6 = 0.031496063f * fSlow5;
		float fSlow7 = std::max<float>(0.0f, std::min<float>(1.0f, fSlow6 + 1.0f));
		float fSlow8 = std::pow(2.0f, 0.020833334f * (static_cast<float>(fHslider5) + -64.0f));
		float fSlow9 = fConst1 * std::min<float>(1.3e+03f * fSlow8, fConst2);
		float fSlow10 = 2.0f * std::cos(fSlow9);
		float fSlow11 = 4.656613e-10f * std::sin(fSlow9);
		int iSlow12 = static_cast<float>(fHslider6) > 0.0f;
		float fSlow13 = static_cast<float>(fHslider7);
		float fSlow14 = std::exp(-(fConst4 / (0.016f - 7.086614e-05f * fSlow13)));
		float fSlow15 = fConst1 * std::min<float>(2.7e+03f * fSlow8, fConst2);
		float fSlow16 = 2.0f * std::cos(fSlow15);
		float fSlow17 = std::sin(fSlow15);
		float fSlow18 = 0.9f * std::max<float>(0.0f, std::min<float>(1.0f, fSlow6));
		float fSlow19 = fConst1 * std::min<float>(1196.0f * fSlow8, fConst2);
		float fSlow20 = 2.0f * std::cos(fSlow19);
		float fSlow21 = 4.656613e-10f * std::sin(fSlow19);
		float fSlow22 = static_cast<float>(fHslider8);
		float fSlow23 = 0.01023622f * fSlow22 + 0.35f;
		float fSlow24 = std::floor(fConst6 * fSlow23 + 0.5f);
		float fSlow25 = fConst1 * std::min<float>(2484.0f * fSlow8, fConst2);
		float fSlow26 = 2.0f * std::cos(fSlow25);
		float fSlow27 = std::sin(fSlow25);
		float fSlow28 = 0.85f * std::max<float>(0.0f, std::min<float>(1.0f, fSlow6 + -1.0f));
		float fSlow29 = fConst1 * std::min<float>(1404.0f * fSlow8, fConst2);
		float fSlow30 = 2.0f * std::cos(fSlow29);
		float fSlow31 = 4.656613e-10f * std::sin(fSlow29);
		float fSlow32 = std::floor(fConst7 * fSlow23 + 0.5f);
		float fSlow33 = fConst1 * std::min<float>(2916.0f * fSlow8, fConst2);
		float fSlow34 = 2.0f * std::cos(fSlow33);
		float fSlow35 = std::sin(fSlow33);
		float fSlow36 = 0.8f * std::max<float>(0.0f, std::min<float>(1.0f, fSlow6 + -2.0f));
		float fSlow37 = fConst1 * std::min<float>(1248.0f * fSlow8, fConst2);
		float fSlow38 = 2.0f * std::cos(fSlow37);
		float fSlow39 = 4.656613e-10f * std::sin(fSlow37);
		float fSlow40 = std::floor(fConst8 * fSlow23 + 0.5f);
		float fSlow41 = fConst1 * std::min<float>(2592.0f * fSlow8, fConst2);
		float fSlow42 = 2.0f * std::cos(fSlow41);
		float fSlow43 = std::sin(fSlow41);
		float fSlow44 = 0.75f * std::max<float>(0.0f, std::min<float>(1.0f, fSlow6 + -3.0f));
		float fSlow45 = fConst1 * std::min<float>(1352.0f * fSlow8, fConst2);
		float fSlow46 = 2.0f * std::cos(fSlow45);
		float fSlow47 = 4.656613e-10f * std::sin(fSlow45);
		float fSlow48 = std::floor(fConst9 * fSlow23 + 0.5f);
		float fSlow49 = fConst1 * std::min<float>(2808.0f * fSlow8, fConst2);
		float fSlow50 = 2.0f * std::cos(fSlow49);
		float fSlow51 = std::sin(fSlow49);
		float fSlow52 = 0.0007874016f * fSlow13;
		float fSlow53 = fConst1 * std::min<float>(9.5e+02f * fSlow8, fConst2);
		float fSlow54 = 2.0f * std::cos(fSlow53);
		float fSlow55 = 4.656613e-10f * std::sin(fSlow53);
		float fSlow56 = std::pow(2.0f, 0.03125f * (static_cast<float>(fHslider9) + -64.0f));
		float fSlow57 = std::exp(-(fConst13 / fSlow56));
		float fSlow58 = fSlow2 + -1.0f;
		float fSlow59 = std::sqrt(std::max<float>(1.0f - std::fabs(fSlow58), 0.0f));
		float fSlow60 = fConst1 * std::min<float>(5.2e+03f * fSlow8 * (0.003937008f * fSlow13 + 1.0f), fConst2);
		float fSlow61 = 2.0f * std::cos(fSlow60);
		float fSlow62 = std::sin(fSlow60);
		float fSlow63 = 1.0f - fConst15 * (0.5580011f * FnaClapDsp_faustpower2_f(fSlow5) + 1.5e+03f);
		float fSlow64 = fConst1 * std::min<float>(8.2e+03f * fSlow8, fConst2);
		float fSlow65 = 2.0f * std::cos(fSlow64);
		float fSlow66 = std::sin(fSlow64);
		float fSlow67 = 0.00023622047f * fSlow22 + 0.012f;
		float fSlow68 = fSlow56 * (0.0011023622f * fSlow22 + 0.05f);
		float fSlow69 = fSlow68 / fSlow67;
		float fSlow70 = std::log(fSlow69);
		float fSlow71 = fSlow68 - fSlow67;
		float fSlow72 = 1.0f / (std::exp(-(fSlow67 * fSlow70 / fSlow71)) - std::exp(-(fSlow68 * fSlow70 / fSlow71)));
		float fSlow73 = std::exp(-(fConst4 / fSlow68));
		float fSlow74 = std::exp(-(fConst4 / fSlow67));
		float fSlow75 = std::log(0.8f * fSlow69);
		float fSlow76 = 0.11581187f * fSlow68 - 0.14476483f * fSlow67;
		float fSlow77 = 0.55f / (std::exp(-(0.14476483f * (fSlow67 * fSlow75 / fSlow76))) - std::exp(-(0.11581187f * (fSlow68 * fSlow75 / fSlow76))));
		float fSlow78 = std::floor(fConst0 * (0.0007874016f * fSlow22 + 0.07f) + 0.5f);
		float fSlow79 = std::exp(-(fConst17 / fSlow68));
		float fSlow80 = std::sqrt(std::max<float>(fSlow58, 0.0f));
		float fSlow81 = 0.05511811f * fSlow5;
		float fSlow82 = std::max<float>(0.0f, std::min<float>(1.0f, fSlow81 + 0.5f));
		float fSlow83 = std::exp(-(fConst18 / fSlow56));
		float fSlow84 = 9.448819e-05f * fSlow22;
		float fSlow85 = fSlow8 * (0.999f - fSlow84);
		float fSlow86 = fConst1 * std::min<float>(4.3e+03f * fSlow85, fConst2);
		float fSlow87 = 2.0f * std::cos(fSlow86);
		float fSlow88 = 0.009448819f * fSlow13 + 0.5f;
		float fSlow89 = fSlow88 * std::sin(fSlow86);
		float fSlow90 = std::exp(-(fConst22 / fSlow56));
		float fSlow91 = fSlow8 * (fSlow84 + 1.001f);
		float fSlow92 = fConst1 * std::min<float>(4.3e+03f * fSlow91, fConst2);
		float fSlow93 = 2.0f * std::cos(fSlow92);
		float fSlow94 = fSlow88 * std::sin(fSlow92);
		float fSlow95 = 0.9f * std::max<float>(0.0f, std::min<float>(1.0f, fSlow81 + -0.5f));
		float fSlow96 = std::exp(-(fConst23 / fSlow56));
		float fSlow97 = fConst1 * std::min<float>(5.2e+03f * fSlow85, fConst2);
		float fSlow98 = 2.0f * std::cos(fSlow97);
		float fSlow99 = fSlow88 * std::sin(fSlow97);
		float fSlow100 = std::exp(-(fConst24 / fSlow56));
		float fSlow101 = fConst1 * std::min<float>(5.2e+03f * fSlow91, fConst2);
		float fSlow102 = 2.0f * std::cos(fSlow101);
		float fSlow103 = fSlow88 * std::sin(fSlow101);
		float fSlow104 = 0.8f * std::max<float>(0.0f, std::min<float>(1.0f, fSlow81 + -1.5f));
		float fSlow105 = std::exp(-(fConst25 / fSlow56));
		float fSlow106 = fConst1 * std::min<float>(6.1e+03f * fSlow85, fConst2);
		float fSlow107 = 2.0f * std::cos(fSlow106);
		float fSlow108 = fSlow88 * std::sin(fSlow106);
		float fSlow109 = std::exp(-(fConst26 / fSlow56));
		float fSlow110 = fConst1 * std::min<float>(6.1e+03f * fSlow91, fConst2);
		float fSlow111 = 2.0f * std::cos(fSlow110);
		float fSlow112 = fSlow88 * std::sin(fSlow110);
		float fSlow113 = 0.7f * std::max<float>(0.0f, std::min<float>(1.0f, fSlow81 + -2.5f));
		float fSlow114 = std::exp(-(fConst27 / fSlow56));
		float fSlow115 = fConst1 * std::min<float>(7.35e+03f * fSlow85, fConst2);
		float fSlow116 = 2.0f * std::cos(fSlow115);
		float fSlow117 = fSlow88 * std::sin(fSlow115);
		float fSlow118 = std::exp(-(fConst28 / fSlow56));
		float fSlow119 = fConst1 * std::min<float>(7.35e+03f * fSlow91, fConst2);
		float fSlow120 = 2.0f * std::cos(fSlow119);
		float fSlow121 = fSlow88 * std::sin(fSlow119);
		float fSlow122 = 0.6f * std::max<float>(0.0f, std::min<float>(1.0f, fSlow81 + -3.5f));
		float fSlow123 = std::exp(-(fConst29 / fSlow56));
		float fSlow124 = fConst1 * std::min<float>(8.8e+03f * fSlow85, fConst2);
		float fSlow125 = 2.0f * std::cos(fSlow124);
		float fSlow126 = fSlow88 * std::sin(fSlow124);
		float fSlow127 = std::exp(-(fConst30 / fSlow56));
		float fSlow128 = fConst1 * std::min<float>(8.8e+03f * fSlow91, fConst2);
		float fSlow129 = 2.0f * std::cos(fSlow128);
		float fSlow130 = fSlow88 * std::sin(fSlow128);
		float fSlow131 = 0.5f * std::max<float>(0.0f, std::min<float>(1.0f, fSlow81 + -4.5f));
		float fSlow132 = std::exp(-(fConst31 / fSlow56));
		float fSlow133 = fConst1 * std::min<float>(1.04e+04f * fSlow85, fConst2);
		float fSlow134 = 2.0f * std::cos(fSlow133);
		float fSlow135 = fSlow88 * std::sin(fSlow133);
		float fSlow136 = std::exp(-(fConst32 / fSlow56));
		float fSlow137 = fConst1 * std::min<float>(1.04e+04f * fSlow91, fConst2);
		float fSlow138 = 2.0f * std::cos(fSlow137);
		float fSlow139 = fSlow88 * std::sin(fSlow137);
		float fSlow140 = 0.4f * std::max<float>(0.0f, std::min<float>(1.0f, fSlow81 + -5.5f));
		float fSlow141 = std::exp(-(fConst33 / fSlow56));
		float fSlow142 = fConst1 * std::min<float>(1.23e+04f * fSlow85, fConst2);
		float fSlow143 = 2.0f * std::cos(fSlow142);
		float fSlow144 = fSlow88 * std::sin(fSlow142);
		float fSlow145 = std::exp(-(fConst34 / fSlow56));
		float fSlow146 = fConst1 * std::min<float>(1.23e+04f * fSlow91, fConst2);
		float fSlow147 = 2.0f * std::cos(fSlow146);
		float fSlow148 = fSlow88 * std::sin(fSlow146);
		float fSlow149 = std::exp(-(fConst35 / fSlow56));
		float fSlow150 = fConst36 * fSlow8;
		float fSlow151 = std::exp(-(fConst4 / (1.1f * (std::max<float>(0.16f * fSlow56 * fSlow3 + 0.05f, std::max<float>(1.6f * fSlow68 * fSlow59, 0.4f * fSlow56 * fSlow80)) + 0.05f) + 0.1f)));
		for (int i0 = 0; i0 < count; i0 = faust_wrap_add(i0, 1)) {
			iRec2[0] = faust_wrap_add(12345, faust_wrap_mul(1103515245, iRec2[1]));
			float fTemp0 = static_cast<float>(iRec2[0]);
			iVec0[0] = iSlow12;
			int iTemp1 = (faust_wrap_sub(iSlow12, iVec0[1])) > 0;
			iRec4[0] = std::max<int>(iRec4[1], iTemp1);
			float fTemp2 = ((iTemp1) ? 0.0f : std::min<float>(1.0f + fRec5[1], 1e+07f));
			fRec5[0] = ((std::fabs(fTemp2) > 1.1754944e-38f) ? fTemp2 : 0.0f);
			float fTemp3 = ((static_cast<float>(faust_wrap_mul(iRec4[0], fRec5[0] == 0.0f)) > 0.5f) ? 1.0f : fSlow14 * fRec3[1]);
			fRec3[0] = ((std::fabs(fTemp3) > 1.1754944e-38f) ? fTemp3 : 0.0f);
			float fTemp4 = fConst3 * (fSlow10 * fRec1[1] - fConst3 * fRec1[2]) + fSlow11 * fTemp0 * fRec3[0];
			fRec1[0] = ((std::fabs(fTemp4) > 1.1754944e-38f) ? fTemp4 : 0.0f);
			float fTemp5 = fConst5 * (fSlow16 * fRec6[1] - fConst5 * fRec6[2]) + fSlow17 * fRec1[0];
			fRec6[0] = ((std::fabs(fTemp5) > 1.1754944e-38f) ? fTemp5 : 0.0f);
			float fTemp6 = ((static_cast<float>(faust_wrap_mul(iRec4[0], fRec5[0] == fSlow24)) > 0.5f) ? 1.0f : fSlow14 * fRec8[1]);
			fRec8[0] = ((std::fabs(fTemp6) > 1.1754944e-38f) ? fTemp6 : 0.0f);
			float fTemp7 = fConst3 * (fSlow20 * fRec7[1] - fConst3 * fRec7[2]) + fSlow21 * fTemp0 * fRec8[0];
			fRec7[0] = ((std::fabs(fTemp7) > 1.1754944e-38f) ? fTemp7 : 0.0f);
			float fTemp8 = fConst5 * (fSlow26 * fRec9[1] - fConst5 * fRec9[2]) + fSlow27 * fRec7[0];
			fRec9[0] = ((std::fabs(fTemp8) > 1.1754944e-38f) ? fTemp8 : 0.0f);
			float fTemp9 = ((static_cast<float>(faust_wrap_mul(iRec4[0], fRec5[0] == fSlow32)) > 0.5f) ? 1.0f : fSlow14 * fRec11[1]);
			fRec11[0] = ((std::fabs(fTemp9) > 1.1754944e-38f) ? fTemp9 : 0.0f);
			float fTemp10 = fConst3 * (fSlow30 * fRec10[1] - fConst3 * fRec10[2]) + fSlow31 * fTemp0 * fRec11[0];
			fRec10[0] = ((std::fabs(fTemp10) > 1.1754944e-38f) ? fTemp10 : 0.0f);
			float fTemp11 = fConst5 * (fSlow34 * fRec12[1] - fConst5 * fRec12[2]) + fSlow35 * fRec10[0];
			fRec12[0] = ((std::fabs(fTemp11) > 1.1754944e-38f) ? fTemp11 : 0.0f);
			float fTemp12 = ((static_cast<float>(faust_wrap_mul(iRec4[0], fRec5[0] == fSlow40)) > 0.5f) ? 1.0f : fSlow14 * fRec14[1]);
			fRec14[0] = ((std::fabs(fTemp12) > 1.1754944e-38f) ? fTemp12 : 0.0f);
			float fTemp13 = fConst3 * (fSlow38 * fRec13[1] - fConst3 * fRec13[2]) + fSlow39 * fTemp0 * fRec14[0];
			fRec13[0] = ((std::fabs(fTemp13) > 1.1754944e-38f) ? fTemp13 : 0.0f);
			float fTemp14 = fConst5 * (fSlow42 * fRec15[1] - fConst5 * fRec15[2]) + fSlow43 * fRec13[0];
			fRec15[0] = ((std::fabs(fTemp14) > 1.1754944e-38f) ? fTemp14 : 0.0f);
			float fTemp15 = ((static_cast<float>(faust_wrap_mul(iRec4[0], fRec5[0] == fSlow48)) > 0.5f) ? 1.0f : fSlow14 * fRec17[1]);
			fRec17[0] = ((std::fabs(fTemp15) > 1.1754944e-38f) ? fTemp15 : 0.0f);
			float fTemp16 = fConst3 * (fSlow46 * fRec16[1] - fConst3 * fRec16[2]) + fSlow47 * fTemp0 * fRec17[0];
			fRec16[0] = ((std::fabs(fTemp16) > 1.1754944e-38f) ? fTemp16 : 0.0f);
			float fTemp17 = fConst5 * (fSlow50 * fRec18[1] - fConst5 * fRec18[2]) + fSlow51 * fRec16[0];
			fRec18[0] = ((std::fabs(fTemp17) > 1.1754944e-38f) ? fTemp17 : 0.0f);
			iRec19[0] = faust_wrap_add(1013904223, faust_wrap_mul(1664525, iRec19[1]));
			float fTemp18 = static_cast<float>(iRec19[0]);
			float fTemp19 = ((iTemp1) ? 1.0f : fConst5 * fRec20[1]);
			fRec20[0] = ((std::fabs(fTemp19) > 1.1754944e-38f) ? fTemp19 : 0.0f);
			float fTemp20 = fTemp18 * fRec20[0];
			float fTemp21 = fConst10 * fRec21[1] + fConst11 * fTemp20;
			fRec21[0] = ((std::fabs(fTemp21) > 1.1754944e-38f) ? fTemp21 : 0.0f);
			float fTemp22 = ((iTemp1) ? 1.0f : fSlow57 * fRec23[1]);
			fRec23[0] = ((std::fabs(fTemp22) > 1.1754944e-38f) ? fTemp22 : 0.0f);
			float fTemp23 = fConst12 * (fSlow54 * fRec22[1] - fConst12 * fRec22[2]) + fSlow55 * fTemp18 * fRec23[0];
			fRec22[0] = ((std::fabs(fTemp23) > 1.1754944e-38f) ? fTemp23 : 0.0f);
			float fTemp24 = fConst14 * (fSlow61 * fRec24[1] - fConst14 * fRec24[2]) + fSlow62 * static_cast<float>((4.656613e-10f * fTemp18) > fSlow63) * std::fabs(4.656613e-10f * fTemp0);
			fRec24[0] = ((std::fabs(fTemp24) > 1.1754944e-38f) ? fTemp24 : 0.0f);
			float fTemp25 = fConst16 * (fSlow65 * fRec25[1] - fConst16 * fRec25[2]) + fSlow66 * fRec24[0];
			fRec25[0] = ((std::fabs(fTemp25) > 1.1754944e-38f) ? fTemp25 : 0.0f);
			float fTemp26 = fRec24[0] + 0.6f * fRec25[0];
			int iTemp27 = static_cast<float>(iTemp1) > 0.5f;
			float fTemp28 = ((iTemp27) ? 1.0f : fSlow73 * fRec26[1]);
			fRec26[0] = ((std::fabs(fTemp28) > 1.1754944e-38f) ? fTemp28 : 0.0f);
			float fTemp29 = ((iTemp27) ? 1.0f : fSlow74 * fRec27[1]);
			fRec27[0] = ((std::fabs(fTemp29) > 1.1754944e-38f) ? fTemp29 : 0.0f);
			int iTemp30 = static_cast<float>(faust_wrap_mul(iRec4[0], fRec5[0] == fSlow78)) > 0.5f;
			float fTemp31 = ((iTemp30) ? 1.0f : fSlow79 * fRec28[1]);
			fRec28[0] = ((std::fabs(fTemp31) > 1.1754944e-38f) ? fTemp31 : 0.0f);
			float fTemp32 = ((iTemp30) ? 1.0f : fSlow74 * fRec29[1]);
			fRec29[0] = ((std::fabs(fTemp32) > 1.1754944e-38f) ? fTemp32 : 0.0f);
			float fTemp33 = ((iTemp1) ? 1.0f : fConst19 * fRec31[1]);
			fRec31[0] = ((std::fabs(fTemp33) > 1.1754944e-38f) ? fTemp33 : 0.0f);
			float fTemp34 = fTemp0 * fRec31[0];
			float fTemp35 = fConst20 * fRec32[1] + fConst21 * fTemp34;
			fRec32[0] = ((std::fabs(fTemp35) > 1.1754944e-38f) ? fTemp35 : 0.0f);
			float fTemp36 = 4.656613e-10f * fTemp34 - fRec32[0];
			float fTemp37 = fSlow83 * (fSlow87 * fRec30[1] - fSlow83 * fRec30[2]) + fSlow89 * fTemp36;
			fRec30[0] = ((std::fabs(fTemp37) > 1.1754944e-38f) ? fTemp37 : 0.0f);
			float fTemp38 = fSlow90 * (fSlow93 * fRec33[1] - fSlow90 * fRec33[2]) + fSlow94 * fTemp36;
			fRec33[0] = ((std::fabs(fTemp38) > 1.1754944e-38f) ? fTemp38 : 0.0f);
			float fTemp39 = fSlow96 * (fSlow98 * fRec34[1] - fSlow96 * fRec34[2]) + fSlow99 * fTemp36;
			fRec34[0] = ((std::fabs(fTemp39) > 1.1754944e-38f) ? fTemp39 : 0.0f);
			float fTemp40 = fSlow100 * (fSlow102 * fRec35[1] - fSlow100 * fRec35[2]) + fSlow103 * fTemp36;
			fRec35[0] = ((std::fabs(fTemp40) > 1.1754944e-38f) ? fTemp40 : 0.0f);
			float fTemp41 = fSlow105 * (fSlow107 * fRec36[1] - fSlow105 * fRec36[2]) + fSlow108 * fTemp36;
			fRec36[0] = ((std::fabs(fTemp41) > 1.1754944e-38f) ? fTemp41 : 0.0f);
			float fTemp42 = fSlow109 * (fSlow111 * fRec37[1] - fSlow109 * fRec37[2]) + fSlow112 * fTemp36;
			fRec37[0] = ((std::fabs(fTemp42) > 1.1754944e-38f) ? fTemp42 : 0.0f);
			float fTemp43 = fSlow114 * (fSlow116 * fRec38[1] - fSlow114 * fRec38[2]) + fSlow117 * fTemp36;
			fRec38[0] = ((std::fabs(fTemp43) > 1.1754944e-38f) ? fTemp43 : 0.0f);
			float fTemp44 = fSlow118 * (fSlow120 * fRec39[1] - fSlow118 * fRec39[2]) + fSlow121 * fTemp36;
			fRec39[0] = ((std::fabs(fTemp44) > 1.1754944e-38f) ? fTemp44 : 0.0f);
			float fTemp45 = fSlow123 * (fSlow125 * fRec40[1] - fSlow123 * fRec40[2]) + fSlow126 * fTemp36;
			fRec40[0] = ((std::fabs(fTemp45) > 1.1754944e-38f) ? fTemp45 : 0.0f);
			float fTemp46 = fSlow127 * (fSlow129 * fRec41[1] - fSlow127 * fRec41[2]) + fSlow130 * fTemp36;
			fRec41[0] = ((std::fabs(fTemp46) > 1.1754944e-38f) ? fTemp46 : 0.0f);
			float fTemp47 = fSlow132 * (fSlow134 * fRec42[1] - fSlow132 * fRec42[2]) + fSlow135 * fTemp36;
			fRec42[0] = ((std::fabs(fTemp47) > 1.1754944e-38f) ? fTemp47 : 0.0f);
			float fTemp48 = fSlow136 * (fSlow138 * fRec43[1] - fSlow136 * fRec43[2]) + fSlow139 * fTemp36;
			fRec43[0] = ((std::fabs(fTemp48) > 1.1754944e-38f) ? fTemp48 : 0.0f);
			float fTemp49 = fSlow141 * (fSlow143 * fRec44[1] - fSlow141 * fRec44[2]) + fSlow144 * fTemp36;
			fRec44[0] = ((std::fabs(fTemp49) > 1.1754944e-38f) ? fTemp49 : 0.0f);
			float fTemp50 = fSlow145 * (fSlow147 * fRec45[1] - fSlow145 * fRec45[2]) + fSlow148 * fTemp36;
			fRec45[0] = ((std::fabs(fTemp50) > 1.1754944e-38f) ? fTemp50 : 0.0f);
			float fTemp51 = ((iTemp1) ? 1.0f : fSlow149 * fRec46[1]);
			fRec46[0] = ((std::fabs(fTemp51) > 1.1754944e-38f) ? fTemp51 : 0.0f);
			float fTemp52 = ((iTemp1) ? 1.0f : fConst37 * fRec48[1]);
			fRec48[0] = ((std::fabs(fTemp52) > 1.1754944e-38f) ? fTemp52 : 0.0f);
			float fTemp53 = fRec47[1] + fSlow150 * (1.0f + 0.1f * fRec48[0]);
			float fTemp54 = ((iTemp1) ? 0.05f : fTemp53 - std::floor(fTemp53));
			fRec47[0] = ((std::fabs(fTemp54) > 1.1754944e-38f) ? fTemp54 : 0.0f);
			float fTemp55 = ((iTemp1) ? 1.0f : fConst38 * fRec49[1]);
			fRec49[0] = ((std::fabs(fTemp55) > 1.1754944e-38f) ? fTemp55 : 0.0f);
			float fTemp56 = fSlow0 * fRec0[1] + fSlow1 * (fSlow4 * (fSlow7 * (fRec1[0] + 0.7f * fRec6[0]) + fSlow18 * (fRec7[0] + 0.7f * fRec9[0]) + fSlow28 * (fRec10[0] + 0.7f * fRec12[0]) + fSlow36 * (fRec13[0] + 0.7f * fRec15[0]) + fSlow44 * (fRec16[0] + 0.7f * fRec18[0]) + fSlow52 * (4.656613e-10f * fTemp20 - fRec21[0]) + 0.5f * fRec22[0]) + 1.75f * (fSlow59 * fTemp26 * (fSlow72 * (fRec26[0] - fRec27[0]) + fSlow77 * (fRec28[0] - fRec29[0])) + fSlow80 * (0.15f * (fSlow82 * (fRec30[0] + fRec33[0]) + fSlow95 * (fRec34[0] + fRec35[0]) + fSlow104 * (fRec36[0] + fRec37[0]) + fSlow113 * (fRec38[0] + fRec39[0]) + fSlow122 * (fRec40[0] + fRec41[0]) + fSlow131 * (fRec42[0] + fRec43[0]) + fSlow140 * (fRec44[0] + fRec45[0])) + 0.5f * (fTemp26 * fRec46[0] + std::sin(6.2831855f * fRec47[0]) * fRec49[0]))));
			fRec0[0] = ((std::fabs(fTemp56) > 1.1754944e-38f) ? fTemp56 : 0.0f);
			output0[i0] = static_cast<FAUSTFLOAT>(fRec0[0]);
			float fTemp57 = ((iTemp1) ? 1.0f : fSlow151 * fRec50[1]);
			fRec50[0] = ((std::fabs(fTemp57) > 1.1754944e-38f) ? fTemp57 : 0.0f);
			output1[i0] = static_cast<FAUSTFLOAT>(fRec50[0]);
			iRec2[1] = iRec2[0];
			iVec0[1] = iVec0[0];
			iRec4[1] = iRec4[0];
			fRec5[1] = fRec5[0];
			fRec3[1] = fRec3[0];
			fRec1[2] = fRec1[1];
			fRec1[1] = fRec1[0];
			fRec6[2] = fRec6[1];
			fRec6[1] = fRec6[0];
			fRec8[1] = fRec8[0];
			fRec7[2] = fRec7[1];
			fRec7[1] = fRec7[0];
			fRec9[2] = fRec9[1];
			fRec9[1] = fRec9[0];
			fRec11[1] = fRec11[0];
			fRec10[2] = fRec10[1];
			fRec10[1] = fRec10[0];
			fRec12[2] = fRec12[1];
			fRec12[1] = fRec12[0];
			fRec14[1] = fRec14[0];
			fRec13[2] = fRec13[1];
			fRec13[1] = fRec13[0];
			fRec15[2] = fRec15[1];
			fRec15[1] = fRec15[0];
			fRec17[1] = fRec17[0];
			fRec16[2] = fRec16[1];
			fRec16[1] = fRec16[0];
			fRec18[2] = fRec18[1];
			fRec18[1] = fRec18[0];
			iRec19[1] = iRec19[0];
			fRec20[1] = fRec20[0];
			fRec21[1] = fRec21[0];
			fRec23[1] = fRec23[0];
			fRec22[2] = fRec22[1];
			fRec22[1] = fRec22[0];
			fRec24[2] = fRec24[1];
			fRec24[1] = fRec24[0];
			fRec25[2] = fRec25[1];
			fRec25[1] = fRec25[0];
			fRec26[1] = fRec26[0];
			fRec27[1] = fRec27[0];
			fRec28[1] = fRec28[0];
			fRec29[1] = fRec29[0];
			fRec31[1] = fRec31[0];
			fRec32[1] = fRec32[0];
			fRec30[2] = fRec30[1];
			fRec30[1] = fRec30[0];
			fRec33[2] = fRec33[1];
			fRec33[1] = fRec33[0];
			fRec34[2] = fRec34[1];
			fRec34[1] = fRec34[0];
			fRec35[2] = fRec35[1];
			fRec35[1] = fRec35[0];
			fRec36[2] = fRec36[1];
			fRec36[1] = fRec36[0];
			fRec37[2] = fRec37[1];
			fRec37[1] = fRec37[0];
			fRec38[2] = fRec38[1];
			fRec38[1] = fRec38[0];
			fRec39[2] = fRec39[1];
			fRec39[1] = fRec39[0];
			fRec40[2] = fRec40[1];
			fRec40[1] = fRec40[0];
			fRec41[2] = fRec41[1];
			fRec41[1] = fRec41[0];
			fRec42[2] = fRec42[1];
			fRec42[1] = fRec42[0];
			fRec43[2] = fRec43[1];
			fRec43[1] = fRec43[0];
			fRec44[2] = fRec44[1];
			fRec44[1] = fRec44[0];
			fRec45[2] = fRec45[1];
			fRec45[1] = fRec45[0];
			fRec46[1] = fRec46[0];
			fRec48[1] = fRec48[0];
			fRec47[1] = fRec47[0];
			fRec49[1] = fRec49[0];
			fRec0[1] = fRec0[0];
			fRec50[1] = fRec50[0];
		}
	}

};
}

#endif
