/* ------------------------------------------------------------
author: "Future Native Audio"
copyright: "Future Native Audio 2026"
license: "Future Native Audio, all rights reserved (own work; no Faust library used)"
name: "Tom"
Code generated with Faust 2.88.0 (https://faust.grame.fr)
Compilation options: -a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaTomDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1
------------------------------------------------------------ */

#ifndef  __FnaTomDsp_H__
#define  __FnaTomDsp_H__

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
#define FAUSTCLASS FnaTomDsp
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

static float FnaTomDsp_faustpower2_f(float value) {
	return value * value;
}

class FnaTomDsp : public dsp {
	
 private:
	
	int fSampleRate;
	float fConst0;
	float fConst1;
	FAUSTFLOAT fHslider0;
	float fConst2;
	FAUSTFLOAT fHslider1;
	FAUSTFLOAT fHslider2;
	FAUSTFLOAT fHslider3;
	int iVec0[2];
	float fConst3;
	FAUSTFLOAT fHslider4;
	FAUSTFLOAT fHslider5;
	float fConst4;
	float fRec2[2];
	float fRec1[2];
	float fConst5;
	FAUSTFLOAT fHslider6;
	FAUSTFLOAT fHslider7;
	float fRec3[2];
	FAUSTFLOAT fHslider8;
	float fConst6;
	float fRec4[2];
	float fConst7;
	float fRec5[2];
	float fConst8;
	float fRec6[2];
	float fConst9;
	float fRec7[2];
	float fConst10;
	float fRec8[2];
	float fConst11;
	float fRec9[2];
	float fConst12;
	float fRec10[2];
	float fConst13;
	float fRec11[2];
	float fConst14;
	float fRec12[2];
	FAUSTFLOAT fHslider9;
	float fRec13[2];
	float fConst15;
	float fRec14[2];
	float fRec15[2];
	float fConst16;
	float fRec16[2];
	int iRec18[2];
	float fConst17;
	float fRec19[2];
	float fRec17[2];
	float fConst18;
	float fConst19;
	float fRec20[2];
	float fRec0[2];
	float fConst20;
	float fRec21[2];
	
 public:
	FnaTomDsp() {
	}
	
	FnaTomDsp(const FnaTomDsp&) = default;
	
	virtual ~FnaTomDsp() = default;
	
	FnaTomDsp& operator=(const FnaTomDsp&) = default;
	
	void metadata(Meta* m) { 
		m->declare("author", "Future Native Audio");
		m->declare("compile_options", "-a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaTomDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1");
		m->declare("copyright", "Future Native Audio 2026");
		m->declare("description", "a two-headed tom: the batter head's membrane modes with a settling pitch, the resonant head swelling in a little above or below it so the two beat, a mallet-to-stick knob and damping.");
		m->declare("filename", "fna-tom.dsp");
		m->declare("fna_note_step", "0.25");
		m->declare("fna_pool_sustains", "0");
		m->declare("license", "Future Native Audio, all rights reserved (own work; no Faust library used)");
		m->declare("name", "Tom");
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
		fConst3 = 4.4e+02f / fConst0;
		fConst4 = std::exp(-(172.69388f / fConst0));
		fConst5 = 10.6273155f / fConst0;
		fConst6 = 699.6f / fConst0;
		fConst7 = 17.712193f / fConst0;
		fConst8 = 941.6f / fConst0;
		fConst9 = 23.616257f / fConst0;
		fConst10 = 1012.0f / fConst0;
		fConst11 = 26.568289f / fConst0;
		fConst12 = 1166.0f / fConst0;
		fConst13 = 35.424385f / fConst0;
		fConst14 = std::exp(-(460.517f / fConst0));
		fConst15 = 9.241144f / fConst0;
		fConst16 = 16.80208f / fConst0;
		fConst17 = std::exp(-(2302.585f / fConst0));
		fConst18 = std::exp(-(6.2831855f * (std::min<float>(1.5e+03f, fConst2) / fConst0)));
		fConst19 = 1.0f - fConst18;
		fConst20 = 6.907755f / fConst0;
	}
	
	virtual void instanceResetUserInterface() {
		fHslider0 = static_cast<FAUSTFLOAT>(1.1e+02f);
		fHslider1 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider2 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider3 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider4 = static_cast<FAUSTFLOAT>(48.0f);
		fHslider5 = static_cast<FAUSTFLOAT>(5e+01f);
		fHslider6 = static_cast<FAUSTFLOAT>(4e+01f);
		fHslider7 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider8 = static_cast<FAUSTFLOAT>(4e+01f);
		fHslider9 = static_cast<FAUSTFLOAT>(72.0f);
	}
	
	virtual void instanceClear() {
		for (int l0 = 0; l0 < 2; l0 = faust_wrap_add(l0, 1)) {
			iVec0[l0] = 0;
		}
		for (int l1 = 0; l1 < 2; l1 = faust_wrap_add(l1, 1)) {
			fRec2[l1] = 0.0f;
		}
		for (int l2 = 0; l2 < 2; l2 = faust_wrap_add(l2, 1)) {
			fRec1[l2] = 0.0f;
		}
		for (int l3 = 0; l3 < 2; l3 = faust_wrap_add(l3, 1)) {
			fRec3[l3] = 0.0f;
		}
		for (int l4 = 0; l4 < 2; l4 = faust_wrap_add(l4, 1)) {
			fRec4[l4] = 0.0f;
		}
		for (int l5 = 0; l5 < 2; l5 = faust_wrap_add(l5, 1)) {
			fRec5[l5] = 0.0f;
		}
		for (int l6 = 0; l6 < 2; l6 = faust_wrap_add(l6, 1)) {
			fRec6[l6] = 0.0f;
		}
		for (int l7 = 0; l7 < 2; l7 = faust_wrap_add(l7, 1)) {
			fRec7[l7] = 0.0f;
		}
		for (int l8 = 0; l8 < 2; l8 = faust_wrap_add(l8, 1)) {
			fRec8[l8] = 0.0f;
		}
		for (int l9 = 0; l9 < 2; l9 = faust_wrap_add(l9, 1)) {
			fRec9[l9] = 0.0f;
		}
		for (int l10 = 0; l10 < 2; l10 = faust_wrap_add(l10, 1)) {
			fRec10[l10] = 0.0f;
		}
		for (int l11 = 0; l11 < 2; l11 = faust_wrap_add(l11, 1)) {
			fRec11[l11] = 0.0f;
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
			iRec18[l17] = 0;
		}
		for (int l18 = 0; l18 < 2; l18 = faust_wrap_add(l18, 1)) {
			fRec19[l18] = 0.0f;
		}
		for (int l19 = 0; l19 < 2; l19 = faust_wrap_add(l19, 1)) {
			fRec17[l19] = 0.0f;
		}
		for (int l20 = 0; l20 < 2; l20 = faust_wrap_add(l20, 1)) {
			fRec20[l20] = 0.0f;
		}
		for (int l21 = 0; l21 < 2; l21 = faust_wrap_add(l21, 1)) {
			fRec0[l21] = 0.0f;
		}
		for (int l22 = 0; l22 < 2; l22 = faust_wrap_add(l22, 1)) {
			fRec21[l22] = 0.0f;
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
	
	virtual FnaTomDsp* clone() {
		return new FnaTomDsp(*this);
	}
	
	virtual int getSampleRate() {
		return fSampleRate;
	}
	
	virtual void buildUserInterface(UI* ui_interface) {
		ui_interface->openVerticalBox("Tom");
		ui_interface->declare(&fHslider6, "group", "Amp");
		ui_interface->addHorizontalSlider("damp", &fHslider6, FAUSTFLOAT(4e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider7, "group", "Amp");
		ui_interface->addHorizontalSlider("dec", &fHslider7, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("drop", &fHslider5, FAUSTFLOAT(5e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider2, "group", "Amp");
		ui_interface->addHorizontalSlider("lvl", &fHslider2, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("mall", &fHslider8, FAUSTFLOAT(4e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("ptch", &fHslider4, FAUSTFLOAT(48.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("split", &fHslider9, FAUSTFLOAT(72.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("tone", &fHslider0, FAUSTFLOAT(1.1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("trig", &fHslider3, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("vel", &fHslider1, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->closeBox();
	}
	
	virtual void compute(int count, FAUSTFLOAT** RESTRICT inputs, FAUSTFLOAT** RESTRICT outputs) {
		FAUSTFLOAT* output0 = outputs[0];
		FAUSTFLOAT* output1 = outputs[1];
		float fSlow0 = std::exp(-(fConst1 * std::min<float>(2e+02f * std::pow(2.0f, 0.051968504f * static_cast<float>(fHslider0)), fConst2)));
		float fSlow1 = 0.007110236f * static_cast<float>(fHslider1) * (1.0f - fSlow0) * std::pow(0.007874016f * static_cast<float>(fHslider2), 1.5f);
		int iSlow2 = static_cast<float>(fHslider3) > 0.0f;
		float fSlow3 = std::pow(2.0f, 0.083333336f * (0.25f * static_cast<float>(fHslider4) + -36.0f));
		float fSlow4 = fConst3 * fSlow3;
		float fSlow5 = 0.0015748031f * static_cast<float>(fHslider5);
		float fSlow6 = std::pow(0.2f, 0.007874016f * static_cast<float>(fHslider6)) * std::pow(2.0f, 0.03125f * (static_cast<float>(fHslider7) + -64.0f));
		float fSlow7 = std::exp(-(fConst5 / fSlow6));
		float fSlow8 = static_cast<float>(fHslider8);
		float fSlow9 = 0.007086614f * fSlow8 + 0.3f;
		float fSlow10 = fConst6 * fSlow3;
		float fSlow11 = std::exp(-(fConst7 / fSlow6));
		float fSlow12 = fConst8 * fSlow3;
		float fSlow13 = std::exp(-(fConst9 / fSlow6));
		float fSlow14 = fConst10 * fSlow3;
		float fSlow15 = std::exp(-(fConst11 / fSlow6));
		float fSlow16 = fConst12 * fSlow3;
		float fSlow17 = std::exp(-(fConst13 / fSlow6));
		float fSlow18 = fSlow3 * std::pow(2.0f, 0.0026041667f * (static_cast<float>(fHslider9) + -64.0f));
		float fSlow19 = fConst3 * fSlow18;
		float fSlow20 = std::exp(-(fConst15 / fSlow6));
		float fSlow21 = 0.2f * fSlow9;
		float fSlow22 = fConst6 * fSlow18;
		float fSlow23 = std::exp(-(fConst16 / fSlow6));
		float fSlow24 = 3.100006e-05f * FnaTomDsp_faustpower2_f(fSlow8) + 0.02f;
		float fSlow25 = std::exp(-(fConst1 * std::min<float>(7e+02f * std::pow(2.0f, 0.036220472f * fSlow8), fConst2)));
		float fSlow26 = 4.656613e-10f * (1.0f - fSlow25);
		float fSlow27 = std::exp(-(fConst20 / (0.78f * fSlow6 + 0.1f)));
		for (int i0 = 0; i0 < count; i0 = faust_wrap_add(i0, 1)) {
			iVec0[0] = iSlow2;
			int iTemp0 = (faust_wrap_sub(iSlow2, iVec0[1])) > 0;
			float fTemp1 = ((iTemp0) ? 1.0f : fConst4 * fRec2[1]);
			fRec2[0] = ((std::fabs(fTemp1) > 1.1754944e-38f) ? fTemp1 : 0.0f);
			float fTemp2 = 1.0f + fSlow5 * fRec2[0];
			float fTemp3 = fRec1[1] + fSlow4 * fTemp2;
			float fTemp4 = ((iTemp0) ? 0.05f : fTemp3 - std::floor(fTemp3));
			fRec1[0] = ((std::fabs(fTemp4) > 1.1754944e-38f) ? fTemp4 : 0.0f);
			float fTemp5 = ((iTemp0) ? 1.0f : fSlow7 * fRec3[1]);
			fRec3[0] = ((std::fabs(fTemp5) > 1.1754944e-38f) ? fTemp5 : 0.0f);
			float fTemp6 = fRec4[1] + fSlow10 * fTemp2;
			float fTemp7 = ((iTemp0) ? 0.05f : fTemp6 - std::floor(fTemp6));
			fRec4[0] = ((std::fabs(fTemp7) > 1.1754944e-38f) ? fTemp7 : 0.0f);
			float fTemp8 = ((iTemp0) ? 1.0f : fSlow11 * fRec5[1]);
			fRec5[0] = ((std::fabs(fTemp8) > 1.1754944e-38f) ? fTemp8 : 0.0f);
			float fTemp9 = fRec6[1] + fSlow12 * fTemp2;
			float fTemp10 = ((iTemp0) ? 0.05f : fTemp9 - std::floor(fTemp9));
			fRec6[0] = ((std::fabs(fTemp10) > 1.1754944e-38f) ? fTemp10 : 0.0f);
			float fTemp11 = ((iTemp0) ? 1.0f : fSlow13 * fRec7[1]);
			fRec7[0] = ((std::fabs(fTemp11) > 1.1754944e-38f) ? fTemp11 : 0.0f);
			float fTemp12 = fRec8[1] + fSlow14 * fTemp2;
			float fTemp13 = ((iTemp0) ? 0.05f : fTemp12 - std::floor(fTemp12));
			fRec8[0] = ((std::fabs(fTemp13) > 1.1754944e-38f) ? fTemp13 : 0.0f);
			float fTemp14 = ((iTemp0) ? 1.0f : fSlow15 * fRec9[1]);
			fRec9[0] = ((std::fabs(fTemp14) > 1.1754944e-38f) ? fTemp14 : 0.0f);
			float fTemp15 = fRec10[1] + fSlow16 * fTemp2;
			float fTemp16 = ((iTemp0) ? 0.05f : fTemp15 - std::floor(fTemp15));
			fRec10[0] = ((std::fabs(fTemp16) > 1.1754944e-38f) ? fTemp16 : 0.0f);
			float fTemp17 = ((iTemp0) ? 1.0f : fSlow17 * fRec11[1]);
			fRec11[0] = ((std::fabs(fTemp17) > 1.1754944e-38f) ? fTemp17 : 0.0f);
			float fTemp18 = ((iTemp0) ? 1.0f : fConst14 * fRec12[1]);
			fRec12[0] = ((std::fabs(fTemp18) > 1.1754944e-38f) ? fTemp18 : 0.0f);
			float fTemp19 = fRec13[1] + fSlow19 * fTemp2;
			float fTemp20 = ((iTemp0) ? 0.05f : fTemp19 - std::floor(fTemp19));
			fRec13[0] = ((std::fabs(fTemp20) > 1.1754944e-38f) ? fTemp20 : 0.0f);
			float fTemp21 = ((iTemp0) ? 1.0f : fSlow20 * fRec14[1]);
			fRec14[0] = ((std::fabs(fTemp21) > 1.1754944e-38f) ? fTemp21 : 0.0f);
			float fTemp22 = fRec15[1] + fSlow22 * fTemp2;
			float fTemp23 = ((iTemp0) ? 0.05f : fTemp22 - std::floor(fTemp22));
			fRec15[0] = ((std::fabs(fTemp23) > 1.1754944e-38f) ? fTemp23 : 0.0f);
			float fTemp24 = ((iTemp0) ? 1.0f : fSlow23 * fRec16[1]);
			fRec16[0] = ((std::fabs(fTemp24) > 1.1754944e-38f) ? fTemp24 : 0.0f);
			iRec18[0] = faust_wrap_add(12345, faust_wrap_mul(1103515245, iRec18[1]));
			float fTemp25 = ((iTemp0) ? 1.0f : fConst17 * fRec19[1]);
			fRec19[0] = ((std::fabs(fTemp25) > 1.1754944e-38f) ? fTemp25 : 0.0f);
			float fTemp26 = fSlow25 * fRec17[1] + fSlow26 * static_cast<float>(iRec18[0]) * fRec19[0];
			fRec17[0] = ((std::fabs(fTemp26) > 1.1754944e-38f) ? fTemp26 : 0.0f);
			float fTemp27 = fConst18 * fRec20[1] + fConst19 * fRec17[0];
			fRec20[0] = ((std::fabs(fTemp27) > 1.1754944e-38f) ? fTemp27 : 0.0f);
			float fTemp28 = fSlow0 * fRec0[1] + fSlow1 * (0.45f * (std::sin(6.2831855f * fRec1[0]) * fRec3[0] + fSlow9 * (0.42f * std::sin(6.2831855f * fRec4[0]) * fRec5[0] + 0.24f * std::sin(6.2831855f * fRec6[0]) * fRec7[0] + 0.2f * std::sin(6.2831855f * fRec8[0]) * fRec9[0] + 0.12f * std::sin(6.2831855f * fRec10[0]) * fRec11[0]) + (1.0f - fRec12[0]) * (0.75f * std::sin(6.2831855f * fRec13[0]) * fRec14[0] + fSlow21 * std::sin(6.2831855f * fRec15[0]) * fRec16[0])) + fSlow24 * (fRec17[0] - fRec20[0]));
			fRec0[0] = ((std::fabs(fTemp28) > 1.1754944e-38f) ? fTemp28 : 0.0f);
			output0[i0] = static_cast<FAUSTFLOAT>(fRec0[0]);
			float fTemp29 = ((iTemp0) ? 1.0f : fSlow27 * fRec21[1]);
			fRec21[0] = ((std::fabs(fTemp29) > 1.1754944e-38f) ? fTemp29 : 0.0f);
			output1[i0] = static_cast<FAUSTFLOAT>(fRec21[0]);
			iVec0[1] = iVec0[0];
			fRec2[1] = fRec2[0];
			fRec1[1] = fRec1[0];
			fRec3[1] = fRec3[0];
			fRec4[1] = fRec4[0];
			fRec5[1] = fRec5[0];
			fRec6[1] = fRec6[0];
			fRec7[1] = fRec7[0];
			fRec8[1] = fRec8[0];
			fRec9[1] = fRec9[0];
			fRec10[1] = fRec10[0];
			fRec11[1] = fRec11[0];
			fRec12[1] = fRec12[0];
			fRec13[1] = fRec13[0];
			fRec14[1] = fRec14[0];
			fRec15[1] = fRec15[0];
			fRec16[1] = fRec16[0];
			iRec18[1] = iRec18[0];
			fRec19[1] = fRec19[0];
			fRec17[1] = fRec17[0];
			fRec20[1] = fRec20[0];
			fRec0[1] = fRec0[0];
			fRec21[1] = fRec21[0];
		}
	}

};
}

#endif
