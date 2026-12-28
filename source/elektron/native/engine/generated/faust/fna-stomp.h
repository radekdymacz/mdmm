/* ------------------------------------------------------------
author: "Future Native Audio"
copyright: "Future Native Audio 2026"
license: "Future Native Audio, all rights reserved (own work; no Faust library used)"
name: "Folk thumb/stomp"
Code generated with Faust 2.88.0 (https://faust.grame.fr)
Compilation options: -a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaStompDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1
------------------------------------------------------------ */

#ifndef  __FnaStompDsp_H__
#define  __FnaStompDsp_H__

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
#define FAUSTCLASS FnaStompDsp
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

static float FnaStompDsp_faustpower2_f(float value) {
	return value * value;
}

class FnaStompDsp : public dsp {
	
 private:
	
	int fSampleRate;
	float fConst0;
	float fConst1;
	FAUSTFLOAT fHslider0;
	float fConst2;
	FAUSTFLOAT fHslider1;
	FAUSTFLOAT fHslider2;
	FAUSTFLOAT fHslider3;
	float fConst3;
	FAUSTFLOAT fHslider4;
	FAUSTFLOAT fHslider5;
	FAUSTFLOAT fHslider6;
	FAUSTFLOAT fHslider7;
	FAUSTFLOAT fHslider8;
	int iVec0[2];
	float fRec3[2];
	float fRec2[2];
	float fRec1[3];
	float fConst4;
	float fRec4[3];
	float fConst5;
	float fRec5[3];
	float fConst6;
	float fRec6[3];
	float fConst7;
	float fRec7[3];
	int iRec8[2];
	float fConst8;
	float fRec9[2];
	float fConst9;
	float fConst10;
	float fRec10[2];
	float fConst11;
	FAUSTFLOAT fHslider9;
	float fConst12;
	float fRec13[2];
	float fRec12[2];
	float fRec11[3];
	float fConst13;
	float fRec14[3];
	float fConst14;
	float fRec15[3];
	float fConst15;
	float fRec16[3];
	float fConst16;
	float fRec17[3];
	float fRec18[3];
	float fRec19[3];
	float fRec20[3];
	float fRec21[3];
	float fRec22[3];
	float fConst17;
	float fRec23[2];
	float fConst18;
	float fConst19;
	float fRec24[2];
	float fConst20;
	float fConst21;
	float fConst22;
	float fRec27[2];
	float fRec26[2];
	float fConst23;
	float fRec29[2];
	float fRec28[2];
	float fRec25[3];
	float fConst24;
	float fRec30[3];
	float fConst25;
	float fConst26;
	float fRec32[2];
	float fRec31[3];
	float fConst27;
	float fRec33[3];
	float fConst28;
	float fRec34[2];
	float fConst29;
	float fConst30;
	float fRec35[2];
	float fRec0[2];
	float fConst31;
	float fRec36[2];
	
 public:
	FnaStompDsp() {
	}
	
	FnaStompDsp(const FnaStompDsp&) = default;
	
	virtual ~FnaStompDsp() = default;
	
	FnaStompDsp& operator=(const FnaStompDsp&) = default;
	
	void metadata(Meta* m) { 
		m->declare("author", "Future Native Audio");
		m->declare("compile_options", "-a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaStompDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1");
		m->declare("copyright", "Future Native Audio 2026");
		m->declare("description", "a folk player's percussive kit: a thumb on a palm-muted low string, a palm slap on a guitar top and a foot on a wooden stomp box, blended by MIX, each a small bank of damped modes excited by its own one-shot pulse.");
		m->declare("filename", "fna-stomp.dsp");
		m->declare("fna_note_step", "0.25");
		m->declare("fna_pool_sustains", "0");
		m->declare("license", "Future Native Audio, all rights reserved (own work; no Faust library used)");
		m->declare("name", "Folk thumb/stomp");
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
		fConst3 = 4.317347f / fConst0;
		fConst4 = 6.691888f / fConst0;
		fConst5 = 9.066428f / fConst0;
		fConst6 = 11.440969f / fConst0;
		fConst7 = 13.81551f / fConst0;
		fConst8 = std::exp(-(1726.9387f / fConst0));
		fConst9 = std::exp(-(6.2831855f * (std::min<float>(2.5e+03f, fConst2) / fConst0)));
		fConst10 = 4.656613e-10f * (1.0f - fConst9);
		fConst11 = 43.17347f / fConst0;
		fConst12 = std::exp(-(1151.2925f / fConst0));
		fConst13 = 62.79777f / fConst0;
		fConst14 = 98.68221f / fConst0;
		fConst15 = 138.1551f / fConst0;
		fConst16 = 197.36443f / fConst0;
		fConst17 = std::exp(-(2302.585f / fConst0));
		fConst18 = std::exp(-(6.2831855f * (std::min<float>(1.8e+03f, fConst2) / fConst0)));
		fConst19 = 4.656613e-10f * (1.0f - fConst18);
		fConst20 = 230.2585f / fConst0;
		fConst21 = std::exp(-(6.2831855f * (std::min<float>(1.4e+02f, fConst2) / fConst0)));
		fConst22 = 1.0f - fConst21;
		fConst23 = std::exp(-(863.46936f / fConst0));
		fConst24 = 115.12925f / fConst0;
		fConst25 = 24.670553f / fConst0;
		fConst26 = std::exp(-fConst15);
		fConst27 = 57.564625f / fConst0;
		fConst28 = std::exp(-(3453.8774f / fConst0));
		fConst29 = std::exp(-(6.2831855f * (std::min<float>(3e+03f, fConst2) / fConst0)));
		fConst30 = 4.656613e-10f * (1.0f - fConst29);
		fConst31 = 6.907755f / fConst0;
	}
	
	virtual void instanceResetUserInterface() {
		fHslider0 = static_cast<FAUSTFLOAT>(96.0f);
		fHslider1 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider2 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider3 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider4 = static_cast<FAUSTFLOAT>(8e+01f);
		fHslider5 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider6 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider7 = static_cast<FAUSTFLOAT>(48.0f);
		fHslider8 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider9 = static_cast<FAUSTFLOAT>(64.0f);
	}
	
	virtual void instanceClear() {
		for (int l0 = 0; l0 < 2; l0 = faust_wrap_add(l0, 1)) {
			iVec0[l0] = 0;
		}
		for (int l1 = 0; l1 < 2; l1 = faust_wrap_add(l1, 1)) {
			fRec3[l1] = 0.0f;
		}
		for (int l2 = 0; l2 < 2; l2 = faust_wrap_add(l2, 1)) {
			fRec2[l2] = 0.0f;
		}
		for (int l3 = 0; l3 < 3; l3 = faust_wrap_add(l3, 1)) {
			fRec1[l3] = 0.0f;
		}
		for (int l4 = 0; l4 < 3; l4 = faust_wrap_add(l4, 1)) {
			fRec4[l4] = 0.0f;
		}
		for (int l5 = 0; l5 < 3; l5 = faust_wrap_add(l5, 1)) {
			fRec5[l5] = 0.0f;
		}
		for (int l6 = 0; l6 < 3; l6 = faust_wrap_add(l6, 1)) {
			fRec6[l6] = 0.0f;
		}
		for (int l7 = 0; l7 < 3; l7 = faust_wrap_add(l7, 1)) {
			fRec7[l7] = 0.0f;
		}
		for (int l8 = 0; l8 < 2; l8 = faust_wrap_add(l8, 1)) {
			iRec8[l8] = 0;
		}
		for (int l9 = 0; l9 < 2; l9 = faust_wrap_add(l9, 1)) {
			fRec9[l9] = 0.0f;
		}
		for (int l10 = 0; l10 < 2; l10 = faust_wrap_add(l10, 1)) {
			fRec10[l10] = 0.0f;
		}
		for (int l11 = 0; l11 < 2; l11 = faust_wrap_add(l11, 1)) {
			fRec13[l11] = 0.0f;
		}
		for (int l12 = 0; l12 < 2; l12 = faust_wrap_add(l12, 1)) {
			fRec12[l12] = 0.0f;
		}
		for (int l13 = 0; l13 < 3; l13 = faust_wrap_add(l13, 1)) {
			fRec11[l13] = 0.0f;
		}
		for (int l14 = 0; l14 < 3; l14 = faust_wrap_add(l14, 1)) {
			fRec14[l14] = 0.0f;
		}
		for (int l15 = 0; l15 < 3; l15 = faust_wrap_add(l15, 1)) {
			fRec15[l15] = 0.0f;
		}
		for (int l16 = 0; l16 < 3; l16 = faust_wrap_add(l16, 1)) {
			fRec16[l16] = 0.0f;
		}
		for (int l17 = 0; l17 < 3; l17 = faust_wrap_add(l17, 1)) {
			fRec17[l17] = 0.0f;
		}
		for (int l18 = 0; l18 < 3; l18 = faust_wrap_add(l18, 1)) {
			fRec18[l18] = 0.0f;
		}
		for (int l19 = 0; l19 < 3; l19 = faust_wrap_add(l19, 1)) {
			fRec19[l19] = 0.0f;
		}
		for (int l20 = 0; l20 < 3; l20 = faust_wrap_add(l20, 1)) {
			fRec20[l20] = 0.0f;
		}
		for (int l21 = 0; l21 < 3; l21 = faust_wrap_add(l21, 1)) {
			fRec21[l21] = 0.0f;
		}
		for (int l22 = 0; l22 < 3; l22 = faust_wrap_add(l22, 1)) {
			fRec22[l22] = 0.0f;
		}
		for (int l23 = 0; l23 < 2; l23 = faust_wrap_add(l23, 1)) {
			fRec23[l23] = 0.0f;
		}
		for (int l24 = 0; l24 < 2; l24 = faust_wrap_add(l24, 1)) {
			fRec24[l24] = 0.0f;
		}
		for (int l25 = 0; l25 < 2; l25 = faust_wrap_add(l25, 1)) {
			fRec27[l25] = 0.0f;
		}
		for (int l26 = 0; l26 < 2; l26 = faust_wrap_add(l26, 1)) {
			fRec26[l26] = 0.0f;
		}
		for (int l27 = 0; l27 < 2; l27 = faust_wrap_add(l27, 1)) {
			fRec29[l27] = 0.0f;
		}
		for (int l28 = 0; l28 < 2; l28 = faust_wrap_add(l28, 1)) {
			fRec28[l28] = 0.0f;
		}
		for (int l29 = 0; l29 < 3; l29 = faust_wrap_add(l29, 1)) {
			fRec25[l29] = 0.0f;
		}
		for (int l30 = 0; l30 < 3; l30 = faust_wrap_add(l30, 1)) {
			fRec30[l30] = 0.0f;
		}
		for (int l31 = 0; l31 < 2; l31 = faust_wrap_add(l31, 1)) {
			fRec32[l31] = 0.0f;
		}
		for (int l32 = 0; l32 < 3; l32 = faust_wrap_add(l32, 1)) {
			fRec31[l32] = 0.0f;
		}
		for (int l33 = 0; l33 < 3; l33 = faust_wrap_add(l33, 1)) {
			fRec33[l33] = 0.0f;
		}
		for (int l34 = 0; l34 < 2; l34 = faust_wrap_add(l34, 1)) {
			fRec34[l34] = 0.0f;
		}
		for (int l35 = 0; l35 < 2; l35 = faust_wrap_add(l35, 1)) {
			fRec35[l35] = 0.0f;
		}
		for (int l36 = 0; l36 < 2; l36 = faust_wrap_add(l36, 1)) {
			fRec0[l36] = 0.0f;
		}
		for (int l37 = 0; l37 < 2; l37 = faust_wrap_add(l37, 1)) {
			fRec36[l37] = 0.0f;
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
	
	virtual FnaStompDsp* clone() {
		return new FnaStompDsp(*this);
	}
	
	virtual int getSampleRate() {
		return fSampleRate;
	}
	
	virtual void buildUserInterface(UI* ui_interface) {
		ui_interface->openVerticalBox("Folk thumb/stomp");
		ui_interface->addHorizontalSlider("body", &fHslider9, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider5, "group", "Amp");
		ui_interface->addHorizontalSlider("dec", &fHslider5, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider2, "group", "Amp");
		ui_interface->addHorizontalSlider("lvl", &fHslider2, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("mix", &fHslider3, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("mute", &fHslider4, FAUSTFLOAT(8e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("ptch", &fHslider6, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("snap", &fHslider7, FAUSTFLOAT(48.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("tone", &fHslider0, FAUSTFLOAT(96.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("trig", &fHslider8, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("vel", &fHslider1, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->closeBox();
	}
	
	virtual void compute(int count, FAUSTFLOAT** RESTRICT inputs, FAUSTFLOAT** RESTRICT outputs) {
		FAUSTFLOAT* output0 = outputs[0];
		FAUSTFLOAT* output1 = outputs[1];
		float fSlow0 = std::exp(-(fConst1 * std::min<float>(2e+02f * std::pow(2.0f, 0.051968504f * static_cast<float>(fHslider0)), fConst2)));
		float fSlow1 = 0.0010913386f * static_cast<float>(fHslider1) * (1.0f - fSlow0) * std::pow(0.007874016f * static_cast<float>(fHslider2), 1.5f);
		float fSlow2 = static_cast<float>(fHslider3);
		float fSlow3 = 0.015748031f * fSlow2;
		int iSlow4 = fSlow3 < 1.0f;
		float fSlow5 = std::cos(1.5707964f * std::min<float>(fSlow3, 1.0f)) * static_cast<float>(iSlow4);
		float fSlow6 = 0.254f * fSlow5;
		float fSlow7 = std::pow(2.0f, 0.03125f * (static_cast<float>(fHslider5) + -64.0f));
		float fSlow8 = std::pow(0.0156f, 0.007874016f * static_cast<float>(fHslider4)) * fSlow7;
		float fSlow9 = std::exp(-(fConst3 / fSlow8));
		float fSlow10 = std::pow(2.0f, 0.083333336f * (0.25f * static_cast<float>(fHslider6) + -16.0f));
		float fSlow11 = fConst1 * std::min<float>(82.41719f * fSlow10, fConst2);
		float fSlow12 = 2.0f * std::cos(fSlow11);
		float fSlow13 = std::sin(fSlow11);
		float fSlow14 = 18.0f * fSlow13;
		float fSlow15 = static_cast<float>(fHslider7);
		float fSlow16 = std::pow(2.0f, 0.031496063f * fSlow15);
		float fSlow17 = std::exp(-(fConst1 * std::min<float>(2.1e+02f * fSlow16, fConst2)));
		float fSlow18 = 1.0f - fSlow17;
		int iSlow19 = static_cast<float>(fHslider8) > 0.0f;
		float fSlow20 = std::exp(-(fConst4 / fSlow8));
		float fSlow21 = fConst1 * std::min<float>(164.89616f * fSlow10, fConst2);
		float fSlow22 = 2.0f * std::cos(fSlow21);
		float fSlow23 = std::sin(fSlow21);
		float fSlow24 = 18.0f * fSlow23;
		float fSlow25 = std::exp(-(fConst5 / fSlow8));
		float fSlow26 = fConst1 * std::min<float>(247.49864f * fSlow10, fConst2);
		float fSlow27 = 2.0f * std::cos(fSlow26);
		float fSlow28 = std::sin(fSlow26);
		float fSlow29 = 18.0f * fSlow28;
		float fSlow30 = std::exp(-(fConst6 / fSlow8));
		float fSlow31 = fConst1 * std::min<float>(330.28616f * fSlow10, fConst2);
		float fSlow32 = 2.0f * std::cos(fSlow31);
		float fSlow33 = std::sin(fSlow31);
		float fSlow34 = 18.0f * fSlow33;
		float fSlow35 = std::exp(-(fConst7 / fSlow8));
		float fSlow36 = fConst1 * std::min<float>(413.32004f * fSlow10, fConst2);
		float fSlow37 = 2.0f * std::cos(fSlow36);
		float fSlow38 = std::sin(fSlow36);
		float fSlow39 = 18.0f * fSlow38;
		float fSlow40 = FnaStompDsp_faustpower2_f(0.007874016f * fSlow15);
		float fSlow41 = 1.2f * fSlow40;
		float fSlow42 = fSlow3 + -1.0f;
		float fSlow43 = ((iSlow4) ? std::sin(0.02473695f * fSlow2) : std::cos(1.5707964f * fSlow42));
		float fSlow44 = std::exp(-(fConst11 / fSlow7));
		float fSlow45 = fSlow10 * std::pow(2.0f, 0.015625f * (64.0f - static_cast<float>(fHslider9)));
		float fSlow46 = fConst1 * std::min<float>(98.0f * fSlow45, fConst2);
		float fSlow47 = 2.0f * std::cos(fSlow46);
		float fSlow48 = fSlow40 + 1.0f;
		float fSlow49 = 2.2f * fSlow48 * std::sin(fSlow46);
		float fSlow50 = std::exp(-(fConst1 * std::min<float>(3e+02f * fSlow16, fConst2)));
		float fSlow51 = 4.656613e-10f * (1.0f - fSlow50);
		float fSlow52 = std::exp(-(fConst13 / fSlow7));
		float fSlow53 = fConst1 * std::min<float>(204.0f * fSlow45, fConst2);
		float fSlow54 = 2.0f * std::cos(fSlow53);
		float fSlow55 = 2.2f * fSlow48 * std::sin(fSlow53);
		float fSlow56 = std::exp(-(fConst14 / fSlow7));
		float fSlow57 = fConst1 * std::min<float>(3.9e+02f * fSlow45, fConst2);
		float fSlow58 = 2.0f * std::cos(fSlow57);
		float fSlow59 = 2.2f * fSlow48 * std::sin(fSlow57);
		float fSlow60 = std::exp(-(fConst15 / fSlow7));
		float fSlow61 = fConst1 * std::min<float>(5.6e+02f * fSlow45, fConst2);
		float fSlow62 = 2.0f * std::cos(fSlow61);
		float fSlow63 = 2.2f * fSlow48 * std::sin(fSlow61);
		float fSlow64 = std::exp(-(fConst16 / fSlow7));
		float fSlow65 = fConst1 * std::min<float>(8.2e+02f * fSlow45, fConst2);
		float fSlow66 = 2.0f * std::cos(fSlow65);
		float fSlow67 = 2.2f * fSlow48 * std::sin(fSlow65);
		float fSlow68 = 0.5f * fSlow48 * fSlow13;
		float fSlow69 = 0.5f * fSlow48 * fSlow23;
		float fSlow70 = 0.5f * fSlow48 * fSlow28;
		float fSlow71 = 0.5f * fSlow48 * fSlow33;
		float fSlow72 = 0.5f * fSlow48 * fSlow38;
		float fSlow73 = 0.0715f * std::sin(1.5707964f * std::max<float>(fSlow42, 0.0f)) * static_cast<float>(fSlow3 > 1.0f);
		float fSlow74 = std::exp(-(fConst20 / fSlow7));
		float fSlow75 = fConst1 * std::min<float>(7.3e+02f * fSlow45, fConst2);
		float fSlow76 = 2.0f * std::cos(fSlow75);
		float fSlow77 = std::sin(fSlow75);
		float fSlow78 = std::exp(-(fConst1 * std::min<float>(1.4e+02f * (2.0f * fSlow40 + 1.0f), fConst2)));
		float fSlow79 = 1.0f - fSlow78;
		float fSlow80 = 12.0f * fSlow40 + 3.0f;
		float fSlow81 = std::exp(-(fConst1 * std::min<float>(2.4e+02f * fSlow16, fConst2)));
		float fSlow82 = 4.656613e-10f * (1.0f - fSlow81);
		float fSlow83 = std::exp(-(fConst24 / fSlow7));
		float fSlow84 = fConst1 * std::min<float>(315.0f * fSlow45, fConst2);
		float fSlow85 = 2.0f * std::cos(fSlow84);
		float fSlow86 = std::sin(fSlow84);
		float fSlow87 = std::exp(-(fConst25 / fSlow7));
		float fSlow88 = std::max<float>(62.0f * fSlow45, 4e+01f);
		float fSlow89 = std::exp(-(fConst27 / fSlow7));
		float fSlow90 = fConst1 * std::min<float>(148.0f * fSlow45, fConst2);
		float fSlow91 = 2.0f * std::cos(fSlow90);
		float fSlow92 = std::sin(fSlow90);
		float fSlow93 = 8.0f * fSlow40;
		float fSlow94 = std::exp(-(fConst31 / (std::max<float>(fSlow8 * (0.56f * fSlow43 + 1.6f * fSlow5), 0.3f * fSlow7) + 0.05f)));
		for (int i0 = 0; i0 < count; i0 = faust_wrap_add(i0, 1)) {
			iVec0[0] = iSlow19;
			int iTemp0 = (faust_wrap_sub(iSlow19, iVec0[1])) > 0;
			float fTemp1 = static_cast<float>(iTemp0);
			float fTemp2 = fSlow18 * fTemp1 + fSlow17 * fRec3[1];
			fRec3[0] = ((std::fabs(fTemp2) > 1.1754944e-38f) ? fTemp2 : 0.0f);
			float fTemp3 = fSlow17 * fRec2[1] + fSlow18 * fRec3[0];
			fRec2[0] = ((std::fabs(fTemp3) > 1.1754944e-38f) ? fTemp3 : 0.0f);
			float fTemp4 = fSlow9 * (fSlow12 * fRec1[1] - fSlow9 * fRec1[2]) + fSlow14 * fRec2[0];
			fRec1[0] = ((std::fabs(fTemp4) > 1.1754944e-38f) ? fTemp4 : 0.0f);
			float fTemp5 = fSlow20 * (fSlow22 * fRec4[1] - fSlow20 * fRec4[2]) + fSlow24 * fRec2[0];
			fRec4[0] = ((std::fabs(fTemp5) > 1.1754944e-38f) ? fTemp5 : 0.0f);
			float fTemp6 = fSlow25 * (fSlow27 * fRec5[1] - fSlow25 * fRec5[2]) + fSlow29 * fRec2[0];
			fRec5[0] = ((std::fabs(fTemp6) > 1.1754944e-38f) ? fTemp6 : 0.0f);
			float fTemp7 = fSlow30 * (fSlow32 * fRec6[1] - fSlow30 * fRec6[2]) + fSlow34 * fRec2[0];
			fRec6[0] = ((std::fabs(fTemp7) > 1.1754944e-38f) ? fTemp7 : 0.0f);
			float fTemp8 = fSlow35 * (fSlow37 * fRec7[1] - fSlow35 * fRec7[2]) + fSlow39 * fRec2[0];
			fRec7[0] = ((std::fabs(fTemp8) > 1.1754944e-38f) ? fTemp8 : 0.0f);
			iRec8[0] = faust_wrap_add(12345, faust_wrap_mul(1103515245, iRec8[1]));
			float fTemp9 = static_cast<float>(iRec8[0]);
			float fTemp10 = ((iTemp0) ? 1.0f : fConst8 * fRec9[1]);
			fRec9[0] = ((std::fabs(fTemp10) > 1.1754944e-38f) ? fTemp10 : 0.0f);
			float fTemp11 = fTemp9 * fRec9[0];
			float fTemp12 = fConst9 * fRec10[1] + fConst10 * fTemp11;
			fRec10[0] = ((std::fabs(fTemp12) > 1.1754944e-38f) ? fTemp12 : 0.0f);
			float fTemp13 = ((iTemp0) ? 1.0f : fConst12 * fRec13[1]);
			fRec13[0] = ((std::fabs(fTemp13) > 1.1754944e-38f) ? fTemp13 : 0.0f);
			float fTemp14 = fSlow50 * fRec12[1] + fSlow51 * fTemp9 * fRec13[0];
			fRec12[0] = ((std::fabs(fTemp14) > 1.1754944e-38f) ? fTemp14 : 0.0f);
			float fTemp15 = fSlow44 * (fSlow47 * fRec11[1] - fSlow44 * fRec11[2]) + fSlow49 * fRec12[0];
			fRec11[0] = ((std::fabs(fTemp15) > 1.1754944e-38f) ? fTemp15 : 0.0f);
			float fTemp16 = fSlow52 * (fSlow54 * fRec14[1] - fSlow52 * fRec14[2]) + fSlow55 * fRec12[0];
			fRec14[0] = ((std::fabs(fTemp16) > 1.1754944e-38f) ? fTemp16 : 0.0f);
			float fTemp17 = fSlow56 * (fSlow58 * fRec15[1] - fSlow56 * fRec15[2]) + fSlow59 * fRec12[0];
			fRec15[0] = ((std::fabs(fTemp17) > 1.1754944e-38f) ? fTemp17 : 0.0f);
			float fTemp18 = fSlow60 * (fSlow62 * fRec16[1] - fSlow60 * fRec16[2]) + fSlow63 * fRec12[0];
			fRec16[0] = ((std::fabs(fTemp18) > 1.1754944e-38f) ? fTemp18 : 0.0f);
			float fTemp19 = fSlow64 * (fSlow66 * fRec17[1] - fSlow64 * fRec17[2]) + fSlow67 * fRec12[0];
			fRec17[0] = ((std::fabs(fTemp19) > 1.1754944e-38f) ? fTemp19 : 0.0f);
			float fTemp20 = fSlow9 * (fSlow12 * fRec18[1] - fSlow9 * fRec18[2]) + fSlow68 * fRec12[0];
			fRec18[0] = ((std::fabs(fTemp20) > 1.1754944e-38f) ? fTemp20 : 0.0f);
			float fTemp21 = fSlow20 * (fSlow22 * fRec19[1] - fSlow20 * fRec19[2]) + fSlow69 * fRec12[0];
			fRec19[0] = ((std::fabs(fTemp21) > 1.1754944e-38f) ? fTemp21 : 0.0f);
			float fTemp22 = fSlow25 * (fSlow27 * fRec20[1] - fSlow25 * fRec20[2]) + fSlow70 * fRec12[0];
			fRec20[0] = ((std::fabs(fTemp22) > 1.1754944e-38f) ? fTemp22 : 0.0f);
			float fTemp23 = fSlow30 * (fSlow32 * fRec21[1] - fSlow30 * fRec21[2]) + fSlow71 * fRec12[0];
			fRec21[0] = ((std::fabs(fTemp23) > 1.1754944e-38f) ? fTemp23 : 0.0f);
			float fTemp24 = fSlow35 * (fSlow37 * fRec22[1] - fSlow35 * fRec22[2]) + fSlow72 * fRec12[0];
			fRec22[0] = ((std::fabs(fTemp24) > 1.1754944e-38f) ? fTemp24 : 0.0f);
			float fTemp25 = ((iTemp0) ? 1.0f : fConst17 * fRec23[1]);
			fRec23[0] = ((std::fabs(fTemp25) > 1.1754944e-38f) ? fTemp25 : 0.0f);
			float fTemp26 = fTemp9 * fRec23[0];
			float fTemp27 = fConst18 * fRec24[1] + fConst19 * fTemp26;
			fRec24[0] = ((std::fabs(fTemp27) > 1.1754944e-38f) ? fTemp27 : 0.0f);
			float fTemp28 = fSlow79 * fTemp1 + fSlow78 * fRec27[1];
			fRec27[0] = ((std::fabs(fTemp28) > 1.1754944e-38f) ? fTemp28 : 0.0f);
			float fTemp29 = fConst21 * fRec26[1] + fConst22 * fRec27[0];
			fRec26[0] = ((std::fabs(fTemp29) > 1.1754944e-38f) ? fTemp29 : 0.0f);
			float fTemp30 = ((iTemp0) ? 1.0f : fConst23 * fRec29[1]);
			fRec29[0] = ((std::fabs(fTemp30) > 1.1754944e-38f) ? fTemp30 : 0.0f);
			float fTemp31 = fSlow81 * fRec28[1] + fSlow82 * fTemp9 * fRec29[0];
			fRec28[0] = ((std::fabs(fTemp31) > 1.1754944e-38f) ? fTemp31 : 0.0f);
			float fTemp32 = 36.0f * fRec26[0] + fSlow80 * fRec28[0];
			float fTemp33 = fSlow74 * (fSlow76 * fRec25[1] - fSlow74 * fRec25[2]) + fSlow77 * fTemp32;
			fRec25[0] = ((std::fabs(fTemp33) > 1.1754944e-38f) ? fTemp33 : 0.0f);
			float fTemp34 = fSlow83 * (fSlow85 * fRec30[1] - fSlow83 * fRec30[2]) + fSlow86 * fTemp32;
			fRec30[0] = ((std::fabs(fTemp34) > 1.1754944e-38f) ? fTemp34 : 0.0f);
			float fTemp35 = ((iTemp0) ? 1.0f : fConst26 * fRec32[1]);
			fRec32[0] = ((std::fabs(fTemp35) > 1.1754944e-38f) ? fTemp35 : 0.0f);
			float fTemp36 = fConst1 * std::min<float>(fSlow88 * (1.0f + 0.18f * fRec32[0]), fConst2);
			float fTemp37 = fSlow87 * (2.0f * fRec31[1] * std::cos(fTemp36) - fSlow87 * fRec31[2]) + 6e+01f * fRec26[0] * std::sin(fTemp36);
			fRec31[0] = ((std::fabs(fTemp37) > 1.1754944e-38f) ? fTemp37 : 0.0f);
			float fTemp38 = fSlow89 * (fSlow91 * fRec33[1] - fSlow89 * fRec33[2]) + fSlow92 * fTemp32;
			fRec33[0] = ((std::fabs(fTemp38) > 1.1754944e-38f) ? fTemp38 : 0.0f);
			float fTemp39 = ((iTemp0) ? 1.0f : fConst28 * fRec34[1]);
			fRec34[0] = ((std::fabs(fTemp39) > 1.1754944e-38f) ? fTemp39 : 0.0f);
			float fTemp40 = fTemp9 * fRec34[0];
			float fTemp41 = fConst29 * fRec35[1] + fConst30 * fTemp40;
			fRec35[0] = ((std::fabs(fTemp41) > 1.1754944e-38f) ? fTemp41 : 0.0f);
			float fTemp42 = fSlow0 * fRec0[1] + fSlow1 * (fSlow6 * (fRec1[0] + 0.5f * fRec4[0] + 0.33333334f * fRec5[0] + 0.25f * fRec6[0] + 0.2f * fRec7[0] + fSlow41 * (4.656613e-10f * fTemp11 - fRec10[0])) + fSlow43 * (fRec11[0] + 0.8f * fRec14[0] + 0.55f * fRec15[0] + 0.4f * fRec16[0] + 0.3f * fRec17[0] + 0.35f * (fRec18[0] + 0.5f * fRec19[0] + 0.33333334f * fRec20[0] + 0.25f * fRec21[0] + 0.2f * fRec22[0]) + fSlow40 * (4.656613e-10f * fTemp26 - fRec24[0])) + fSlow73 * (0.3f * fRec25[0] + 0.45f * fRec30[0] + 1.4f * fRec31[0] + 0.7f * fRec33[0] + fSlow93 * (4.656613e-10f * fTemp40 - fRec35[0])));
			fRec0[0] = ((std::fabs(fTemp42) > 1.1754944e-38f) ? fTemp42 : 0.0f);
			output0[i0] = static_cast<FAUSTFLOAT>(fRec0[0]);
			float fTemp43 = ((iTemp0) ? 1.0f : fSlow94 * fRec36[1]);
			fRec36[0] = ((std::fabs(fTemp43) > 1.1754944e-38f) ? fTemp43 : 0.0f);
			output1[i0] = static_cast<FAUSTFLOAT>(fRec36[0]);
			iVec0[1] = iVec0[0];
			fRec3[1] = fRec3[0];
			fRec2[1] = fRec2[0];
			fRec1[2] = fRec1[1];
			fRec1[1] = fRec1[0];
			fRec4[2] = fRec4[1];
			fRec4[1] = fRec4[0];
			fRec5[2] = fRec5[1];
			fRec5[1] = fRec5[0];
			fRec6[2] = fRec6[1];
			fRec6[1] = fRec6[0];
			fRec7[2] = fRec7[1];
			fRec7[1] = fRec7[0];
			iRec8[1] = iRec8[0];
			fRec9[1] = fRec9[0];
			fRec10[1] = fRec10[0];
			fRec13[1] = fRec13[0];
			fRec12[1] = fRec12[0];
			fRec11[2] = fRec11[1];
			fRec11[1] = fRec11[0];
			fRec14[2] = fRec14[1];
			fRec14[1] = fRec14[0];
			fRec15[2] = fRec15[1];
			fRec15[1] = fRec15[0];
			fRec16[2] = fRec16[1];
			fRec16[1] = fRec16[0];
			fRec17[2] = fRec17[1];
			fRec17[1] = fRec17[0];
			fRec18[2] = fRec18[1];
			fRec18[1] = fRec18[0];
			fRec19[2] = fRec19[1];
			fRec19[1] = fRec19[0];
			fRec20[2] = fRec20[1];
			fRec20[1] = fRec20[0];
			fRec21[2] = fRec21[1];
			fRec21[1] = fRec21[0];
			fRec22[2] = fRec22[1];
			fRec22[1] = fRec22[0];
			fRec23[1] = fRec23[0];
			fRec24[1] = fRec24[0];
			fRec27[1] = fRec27[0];
			fRec26[1] = fRec26[0];
			fRec29[1] = fRec29[0];
			fRec28[1] = fRec28[0];
			fRec25[2] = fRec25[1];
			fRec25[1] = fRec25[0];
			fRec30[2] = fRec30[1];
			fRec30[1] = fRec30[0];
			fRec32[1] = fRec32[0];
			fRec31[2] = fRec31[1];
			fRec31[1] = fRec31[0];
			fRec33[2] = fRec33[1];
			fRec33[1] = fRec33[0];
			fRec34[1] = fRec34[0];
			fRec35[1] = fRec35[0];
			fRec0[1] = fRec0[0];
			fRec36[1] = fRec36[0];
		}
	}

};
}

#endif
