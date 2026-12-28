/* ------------------------------------------------------------
author: "Future Native Audio"
copyright: "Future Native Audio 2026"
license: "Future Native Audio, all rights reserved (own work; no Faust library used)"
name: "Chimes and bells"
Code generated with Faust 2.88.0 (https://faust.grame.fr)
Compilation options: -a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaChimeDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1
------------------------------------------------------------ */

#ifndef  __FnaChimeDsp_H__
#define  __FnaChimeDsp_H__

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
#define FAUSTCLASS FnaChimeDsp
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


class FnaChimeDsp : public dsp {
	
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
	FAUSTFLOAT fHslider9;
	float fConst5;
	float fRec4[3];
	float fRec5[3];
	float fRec6[3];
	float fRec7[3];
	float fRec8[3];
	float fRec9[3];
	float fRec10[3];
	float fRec11[3];
	float fRec12[3];
	float fRec13[3];
	float fRec14[3];
	float fRec15[3];
	float fRec16[3];
	float fRec17[3];
	float fRec18[3];
	float fConst6;
	float fConst7;
	int iRec20[2];
	float fConst8;
	float fRec21[2];
	float fConst9;
	float fConst10;
	float fRec22[2];
	float fRec19[2];
	float fConst11;
	float fConst12;
	float fConst13;
	float fConst14;
	float fRec25[2];
	float fRec24[2];
	float fRec23[2];
	float fRec0[2];
	float fRec26[2];
	
 public:
	FnaChimeDsp() {
	}
	
	FnaChimeDsp(const FnaChimeDsp&) = default;
	
	virtual ~FnaChimeDsp() = default;
	
	FnaChimeDsp& operator=(const FnaChimeDsp&) = default;
	
	void metadata(Meta* m) { 
		m->declare("author", "Future Native Audio");
		m->declare("compile_options", "-a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaChimeDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1");
		m->declare("copyright", "Future Native Audio 2026");
		m->declare("description", "struck bells, tubular bells and chime bars: eight damped modes with the real partial series, a clapper or mallet pulse and a beating shimmer; pitch follows the note.");
		m->declare("filename", "fna-chime.dsp");
		m->declare("fna_note_step", "0.75");
		m->declare("fna_pool_sustains", "0");
		m->declare("license", "Future Native Audio, all rights reserved (own work; no Faust library used)");
		m->declare("name", "Chimes and bells");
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
		fConst6 = std::exp(-(6.2831855f * (std::min<float>(9e+03f, fConst2) / fConst0)));
		fConst7 = 1.0f - fConst6;
		fConst8 = std::exp(-(1151.2925f / fConst0));
		fConst9 = std::exp(-(6.2831855f * (std::min<float>(2.5e+03f, fConst2) / fConst0)));
		fConst10 = 4.656613e-10f * (1.0f - fConst9);
		fConst11 = std::exp(-(6.2831855f * (std::min<float>(2e+02f, fConst2) / fConst0)));
		fConst12 = 1.0f - fConst11;
		fConst13 = 4.656613e-10f * fConst12;
		fConst14 = std::exp(-(460.517f / fConst0));
	}
	
	virtual void instanceResetUserInterface() {
		fHslider0 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider1 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider2 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider3 = static_cast<FAUSTFLOAT>(16.0f);
		fHslider4 = static_cast<FAUSTFLOAT>(8e+01f);
		fHslider5 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider6 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider7 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider8 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider9 = static_cast<FAUSTFLOAT>(4e+01f);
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
		for (int l10 = 0; l10 < 3; l10 = faust_wrap_add(l10, 1)) {
			fRec10[l10] = 0.0f;
		}
		for (int l11 = 0; l11 < 3; l11 = faust_wrap_add(l11, 1)) {
			fRec11[l11] = 0.0f;
		}
		for (int l12 = 0; l12 < 3; l12 = faust_wrap_add(l12, 1)) {
			fRec12[l12] = 0.0f;
		}
		for (int l13 = 0; l13 < 3; l13 = faust_wrap_add(l13, 1)) {
			fRec13[l13] = 0.0f;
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
		for (int l19 = 0; l19 < 2; l19 = faust_wrap_add(l19, 1)) {
			iRec20[l19] = 0;
		}
		for (int l20 = 0; l20 < 2; l20 = faust_wrap_add(l20, 1)) {
			fRec21[l20] = 0.0f;
		}
		for (int l21 = 0; l21 < 2; l21 = faust_wrap_add(l21, 1)) {
			fRec22[l21] = 0.0f;
		}
		for (int l22 = 0; l22 < 2; l22 = faust_wrap_add(l22, 1)) {
			fRec19[l22] = 0.0f;
		}
		for (int l23 = 0; l23 < 2; l23 = faust_wrap_add(l23, 1)) {
			fRec25[l23] = 0.0f;
		}
		for (int l24 = 0; l24 < 2; l24 = faust_wrap_add(l24, 1)) {
			fRec24[l24] = 0.0f;
		}
		for (int l25 = 0; l25 < 2; l25 = faust_wrap_add(l25, 1)) {
			fRec23[l25] = 0.0f;
		}
		for (int l26 = 0; l26 < 2; l26 = faust_wrap_add(l26, 1)) {
			fRec0[l26] = 0.0f;
		}
		for (int l27 = 0; l27 < 2; l27 = faust_wrap_add(l27, 1)) {
			fRec26[l27] = 0.0f;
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
	
	virtual FnaChimeDsp* clone() {
		return new FnaChimeDsp(*this);
	}
	
	virtual int getSampleRate() {
		return fSampleRate;
	}
	
	virtual void buildUserInterface(UI* ui_interface) {
		ui_interface->openVerticalBox("Chimes and bells");
		ui_interface->declare(&fHslider6, "group", "Amp");
		ui_interface->addHorizontalSlider("dec", &fHslider6, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("hard", &fHslider7, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider2, "group", "Amp");
		ui_interface->addHorizontalSlider("lvl", &fHslider2, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("posn", &fHslider4, FAUSTFLOAT(8e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("ptch", &fHslider5, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("shim", &fHslider9, FAUSTFLOAT(4e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("tone", &fHslider0, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("trig", &fHslider8, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("type", &fHslider3, FAUSTFLOAT(16.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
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
		float fSlow5 = static_cast<float>(iSlow2 == 2);
		float fSlow6 = 0.003937008f * fSlow1 * (1.0f - fSlow0) * std::pow(0.007874016f * static_cast<float>(fHslider2), 1.5f) * (0.476f * fSlow3 + 0.674f * fSlow4 + 0.783f * fSlow5);
		float fSlow7 = 0.5f * fSlow3;
		float fSlow8 = 0.003464567f * static_cast<float>(fHslider4) + 0.06f;
		float fSlow9 = std::pow(2.0f, 0.083333336f * (0.75f * static_cast<float>(fHslider5) + -45.0f));
		float fSlow10 = fSlow9 * (fSlow5 + fSlow7 + 0.2222f * fSlow4);
		float fSlow11 = (fSlow5 + fSlow7 + 0.08f * fSlow4) * (0.75f * std::fabs(std::sin(3.1415927f * fSlow8)) + 0.25f) * static_cast<float>((444.4f * fSlow10) < fConst3);
		float fSlow12 = fSlow3 + fSlow4;
		float fSlow13 = 0.3f * fSlow5;
		float fSlow14 = std::max<float>(std::min<float>(std::min<float>((6.0f * fSlow3 + 5.0f * fSlow4 + 4.5f * fSlow5) * std::pow(0.59460366f / fSlow9, 0.4f * fSlow12 + fSlow13), 16.0f) * std::pow(2.0f, 0.03125f * (static_cast<float>(fHslider6) + -64.0f)), 3e+01f), 0.05f);
		float fSlow15 = fSlow14 * (fSlow5 + 1.6f * fSlow3 + 1.2f * fSlow4);
		float fSlow16 = std::exp(-(fConst4 / fSlow15));
		float fSlow17 = fConst1 * std::min<float>(4.4e+02f * fSlow10, fConst2);
		float fSlow18 = 2.0f * std::cos(fSlow17);
		float fSlow19 = std::sin(fSlow17);
		float fSlow20 = std::pow(2.0f, 0.03937008f * (static_cast<float>(fHslider7) + -64.0f));
		float fSlow21 = std::pow(2.0f, 0.009448819f * (fSlow1 + -1e+02f));
		float fSlow22 = std::exp(-(fConst1 * std::min<float>((2.2e+03f * fSlow3 + 1.5e+03f * fSlow4 + 2.8e+03f * fSlow5) * fSlow20 * fSlow21, fConst2)));
		float fSlow23 = 1.0f - fSlow22;
		int iSlow24 = static_cast<float>(fHslider8) > 0.0f;
		float fSlow25 = 0.007874016f * static_cast<float>(fHslider9);
		float fSlow26 = std::exp(-(fConst5 / fSlow15));
		float fSlow27 = fConst1 * std::min<float>(441.1f * fSlow10, fConst2);
		float fSlow28 = 2.0f * std::cos(fSlow27);
		float fSlow29 = std::sin(fSlow27);
		float fSlow30 = 0.25f * fSlow4;
		float fSlow31 = fSlow9 * (fSlow3 + 0.6173f * fSlow4 + 2.756f * fSlow5);
		float fSlow32 = (fSlow3 + fSlow30 + 0.5f * fSlow5) * (0.75f * std::fabs(std::sin(6.2831855f * fSlow8)) + 0.25f) * static_cast<float>((444.4f * fSlow31) < fConst3);
		float fSlow33 = fSlow14 * (1.2f * fSlow12 + 0.6f * fSlow5);
		float fSlow34 = std::exp(-(fConst4 / fSlow33));
		float fSlow35 = fConst1 * std::min<float>(4.4e+02f * fSlow31, fConst2);
		float fSlow36 = 2.0f * std::cos(fSlow35);
		float fSlow37 = std::sin(fSlow35);
		float fSlow38 = std::exp(-(fConst5 / fSlow33));
		float fSlow39 = fConst1 * std::min<float>(441.485f * fSlow31, fConst2);
		float fSlow40 = 2.0f * std::cos(fSlow39);
		float fSlow41 = std::sin(fSlow39);
		float fSlow42 = 0.8f * fSlow3;
		float fSlow43 = 0.45f * fSlow4;
		float fSlow44 = fSlow9 * (1.2f * fSlow3 + 1.2099f * fSlow4 + 5.404f * fSlow5);
		float fSlow45 = (fSlow13 + fSlow42 + fSlow43) * (0.75f * std::fabs(std::sin(9.424778f * fSlow8)) + 0.25f) * static_cast<float>((444.4f * fSlow44) < fConst3);
		float fSlow46 = 0.35f * fSlow5;
		float fSlow47 = fSlow14 * (fSlow42 + 1.1f * fSlow4 + fSlow46);
		float fSlow48 = std::exp(-(fConst4 / fSlow47));
		float fSlow49 = fConst1 * std::min<float>(4.4e+02f * fSlow44, fConst2);
		float fSlow50 = 2.0f * std::cos(fSlow49);
		float fSlow51 = std::sin(fSlow49);
		float fSlow52 = std::exp(-(fConst5 / fSlow47));
		float fSlow53 = fConst1 * std::min<float>(441.87f * fSlow44, fConst2);
		float fSlow54 = 2.0f * std::cos(fSlow53);
		float fSlow55 = std::sin(fSlow53);
		float fSlow56 = 0.2f * fSlow5;
		float fSlow57 = 1.5f * fSlow3;
		float fSlow58 = fSlow9 * (fSlow57 + 2.0f * fSlow4 + 8.933f * fSlow5);
		float fSlow59 = (fSlow56 + fSlow4 + 0.45f * fSlow3) * (0.75f * std::fabs(std::sin(12.566371f * fSlow8)) + 0.25f) * static_cast<float>((444.4f * fSlow58) < fConst3);
		float fSlow60 = fSlow14 * (fSlow4 + 0.6f * fSlow3 + fSlow56);
		float fSlow61 = std::exp(-(fConst4 / fSlow60));
		float fSlow62 = fConst1 * std::min<float>(4.4e+02f * fSlow58, fConst2);
		float fSlow63 = 2.0f * std::cos(fSlow62);
		float fSlow64 = std::sin(fSlow62);
		float fSlow65 = std::exp(-(fConst5 / fSlow60));
		float fSlow66 = fConst1 * std::min<float>(442.255f * fSlow58, fConst2);
		float fSlow67 = 2.0f * std::cos(fSlow66);
		float fSlow68 = std::sin(fSlow66);
		float fSlow69 = 0.12f * fSlow5;
		float fSlow70 = 0.9f * fSlow3;
		float fSlow71 = fSlow9 * (2.0f * fSlow3 + 2.9877f * fSlow4 + 13.34f * fSlow5);
		float fSlow72 = (fSlow69 + fSlow4 + fSlow70) * (0.75f * std::fabs(std::sin(15.707963f * fSlow8)) + 0.25f) * static_cast<float>((444.4f * fSlow71) < fConst3);
		float fSlow73 = fSlow14 * (fSlow70 + 0.8f * fSlow4 + fSlow69);
		float fSlow74 = std::exp(-(fConst4 / fSlow73));
		float fSlow75 = fConst1 * std::min<float>(4.4e+02f * fSlow71, fConst2);
		float fSlow76 = 2.0f * std::cos(fSlow75);
		float fSlow77 = std::sin(fSlow75);
		float fSlow78 = std::exp(-(fConst5 / fSlow73));
		float fSlow79 = fConst1 * std::min<float>(442.64f * fSlow71, fConst2);
		float fSlow80 = 2.0f * std::cos(fSlow79);
		float fSlow81 = std::sin(fSlow79);
		float fSlow82 = 0.08f * fSlow5;
		float fSlow83 = 0.3f * fSlow3;
		float fSlow84 = fSlow9 * (2.5f * fSlow3 + 4.1728f * fSlow4 + 18.64f * fSlow5);
		float fSlow85 = (fSlow82 + fSlow83 + 0.7f * fSlow4) * (0.75f * std::fabs(std::sin(18.849556f * fSlow8)) + 0.25f) * static_cast<float>((444.4f * fSlow84) < fConst3);
		float fSlow86 = fSlow14 * (0.4f * fSlow3 + 0.6f * fSlow4 + fSlow82);
		float fSlow87 = std::exp(-(fConst4 / fSlow86));
		float fSlow88 = fConst1 * std::min<float>(4.4e+02f * fSlow84, fConst2);
		float fSlow89 = 2.0f * std::cos(fSlow88);
		float fSlow90 = std::sin(fSlow88);
		float fSlow91 = std::exp(-(fConst5 / fSlow86));
		float fSlow92 = fConst1 * std::min<float>(443.025f * fSlow84, fConst2);
		float fSlow93 = 2.0f * std::cos(fSlow92);
		float fSlow94 = std::sin(fSlow92);
		float fSlow95 = fSlow9 * (3.0f * fSlow3 + 5.5556f * fSlow4 + 25.1f * fSlow5);
		float fSlow96 = (0.4f * fSlow4 + 0.25f * fSlow3 + 0.04f * fSlow5) * (0.75f * std::fabs(std::sin(21.991148f * fSlow8)) + 0.25f) * static_cast<float>((444.4f * fSlow95) < fConst3);
		float fSlow97 = fSlow14 * (fSlow83 + fSlow43 + 0.05f * fSlow5);
		float fSlow98 = std::exp(-(fConst4 / fSlow97));
		float fSlow99 = fConst1 * std::min<float>(4.4e+02f * fSlow95, fConst2);
		float fSlow100 = 2.0f * std::cos(fSlow99);
		float fSlow101 = std::sin(fSlow99);
		float fSlow102 = std::exp(-(fConst5 / fSlow97));
		float fSlow103 = fConst1 * std::min<float>(443.41f * fSlow95, fConst2);
		float fSlow104 = 2.0f * std::cos(fSlow103);
		float fSlow105 = std::sin(fSlow103);
		float fSlow106 = 0.2f * fSlow3;
		float fSlow107 = fSlow9 * (4.0f * fSlow3 + 7.1358f * fSlow4 + 32.7f * fSlow5);
		float fSlow108 = (fSlow106 + fSlow30 + 0.02f * fSlow5) * (0.75f * std::fabs(std::sin(25.132742f * fSlow8)) + 0.25f) * static_cast<float>((444.4f * fSlow107) < fConst3);
		float fSlow109 = fSlow14 * (fSlow106 + 0.3f * fSlow4 + 0.03f * fSlow5);
		float fSlow110 = std::exp(-(fConst4 / fSlow109));
		float fSlow111 = fConst1 * std::min<float>(4.4e+02f * fSlow107, fConst2);
		float fSlow112 = 2.0f * std::cos(fSlow111);
		float fSlow113 = std::sin(fSlow111);
		float fSlow114 = std::exp(-(fConst5 / fSlow109));
		float fSlow115 = fConst1 * std::min<float>(443.795f * fSlow107, fConst2);
		float fSlow116 = 2.0f * std::cos(fSlow115);
		float fSlow117 = std::sin(fSlow115);
		float fSlow118 = fSlow20 * fSlow21;
		float fSlow119 = (fSlow46 + fSlow7 + fSlow30) * std::min<float>(fSlow118, 6.0f);
		float fSlow120 = (fSlow57 + 3.0f * fSlow4) * std::min<float>(fSlow118, 3.0f);
		float fSlow121 = std::exp(-(fConst4 / (1.4166666f * fSlow15 + 0.05f)));
		for (int i0 = 0; i0 < count; i0 = faust_wrap_add(i0, 1)) {
			iVec0[0] = iSlow24;
			int iTemp0 = (faust_wrap_sub(iSlow24, iVec0[1])) > 0;
			float fTemp1 = fSlow23 * static_cast<float>(iTemp0) + fSlow22 * fRec3[1];
			fRec3[0] = ((std::fabs(fTemp1) > 1.1754944e-38f) ? fTemp1 : 0.0f);
			float fTemp2 = fSlow22 * fRec2[1] + fSlow23 * fRec3[0];
			fRec2[0] = ((std::fabs(fTemp2) > 1.1754944e-38f) ? fTemp2 : 0.0f);
			float fTemp3 = fSlow16 * (fSlow18 * fRec1[1] - fSlow16 * fRec1[2]) + fSlow19 * fRec2[0];
			fRec1[0] = ((std::fabs(fTemp3) > 1.1754944e-38f) ? fTemp3 : 0.0f);
			float fTemp4 = fSlow26 * (fSlow28 * fRec4[1] - fSlow26 * fRec4[2]) + fSlow29 * fRec2[0];
			fRec4[0] = ((std::fabs(fTemp4) > 1.1754944e-38f) ? fTemp4 : 0.0f);
			float fTemp5 = fSlow34 * (fSlow36 * fRec5[1] - fSlow34 * fRec5[2]) + fSlow37 * fRec2[0];
			fRec5[0] = ((std::fabs(fTemp5) > 1.1754944e-38f) ? fTemp5 : 0.0f);
			float fTemp6 = fSlow38 * (fSlow40 * fRec6[1] - fSlow38 * fRec6[2]) + fSlow41 * fRec2[0];
			fRec6[0] = ((std::fabs(fTemp6) > 1.1754944e-38f) ? fTemp6 : 0.0f);
			float fTemp7 = fSlow48 * (fSlow50 * fRec7[1] - fSlow48 * fRec7[2]) + fSlow51 * fRec2[0];
			fRec7[0] = ((std::fabs(fTemp7) > 1.1754944e-38f) ? fTemp7 : 0.0f);
			float fTemp8 = fSlow52 * (fSlow54 * fRec8[1] - fSlow52 * fRec8[2]) + fSlow55 * fRec2[0];
			fRec8[0] = ((std::fabs(fTemp8) > 1.1754944e-38f) ? fTemp8 : 0.0f);
			float fTemp9 = fSlow61 * (fSlow63 * fRec9[1] - fSlow61 * fRec9[2]) + fSlow64 * fRec2[0];
			fRec9[0] = ((std::fabs(fTemp9) > 1.1754944e-38f) ? fTemp9 : 0.0f);
			float fTemp10 = fSlow65 * (fSlow67 * fRec10[1] - fSlow65 * fRec10[2]) + fSlow68 * fRec2[0];
			fRec10[0] = ((std::fabs(fTemp10) > 1.1754944e-38f) ? fTemp10 : 0.0f);
			float fTemp11 = fSlow74 * (fSlow76 * fRec11[1] - fSlow74 * fRec11[2]) + fSlow77 * fRec2[0];
			fRec11[0] = ((std::fabs(fTemp11) > 1.1754944e-38f) ? fTemp11 : 0.0f);
			float fTemp12 = fSlow78 * (fSlow80 * fRec12[1] - fSlow78 * fRec12[2]) + fSlow81 * fRec2[0];
			fRec12[0] = ((std::fabs(fTemp12) > 1.1754944e-38f) ? fTemp12 : 0.0f);
			float fTemp13 = fSlow87 * (fSlow89 * fRec13[1] - fSlow87 * fRec13[2]) + fSlow90 * fRec2[0];
			fRec13[0] = ((std::fabs(fTemp13) > 1.1754944e-38f) ? fTemp13 : 0.0f);
			float fTemp14 = fSlow91 * (fSlow93 * fRec14[1] - fSlow91 * fRec14[2]) + fSlow94 * fRec2[0];
			fRec14[0] = ((std::fabs(fTemp14) > 1.1754944e-38f) ? fTemp14 : 0.0f);
			float fTemp15 = fSlow98 * (fSlow100 * fRec15[1] - fSlow98 * fRec15[2]) + fSlow101 * fRec2[0];
			fRec15[0] = ((std::fabs(fTemp15) > 1.1754944e-38f) ? fTemp15 : 0.0f);
			float fTemp16 = fSlow102 * (fSlow104 * fRec16[1] - fSlow102 * fRec16[2]) + fSlow105 * fRec2[0];
			fRec16[0] = ((std::fabs(fTemp16) > 1.1754944e-38f) ? fTemp16 : 0.0f);
			float fTemp17 = fSlow110 * (fSlow112 * fRec17[1] - fSlow110 * fRec17[2]) + fSlow113 * fRec2[0];
			fRec17[0] = ((std::fabs(fTemp17) > 1.1754944e-38f) ? fTemp17 : 0.0f);
			float fTemp18 = fSlow114 * (fSlow116 * fRec18[1] - fSlow114 * fRec18[2]) + fSlow117 * fRec2[0];
			fRec18[0] = ((std::fabs(fTemp18) > 1.1754944e-38f) ? fTemp18 : 0.0f);
			iRec20[0] = faust_wrap_add(12345, faust_wrap_mul(1103515245, iRec20[1]));
			float fTemp19 = static_cast<float>(iRec20[0]);
			float fTemp20 = ((iTemp0) ? 1.0f : fConst8 * fRec21[1]);
			fRec21[0] = ((std::fabs(fTemp20) > 1.1754944e-38f) ? fTemp20 : 0.0f);
			float fTemp21 = fTemp19 * fRec21[0];
			float fTemp22 = fConst9 * fRec22[1] + fConst10 * fTemp21;
			fRec22[0] = ((std::fabs(fTemp22) > 1.1754944e-38f) ? fTemp22 : 0.0f);
			float fTemp23 = fConst6 * fRec19[1] + fConst7 * (4.656613e-10f * fTemp21 - fRec22[0]);
			fRec19[0] = ((std::fabs(fTemp23) > 1.1754944e-38f) ? fTemp23 : 0.0f);
			float fTemp24 = ((iTemp0) ? 1.0f : fConst14 * fRec25[1]);
			fRec25[0] = ((std::fabs(fTemp24) > 1.1754944e-38f) ? fTemp24 : 0.0f);
			float fTemp25 = fConst11 * fRec24[1] + fConst13 * fTemp19 * fRec25[0];
			fRec24[0] = ((std::fabs(fTemp25) > 1.1754944e-38f) ? fTemp25 : 0.0f);
			float fTemp26 = fConst11 * fRec23[1] + fConst12 * fRec24[0];
			fRec23[0] = ((std::fabs(fTemp26) > 1.1754944e-38f) ? fTemp26 : 0.0f);
			float fTemp27 = fSlow0 * fRec0[1] + fSlow6 * (fSlow11 * (fRec1[0] + fSlow25 * fRec4[0]) + fSlow32 * (fRec5[0] + fSlow25 * fRec6[0]) + fSlow45 * (fRec7[0] + fSlow25 * fRec8[0]) + fSlow59 * (fRec9[0] + fSlow25 * fRec10[0]) + fSlow72 * (fRec11[0] + fSlow25 * fRec12[0]) + fSlow85 * (fRec13[0] + fSlow25 * fRec14[0]) + fSlow96 * (fRec15[0] + fSlow25 * fRec16[0]) + fSlow108 * (fRec17[0] + fSlow25 * fRec18[0]) + fSlow119 * fRec19[0] + fSlow120 * fRec23[0]);
			fRec0[0] = ((std::fabs(fTemp27) > 1.1754944e-38f) ? fTemp27 : 0.0f);
			output0[i0] = static_cast<FAUSTFLOAT>(fRec0[0]);
			float fTemp28 = ((iTemp0) ? 1.0f : fSlow121 * fRec26[1]);
			fRec26[0] = ((std::fabs(fTemp28) > 1.1754944e-38f) ? fTemp28 : 0.0f);
			output1[i0] = static_cast<FAUSTFLOAT>(fRec26[0]);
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
			fRec10[2] = fRec10[1];
			fRec10[1] = fRec10[0];
			fRec11[2] = fRec11[1];
			fRec11[1] = fRec11[0];
			fRec12[2] = fRec12[1];
			fRec12[1] = fRec12[0];
			fRec13[2] = fRec13[1];
			fRec13[1] = fRec13[0];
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
			iRec20[1] = iRec20[0];
			fRec21[1] = fRec21[0];
			fRec22[1] = fRec22[0];
			fRec19[1] = fRec19[0];
			fRec25[1] = fRec25[0];
			fRec24[1] = fRec24[0];
			fRec23[1] = fRec23[0];
			fRec0[1] = fRec0[0];
			fRec26[1] = fRec26[0];
		}
	}

};
}

#endif
