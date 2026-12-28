/* ------------------------------------------------------------
author: "Future Native Audio"
copyright: "Future Native Audio 2026"
license: "Future Native Audio, all rights reserved (own work; uses only the delays.lib fractional delay, LGPL with the Faust exception)"
name: "Upright/slap bass"
Code generated with Faust 2.88.0 (https://faust.grame.fr)
Compilation options: -a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaUbassDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1
------------------------------------------------------------ */

#ifndef  __FnaUbassDsp_H__
#define  __FnaUbassDsp_H__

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
#define FAUSTCLASS FnaUbassDsp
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

static float FnaUbassDsp_faustpower2_f(float value) {
	return value * value;
}

class FnaUbassDsp : public dsp {
	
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
	FAUSTFLOAT fHslider6;
	FAUSTFLOAT fHslider7;
	float fConst4;
	float fRec1[2];
	float fRec2[2];
	float fRec3[2];
	FAUSTFLOAT fHslider8;
	int iVec0[2];
	float fConst5;
	float fRec5[2];
	int iRec6[2];
	float fConst6;
	float fRec7[2];
	float fRec8[2];
	float fRec10[2];
	float fRec9[2];
	FAUSTFLOAT fHslider9;
	int IOTA0;
	float fVec1[2048];
	float fVec2[4096];
	float fRec4[3];
	float fConst7;
	float fRec11[2];
	float fConst8;
	float fConst9;
	float fRec12[2];
	float fConst10;
	float fConst11;
	float fConst12;
	float fRec13[3];
	float fConst13;
	float fConst14;
	float fConst15;
	float fRec14[3];
	float fConst16;
	float fConst17;
	float fConst18;
	float fRec15[3];
	float fConst19;
	float fConst20;
	float fConst21;
	float fRec16[3];
	float fConst22;
	float fConst23;
	float fConst24;
	float fRec17[3];
	float fConst25;
	float fConst26;
	float fConst27;
	float fRec18[3];
	float fConst28;
	float fConst29;
	float fConst30;
	float fRec19[3];
	float fConst31;
	float fConst32;
	float fConst33;
	float fRec20[3];
	float fConst34;
	float fConst35;
	float fConst36;
	float fRec21[3];
	float fRec0[2];
	float fConst37;
	float fRec22[2];
	
 public:
	FnaUbassDsp() {
	}
	
	FnaUbassDsp(const FnaUbassDsp&) = default;
	
	virtual ~FnaUbassDsp() = default;
	
	FnaUbassDsp& operator=(const FnaUbassDsp&) = default;
	
	void metadata(Meta* m) { 
		m->declare("author", "Future Native Audio");
		m->declare("compile_options", "-a engine/faust/fnaFaustArch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn FnaUbassDsp -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 1");
		m->declare("copyright", "Future Native Audio 2026");
		m->declare("delays.lib/fdelay4:author", "Julius O. Smith III");
		m->declare("delays.lib/fdelayltv:author", "Julius O. Smith III");
		m->declare("delays.lib/name", "Faust Delay Library");
		m->declare("delays.lib/version", "1.2.0");
		m->declare("description", "an upright bass: a long waveguide string with frequency-dependent loss, pulled by a finger at a chosen position, through a large wooden body; TYPE morphs the pizzicato into a slap with fingerboard clack and buzz, MUTE lays the palm on the string.");
		m->declare("filename", "fna-ubass.dsp");
		m->declare("fna_note_step", "0.5");
		m->declare("fna_pool_sustains", "1");
		m->declare("license", "Future Native Audio, all rights reserved (own work; uses only the delays.lib fractional delay, LGPL with the Faust exception)");
		m->declare("maths.lib/author", "GRAME");
		m->declare("maths.lib/copyright", "GRAME");
		m->declare("maths.lib/license", "LicenseRef-LGPL-2.1-or-later-with-Faust-exception");
		m->declare("maths.lib/name", "Faust Math Library");
		m->declare("maths.lib/version", "2.9.0");
		m->declare("name", "Upright/slap bass");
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
		fConst3 = 5.0660592e-08f * FnaUbassDsp_faustpower2_f(fConst0);
		fConst4 = 0.2f * fConst0;
		fConst5 = std::exp(-(86.34694f / fConst0));
		fConst6 = std::exp(-(2302.585f / fConst0));
		fConst7 = std::exp(-(27.63102f / fConst0));
		fConst8 = std::exp(-(6.2831855f * (std::min<float>(3e+01f, fConst2) / fConst0)));
		fConst9 = 1.0f - fConst8;
		fConst10 = std::exp(-(22.776546f / fConst0));
		fConst11 = 2.0f * std::cos(6.2831855f * (std::min<float>(58.0f, fConst2) / fConst0));
		fConst12 = 0.5f * (1.0f - FnaUbassDsp_faustpower2_f(fConst10));
		fConst13 = std::exp(-(30.787607f / fConst0));
		fConst14 = 2.0f * std::cos(6.2831855f * (std::min<float>(98.0f, fConst2) / fConst0));
		fConst15 = 0.5f * (1.0f - FnaUbassDsp_faustpower2_f(fConst13));
		fConst16 = std::exp(-(54.97787f / fConst0));
		fConst17 = 2.0f * std::cos(6.2831855f * (std::min<float>(175.0f, fConst2) / fConst0));
		fConst18 = 0.5f * (1.0f - FnaUbassDsp_faustpower2_f(fConst16));
		fConst19 = std::exp(-(76.96902f / fConst0));
		fConst20 = 2.0f * std::cos(6.2831855f * (std::min<float>(245.0f, fConst2) / fConst0));
		fConst21 = 0.5f * (1.0f - FnaUbassDsp_faustpower2_f(fConst19));
		fConst22 = std::exp(-(106.81415f / fConst0));
		fConst23 = 2.0f * std::cos(6.2831855f * (std::min<float>(3.4e+02f, fConst2) / fConst0));
		fConst24 = 0.5f * (1.0f - FnaUbassDsp_faustpower2_f(fConst22));
		fConst25 = std::exp(-(167.5516f / fConst0));
		fConst26 = 2.0f * std::cos(6.2831855f * (std::min<float>(4.8e+02f, fConst2) / fConst0));
		fConst27 = 0.5f * (1.0f - FnaUbassDsp_faustpower2_f(fConst25));
		fConst28 = std::exp(-(282.74335f / fConst0));
		fConst29 = 2.0f * std::cos(6.2831855f * (std::min<float>(7.2e+02f, fConst2) / fConst0));
		fConst30 = 0.5f * (1.0f - FnaUbassDsp_faustpower2_f(fConst28));
		fConst31 = std::exp(-(575.9587f / fConst0));
		fConst32 = 2.0f * std::cos(6.2831855f * (std::min<float>(1.1e+03f, fConst2) / fConst0));
		fConst33 = 0.5f * (1.0f - FnaUbassDsp_faustpower2_f(fConst31));
		fConst34 = std::exp(-(2617.994f / fConst0));
		fConst35 = 2.0f * std::cos(6.2831855f * (std::min<float>(2.5e+03f, fConst2) / fConst0));
		fConst36 = 0.5f * (1.0f - FnaUbassDsp_faustpower2_f(fConst34));
		fConst37 = 6.907755f / fConst0;
	}
	
	virtual void instanceResetUserInterface() {
		fHslider0 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider1 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider2 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider3 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider4 = static_cast<FAUSTFLOAT>(8e+01f);
		fHslider5 = static_cast<FAUSTFLOAT>(64.0f);
		fHslider6 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider7 = static_cast<FAUSTFLOAT>(56.0f);
		fHslider8 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider9 = static_cast<FAUSTFLOAT>(4e+01f);
	}
	
	virtual void instanceClear() {
		for (int l0 = 0; l0 < 2; l0 = faust_wrap_add(l0, 1)) {
			fRec1[l0] = 0.0f;
		}
		for (int l1 = 0; l1 < 2; l1 = faust_wrap_add(l1, 1)) {
			fRec2[l1] = 0.0f;
		}
		for (int l2 = 0; l2 < 2; l2 = faust_wrap_add(l2, 1)) {
			fRec3[l2] = 0.0f;
		}
		for (int l3 = 0; l3 < 2; l3 = faust_wrap_add(l3, 1)) {
			iVec0[l3] = 0;
		}
		for (int l4 = 0; l4 < 2; l4 = faust_wrap_add(l4, 1)) {
			fRec5[l4] = 0.0f;
		}
		for (int l5 = 0; l5 < 2; l5 = faust_wrap_add(l5, 1)) {
			iRec6[l5] = 0;
		}
		for (int l6 = 0; l6 < 2; l6 = faust_wrap_add(l6, 1)) {
			fRec7[l6] = 0.0f;
		}
		for (int l7 = 0; l7 < 2; l7 = faust_wrap_add(l7, 1)) {
			fRec8[l7] = 0.0f;
		}
		for (int l8 = 0; l8 < 2; l8 = faust_wrap_add(l8, 1)) {
			fRec10[l8] = 0.0f;
		}
		for (int l9 = 0; l9 < 2; l9 = faust_wrap_add(l9, 1)) {
			fRec9[l9] = 0.0f;
		}
		IOTA0 = 0;
		for (int l10 = 0; l10 < 2048; l10 = faust_wrap_add(l10, 1)) {
			fVec1[l10] = 0.0f;
		}
		for (int l11 = 0; l11 < 4096; l11 = faust_wrap_add(l11, 1)) {
			fVec2[l11] = 0.0f;
		}
		for (int l12 = 0; l12 < 3; l12 = faust_wrap_add(l12, 1)) {
			fRec4[l12] = 0.0f;
		}
		for (int l13 = 0; l13 < 2; l13 = faust_wrap_add(l13, 1)) {
			fRec11[l13] = 0.0f;
		}
		for (int l14 = 0; l14 < 2; l14 = faust_wrap_add(l14, 1)) {
			fRec12[l14] = 0.0f;
		}
		for (int l15 = 0; l15 < 3; l15 = faust_wrap_add(l15, 1)) {
			fRec13[l15] = 0.0f;
		}
		for (int l16 = 0; l16 < 3; l16 = faust_wrap_add(l16, 1)) {
			fRec14[l16] = 0.0f;
		}
		for (int l17 = 0; l17 < 3; l17 = faust_wrap_add(l17, 1)) {
			fRec15[l17] = 0.0f;
		}
		for (int l18 = 0; l18 < 3; l18 = faust_wrap_add(l18, 1)) {
			fRec16[l18] = 0.0f;
		}
		for (int l19 = 0; l19 < 3; l19 = faust_wrap_add(l19, 1)) {
			fRec17[l19] = 0.0f;
		}
		for (int l20 = 0; l20 < 3; l20 = faust_wrap_add(l20, 1)) {
			fRec18[l20] = 0.0f;
		}
		for (int l21 = 0; l21 < 3; l21 = faust_wrap_add(l21, 1)) {
			fRec19[l21] = 0.0f;
		}
		for (int l22 = 0; l22 < 3; l22 = faust_wrap_add(l22, 1)) {
			fRec20[l22] = 0.0f;
		}
		for (int l23 = 0; l23 < 3; l23 = faust_wrap_add(l23, 1)) {
			fRec21[l23] = 0.0f;
		}
		for (int l24 = 0; l24 < 2; l24 = faust_wrap_add(l24, 1)) {
			fRec0[l24] = 0.0f;
		}
		for (int l25 = 0; l25 < 2; l25 = faust_wrap_add(l25, 1)) {
			fRec22[l25] = 0.0f;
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
	
	virtual FnaUbassDsp* clone() {
		return new FnaUbassDsp(*this);
	}
	
	virtual int getSampleRate() {
		return fSampleRate;
	}
	
	virtual void buildUserInterface(UI* ui_interface) {
		ui_interface->openVerticalBox("Upright/slap bass");
		ui_interface->addHorizontalSlider("body", &fHslider4, FAUSTFLOAT(8e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider5, "group", "Amp");
		ui_interface->addHorizontalSlider("dec", &fHslider5, FAUSTFLOAT(64.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider2, "group", "Amp");
		ui_interface->addHorizontalSlider("lvl", &fHslider2, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("mute", &fHslider6, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("pos", &fHslider9, FAUSTFLOAT(4e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("ptch", &fHslider7, FAUSTFLOAT(56.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("tone", &fHslider0, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("trig", &fHslider8, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("type", &fHslider3, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->addHorizontalSlider("vel", &fHslider1, FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.0f), FAUSTFLOAT(127.0f), FAUSTFLOAT(1.0f));
		ui_interface->closeBox();
	}
	
	virtual void compute(int count, FAUSTFLOAT** RESTRICT inputs, FAUSTFLOAT** RESTRICT outputs) {
		FAUSTFLOAT* output0 = outputs[0];
		FAUSTFLOAT* output1 = outputs[1];
		float fSlow0 = std::exp(-(fConst1 * std::min<float>(2e+02f * std::pow(2.0f, 0.051968504f * static_cast<float>(fHslider0)), fConst2)));
		float fSlow1 = static_cast<float>(fHslider1);
		float fSlow2 = static_cast<float>(fHslider3);
		float fSlow3 = 0.11338583f * fSlow1 * (1.0f - fSlow0) * std::pow(0.007874016f * static_cast<float>(fHslider2), 1.5f) * (1.0f - 0.0057480317f * fSlow2);
		float fSlow4 = static_cast<float>(fHslider4);
		float fSlow5 = 0.85f - 0.003543307f * fSlow4;
		float fSlow6 = std::pow(2.0f, 0.027541667f * (static_cast<float>(fHslider5) + -64.0f));
		float fSlow7 = 0.007874016f * fSlow2;
		float fSlow8 = 1.0f - fSlow7;
		float fSlow9 = std::pow(0.007874016f * static_cast<float>(fHslider6), 0.7f);
		float fSlow10 = (2.2f * fSlow8 + 0.011023622f * fSlow2) * fSlow6 * std::pow(0.02f, fSlow9);
		float fSlow11 = std::min<float>(4.4e+02f * std::pow(2.0f, 0.083333336f * (std::max<float>(0.5f * static_cast<float>(fHslider7) + 12.0f, 8.0f) + -69.0f)), fConst4);
		float fSlow12 = std::pow(82.0f / fSlow11, 0.3f);
		float fSlow13 = fSlow10 * fSlow12;
		float fSlow14 = std::max<float>(fConst3 * (std::max<float>(6.907755f * (1.0f / std::min<float>(fSlow6 * (0.22f * fSlow8 + 0.003543307f * fSlow2) * std::pow(0.03f, fSlow9), 0.7f * fSlow13) - 1.0f / fSlow13), 0.5f) / fSlow11), 0.0005f);
		float fSlow15 = std::min<float>(((fSlow14 < 0.01f) ? fSlow14 : 0.5f * ((2.0f * fSlow14 + (1.0f - std::sqrt(4.0f * fSlow14 + 1.0f))) / fSlow14)), 0.95f);
		float fSlow16 = 1.0f - fSlow15;
		float fSlow17 = 0.05f * (fSlow7 - 1.0f);
		float fSlow18 = 0.0007086614f * fSlow2;
		float fSlow19 = fSlow17 - fSlow18;
		float fSlow20 = fConst1 * fSlow11;
		float fSlow21 = std::sin(fSlow20);
		float fSlow22 = std::cos(fSlow20);
		float fSlow23 = std::min<float>(std::max<float>(fConst0 * ((1.0f - 0.15915494f * std::atan2(fSlow15 * fSlow21, 1.0f - fSlow15 * fSlow22) - 0.31830987f * (std::atan2(fSlow21, fSlow17 + fSlow22 - fSlow18) - std::atan2(fSlow19 * fSlow21, fSlow19 * fSlow22 + 1.0f))) / fSlow11) + -1.0f, 4.0f), 4.09e+03f);
		float fSlow24 = 0.0006f * fSlow8 + 2.7559056e-05f * fSlow2;
		int iSlow25 = static_cast<float>(fHslider8) > 0.0f;
		float fSlow26 = 0.5f * (0.05f * fSlow8 + 0.015748031f * fSlow2);
		float fSlow27 = std::exp(-(fConst1 * std::min<float>(1.8e+03f * fSlow8 + 9.448819f * fSlow2, fConst2)));
		float fSlow28 = 4.656613e-10f * (1.0f - fSlow27);
		float fSlow29 = std::exp(-(6.907755f / (fSlow10 * fSlow11 * fSlow12) + 0.5f * std::log(FnaUbassDsp_faustpower2_f(fSlow16) / (fSlow15 * (fSlow15 - 2.0f * fSlow22) + 1.0f))));
		float fSlow30 = std::exp(-(fConst1 * std::min<float>((7e+02f * fSlow8 + 35.43307f * fSlow2) * (0.005511811f * fSlow1 + 0.55f), fConst2)));
		float fSlow31 = 1.0f - fSlow30;
		float fSlow32 = std::min<float>(std::max<float>(fConst0 * ((0.0036220471f * static_cast<float>(fHslider9) + 0.04f) / fSlow11), 1.0f), 2e+03f);
		float fSlow33 = std::floor(fSlow32);
		float fSlow34 = fSlow33 + (1.0f - fSlow32);
		int iSlow35 = static_cast<int>(fSlow32);
		int iSlow36 = std::min<int>(2048, std::max<int>(0, iSlow35));
		float fSlow37 = fSlow32 - fSlow33;
		int iSlow38 = std::min<int>(2048, std::max<int>(0, faust_wrap_add(iSlow35, 1)));
		float fSlow39 = 0.0047244094f * fSlow2;
		float fSlow40 = 0.007086614f * fSlow2;
		float fSlow41 = 0.017322835f * fSlow4;
		float fSlow42 = std::exp(-(fConst37 / (0.8f * fSlow13 + 0.1f)));
		for (int i0 = 0; i0 < count; i0 = faust_wrap_add(i0, 1)) {
			float fTemp0 = fSlow15 * fRec1[1] + fSlow16 * fRec4[1];
			fRec1[0] = ((std::fabs(fTemp0) > 1.1754944e-38f) ? fTemp0 : 0.0f);
			float fTemp1 = fRec1[0] - fSlow19 * fRec2[1];
			fRec2[0] = ((std::fabs(fTemp1) > 1.1754944e-38f) ? fTemp1 : 0.0f);
			float fTemp2 = fRec2[1] - fSlow19 * (fRec3[1] - fRec2[0]);
			fRec3[0] = ((std::fabs(fTemp2) > 1.1754944e-38f) ? fTemp2 : 0.0f);
			iVec0[0] = iSlow25;
			int iTemp3 = (faust_wrap_sub(iSlow25, iVec0[1])) > 0;
			float fTemp4 = ((iTemp3) ? 1.0f : fConst5 * fRec5[1]);
			fRec5[0] = ((std::fabs(fTemp4) > 1.1754944e-38f) ? fTemp4 : 0.0f);
			float fTemp5 = fSlow23 * (1.0f - fSlow24 * fRec5[0]);
			float fTemp6 = -1.499995f + fTemp5;
			float fTemp7 = std::floor(fTemp6);
			float fTemp8 = -3.0f - fTemp7 + fTemp5;
			float fTemp9 = -2.0f - fTemp7 + fTemp5;
			iRec6[0] = faust_wrap_add(12345, faust_wrap_mul(1103515245, iRec6[1]));
			float fTemp10 = ((iTemp3) ? 1.0f : fConst6 * fRec7[1]);
			fRec7[0] = ((std::fabs(fTemp10) > 1.1754944e-38f) ? fTemp10 : 0.0f);
			float fTemp11 = static_cast<float>(iRec6[0]) * fRec7[0];
			float fTemp12 = fSlow27 * fRec8[1] + fSlow28 * fTemp11;
			fRec8[0] = ((std::fabs(fTemp12) > 1.1754944e-38f) ? fTemp12 : 0.0f);
			float fTemp13 = fSlow26 * (4.656613e-10f * fTemp11 - fRec8[0]);
			float fTemp14 = fSlow31 * static_cast<float>(iTemp3) + fSlow30 * fRec10[1];
			fRec10[0] = ((std::fabs(fTemp14) > 1.1754944e-38f) ? fTemp14 : 0.0f);
			float fTemp15 = fSlow30 * fRec9[1] + fSlow31 * fRec10[0];
			fRec9[0] = ((std::fabs(fTemp15) > 1.1754944e-38f) ? fTemp15 : 0.0f);
			float fTemp16 = fRec9[0] + fTemp13;
			fVec1[IOTA0 & 2047] = fTemp16;
			float fTemp17 = fTemp13 + fSlow29 * (fRec3[1] + fSlow19 * fRec3[0]) + fRec9[0] - (fSlow34 * fVec1[(faust_wrap_sub(IOTA0, iSlow36)) & 2047] + fSlow37 * fVec1[(faust_wrap_sub(IOTA0, iSlow38)) & 2047]);
			fVec2[IOTA0 & 4095] = fTemp17;
			int iTemp18 = static_cast<int>(fTemp6);
			float fTemp19 = -1.0f - fTemp7 + fTemp5;
			float fTemp20 = fTemp5 - fTemp7;
			float fTemp21 = fTemp20 * fTemp19;
			float fTemp22 = fTemp21 * fTemp9;
			float fTemp23 = (-4.0f - fTemp7 + fTemp5) * (fTemp8 * (fTemp9 * (0.041666668f * fVec2[(faust_wrap_sub(IOTA0, std::min<int>(4095, std::max<int>(0, iTemp18)))) & 4095] * fTemp19 - 0.16666667f * fTemp20 * fVec2[(faust_wrap_sub(IOTA0, std::min<int>(4095, std::max<int>(0, faust_wrap_add(1, iTemp18))))) & 4095]) + 0.25f * fTemp21 * fVec2[(faust_wrap_sub(IOTA0, std::min<int>(4095, std::max<int>(0, faust_wrap_add(2, iTemp18))))) & 4095]) - 0.16666667f * fTemp22 * fVec2[(faust_wrap_sub(IOTA0, std::min<int>(4095, std::max<int>(0, faust_wrap_add(3, iTemp18))))) & 4095]) + 0.041666668f * fTemp22 * fTemp8 * fVec2[(faust_wrap_sub(IOTA0, std::min<int>(4095, std::max<int>(0, faust_wrap_add(4, iTemp18))))) & 4095];
			fRec4[0] = ((std::fabs(fTemp23) > 1.1754944e-38f) ? fTemp23 : 0.0f);
			float fTemp24 = ((iTemp3) ? 1.0f : fConst7 * fRec11[1]);
			fRec11[0] = ((std::fabs(fTemp24) > 1.1754944e-38f) ? fTemp24 : 0.0f);
			float fTemp25 = fRec4[0] * (1.0f - fSlow39 * fRec11[0] + fSlow40 * (fRec11[0] / (1.0f + std::fabs(25.0f * fRec4[0]))));
			float fTemp26 = fConst8 * fRec12[1] + fConst9 * fTemp25;
			fRec12[0] = ((std::fabs(fTemp26) > 1.1754944e-38f) ? fTemp26 : 0.0f);
			float fTemp27 = fRec4[0] - fRec4[2];
			float fTemp28 = fConst10 * (fConst11 * fRec13[1] - fConst10 * fRec13[2]) + fConst12 * fTemp27;
			fRec13[0] = ((std::fabs(fTemp28) > 1.1754944e-38f) ? fTemp28 : 0.0f);
			float fTemp29 = fConst13 * (fConst14 * fRec14[1] - fConst13 * fRec14[2]) + fConst15 * fTemp27;
			fRec14[0] = ((std::fabs(fTemp29) > 1.1754944e-38f) ? fTemp29 : 0.0f);
			float fTemp30 = fConst16 * (fConst17 * fRec15[1] - fConst16 * fRec15[2]) + fConst18 * fTemp27;
			fRec15[0] = ((std::fabs(fTemp30) > 1.1754944e-38f) ? fTemp30 : 0.0f);
			float fTemp31 = fConst19 * (fConst20 * fRec16[1] - fConst19 * fRec16[2]) + fConst21 * fTemp27;
			fRec16[0] = ((std::fabs(fTemp31) > 1.1754944e-38f) ? fTemp31 : 0.0f);
			float fTemp32 = fConst22 * (fConst23 * fRec17[1] - fConst22 * fRec17[2]) + fConst24 * fTemp27;
			fRec17[0] = ((std::fabs(fTemp32) > 1.1754944e-38f) ? fTemp32 : 0.0f);
			float fTemp33 = fConst25 * (fConst26 * fRec18[1] - fConst25 * fRec18[2]) + fConst27 * fTemp27;
			fRec18[0] = ((std::fabs(fTemp33) > 1.1754944e-38f) ? fTemp33 : 0.0f);
			float fTemp34 = fConst28 * (fConst29 * fRec19[1] - fConst28 * fRec19[2]) + fConst30 * fTemp27;
			fRec19[0] = ((std::fabs(fTemp34) > 1.1754944e-38f) ? fTemp34 : 0.0f);
			float fTemp35 = fConst31 * (fConst32 * fRec20[1] - fConst31 * fRec20[2]) + fConst33 * fTemp27;
			fRec20[0] = ((std::fabs(fTemp35) > 1.1754944e-38f) ? fTemp35 : 0.0f);
			float fTemp36 = fConst34 * (fConst35 * fRec21[1] - fConst34 * fRec21[2]) + fConst36 * fTemp27;
			fRec21[0] = ((std::fabs(fTemp36) > 1.1754944e-38f) ? fTemp36 : 0.0f);
			float fTemp37 = fSlow0 * fRec0[1] + fSlow3 * (fSlow5 * (fTemp25 - fRec12[0]) + fSlow41 * (fRec13[0] + 1.3f * fRec14[0] + fRec15[0] + 0.9f * fRec16[0] + 0.7f * fRec17[0] + 0.6f * fRec18[0] + 0.5f * fRec19[0] + 0.35f * fRec20[0] + 0.3f * fRec21[0]));
			fRec0[0] = ((std::fabs(fTemp37) > 1.1754944e-38f) ? fTemp37 : 0.0f);
			output0[i0] = static_cast<FAUSTFLOAT>(fRec0[0]);
			float fTemp38 = ((iTemp3) ? 1.0f : fSlow42 * fRec22[1]);
			fRec22[0] = ((std::fabs(fTemp38) > 1.1754944e-38f) ? fTemp38 : 0.0f);
			output1[i0] = static_cast<FAUSTFLOAT>(fRec22[0]);
			fRec1[1] = fRec1[0];
			fRec2[1] = fRec2[0];
			fRec3[1] = fRec3[0];
			iVec0[1] = iVec0[0];
			fRec5[1] = fRec5[0];
			iRec6[1] = iRec6[0];
			fRec7[1] = fRec7[0];
			fRec8[1] = fRec8[0];
			fRec10[1] = fRec10[0];
			fRec9[1] = fRec9[0];
			IOTA0 = faust_wrap_add(IOTA0, 1);
			fRec4[2] = fRec4[1];
			fRec4[1] = fRec4[0];
			fRec11[1] = fRec11[0];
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
			fRec19[2] = fRec19[1];
			fRec19[1] = fRec19[0];
			fRec20[2] = fRec20[1];
			fRec20[1] = fRec20[0];
			fRec21[2] = fRec21[1];
			fRec21[1] = fRec21[0];
			fRec0[1] = fRec0[0];
			fRec22[1] = fRec22[0];
		}
	}

};
}

#endif
