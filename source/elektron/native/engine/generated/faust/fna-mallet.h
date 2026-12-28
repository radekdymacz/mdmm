/* ------------------------------------------------------------
author: "Future Native Audio"
copyright: "Future Native Audio 2026"
license: "Future Native Audio, all rights reserved (own work; no Faust library used)"
name: "Mallet bars"
Code generated with Faust 2.88.0 (https://faust.grame.fr)
Compilation options: -a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaMalletDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1
------------------------------------------------------------ */

#ifndef  __FnaMalletDsp_H__
#define  __FnaMalletDsp_H__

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
#define FAUSTCLASS FnaMalletDsp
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


class FnaMalletDsp : public dsp {
	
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
	float fRec3[2];
	float fRec2[2];
	float fRec1[3];
	float fConst5;
	float fRec4[3];
	float fRec5[3];
	float fRec6[3];
	float fRec7[3];
	FAUSTFLOAT fHslider9;
	float fConst6;
	float fRec8[3];
	float fConst7;
	float fConst8;
	float fConst9;
	float fConst10;
	float fRec9[3];
	int iRec11[2];
	float fConst11;
	float fRec12[2];
	float fRec13[2];
	float fRec10[2];
	float fConst12;
	float fConst13;
	float fConst14;
	float fConst15;
	float fRec16[2];
	float fRec15[2];
	float fRec14[2];
	float fRec0[2];
	float fRec17[2];
	
 public:
	FnaMalletDsp() {
	}
	
	FnaMalletDsp(const FnaMalletDsp&) = default;
	
	virtual ~FnaMalletDsp() = default;
	
	FnaMalletDsp& operator=(const FnaMalletDsp&) = default;
	
	void metadata(Meta* m) { 
		m->declare("author", "Future Native Audio");
		m->declare("compile_options", "-a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaMalletDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1");
		m->declare("copyright", "Future Native Audio 2026");
		m->declare("description", "struck tuned bars: marimba, vibes, kalimba or glockenspiel, each a bank of damped bar modes under one mallet pulse with a resonator tube or box; pitch follows the note.");
		m->declare("filename", "fna-mallet.dsp");
		m->declare("fna_note_step", "0.75");
		m->declare("fna_pool_sustains", "0");
		m->declare("license", "Future Native Audio, all rights reserved (own work; no Faust library used)");
		m->declare("name", "Mallet bars");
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
		fConst5 = 7.6752834f / fConst0;
		fConst6 = 8.634694f / fConst0;
		fConst7 = std::exp(-(49.341106f / fConst0));
		fConst8 = 6.2831855f * (std::min<float>(3.3e+02f, fConst2) / fConst0);
		fConst9 = 2.0f * std::cos(fConst8);
		fConst10 = std::sin(fConst8);
		fConst11 = std::exp(-(1726.9387f / fConst0));
		fConst12 = std::exp(-(6.2831855f * (std::min<float>(2.2e+02f, fConst2) / fConst0)));
		fConst13 = 1.0f - fConst12;
		fConst14 = 4.656613e-10f * fConst13;
		fConst15 = std::exp(-(575.64624f / fConst0));
	}
	
	virtual void instanceResetUserInterface() {
		fHslider0 = static_cast<FAUSTFLOAT>(96.0f);
		fHslider1 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider2 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider3 = static_cast<FAUSTFLOAT>(16.0f);
		fHslider4 = static_cast<FAUSTFLOAT>(96.0f);
		fHslider5 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider6 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider7 = static_cast<FAUSTFLOAT>(64.0f);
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
		for (int l8 = 0; l8 < 3; l8 = faust_wrap_add(l8, 1)) {
			fRec8[l8] = 0.0f;
		}
		for (int l9 = 0; l9 < 3; l9 = faust_wrap_add(l9, 1)) {
			fRec9[l9] = 0.0f;
		}
		for (int l10 = 0; l10 < 2; l10 = faust_wrap_add(l10, 1)) {
			iRec11[l10] = 0;
		}
		for (int l11 = 0; l11 < 2; l11 = faust_wrap_add(l11, 1)) {
			fRec12[l11] = 0.0f;
		}
		for (int l12 = 0; l12 < 2; l12 = faust_wrap_add(l12, 1)) {
			fRec13[l12] = 0.0f;
		}
		for (int l13 = 0; l13 < 2; l13 = faust_wrap_add(l13, 1)) {
			fRec10[l13] = 0.0f;
		}
		for (int l14 = 0; l14 < 2; l14 = faust_wrap_add(l14, 1)) {
			fRec16[l14] = 0.0f;
		}
		for (int l15 = 0; l15 < 2; l15 = faust_wrap_add(l15, 1)) {
			fRec15[l15] = 0.0f;
		}
		for (int l16 = 0; l16 < 2; l16 = faust_wrap_add(l16, 1)) {
			fRec14[l16] = 0.0f;
		}
		for (int l17 = 0; l17 < 2; l17 = faust_wrap_add(l17, 1)) {
			fRec0[l17] = 0.0f;
		}
		for (int l18 = 0; l18 < 2; l18 = faust_wrap_add(l18, 1)) {
			fRec17[l18] = 0.0f;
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
	
	virtual FnaMalletDsp* clone() {
		return new FnaMalletDsp(*this);
	}
	
	virtual int getSampleRate() {
		return fSampleRate;
	}
	
	virtual void buildUserInterface(UI* ui_interface) {
		ui_interface->openVerticalBox("Mallet bars");
		ui_interface->declare(&fHslider6, "group", "Amp");
		ui_interface->addHorizontalSlider("dec", &fHslider6, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("hard", &fHslider7, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider2, "group", "Amp");
		ui_interface->addHorizontalSlider("lvl", &fHslider2, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("posn", &fHslider4, FAUSTFLOAT(96.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("ptch", &fHslider5, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("tone", &fHslider0, FAUSTFLOAT(96.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("trig", &fHslider8, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("tube", &fHslider9, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("type", &fHslider3, FAUSTFLOAT(16.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("vel", &fHslider1, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->closeBox();
	}
	
	virtual void compute(int count, FAUSTFLOAT** RESTRICT inputs, FAUSTFLOAT** RESTRICT outputs) {
		FAUSTFLOAT* output0 = outputs[0];
		FAUSTFLOAT* output1 = outputs[1];
		float fSlow0 = std::exp(-(fConst1 * std::min<float>(2e+02f * std::pow(2.0f, 0.051968504f * static_cast<float>(fHslider0)), fConst2)));
		float fSlow1 = static_cast<float>(fHslider1);
		int iSlow2 = std::min<int>(static_cast<int>(0.03125f * static_cast<float>(fHslider3)), 3);
		float fSlow3 = static_cast<float>(iSlow2 == 0);
		float fSlow4 = static_cast<float>(iSlow2 == 1);
		float fSlow5 = static_cast<float>(iSlow2 == 2);
		float fSlow6 = static_cast<float>(iSlow2 == 3);
		float fSlow7 = 0.003937008f * fSlow1 * (1.0f - fSlow0) * std::pow(0.007874016f * static_cast<float>(fHslider2), 1.5f) * (0.674f * fSlow3 + 0.745f * fSlow4 + 0.594f * fSlow5 + 0.683f * fSlow6);
		float fSlow8 = 0.003464567f * static_cast<float>(fHslider4) + 0.06f;
		float fSlow9 = 0.8f * std::fabs(std::sin(3.1415927f * fSlow8)) + 0.2f;
		float fSlow10 = std::pow(2.0f, 0.083333336f * (0.75f * static_cast<float>(fHslider5) + -45.0f));
		float fSlow11 = 4.4e+02f * fSlow10;
		float fSlow12 = static_cast<float>(fSlow11 < fConst3);
		float fSlow13 = 3.0f * fSlow5;
		float fSlow14 = std::max<float>(std::min<float>(std::min<float>((2.2f * fSlow3 + 6.0f * fSlow4 + fSlow13 + 4.2f * fSlow6) * std::pow(0.59460366f / fSlow10, 0.5f * (fSlow3 + fSlow4) + 0.3f * (fSlow5 + fSlow6)), 14.0f) * std::pow(2.0f, 0.03125f * (static_cast<float>(fHslider6) + -64.0f)), 25.0f), 0.05f);
		float fSlow15 = std::exp(-(fConst4 / std::max<float>(fSlow14, 0.02f)));
		float fSlow16 = fConst1 * std::min<float>(fSlow11, fConst2);
		float fSlow17 = 2.0f * std::cos(fSlow16);
		float fSlow18 = std::sin(fSlow16);
		float fSlow19 = 6.5e+03f * fSlow6;
		float fSlow20 = std::pow(2.0f, 0.03937008f * (static_cast<float>(fHslider7) + -64.0f));
		float fSlow21 = std::pow(2.0f, 0.009448819f * (fSlow1 + -1e+02f));
		float fSlow22 = std::exp(-(fConst1 * std::min<float>((2.4e+03f * fSlow3 + 3e+03f * fSlow4 + 3.2e+03f * fSlow5 + fSlow19) * fSlow20 * fSlow21, fConst2)));
		float fSlow23 = 1.0f - fSlow22;
		int iSlow24 = static_cast<float>(fHslider8) > 0.0f;
		float fSlow25 = std::exp(-(fConst5 / fSlow14));
		float fSlow26 = fConst1 * std::min<float>(441.54f * fSlow10, fConst2);
		float fSlow27 = 2.0f * std::cos(fSlow26);
		float fSlow28 = std::sin(fSlow26);
		float fSlow29 = 0.02f * fSlow5;
		float fSlow30 = 0.1f * fSlow3;
		float fSlow31 = 4.4e+02f * fSlow10 * (19.0f * fSlow3 + 18.5f * fSlow4 + 34.4f * fSlow5 + 8.933f * fSlow6);
		float fSlow32 = (fSlow29 + fSlow30 + 0.04f * fSlow4 + 0.35f * fSlow6) * (0.8f * std::fabs(std::sin(12.566371f * fSlow8)) + 0.2f) * static_cast<float>(fSlow31 < fConst3);
		float fSlow33 = std::exp(-(fConst4 / std::max<float>(fSlow14 * (0.04f * fSlow3 + 0.06f * fSlow4 + fSlow29 + 0.18f * fSlow6), 0.02f)));
		float fSlow34 = fConst1 * std::min<float>(fSlow31, fConst2);
		float fSlow35 = 2.0f * std::cos(fSlow34);
		float fSlow36 = std::sin(fSlow34);
		float fSlow37 = 0.35f * fSlow4;
		float fSlow38 = 4.4e+02f * fSlow10 * (3.97f * fSlow3 + 3.99f * fSlow4 + 6.267f * fSlow5 + 2.756f * fSlow6);
		float fSlow39 = (0.6f * (fSlow3 + fSlow6) + 0.3f * fSlow5 + fSlow37) * (0.8f * std::fabs(std::sin(6.2831855f * fSlow8)) + 0.2f) * static_cast<float>(fSlow38 < fConst3);
		float fSlow40 = 0.12f * fSlow5;
		float fSlow41 = std::exp(-(fConst4 / std::max<float>(fSlow14 * (0.3f * fSlow3 + fSlow37 + fSlow40 + 0.55f * fSlow6), 0.02f)));
		float fSlow42 = fConst1 * std::min<float>(fSlow38, fConst2);
		float fSlow43 = 2.0f * std::cos(fSlow42);
		float fSlow44 = std::sin(fSlow42);
		float fSlow45 = 4.4e+02f * fSlow10 * (9.9f * fSlow3 + 9.92f * fSlow4 + 17.55f * fSlow5 + 5.404f * fSlow6);
		float fSlow46 = (0.25f * fSlow3 + 0.12f * fSlow4 + 0.05f * fSlow5 + 0.45f * fSlow6) * (0.8f * std::fabs(std::sin(9.424778f * fSlow8)) + 0.2f) * static_cast<float>(fSlow45 < fConst3);
		float fSlow47 = 0.3f * fSlow6;
		float fSlow48 = std::exp(-(fConst4 / std::max<float>(fSlow14 * (fSlow47 + fSlow30 + 0.15f * fSlow4 + 0.04f * fSlow5), 0.02f)));
		float fSlow49 = fConst1 * std::min<float>(fSlow45, fConst2);
		float fSlow50 = 2.0f * std::cos(fSlow49);
		float fSlow51 = std::sin(fSlow49);
		float fSlow52 = static_cast<float>(fHslider9);
		float fSlow53 = 0.007874016f * (0.9f * fSlow3 + 0.7f * fSlow4);
		float fSlow54 = std::exp(-(fConst6 / fSlow14));
		float fSlow55 = 0.01968504f * fSlow5;
		float fSlow56 = fSlow20 * fSlow21;
		float fSlow57 = (fSlow47 + fSlow40 + 0.35f * fSlow3 + 0.18f * fSlow4) * std::min<float>(fSlow56, 6.0f);
		float fSlow58 = fSlow19 + 1.8e+03f * fSlow3 + 3.5e+03f * fSlow4 + 2.6e+03f * fSlow5;
		float fSlow59 = std::exp(-(fConst1 * std::min<float>(1.6f * fSlow58, fConst2)));
		float fSlow60 = 1.0f - fSlow59;
		float fSlow61 = std::exp(-(fConst1 * std::min<float>(0.4f * fSlow58, fConst2)));
		float fSlow62 = 4.656613e-10f * (1.0f - fSlow61);
		float fSlow63 = (fSlow13 + 5.0f * fSlow3 + 2.0f * fSlow4) * std::min<float>(fSlow56, 3.0f);
		float fSlow64 = std::exp(-(fConst4 / (fSlow14 + 0.05f)));
		for (int i0 = 0; i0 < count; i0 = faust_wrap_add(i0, 1)) {
			iVec0[0] = iSlow24;
			int iTemp0 = (faust_wrap_sub(iSlow24, iVec0[1])) > 0;
			float fTemp1 = fSlow23 * static_cast<float>(iTemp0) + fSlow22 * fRec3[1];
			fRec3[0] = ((std::fabs(fTemp1) > 1.1754944e-38f) ? fTemp1 : 0.0f);
			float fTemp2 = fSlow22 * fRec2[1] + fSlow23 * fRec3[0];
			fRec2[0] = ((std::fabs(fTemp2) > 1.1754944e-38f) ? fTemp2 : 0.0f);
			float fTemp3 = fSlow18 * fRec2[0];
			float fTemp4 = fSlow15 * (fSlow17 * fRec1[1] - fSlow15 * fRec1[2]) + fTemp3;
			fRec1[0] = ((std::fabs(fTemp4) > 1.1754944e-38f) ? fTemp4 : 0.0f);
			float fTemp5 = fSlow25 * (fSlow27 * fRec4[1] - fSlow25 * fRec4[2]) + fSlow28 * fRec2[0];
			fRec4[0] = ((std::fabs(fTemp5) > 1.1754944e-38f) ? fTemp5 : 0.0f);
			float fTemp6 = fSlow33 * (fSlow35 * fRec5[1] - fSlow33 * fRec5[2]) + fSlow36 * fRec2[0];
			fRec5[0] = ((std::fabs(fTemp6) > 1.1754944e-38f) ? fTemp6 : 0.0f);
			float fTemp7 = fSlow41 * (fSlow43 * fRec6[1] - fSlow41 * fRec6[2]) + fSlow44 * fRec2[0];
			fRec6[0] = ((std::fabs(fTemp7) > 1.1754944e-38f) ? fTemp7 : 0.0f);
			float fTemp8 = fSlow48 * (fSlow50 * fRec7[1] - fSlow48 * fRec7[2]) + fSlow51 * fRec2[0];
			fRec7[0] = ((std::fabs(fTemp8) > 1.1754944e-38f) ? fTemp8 : 0.0f);
			float fTemp9 = fTemp3 + fSlow54 * (fSlow17 * fRec8[1] - fSlow54 * fRec8[2]);
			fRec8[0] = ((std::fabs(fTemp9) > 1.1754944e-38f) ? fTemp9 : 0.0f);
			float fTemp10 = fConst7 * (fConst9 * fRec9[1] - fConst7 * fRec9[2]) + fConst10 * fRec2[0];
			fRec9[0] = ((std::fabs(fTemp10) > 1.1754944e-38f) ? fTemp10 : 0.0f);
			iRec11[0] = faust_wrap_add(12345, faust_wrap_mul(1103515245, iRec11[1]));
			float fTemp11 = static_cast<float>(iRec11[0]);
			float fTemp12 = ((iTemp0) ? 1.0f : fConst11 * fRec12[1]);
			fRec12[0] = ((std::fabs(fTemp12) > 1.1754944e-38f) ? fTemp12 : 0.0f);
			float fTemp13 = fTemp11 * fRec12[0];
			float fTemp14 = fSlow61 * fRec13[1] + fSlow62 * fTemp13;
			fRec13[0] = ((std::fabs(fTemp14) > 1.1754944e-38f) ? fTemp14 : 0.0f);
			float fTemp15 = fSlow59 * fRec10[1] + fSlow60 * (4.656613e-10f * fTemp13 - fRec13[0]);
			fRec10[0] = ((std::fabs(fTemp15) > 1.1754944e-38f) ? fTemp15 : 0.0f);
			float fTemp16 = ((iTemp0) ? 1.0f : fConst15 * fRec16[1]);
			fRec16[0] = ((std::fabs(fTemp16) > 1.1754944e-38f) ? fTemp16 : 0.0f);
			float fTemp17 = fConst12 * fRec15[1] + fConst14 * fTemp11 * fRec16[0];
			fRec15[0] = ((std::fabs(fTemp17) > 1.1754944e-38f) ? fTemp17 : 0.0f);
			float fTemp18 = fConst12 * fRec14[1] + fConst13 * fRec15[0];
			fRec14[0] = ((std::fabs(fTemp18) > 1.1754944e-38f) ? fTemp18 : 0.0f);
			float fTemp19 = fSlow0 * fRec0[1] + fSlow7 * (fSlow9 * (fSlow12 * fRec1[0] + 0.35f * fRec4[0]) + fSlow32 * fRec5[0] + fSlow39 * fRec6[0] + fSlow46 * fRec7[0] + fSlow52 * (fSlow53 * fRec8[0] + fSlow55 * fRec9[0]) + fSlow57 * fRec10[0] + fSlow63 * fRec14[0]);
			fRec0[0] = ((std::fabs(fTemp19) > 1.1754944e-38f) ? fTemp19 : 0.0f);
			output0[i0] = static_cast<FAUSTFLOAT>(fRec0[0]);
			float fTemp20 = ((iTemp0) ? 1.0f : fSlow64 * fRec17[1]);
			fRec17[0] = ((std::fabs(fTemp20) > 1.1754944e-38f) ? fTemp20 : 0.0f);
			output1[i0] = static_cast<FAUSTFLOAT>(fRec17[0]);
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
			fRec8[2] = fRec8[1];
			fRec8[1] = fRec8[0];
			fRec9[2] = fRec9[1];
			fRec9[1] = fRec9[0];
			iRec11[1] = iRec11[0];
			fRec12[1] = fRec12[0];
			fRec13[1] = fRec13[0];
			fRec10[1] = fRec10[0];
			fRec16[1] = fRec16[0];
			fRec15[1] = fRec15[0];
			fRec14[1] = fRec14[0];
			fRec0[1] = fRec0[0];
			fRec17[1] = fRec17[0];
		}
	}

};
}

#endif
