/* ------------------------------------------------------------
author: "Future Native Audio"
copyright: "Future Native Audio 2026"
license: "Future Native Audio, all rights reserved (own work; no Faust library used)"
name: "Snare and rim"
Code generated with Faust 2.88.0 (https://faust.grame.fr)
Compilation options: -a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaSnareDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1
------------------------------------------------------------ */

#ifndef  __FnaSnareDsp_H__
#define  __FnaSnareDsp_H__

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
#define FAUSTCLASS FnaSnareDsp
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


class FnaSnareDsp : public dsp {
	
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
	int iVec0[2];
	float fConst3;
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
	float fConst15;
	float fRec13[2];
	int iRec14[2];
	float fConst16;
	float fRec15[2];
	float fConst17;
	float fConst18;
	float fRec16[2];
	float fConst19;
	float fConst20;
	float fConst21;
	float fConst22;
	float fRec19[2];
	float fRec18[2];
	float fRec17[3];
	float fConst23;
	float fConst24;
	float fConst25;
	float fConst26;
	float fRec20[3];
	float fConst27;
	float fConst28;
	float fConst29;
	float fConst30;
	float fRec21[3];
	float fConst31;
	float fConst32;
	float fConst33;
	float fConst34;
	float fRec22[3];
	float fConst35;
	float fConst36;
	float fConst37;
	float fConst38;
	float fRec23[3];
	float fConst39;
	float fConst40;
	float fConst41;
	float fConst42;
	float fRec24[3];
	float fConst43;
	float fConst44;
	float fConst45;
	float fConst46;
	float fRec25[3];
	float fRec26[3];
	FAUSTFLOAT fHslider9;
	float fConst47;
	float fConst48;
	float fConst49;
	float fConst50;
	float fRec28[2];
	float fRec27[2];
	float fConst51;
	float fConst52;
	float fConst53;
	float fRec29[3];
	float fConst54;
	float fRec30[2];
	float fConst55;
	float fConst56;
	float fRec31[2];
	float fRec0[2];
	float fConst57;
	float fRec32[2];
	
 public:
	FnaSnareDsp() {
	}
	
	FnaSnareDsp(const FnaSnareDsp&) = default;
	
	virtual ~FnaSnareDsp() = default;
	
	FnaSnareDsp& operator=(const FnaSnareDsp&) = default;
	
	void metadata(Meta* m) { 
		m->declare("author", "Future Native Audio");
		m->declare("compile_options", "-a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaSnareDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1");
		m->declare("copyright", "Future Native Audio 2026");
		m->declare("description", "an acoustic snare drum: a head with its membrane modes and the buzzing snare wires, blended by RIM with a rimshot and a woody cross-stick, with wire level, damping and stick hardness.");
		m->declare("filename", "fna-snare.dsp");
		m->declare("fna_note_step", "0.25");
		m->declare("fna_pool_sustains", "0");
		m->declare("license", "Future Native Audio, all rights reserved (own work; no Faust library used)");
		m->declare("name", "Snare and rim");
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
		fConst4 = std::exp(-(460.517f / fConst0));
		fConst5 = 31.398886f / fConst0;
		fConst6 = 699.6f / fConst0;
		fConst7 = 44.855553f / fConst0;
		fConst8 = 941.6f / fConst0;
		fConst9 = 57.088882f / fConst0;
		fConst10 = 1012.0f / fConst0;
		fConst11 = 62.79777f / fConst0;
		fConst12 = 1166.0f / fConst0;
		fConst13 = 78.497215f / fConst0;
		fConst14 = 1284.8f / fConst0;
		fConst15 = 104.66296f / fConst0;
		fConst16 = std::exp(-(2302.585f / fConst0));
		fConst17 = std::exp(-(6.2831855f * (std::min<float>(2.5e+03f, fConst2) / fConst0)));
		fConst18 = 4.656613e-10f * (1.0f - fConst17);
		fConst19 = std::exp(-(115.12925f / fConst0));
		fConst20 = 6.2831855f * (std::min<float>(4.8e+02f, fConst2) / fConst0);
		fConst21 = 2.0f * std::cos(fConst20);
		fConst22 = std::sin(fConst20);
		fConst23 = std::exp(-(138.1551f / fConst0));
		fConst24 = 6.2831855f * (std::min<float>(1.13e+03f, fConst2) / fConst0);
		fConst25 = 2.0f * std::cos(fConst24);
		fConst26 = std::sin(fConst24);
		fConst27 = std::exp(-(172.69388f / fConst0));
		fConst28 = 6.2831855f * (std::min<float>(1.84e+03f, fConst2) / fConst0);
		fConst29 = 2.0f * std::cos(fConst28);
		fConst30 = std::sin(fConst28);
		fConst31 = std::exp(-(230.2585f / fConst0));
		fConst32 = 6.2831855f * (std::min<float>(2.9e+03f, fConst2) / fConst0);
		fConst33 = 2.0f * std::cos(fConst32);
		fConst34 = std::sin(fConst32);
		fConst35 = std::exp(-(345.38776f / fConst0));
		fConst36 = 6.2831855f * (std::min<float>(4.3e+03f, fConst2) / fConst0);
		fConst37 = 2.0f * std::cos(fConst36);
		fConst38 = std::sin(fConst36);
		fConst39 = std::exp(-(153.50566f / fConst0));
		fConst40 = 6.2831855f * (std::min<float>(7.8e+02f, fConst2) / fConst0);
		fConst41 = 2.0f * std::cos(fConst40);
		fConst42 = std::sin(fConst40);
		fConst43 = std::exp(-(276.3102f / fConst0));
		fConst44 = 6.2831855f * (std::min<float>(1.65e+03f, fConst2) / fConst0);
		fConst45 = 2.0f * std::cos(fConst44);
		fConst46 = std::sin(fConst44);
		fConst47 = std::exp(-(6.2831855f * (std::min<float>(6.5e+03f, fConst2) / fConst0)));
		fConst48 = 1.0f - fConst47;
		fConst49 = std::exp(-(6.2831855f * (std::min<float>(2.2e+03f, fConst2) / fConst0)));
		fConst50 = 4.656613e-10f * (1.0f - fConst49);
		fConst51 = 6.2831855f * (std::min<float>(4.2e+03f, fConst2) / fConst0);
		fConst52 = 2.0f * std::cos(fConst51);
		fConst53 = 4.656613e-10f * std::sin(fConst51);
		fConst54 = 34.538776f / fConst0;
		fConst55 = std::exp(-(6.2831855f * (std::min<float>(9e+01f, fConst2) / fConst0)));
		fConst56 = 1.0f - fConst55;
		fConst57 = 6.907755f / fConst0;
	}
	
	virtual void instanceResetUserInterface() {
		fHslider0 = static_cast<FAUSTFLOAT>(1.1e+02f);
		fHslider1 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider2 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider3 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider4 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider5 = static_cast<FAUSTFLOAT>(4e+01f);
		fHslider6 = static_cast<FAUSTFLOAT>(48.0f);
		fHslider7 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider8 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider9 = static_cast<FAUSTFLOAT>(9e+01f);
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
			iRec14[l14] = 0;
		}
		for (int l15 = 0; l15 < 2; l15 = faust_wrap_add(l15, 1)) {
			fRec15[l15] = 0.0f;
		}
		for (int l16 = 0; l16 < 2; l16 = faust_wrap_add(l16, 1)) {
			fRec16[l16] = 0.0f;
		}
		for (int l17 = 0; l17 < 2; l17 = faust_wrap_add(l17, 1)) {
			fRec19[l17] = 0.0f;
		}
		for (int l18 = 0; l18 < 2; l18 = faust_wrap_add(l18, 1)) {
			fRec18[l18] = 0.0f;
		}
		for (int l19 = 0; l19 < 3; l19 = faust_wrap_add(l19, 1)) {
			fRec17[l19] = 0.0f;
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
		for (int l23 = 0; l23 < 3; l23 = faust_wrap_add(l23, 1)) {
			fRec23[l23] = 0.0f;
		}
		for (int l24 = 0; l24 < 3; l24 = faust_wrap_add(l24, 1)) {
			fRec24[l24] = 0.0f;
		}
		for (int l25 = 0; l25 < 3; l25 = faust_wrap_add(l25, 1)) {
			fRec25[l25] = 0.0f;
		}
		for (int l26 = 0; l26 < 3; l26 = faust_wrap_add(l26, 1)) {
			fRec26[l26] = 0.0f;
		}
		for (int l27 = 0; l27 < 2; l27 = faust_wrap_add(l27, 1)) {
			fRec28[l27] = 0.0f;
		}
		for (int l28 = 0; l28 < 2; l28 = faust_wrap_add(l28, 1)) {
			fRec27[l28] = 0.0f;
		}
		for (int l29 = 0; l29 < 3; l29 = faust_wrap_add(l29, 1)) {
			fRec29[l29] = 0.0f;
		}
		for (int l30 = 0; l30 < 2; l30 = faust_wrap_add(l30, 1)) {
			fRec30[l30] = 0.0f;
		}
		for (int l31 = 0; l31 < 2; l31 = faust_wrap_add(l31, 1)) {
			fRec31[l31] = 0.0f;
		}
		for (int l32 = 0; l32 < 2; l32 = faust_wrap_add(l32, 1)) {
			fRec0[l32] = 0.0f;
		}
		for (int l33 = 0; l33 < 2; l33 = faust_wrap_add(l33, 1)) {
			fRec32[l33] = 0.0f;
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
	
	virtual FnaSnareDsp* clone() {
		return new FnaSnareDsp(*this);
	}
	
	virtual int getSampleRate() {
		return fSampleRate;
	}
	
	virtual void buildUserInterface(UI* ui_interface) {
		ui_interface->openVerticalBox("Snare and rim");
		ui_interface->declare(&fHslider6, "group", "Amp");
		ui_interface->addHorizontalSlider("damp", &fHslider6, FAUSTFLOAT(48.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider7, "group", "Amp");
		ui_interface->addHorizontalSlider("dec", &fHslider7, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("hard", &fHslider8, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider2, "group", "Amp");
		ui_interface->addHorizontalSlider("lvl", &fHslider2, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("ptch", &fHslider5, FAUSTFLOAT(4e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("rim", &fHslider3, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("tone", &fHslider0, FAUSTFLOAT(1.1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("trig", &fHslider4, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("vel", &fHslider1, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("wire", &fHslider9, FAUSTFLOAT(9e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->closeBox();
	}
	
	virtual void compute(int count, FAUSTFLOAT** RESTRICT inputs, FAUSTFLOAT** RESTRICT outputs) {
		FAUSTFLOAT* output0 = outputs[0];
		FAUSTFLOAT* output1 = outputs[1];
		float fSlow0 = std::exp(-(fConst1 * std::min<float>(2e+02f * std::pow(2.0f, 0.051968504f * static_cast<float>(fHslider0)), fConst2)));
		float fSlow1 = 0.0036220471f * static_cast<float>(fHslider1) * (1.0f - fSlow0) * std::pow(0.007874016f * static_cast<float>(fHslider2), 1.5f);
		float fSlow2 = 0.015748031f * static_cast<float>(fHslider3);
		float fSlow3 = std::sqrt(std::max<float>(1.0f - fSlow2, 0.0f));
		float fSlow4 = fSlow2 + -1.0f;
		float fSlow5 = std::sqrt(std::max<float>(1.0f - std::fabs(fSlow4), 0.0f));
		float fSlow6 = std::sqrt(std::max<float>(fSlow4, 0.0f));
		float fSlow7 = 0.12f * fSlow6;
		float fSlow8 = 0.55f * (fSlow3 + 0.8f * fSlow5 + fSlow7);
		int iSlow9 = static_cast<float>(fHslider4) > 0.0f;
		float fSlow10 = std::pow(2.0f, 0.083333336f * (0.25f * static_cast<float>(fHslider5) + -22.0f));
		float fSlow11 = fConst3 * fSlow10;
		float fSlow12 = 0.007874016f * static_cast<float>(fHslider6);
		float fSlow13 = std::pow(2.0f, 0.03125f * (static_cast<float>(fHslider7) + -64.0f));
		float fSlow14 = std::pow(0.23f, fSlow12) * fSlow13;
		float fSlow15 = std::exp(-(fConst5 / fSlow14));
		float fSlow16 = static_cast<float>(fHslider8);
		float fSlow17 = 0.007874016f * fSlow16;
		float fSlow18 = 0.5f * (fSlow17 + 0.35f);
		float fSlow19 = fConst6 * fSlow10;
		float fSlow20 = std::exp(-(fConst7 / fSlow14));
		float fSlow21 = fSlow17 + 0.25f;
		float fSlow22 = fConst8 * fSlow10;
		float fSlow23 = std::exp(-(fConst9 / fSlow14));
		float fSlow24 = fConst10 * fSlow10;
		float fSlow25 = std::exp(-(fConst11 / fSlow14));
		float fSlow26 = fConst12 * fSlow10;
		float fSlow27 = std::exp(-(fConst13 / fSlow14));
		float fSlow28 = fConst14 * fSlow10;
		float fSlow29 = std::exp(-(fConst15 / fSlow14));
		float fSlow30 = 0.0027559055f * fSlow16 + 0.05f;
		float fSlow31 = 0.5f * fSlow5;
		float fSlow32 = std::exp(-(fConst1 * std::min<float>(1.5e+03f * std::pow(2.0f, 0.027559055f * fSlow16), fConst2)));
		float fSlow33 = 1.0f - fSlow32;
		float fSlow34 = 0.6f * fSlow6;
		float fSlow35 = 1.7f * std::pow(0.007874016f * static_cast<float>(fHslider9), 1.5f) * (fSlow7 + fSlow3 + fSlow5);
		float fSlow36 = fSlow13 * (0.4f * std::pow(0.4f, fSlow12) + 0.6f);
		float fSlow37 = std::exp(-(fConst54 / fSlow36));
		float fSlow38 = std::exp(-(fConst57 / (1.1f * std::max<float>(0.22f * fSlow14, 0.2f * fSlow36) + 0.1f)));
		for (int i0 = 0; i0 < count; i0 = faust_wrap_add(i0, 1)) {
			iVec0[0] = iSlow9;
			int iTemp0 = (faust_wrap_sub(iSlow9, iVec0[1])) > 0;
			float fTemp1 = ((iTemp0) ? 1.0f : fConst4 * fRec2[1]);
			fRec2[0] = ((std::fabs(fTemp1) > 1.1754944e-38f) ? fTemp1 : 0.0f);
			float fTemp2 = 1.0f + 0.06f * fRec2[0];
			float fTemp3 = fRec1[1] + fSlow11 * fTemp2;
			float fTemp4 = ((iTemp0) ? 0.05f : fTemp3 - std::floor(fTemp3));
			fRec1[0] = ((std::fabs(fTemp4) > 1.1754944e-38f) ? fTemp4 : 0.0f);
			float fTemp5 = ((iTemp0) ? 1.0f : fSlow15 * fRec3[1]);
			fRec3[0] = ((std::fabs(fTemp5) > 1.1754944e-38f) ? fTemp5 : 0.0f);
			float fTemp6 = fRec4[1] + fSlow19 * fTemp2;
			float fTemp7 = ((iTemp0) ? 0.05f : fTemp6 - std::floor(fTemp6));
			fRec4[0] = ((std::fabs(fTemp7) > 1.1754944e-38f) ? fTemp7 : 0.0f);
			float fTemp8 = ((iTemp0) ? 1.0f : fSlow20 * fRec5[1]);
			fRec5[0] = ((std::fabs(fTemp8) > 1.1754944e-38f) ? fTemp8 : 0.0f);
			float fTemp9 = fRec6[1] + fSlow22 * fTemp2;
			float fTemp10 = ((iTemp0) ? 0.05f : fTemp9 - std::floor(fTemp9));
			fRec6[0] = ((std::fabs(fTemp10) > 1.1754944e-38f) ? fTemp10 : 0.0f);
			float fTemp11 = ((iTemp0) ? 1.0f : fSlow23 * fRec7[1]);
			fRec7[0] = ((std::fabs(fTemp11) > 1.1754944e-38f) ? fTemp11 : 0.0f);
			float fTemp12 = fRec8[1] + fSlow24 * fTemp2;
			float fTemp13 = ((iTemp0) ? 0.05f : fTemp12 - std::floor(fTemp12));
			fRec8[0] = ((std::fabs(fTemp13) > 1.1754944e-38f) ? fTemp13 : 0.0f);
			float fTemp14 = ((iTemp0) ? 1.0f : fSlow25 * fRec9[1]);
			fRec9[0] = ((std::fabs(fTemp14) > 1.1754944e-38f) ? fTemp14 : 0.0f);
			float fTemp15 = fRec10[1] + fSlow26 * fTemp2;
			float fTemp16 = ((iTemp0) ? 0.05f : fTemp15 - std::floor(fTemp15));
			fRec10[0] = ((std::fabs(fTemp16) > 1.1754944e-38f) ? fTemp16 : 0.0f);
			float fTemp17 = ((iTemp0) ? 1.0f : fSlow27 * fRec11[1]);
			fRec11[0] = ((std::fabs(fTemp17) > 1.1754944e-38f) ? fTemp17 : 0.0f);
			float fTemp18 = fRec12[1] + fSlow28 * fTemp2;
			float fTemp19 = ((iTemp0) ? 0.05f : fTemp18 - std::floor(fTemp18));
			fRec12[0] = ((std::fabs(fTemp19) > 1.1754944e-38f) ? fTemp19 : 0.0f);
			float fTemp20 = ((iTemp0) ? 1.0f : fSlow29 * fRec13[1]);
			fRec13[0] = ((std::fabs(fTemp20) > 1.1754944e-38f) ? fTemp20 : 0.0f);
			float fTemp21 = std::sin(6.2831855f * fRec1[0]) * fRec3[0] + fSlow18 * std::sin(6.2831855f * fRec4[0]) * fRec5[0] + fSlow21 * (0.36f * std::sin(6.2831855f * fRec6[0]) * fRec7[0] + 0.3f * std::sin(6.2831855f * fRec8[0]) * fRec9[0]) + fSlow16 * (0.0015748031f * std::sin(6.2831855f * fRec10[0]) * fRec11[0] + 0.0011023622f * std::sin(6.2831855f * fRec12[0]) * fRec13[0]);
			iRec14[0] = faust_wrap_add(12345, faust_wrap_mul(1103515245, iRec14[1]));
			float fTemp22 = static_cast<float>(iRec14[0]);
			float fTemp23 = ((iTemp0) ? 1.0f : fConst16 * fRec15[1]);
			fRec15[0] = ((std::fabs(fTemp23) > 1.1754944e-38f) ? fTemp23 : 0.0f);
			float fTemp24 = fTemp22 * fRec15[0];
			float fTemp25 = fConst17 * fRec16[1] + fConst18 * fTemp24;
			fRec16[0] = ((std::fabs(fTemp25) > 1.1754944e-38f) ? fTemp25 : 0.0f);
			float fTemp26 = fSlow33 * static_cast<float>(iTemp0) + fSlow32 * fRec19[1];
			fRec19[0] = ((std::fabs(fTemp26) > 1.1754944e-38f) ? fTemp26 : 0.0f);
			float fTemp27 = fSlow32 * fRec18[1] + fSlow33 * fRec19[0];
			fRec18[0] = ((std::fabs(fTemp27) > 1.1754944e-38f) ? fTemp27 : 0.0f);
			float fTemp28 = fConst19 * (fConst21 * fRec17[1] - fConst19 * fRec17[2]) + fConst22 * fRec18[0];
			fRec17[0] = ((std::fabs(fTemp28) > 1.1754944e-38f) ? fTemp28 : 0.0f);
			float fTemp29 = fConst23 * (fConst25 * fRec20[1] - fConst23 * fRec20[2]) + fConst26 * fRec18[0];
			fRec20[0] = ((std::fabs(fTemp29) > 1.1754944e-38f) ? fTemp29 : 0.0f);
			float fTemp30 = fConst27 * (fConst29 * fRec21[1] - fConst27 * fRec21[2]) + fConst30 * fRec18[0];
			fRec21[0] = ((std::fabs(fTemp30) > 1.1754944e-38f) ? fTemp30 : 0.0f);
			float fTemp31 = fConst34 * fRec18[0];
			float fTemp32 = fConst31 * (fConst33 * fRec22[1] - fConst31 * fRec22[2]) + fTemp31;
			fRec22[0] = ((std::fabs(fTemp32) > 1.1754944e-38f) ? fTemp32 : 0.0f);
			float fTemp33 = fConst35 * (fConst37 * fRec23[1] - fConst35 * fRec23[2]) + fConst38 * fRec18[0];
			fRec23[0] = ((std::fabs(fTemp33) > 1.1754944e-38f) ? fTemp33 : 0.0f);
			float fTemp34 = fConst39 * (fConst41 * fRec24[1] - fConst39 * fRec24[2]) + fConst42 * fRec18[0];
			fRec24[0] = ((std::fabs(fTemp34) > 1.1754944e-38f) ? fTemp34 : 0.0f);
			float fTemp35 = fConst43 * (fConst45 * fRec25[1] - fConst43 * fRec25[2]) + fConst46 * fRec18[0];
			fRec25[0] = ((std::fabs(fTemp35) > 1.1754944e-38f) ? fTemp35 : 0.0f);
			float fTemp36 = fTemp31 + fConst4 * (fConst33 * fRec26[1] - fConst4 * fRec26[2]);
			fRec26[0] = ((std::fabs(fTemp36) > 1.1754944e-38f) ? fTemp36 : 0.0f);
			float fTemp37 = fConst49 * fRec28[1] + fConst50 * fTemp22;
			fRec28[0] = ((std::fabs(fTemp37) > 1.1754944e-38f) ? fTemp37 : 0.0f);
			float fTemp38 = fConst47 * fRec27[1] + fConst48 * (4.656613e-10f * fTemp22 - fRec28[0]);
			fRec27[0] = ((std::fabs(fTemp38) > 1.1754944e-38f) ? fTemp38 : 0.0f);
			float fTemp39 = fConst16 * (fConst52 * fRec29[1] - fConst16 * fRec29[2]) + fConst53 * fTemp22;
			fRec29[0] = ((std::fabs(fTemp39) > 1.1754944e-38f) ? fTemp39 : 0.0f);
			float fTemp40 = ((iTemp0) ? 1.0f : fSlow37 * fRec30[1]);
			fRec30[0] = ((std::fabs(fTemp40) > 1.1754944e-38f) ? fTemp40 : 0.0f);
			float fTemp41 = fConst55 * fRec31[1] + fConst56 * std::fabs(fTemp21);
			fRec31[0] = ((std::fabs(fTemp41) > 1.1754944e-38f) ? fTemp41 : 0.0f);
			float fTemp42 = fSlow0 * fRec0[1] + fSlow1 * (fSlow8 * fTemp21 + fSlow30 * (4.656613e-10f * fTemp24 - fRec16[0]) + fSlow31 * (fRec17[0] + 0.7f * fRec20[0] + 0.5f * fRec21[0] + 0.35f * fRec22[0] + 0.25f * fRec23[0]) + fSlow34 * (fRec24[0] + 0.55f * fRec25[0] + 0.35f * fRec26[0]) + fSlow35 * (fRec27[0] + 0.12f * fRec29[0]) * (0.65f * fRec30[0] + 0.9f * fRec31[0]));
			fRec0[0] = ((std::fabs(fTemp42) > 1.1754944e-38f) ? fTemp42 : 0.0f);
			output0[i0] = static_cast<FAUSTFLOAT>(fRec0[0]);
			float fTemp43 = ((iTemp0) ? 1.0f : fSlow38 * fRec32[1]);
			fRec32[0] = ((std::fabs(fTemp43) > 1.1754944e-38f) ? fTemp43 : 0.0f);
			output1[i0] = static_cast<FAUSTFLOAT>(fRec32[0]);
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
			iRec14[1] = iRec14[0];
			fRec15[1] = fRec15[0];
			fRec16[1] = fRec16[0];
			fRec19[1] = fRec19[0];
			fRec18[1] = fRec18[0];
			fRec17[2] = fRec17[1];
			fRec17[1] = fRec17[0];
			fRec20[2] = fRec20[1];
			fRec20[1] = fRec20[0];
			fRec21[2] = fRec21[1];
			fRec21[1] = fRec21[0];
			fRec22[2] = fRec22[1];
			fRec22[1] = fRec22[0];
			fRec23[2] = fRec23[1];
			fRec23[1] = fRec23[0];
			fRec24[2] = fRec24[1];
			fRec24[1] = fRec24[0];
			fRec25[2] = fRec25[1];
			fRec25[1] = fRec25[0];
			fRec26[2] = fRec26[1];
			fRec26[1] = fRec26[0];
			fRec28[1] = fRec28[0];
			fRec27[1] = fRec27[0];
			fRec29[2] = fRec29[1];
			fRec29[1] = fRec29[0];
			fRec30[1] = fRec30[0];
			fRec31[1] = fRec31[0];
			fRec0[1] = fRec0[0];
			fRec32[1] = fRec32[0];
		}
	}

};
}

#endif
