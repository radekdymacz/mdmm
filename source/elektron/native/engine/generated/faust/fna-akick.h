/* ------------------------------------------------------------
author: "Future Native Audio"
copyright: "Future Native Audio 2026"
license: "Future Native Audio, all rights reserved (own work; no Faust library used)"
name: "Acoustic kick"
Code generated with Faust 2.88.0 (https://faust.grame.fr)
Compilation options: -a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaAkickDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1
------------------------------------------------------------ */

#ifndef  __FnaAkickDsp_H__
#define  __FnaAkickDsp_H__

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
#define FAUSTCLASS FnaAkickDsp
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


class FnaAkickDsp : public dsp {
	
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
	int iRec2[2];
	FAUSTFLOAT fHslider5;
	int iVec0[2];
	float fConst3;
	float fRec3[2];
	float fRec1[2];
	float fConst4;
	float fConst5;
	float fRec4[2];
	float fConst6;
	FAUSTFLOAT fHslider6;
	FAUSTFLOAT fHslider7;
	float fConst7;
	float fConst8;
	float fConst9;
	float fRec7[2];
	float fRec6[2];
	float fRec5[3];
	float fConst10;
	float fConst11;
	float fConst12;
	float fConst13;
	float fRec8[3];
	float fConst14;
	float fConst15;
	float fConst16;
	float fConst17;
	float fRec9[3];
	float fConst18;
	FAUSTFLOAT fHslider8;
	FAUSTFLOAT fHslider9;
	float fConst19;
	float fRec11[2];
	float fRec10[2];
	float fConst20;
	float fRec12[2];
	float fConst21;
	float fRec13[2];
	float fConst22;
	float fRec14[2];
	float fConst23;
	float fRec15[2];
	float fConst24;
	float fRec16[2];
	float fConst25;
	float fRec17[2];
	float fConst26;
	float fRec18[2];
	float fConst27;
	float fRec19[2];
	float fConst28;
	float fRec21[2];
	float fRec20[2];
	float fConst29;
	float fConst30;
	float fRec22[2];
	float fRec0[2];
	float fConst31;
	float fRec23[2];
	
 public:
	FnaAkickDsp() {
	}
	
	FnaAkickDsp(const FnaAkickDsp&) = default;
	
	virtual ~FnaAkickDsp() = default;
	
	FnaAkickDsp& operator=(const FnaAkickDsp&) = default;
	
	void metadata(Meta* m) { 
		m->declare("author", "Future Native Audio");
		m->declare("compile_options", "-a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaAkickDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1");
		m->declare("copyright", "Future Native Audio 2026");
		m->declare("description", "an acoustic bass drum: a beater hits a head whose low modes ring with a settling pitch and a two-stage decay, plus the beater click and the short resonances of the shell, with a pillow-damp knob.");
		m->declare("filename", "fna-akick.dsp");
		m->declare("fna_note_step", "0.25");
		m->declare("fna_pool_sustains", "0");
		m->declare("license", "Future Native Audio, all rights reserved (own work; no Faust library used)");
		m->declare("name", "Acoustic kick");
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
		fConst3 = std::exp(-(197.36443f / fConst0));
		fConst4 = std::exp(-(6.2831855f * (std::min<float>(1.2e+02f, fConst2) / fConst0)));
		fConst5 = 1.0f - fConst4;
		fConst6 = 76.75283f / fConst0;
		fConst7 = 6.2831855f * (std::min<float>(168.0f, fConst2) / fConst0);
		fConst8 = 2.0f * std::cos(fConst7);
		fConst9 = 0.6f * std::sin(fConst7);
		fConst10 = 98.68221f / fConst0;
		fConst11 = 6.2831855f * (std::min<float>(247.0f, fConst2) / fConst0);
		fConst12 = 2.0f * std::cos(fConst11);
		fConst13 = 0.6f * std::sin(fConst11);
		fConst14 = 138.1551f / fConst0;
		fConst15 = 6.2831855f * (std::min<float>(371.0f, fConst2) / fConst0);
		fConst16 = 2.0f * std::cos(fConst15);
		fConst17 = 0.6f * std::sin(fConst15);
		fConst18 = 1.0f / fConst0;
		fConst19 = std::exp(-(276.3102f / fConst0));
		fConst20 = 41.86518f / fConst0;
		fConst21 = 12.559554f / fConst0;
		fConst22 = 1.59f / fConst0;
		fConst23 = 93.03374f / fConst0;
		fConst24 = 27.910122f / fConst0;
		fConst25 = 2.14f / fConst0;
		fConst26 = 167.46072f / fConst0;
		fConst27 = 50.238216f / fConst0;
		fConst28 = std::exp(-(1726.9387f / fConst0));
		fConst29 = std::exp(-(6.2831855f * (std::min<float>(7e+02f, fConst2) / fConst0)));
		fConst30 = 1.0f - fConst29;
		fConst31 = 6.907755f / fConst0;
	}
	
	virtual void instanceResetUserInterface() {
		fHslider0 = static_cast<FAUSTFLOAT>(1.1e+02f);
		fHslider1 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider2 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider3 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider4 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider5 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider6 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider7 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider8 = static_cast<FAUSTFLOAT>(48.0f);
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
			fRec3[l2] = 0.0f;
		}
		for (int l3 = 0; l3 < 2; l3 = faust_wrap_add(l3, 1)) {
			fRec1[l3] = 0.0f;
		}
		for (int l4 = 0; l4 < 2; l4 = faust_wrap_add(l4, 1)) {
			fRec4[l4] = 0.0f;
		}
		for (int l5 = 0; l5 < 2; l5 = faust_wrap_add(l5, 1)) {
			fRec7[l5] = 0.0f;
		}
		for (int l6 = 0; l6 < 2; l6 = faust_wrap_add(l6, 1)) {
			fRec6[l6] = 0.0f;
		}
		for (int l7 = 0; l7 < 3; l7 = faust_wrap_add(l7, 1)) {
			fRec5[l7] = 0.0f;
		}
		for (int l8 = 0; l8 < 3; l8 = faust_wrap_add(l8, 1)) {
			fRec8[l8] = 0.0f;
		}
		for (int l9 = 0; l9 < 3; l9 = faust_wrap_add(l9, 1)) {
			fRec9[l9] = 0.0f;
		}
		for (int l10 = 0; l10 < 2; l10 = faust_wrap_add(l10, 1)) {
			fRec11[l10] = 0.0f;
		}
		for (int l11 = 0; l11 < 2; l11 = faust_wrap_add(l11, 1)) {
			fRec10[l11] = 0.0f;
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
			fRec21[l20] = 0.0f;
		}
		for (int l21 = 0; l21 < 2; l21 = faust_wrap_add(l21, 1)) {
			fRec20[l21] = 0.0f;
		}
		for (int l22 = 0; l22 < 2; l22 = faust_wrap_add(l22, 1)) {
			fRec22[l22] = 0.0f;
		}
		for (int l23 = 0; l23 < 2; l23 = faust_wrap_add(l23, 1)) {
			fRec0[l23] = 0.0f;
		}
		for (int l24 = 0; l24 < 2; l24 = faust_wrap_add(l24, 1)) {
			fRec23[l24] = 0.0f;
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
	
	virtual FnaAkickDsp* clone() {
		return new FnaAkickDsp(*this);
	}
	
	virtual int getSampleRate() {
		return fSampleRate;
	}
	
	virtual void buildUserInterface(UI* ui_interface) {
		ui_interface->openVerticalBox("Acoustic kick");
		ui_interface->addHorizontalSlider("beat", &fHslider4, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider7, "group", "Amp");
		ui_interface->addHorizontalSlider("damp", &fHslider7, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider6, "group", "Amp");
		ui_interface->addHorizontalSlider("dec", &fHslider6, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("drop", &fHslider9, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider2, "group", "Amp");
		ui_interface->addHorizontalSlider("lvl", &fHslider2, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("ptch", &fHslider8, FAUSTFLOAT(48.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("shell", &fHslider3, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("tone", &fHslider0, FAUSTFLOAT(1.1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("trig", &fHslider5, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("vel", &fHslider1, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->closeBox();
	}
	
	virtual void compute(int count, FAUSTFLOAT** RESTRICT inputs, FAUSTFLOAT** RESTRICT outputs) {
		FAUSTFLOAT* output0 = outputs[0];
		FAUSTFLOAT* output1 = outputs[1];
		float fSlow0 = std::exp(-(fConst1 * std::min<float>(2e+02f * std::pow(2.0f, 0.051968504f * static_cast<float>(fHslider0)), fConst2)));
		float fSlow1 = 0.0056535434f * static_cast<float>(fHslider1) * (1.0f - fSlow0) * std::pow(0.007874016f * static_cast<float>(fHslider2), 1.5f);
		float fSlow2 = 1.8f * std::pow(0.007874016f * static_cast<float>(fHslider3), 1.5f);
		float fSlow3 = static_cast<float>(fHslider4);
		float fSlow4 = std::pow(0.007874016f * fSlow3, 1.5f);
		float fSlow5 = fSlow4 + 1.0f;
		float fSlow6 = std::exp(-(fConst1 * std::min<float>(7e+02f * fSlow5, fConst2)));
		float fSlow7 = 4.656613e-10f * (1.0f - fSlow6);
		int iSlow8 = static_cast<float>(fHslider5) > 0.0f;
		float fSlow9 = std::pow(2.0f, 0.03125f * (static_cast<float>(fHslider6) + -64.0f));
		float fSlow10 = 0.007874016f * static_cast<float>(fHslider7);
		float fSlow11 = fSlow9 * (0.6f * std::pow(0.3f, fSlow10) + 0.4f);
		float fSlow12 = std::exp(-(fConst6 / fSlow11));
		float fSlow13 = std::pow(2.0f, 0.026771653f * fSlow3);
		float fSlow14 = std::exp(-(fConst1 * std::min<float>(225.0f * fSlow13, fConst2)));
		float fSlow15 = 1.0f - fSlow14;
		float fSlow16 = std::exp(-(fConst10 / fSlow11));
		float fSlow17 = std::exp(-(fConst14 / fSlow11));
		float fSlow18 = 1.2f * fSlow4 + 1.0f;
		float fSlow19 = 0.8f * fSlow18;
		float fSlow20 = std::max<float>(4.4e+02f * std::pow(2.0f, 0.083333336f * (0.25f * static_cast<float>(fHslider8) + -46.0f)), 3e+01f);
		float fSlow21 = fConst18 * fSlow20;
		float fSlow22 = 0.9f * std::pow(0.007874016f * static_cast<float>(fHslider9), 1.5f);
		float fSlow23 = std::pow(0.2f, fSlow10) * fSlow9;
		float fSlow24 = std::exp(-(fConst20 / fSlow23));
		float fSlow25 = std::exp(-(fConst21 / fSlow23));
		float fSlow26 = fConst22 * fSlow20;
		float fSlow27 = std::exp(-(fConst23 / fSlow23));
		float fSlow28 = std::exp(-(fConst24 / fSlow23));
		float fSlow29 = fConst25 * fSlow20;
		float fSlow30 = std::exp(-(fConst26 / fSlow23));
		float fSlow31 = std::exp(-(fConst27 / fSlow23));
		float fSlow32 = 0.9f * fSlow4 + 0.12f;
		float fSlow33 = std::exp(-(fConst1 * std::min<float>(9e+02f * fSlow13, fConst2)));
		float fSlow34 = 4.656613e-10f * (1.0f - fSlow33);
		float fSlow35 = std::exp(-(fConst31 / (0.605f * fSlow23 + 0.1f)));
		for (int i0 = 0; i0 < count; i0 = faust_wrap_add(i0, 1)) {
			iRec2[0] = faust_wrap_add(12345, faust_wrap_mul(1103515245, iRec2[1]));
			float fTemp0 = static_cast<float>(iRec2[0]);
			iVec0[0] = iSlow8;
			int iTemp1 = (faust_wrap_sub(iSlow8, iVec0[1])) > 0;
			float fTemp2 = ((iTemp1) ? 1.0f : fConst3 * fRec3[1]);
			fRec3[0] = ((std::fabs(fTemp2) > 1.1754944e-38f) ? fTemp2 : 0.0f);
			float fTemp3 = fSlow6 * fRec1[1] + fSlow7 * fTemp0 * fRec3[0];
			fRec1[0] = ((std::fabs(fTemp3) > 1.1754944e-38f) ? fTemp3 : 0.0f);
			float fTemp4 = fConst4 * fRec4[1] + fConst5 * fRec1[0];
			fRec4[0] = ((std::fabs(fTemp4) > 1.1754944e-38f) ? fTemp4 : 0.0f);
			float fTemp5 = fSlow15 * static_cast<float>(iTemp1) + fSlow14 * fRec7[1];
			fRec7[0] = ((std::fabs(fTemp5) > 1.1754944e-38f) ? fTemp5 : 0.0f);
			float fTemp6 = fSlow14 * fRec6[1] + fSlow15 * fRec7[0];
			fRec6[0] = ((std::fabs(fTemp6) > 1.1754944e-38f) ? fTemp6 : 0.0f);
			float fTemp7 = fSlow12 * (fConst8 * fRec5[1] - fSlow12 * fRec5[2]) + fConst9 * fRec6[0];
			fRec5[0] = ((std::fabs(fTemp7) > 1.1754944e-38f) ? fTemp7 : 0.0f);
			float fTemp8 = fSlow16 * (fConst12 * fRec8[1] - fSlow16 * fRec8[2]) + fConst13 * fRec6[0];
			fRec8[0] = ((std::fabs(fTemp8) > 1.1754944e-38f) ? fTemp8 : 0.0f);
			float fTemp9 = fSlow17 * (fConst16 * fRec9[1] - fSlow17 * fRec9[2]) + fConst17 * fRec6[0];
			fRec9[0] = ((std::fabs(fTemp9) > 1.1754944e-38f) ? fTemp9 : 0.0f);
			float fTemp10 = ((iTemp1) ? 1.0f : fConst19 * fRec11[1]);
			fRec11[0] = ((std::fabs(fTemp10) > 1.1754944e-38f) ? fTemp10 : 0.0f);
			float fTemp11 = 1.0f + fSlow22 * fRec11[0];
			float fTemp12 = fRec10[1] + fSlow21 * fTemp11;
			float fTemp13 = ((iTemp1) ? 0.05f : fTemp12 - std::floor(fTemp12));
			fRec10[0] = ((std::fabs(fTemp13) > 1.1754944e-38f) ? fTemp13 : 0.0f);
			float fTemp14 = ((iTemp1) ? 1.0f : fSlow24 * fRec12[1]);
			fRec12[0] = ((std::fabs(fTemp14) > 1.1754944e-38f) ? fTemp14 : 0.0f);
			float fTemp15 = ((iTemp1) ? 1.0f : fSlow25 * fRec13[1]);
			fRec13[0] = ((std::fabs(fTemp15) > 1.1754944e-38f) ? fTemp15 : 0.0f);
			float fTemp16 = fRec14[1] + fSlow26 * fTemp11;
			float fTemp17 = ((iTemp1) ? 0.05f : fTemp16 - std::floor(fTemp16));
			fRec14[0] = ((std::fabs(fTemp17) > 1.1754944e-38f) ? fTemp17 : 0.0f);
			float fTemp18 = ((iTemp1) ? 1.0f : fSlow27 * fRec15[1]);
			fRec15[0] = ((std::fabs(fTemp18) > 1.1754944e-38f) ? fTemp18 : 0.0f);
			float fTemp19 = ((iTemp1) ? 1.0f : fSlow28 * fRec16[1]);
			fRec16[0] = ((std::fabs(fTemp19) > 1.1754944e-38f) ? fTemp19 : 0.0f);
			float fTemp20 = fRec17[1] + fSlow29 * fTemp11;
			float fTemp21 = ((iTemp1) ? 0.05f : fTemp20 - std::floor(fTemp20));
			fRec17[0] = ((std::fabs(fTemp21) > 1.1754944e-38f) ? fTemp21 : 0.0f);
			float fTemp22 = ((iTemp1) ? 1.0f : fSlow30 * fRec18[1]);
			fRec18[0] = ((std::fabs(fTemp22) > 1.1754944e-38f) ? fTemp22 : 0.0f);
			float fTemp23 = ((iTemp1) ? 1.0f : fSlow31 * fRec19[1]);
			fRec19[0] = ((std::fabs(fTemp23) > 1.1754944e-38f) ? fTemp23 : 0.0f);
			float fTemp24 = std::sin(6.2831855f * fRec10[0]) * (0.55f * fRec12[0] + 0.45f * fRec13[0]) + fSlow5 * (0.22f * std::sin(6.2831855f * fRec14[0]) * (0.55f * fRec15[0] + 0.45f * fRec16[0]) + 0.1f * std::sin(6.2831855f * fRec17[0]) * (0.55f * fRec18[0] + 0.45f * fRec19[0]));
			float fTemp25 = ((iTemp1) ? 1.0f : fConst28 * fRec21[1]);
			fRec21[0] = ((std::fabs(fTemp25) > 1.1754944e-38f) ? fTemp25 : 0.0f);
			float fTemp26 = fSlow33 * fRec20[1] + fSlow34 * fTemp0 * fRec21[0];
			fRec20[0] = ((std::fabs(fTemp26) > 1.1754944e-38f) ? fTemp26 : 0.0f);
			float fTemp27 = fConst29 * fRec22[1] + fConst30 * fRec20[0];
			fRec22[0] = ((std::fabs(fTemp27) > 1.1754944e-38f) ? fTemp27 : 0.0f);
			float fTemp28 = fSlow0 * fRec0[1] + fSlow1 * (fSlow2 * (fRec1[0] - fRec4[0] + fRec5[0] + 0.8f * fRec8[0] + 0.6f * fRec9[0]) + fSlow19 * (fTemp24 / (1.0f + std::fabs(fSlow18 * fTemp24))) + fSlow32 * (fRec20[0] - fRec22[0]));
			fRec0[0] = ((std::fabs(fTemp28) > 1.1754944e-38f) ? fTemp28 : 0.0f);
			output0[i0] = static_cast<FAUSTFLOAT>(fRec0[0]);
			float fTemp29 = ((iTemp1) ? 1.0f : fSlow35 * fRec23[1]);
			fRec23[0] = ((std::fabs(fTemp29) > 1.1754944e-38f) ? fTemp29 : 0.0f);
			output1[i0] = static_cast<FAUSTFLOAT>(fRec23[0]);
			iRec2[1] = iRec2[0];
			iVec0[1] = iVec0[0];
			fRec3[1] = fRec3[0];
			fRec1[1] = fRec1[0];
			fRec4[1] = fRec4[0];
			fRec7[1] = fRec7[0];
			fRec6[1] = fRec6[0];
			fRec5[2] = fRec5[1];
			fRec5[1] = fRec5[0];
			fRec8[2] = fRec8[1];
			fRec8[1] = fRec8[0];
			fRec9[2] = fRec9[1];
			fRec9[1] = fRec9[0];
			fRec11[1] = fRec11[0];
			fRec10[1] = fRec10[0];
			fRec12[1] = fRec12[0];
			fRec13[1] = fRec13[0];
			fRec14[1] = fRec14[0];
			fRec15[1] = fRec15[0];
			fRec16[1] = fRec16[0];
			fRec17[1] = fRec17[0];
			fRec18[1] = fRec18[0];
			fRec19[1] = fRec19[0];
			fRec21[1] = fRec21[0];
			fRec20[1] = fRec20[0];
			fRec22[1] = fRec22[0];
			fRec0[1] = fRec0[0];
			fRec23[1] = fRec23[0];
		}
	}

};
}

#endif
