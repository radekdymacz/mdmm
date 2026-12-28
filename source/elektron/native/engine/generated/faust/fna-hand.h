/* ------------------------------------------------------------
author: "Future Native Audio"
copyright: "Future Native Audio 2026"
license: "Future Native Audio, all rights reserved (own work; no Faust library used)"
name: "Hand drums"
Code generated with Faust 2.88.0 (https://faust.grame.fr)
Compilation options: -a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaHandDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1
------------------------------------------------------------ */

#ifndef  __FnaHandDsp_H__
#define  __FnaHandDsp_H__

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
#define FAUSTCLASS FnaHandDsp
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


class FnaHandDsp : public dsp {
	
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
	FAUSTFLOAT fHslider5;
	float fConst3;
	float fConst4;
	FAUSTFLOAT fHslider6;
	FAUSTFLOAT fHslider7;
	FAUSTFLOAT fHslider8;
	int iVec0[2];
	float fConst5;
	float fRec2[2];
	float fRec4[2];
	float fRec3[2];
	float fRec1[3];
	float fRec5[3];
	float fRec6[3];
	float fRec7[3];
	float fRec8[3];
	float fRec9[3];
	FAUSTFLOAT fHslider9;
	float fRec10[3];
	int iRec12[2];
	float fConst6;
	float fRec13[2];
	float fConst7;
	float fConst8;
	float fRec14[2];
	float fRec11[2];
	float fConst9;
	float fConst10;
	float fConst11;
	float fConst12;
	float fRec17[2];
	float fRec16[2];
	float fRec15[2];
	float fRec0[2];
	float fRec18[2];
	
 public:
	FnaHandDsp() {
	}
	
	FnaHandDsp(const FnaHandDsp&) = default;
	
	virtual ~FnaHandDsp() = default;
	
	FnaHandDsp& operator=(const FnaHandDsp&) = default;
	
	void metadata(Meta* m) { 
		m->declare("author", "Future Native Audio");
		m->declare("compile_options", "-a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaHandDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1");
		m->declare("copyright", "Future Native Audio 2026");
		m->declare("description", "djembe, conga and bongo played by hand: a circular-membrane mode bank under a bass, tone or slap stroke, with a shell resonance and a damping hand; pitch follows the note.");
		m->declare("filename", "fna-hand.dsp");
		m->declare("fna_note_step", "0.5");
		m->declare("fna_pool_sustains", "0");
		m->declare("license", "Future Native Audio, all rights reserved (own work; no Faust library used)");
		m->declare("name", "Hand drums");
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
		fConst3 = 0.42f * fConst0;
		fConst4 = 6.907755f / fConst0;
		fConst5 = std::exp(-(115.12925f / fConst0));
		fConst6 = std::exp(-(575.64624f / fConst0));
		fConst7 = std::exp(-(6.2831855f * (std::min<float>(1.5e+03f, fConst2) / fConst0)));
		fConst8 = 4.656613e-10f * (1.0f - fConst7);
		fConst9 = std::exp(-(6.2831855f * (std::min<float>(1.8e+02f, fConst2) / fConst0)));
		fConst10 = 1.0f - fConst9;
		fConst11 = 4.656613e-10f * fConst10;
		fConst12 = std::exp(-(345.38776f / fConst0));
	}
	
	virtual void instanceResetUserInterface() {
		fHslider0 = static_cast<FAUSTFLOAT>(96.0f);
		fHslider1 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider2 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider3 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider4 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider5 = static_cast<FAUSTFLOAT>(7e+01f);
		fHslider6 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider7 = static_cast<FAUSTFLOAT>(1e+01f);
		fHslider8 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider9 = static_cast<FAUSTFLOAT>(64.0f);
	}
	
	virtual void instanceClear() {
		for (int l0 = 0; l0 < 2; l0 = faust_wrap_add(l0, 1)) {
			iVec0[l0] = 0;
		}
		for (int l1 = 0; l1 < 2; l1 = faust_wrap_add(l1, 1)) {
			fRec2[l1] = 0.0f;
		}
		for (int l2 = 0; l2 < 2; l2 = faust_wrap_add(l2, 1)) {
			fRec4[l2] = 0.0f;
		}
		for (int l3 = 0; l3 < 2; l3 = faust_wrap_add(l3, 1)) {
			fRec3[l3] = 0.0f;
		}
		for (int l4 = 0; l4 < 3; l4 = faust_wrap_add(l4, 1)) {
			fRec1[l4] = 0.0f;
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
		for (int l8 = 0; l8 < 3; l8 = faust_wrap_add(l8, 1)) {
			fRec8[l8] = 0.0f;
		}
		for (int l9 = 0; l9 < 3; l9 = faust_wrap_add(l9, 1)) {
			fRec9[l9] = 0.0f;
		}
		for (int l10 = 0; l10 < 3; l10 = faust_wrap_add(l10, 1)) {
			fRec10[l10] = 0.0f;
		}
		for (int l11 = 0; l11 < 2; l11 = faust_wrap_add(l11, 1)) {
			iRec12[l11] = 0;
		}
		for (int l12 = 0; l12 < 2; l12 = faust_wrap_add(l12, 1)) {
			fRec13[l12] = 0.0f;
		}
		for (int l13 = 0; l13 < 2; l13 = faust_wrap_add(l13, 1)) {
			fRec14[l13] = 0.0f;
		}
		for (int l14 = 0; l14 < 2; l14 = faust_wrap_add(l14, 1)) {
			fRec11[l14] = 0.0f;
		}
		for (int l15 = 0; l15 < 2; l15 = faust_wrap_add(l15, 1)) {
			fRec17[l15] = 0.0f;
		}
		for (int l16 = 0; l16 < 2; l16 = faust_wrap_add(l16, 1)) {
			fRec16[l16] = 0.0f;
		}
		for (int l17 = 0; l17 < 2; l17 = faust_wrap_add(l17, 1)) {
			fRec15[l17] = 0.0f;
		}
		for (int l18 = 0; l18 < 2; l18 = faust_wrap_add(l18, 1)) {
			fRec0[l18] = 0.0f;
		}
		for (int l19 = 0; l19 < 2; l19 = faust_wrap_add(l19, 1)) {
			fRec18[l19] = 0.0f;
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
	
	virtual FnaHandDsp* clone() {
		return new FnaHandDsp(*this);
	}
	
	virtual int getSampleRate() {
		return fSampleRate;
	}
	
	virtual void buildUserInterface(UI* ui_interface) {
		ui_interface->openVerticalBox("Hand drums");
		ui_interface->addHorizontalSlider("body", &fHslider9, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("damp", &fHslider7, FAUSTFLOAT(1e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider6, "group", "Amp");
		ui_interface->addHorizontalSlider("dec", &fHslider6, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider2, "group", "Amp");
		ui_interface->addHorizontalSlider("lvl", &fHslider2, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("ptch", &fHslider5, FAUSTFLOAT(7e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("strk", &fHslider4, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("tone", &fHslider0, FAUSTFLOAT(96.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("trig", &fHslider8, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("type", &fHslider3, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("vel", &fHslider1, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->closeBox();
	}
	
	virtual void compute(int count, FAUSTFLOAT** RESTRICT inputs, FAUSTFLOAT** RESTRICT outputs) {
		FAUSTFLOAT* output0 = outputs[0];
		FAUSTFLOAT* output1 = outputs[1];
		float fSlow0 = std::exp(-(fConst1 * std::min<float>(2e+02f * std::pow(2.0f, 0.051968504f * static_cast<float>(fHslider0)), fConst2)));
		float fSlow1 = static_cast<float>(fHslider1);
		int iSlow2 = std::min<int>(static_cast<int>(0.023255814f * static_cast<float>(fHslider3)), 2);
		float fSlow3 = static_cast<float>(iSlow2 == 0);
		float fSlow4 = static_cast<float>(iSlow2 == 1);
		float fSlow5 = fSlow3 + fSlow4;
		float fSlow6 = static_cast<float>(iSlow2 == 2);
		float fSlow7 = 0.015748031f * static_cast<float>(fHslider4);
		float fSlow8 = std::max<float>(1.0f - fSlow7, 0.0f);
		float fSlow9 = std::max<float>(fSlow7 + -1.0f, 0.0f);
		float fSlow10 = 0.003937008f * fSlow1 * (1.0f - fSlow0) * std::pow(0.007874016f * static_cast<float>(fHslider2), 1.5f) * (0.612f * fSlow5 + 0.633f * fSlow6) * (1.0f - (fSlow8 * (1.0f - (2.6f * fSlow3 + 2.9f * fSlow4 + 3.35f * fSlow6)) + 0.28f * fSlow9));
		float fSlow11 = 1.0f - (fSlow8 + fSlow9);
		float fSlow12 = 0.12f * fSlow11;
		float fSlow13 = std::pow(2.0f, 0.083333336f * (0.5f * static_cast<float>(fHslider5) + -45.0f));
		float fSlow14 = 1.0f - fSlow8;
		float fSlow15 = fSlow13 * std::pow(1.594f, -fSlow14);
		float fSlow16 = (fSlow12 + fSlow8 + 0.04f * fSlow9) * static_cast<float>((484.0f * fSlow15) < fConst3);
		float fSlow17 = std::pow(2.0f, 0.03125f * (static_cast<float>(fHslider6) + -64.0f));
		float fSlow18 = std::pow(0.08f, 0.007874016f * static_cast<float>(fHslider7));
		float fSlow19 = 0.45f * fSlow3;
		float fSlow20 = fSlow17 * fSlow18 * (fSlow19 + 0.9f * fSlow4 + 0.35f * fSlow6);
		float fSlow21 = 1.0f - 0.45f * fSlow9;
		float fSlow22 = std::exp(-(fConst4 / std::max<float>(fSlow20 * (fSlow8 * (1.4f * fSlow3 + 1.3f * fSlow4 + 1.1f * fSlow6) + 0.5f * fSlow14) * fSlow21, 0.01f)));
		float fSlow23 = 4.4e+02f * fSlow15;
		float fSlow24 = 0.07f * fSlow8 + 0.025f * fSlow14;
		int iSlow25 = static_cast<float>(fHslider8) > 0.0f;
		float fSlow26 = std::exp(-(fConst1 * std::min<float>(std::exp(7.3132205f * fSlow11 + 5.768321f * fSlow8 + 8.699514f * fSlow9) * std::pow(2.0f, 0.009448819f * (fSlow1 + -1e+02f)), fConst2)));
		float fSlow27 = 1.0f - fSlow26;
		float fSlow28 = (1.0f - (0.88f * fSlow8 + 0.45f * fSlow9)) * static_cast<float>((771.496f * fSlow15) < fConst3);
		float fSlow29 = fSlow20 * fSlow21;
		float fSlow30 = std::exp(-(fConst4 / std::max<float>(fSlow29, 0.01f)));
		float fSlow31 = 701.36f * fSlow15;
		float fSlow32 = fSlow5 + 1.07f * fSlow6;
		float fSlow33 = fSlow15 * (0.542f * fSlow32 + 1.594f);
		float fSlow34 = (0.6f * fSlow11 + 0.06f * fSlow8 + 0.85f * fSlow9) * static_cast<float>((484.0f * fSlow33) < fConst3);
		float fSlow35 = std::exp(-(fConst4 / std::max<float>(0.7f * fSlow29, 0.01f)));
		float fSlow36 = 4.4e+02f * fSlow33;
		float fSlow37 = fSlow15 * (0.702f * fSlow32 + 1.594f);
		float fSlow38 = (0.18f * fSlow11 + 0.45f * fSlow8 + 0.2f * fSlow9) * static_cast<float>((484.0f * fSlow37) < fConst3);
		float fSlow39 = std::exp(-(fConst4 / std::max<float>(0.6f * fSlow29, 0.01f)));
		float fSlow40 = 4.4e+02f * fSlow37;
		float fSlow41 = fSlow15 * (1.059f * fSlow32 + 1.594f);
		float fSlow42 = (0.5f * fSlow11 + fSlow9 + 0.03f * fSlow8) * static_cast<float>((484.0f * fSlow41) < fConst3);
		float fSlow43 = std::exp(-(fConst4 / std::max<float>(0.45f * fSlow29, 0.01f)));
		float fSlow44 = 4.4e+02f * fSlow41;
		float fSlow45 = fSlow15 * (1.324f * fSlow32 + 1.594f);
		float fSlow46 = (0.3f * fSlow11 + 0.08f * fSlow8 + 0.8f * fSlow9) * static_cast<float>((484.0f * fSlow45) < fConst3);
		float fSlow47 = std::exp(-(fConst4 / std::max<float>(0.35f * fSlow29, 0.01f)));
		float fSlow48 = 4.4e+02f * fSlow45;
		float fSlow49 = 0.15f * fSlow6;
		float fSlow50 = 0.009448819f * static_cast<float>(fHslider9) * (fSlow49 + fSlow3 + 0.6f * fSlow4) * (0.25f * fSlow11 + fSlow8 + 0.05f * fSlow9);
		float fSlow51 = std::exp(-(fConst4 / ((fSlow19 + 0.5f * fSlow4 + fSlow49) * fSlow17 * fSlow18)));
		float fSlow52 = 4.4e+02f * fSlow13 * (0.52f * fSlow3 + 0.62f * fSlow4 + 0.7f * fSlow6) * (1.0f - 0.38f * fSlow14);
		float fSlow53 = fSlow12 + 1.2f * fSlow9;
		float fSlow54 = std::exp(-(fConst1 * std::min<float>(2.0f * (2.8e+03f * fSlow3 + 2.3e+03f * fSlow4 + 4.2e+03f * fSlow6), fConst2)));
		float fSlow55 = 1.0f - fSlow54;
		float fSlow56 = 5.0f * fSlow8;
		float fSlow57 = std::exp(-(fConst4 / (1.5f * fSlow20 + 0.05f)));
		for (int i0 = 0; i0 < count; i0 = faust_wrap_add(i0, 1)) {
			iVec0[0] = iSlow25;
			int iTemp0 = (faust_wrap_sub(iSlow25, iVec0[1])) > 0;
			float fTemp1 = ((iTemp0) ? 1.0f : fConst5 * fRec2[1]);
			fRec2[0] = ((std::fabs(fTemp1) > 1.1754944e-38f) ? fTemp1 : 0.0f);
			float fTemp2 = 1.0f + fSlow24 * fRec2[0];
			float fTemp3 = fConst1 * std::min<float>(fSlow23 * fTemp2, fConst2);
			float fTemp4 = fSlow27 * static_cast<float>(iTemp0) + fSlow26 * fRec4[1];
			fRec4[0] = ((std::fabs(fTemp4) > 1.1754944e-38f) ? fTemp4 : 0.0f);
			float fTemp5 = fSlow26 * fRec3[1] + fSlow27 * fRec4[0];
			fRec3[0] = ((std::fabs(fTemp5) > 1.1754944e-38f) ? fTemp5 : 0.0f);
			float fTemp6 = fSlow22 * (2.0f * fRec1[1] * std::cos(fTemp3) - fSlow22 * fRec1[2]) + fRec3[0] * std::sin(fTemp3);
			fRec1[0] = ((std::fabs(fTemp6) > 1.1754944e-38f) ? fTemp6 : 0.0f);
			float fTemp7 = fConst1 * std::min<float>(fSlow31 * fTemp2, fConst2);
			float fTemp8 = fSlow30 * (2.0f * fRec5[1] * std::cos(fTemp7) - fSlow30 * fRec5[2]) + fRec3[0] * std::sin(fTemp7);
			fRec5[0] = ((std::fabs(fTemp8) > 1.1754944e-38f) ? fTemp8 : 0.0f);
			float fTemp9 = fConst1 * std::min<float>(fSlow36 * fTemp2, fConst2);
			float fTemp10 = fSlow35 * (2.0f * fRec6[1] * std::cos(fTemp9) - fSlow35 * fRec6[2]) + fRec3[0] * std::sin(fTemp9);
			fRec6[0] = ((std::fabs(fTemp10) > 1.1754944e-38f) ? fTemp10 : 0.0f);
			float fTemp11 = fConst1 * std::min<float>(fSlow40 * fTemp2, fConst2);
			float fTemp12 = fSlow39 * (2.0f * fRec7[1] * std::cos(fTemp11) - fSlow39 * fRec7[2]) + fRec3[0] * std::sin(fTemp11);
			fRec7[0] = ((std::fabs(fTemp12) > 1.1754944e-38f) ? fTemp12 : 0.0f);
			float fTemp13 = fConst1 * std::min<float>(fSlow44 * fTemp2, fConst2);
			float fTemp14 = fSlow43 * (2.0f * fRec8[1] * std::cos(fTemp13) - fSlow43 * fRec8[2]) + fRec3[0] * std::sin(fTemp13);
			fRec8[0] = ((std::fabs(fTemp14) > 1.1754944e-38f) ? fTemp14 : 0.0f);
			float fTemp15 = fConst1 * std::min<float>(fSlow48 * fTemp2, fConst2);
			float fTemp16 = fSlow47 * (2.0f * fRec9[1] * std::cos(fTemp15) - fSlow47 * fRec9[2]) + fRec3[0] * std::sin(fTemp15);
			fRec9[0] = ((std::fabs(fTemp16) > 1.1754944e-38f) ? fTemp16 : 0.0f);
			float fTemp17 = fConst1 * std::min<float>(fSlow52 * fTemp2, fConst2);
			float fTemp18 = fSlow51 * (2.0f * fRec10[1] * std::cos(fTemp17) - fSlow51 * fRec10[2]) + fRec3[0] * std::sin(fTemp17);
			fRec10[0] = ((std::fabs(fTemp18) > 1.1754944e-38f) ? fTemp18 : 0.0f);
			iRec12[0] = faust_wrap_add(12345, faust_wrap_mul(1103515245, iRec12[1]));
			float fTemp19 = static_cast<float>(iRec12[0]);
			float fTemp20 = ((iTemp0) ? 1.0f : fConst6 * fRec13[1]);
			fRec13[0] = ((std::fabs(fTemp20) > 1.1754944e-38f) ? fTemp20 : 0.0f);
			float fTemp21 = fTemp19 * fRec13[0];
			float fTemp22 = fConst7 * fRec14[1] + fConst8 * fTemp21;
			fRec14[0] = ((std::fabs(fTemp22) > 1.1754944e-38f) ? fTemp22 : 0.0f);
			float fTemp23 = fSlow54 * fRec11[1] + fSlow55 * (4.656613e-10f * fTemp21 - fRec14[0]);
			fRec11[0] = ((std::fabs(fTemp23) > 1.1754944e-38f) ? fTemp23 : 0.0f);
			float fTemp24 = ((iTemp0) ? 1.0f : fConst12 * fRec17[1]);
			fRec17[0] = ((std::fabs(fTemp24) > 1.1754944e-38f) ? fTemp24 : 0.0f);
			float fTemp25 = fConst9 * fRec16[1] + fConst11 * fTemp19 * fRec17[0];
			fRec16[0] = ((std::fabs(fTemp25) > 1.1754944e-38f) ? fTemp25 : 0.0f);
			float fTemp26 = fConst9 * fRec15[1] + fConst10 * fRec16[0];
			fRec15[0] = ((std::fabs(fTemp26) > 1.1754944e-38f) ? fTemp26 : 0.0f);
			float fTemp27 = fSlow0 * fRec0[1] + fSlow10 * (fSlow16 * fRec1[0] + fSlow28 * fRec5[0] + fSlow34 * fRec6[0] + fSlow38 * fRec7[0] + fSlow42 * fRec8[0] + fSlow46 * fRec9[0] + fSlow50 * fRec10[0] + fSlow53 * fRec11[0] + fSlow56 * fRec15[0]);
			fRec0[0] = ((std::fabs(fTemp27) > 1.1754944e-38f) ? fTemp27 : 0.0f);
			output0[i0] = static_cast<FAUSTFLOAT>(fRec0[0]);
			float fTemp28 = ((iTemp0) ? 1.0f : fSlow57 * fRec18[1]);
			fRec18[0] = ((std::fabs(fTemp28) > 1.1754944e-38f) ? fTemp28 : 0.0f);
			output1[i0] = static_cast<FAUSTFLOAT>(fRec18[0]);
			iVec0[1] = iVec0[0];
			fRec2[1] = fRec2[0];
			fRec4[1] = fRec4[0];
			fRec3[1] = fRec3[0];
			fRec1[2] = fRec1[1];
			fRec1[1] = fRec1[0];
			fRec5[2] = fRec5[1];
			fRec5[1] = fRec5[0];
			fRec6[2] = fRec6[1];
			fRec6[1] = fRec6[0];
			fRec7[2] = fRec7[1];
			fRec7[1] = fRec7[0];
			fRec8[2] = fRec8[1];
			fRec8[1] = fRec8[0];
			fRec9[2] = fRec9[1];
			fRec9[1] = fRec9[0];
			fRec10[2] = fRec10[1];
			fRec10[1] = fRec10[0];
			iRec12[1] = iRec12[0];
			fRec13[1] = fRec13[0];
			fRec14[1] = fRec14[0];
			fRec11[1] = fRec11[0];
			fRec17[1] = fRec17[0];
			fRec16[1] = fRec16[0];
			fRec15[1] = fRec15[0];
			fRec0[1] = fRec0[0];
			fRec18[1] = fRec18[0];
		}
	}

};
}

#endif
