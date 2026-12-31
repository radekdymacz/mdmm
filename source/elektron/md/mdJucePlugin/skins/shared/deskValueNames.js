"use strict";
/* The full names of the values, for the tooltips and the phone's display: the machines and their manuals write four letters
   (FLTF), a person wants "Filter frequency". From the two manuals; the OS X.14 machines (S2, P-I-ML ...) from the editor's own
   descriptions.
     ValueNames.of(mm, machine, short, pid)   mm: the Monomachine; machine: "TRX-BD", "SID-6581"; short: "FLTF"; pid: the value's
                                              place, 0-23 on the Machinedrum, page * 8 + place on the Monomachine (SYN AMP FLT EFX LF1 LF2 LF3 MIDI)
                                              -> "Filter frequency", or "" when there is none
   Pure, no page; ES2020. */
const ValueNames = (() => {
	/* "PTCH Pitch|DEC Decay" -> {PTCH: "Pitch", DEC: "Decay"} */
	const list = t => Object.fromEntries(t.split("|").filter(Boolean).map(x => { const [k, ...v] = x.trim().split(" "); return [k, v.join(" ")]; }));
	/* ---- the Machinedrum: a machine's own list, then its family's, then the common one ---- */
	const MD = list("PTCH Pitch|DEC Decay|RAMP Pitch ramp depth|RDEC Pitch ramp decay|STRT Start point|NOIS Noise|NDEC Noise decay|HARM Harmonics|CLIP Clipping|HOLD Hold time|TICK Start tick|DIRT Bit reduction|DIST Distortion|DTYP Distortion hardness"
		+ "|TUNE Tuning|BUMP Pitch bump|BENV Bump envelope|SNAP Snap|TONE Tone|DAMP Damping|CLPY Clap density|HARD Hardness|RICH Richness|RATE Clap rate|ROOM Room|RSIZ Room size|RTUN Room tone|ENH Body|GAP Hi-hat gap|HPF High-pass filter|LPF Low-pass filter"
		+ "|MTAL Metal|TOP High harmonics|TTUN Top tuning|SIZE Size|PEAK Edge|ATT Attack|SUS Sustain|REV Reverse|RATL Rattle|RTYP Rattle type|DUAL Dual attack|CLIC Start click|MOD Modulation depth|MFRQ Modulation frequency|MDEC Modulation decay|MFB Modulation feedback"
		+ "|CLPS Number of claps|CDEC Clap decay|SNAR Snare|SPTC Snare pitch|SDEC Snare decay|SMOD Snare modulation|FB Feedback|TREM Tremolo depth|TFRQ Tremolo frequency|SPLN Snap length|RTRG Retrigs|RTIM Retrig time|BEND Pitch bend|HP High-pass filter|HPQ High-pass filter Q"
		+ "|RING Ringing|STOP Stop time|BELL Bell|REAL Brush|SLEW Shake|BC Bongo to conga|HAMR Mallet softness|TENS Skin tension|RVOL Rattle volume|POS Striking point|GRNS Number of grains|GLEN Grain decay|CLSN Cymbal contact|AG High frequencies|AU High frequency cut|BR Low frequencies"
		+ "|CLOS Closing time|GRAB Grabbing time|PTC1 Pitch|PTC2 Pitch 2|PTC3 Pitch 3|PTC4 Pitch 4|UNIS Unison|SKEW Skew|WIDT Pulse width|UP Positive time|UVAL Positive value|DOWN Negative time|DVAL Negative value|VOL Volume|GATE Gate sensitivity|ATCK Attack|HLD Hold time"
		+ "|ALEV Input level|AHLD Input hold time|ADEC Input decay|FATK Filter attack|FHLD Filter hold time|FDEC Filter decay|FDPH Filter depth|FFRQ Filter frequency|FQ Filter Q|ATK Attack|REL Release|THRE Threshold|TRHD Threshold|RTIO Ratio|KNEE Knee|SIDE Side chain|MKUP Make-up gain"
		+ "|IVOL Input volume|NBAL Neighbour balance|DEL Delay|TIM1 Time 1|TIM2 Time 2|TD Time spread|TI Time change|FF Feed-forward|DMIX Dry mix"
		+ "|BRR Bit rate reduction|END End point|MLEV Internal level|MBAL Internal balance|ILEV Input level|IBAL Input balance|CUE1 Cue 1 level|CUE2 Cue 2 level|LEN Length|NOTE Note|N2 Second note|N3 Third note|VEL Velocity|PB Pitch bend|MW Modulation wheel|AT Aftertouch|PCHG Program change"
		+ "|TIME Delay time|MONO Feedback panning|LEV Output level|DVOL Delay to reverb|PRED Pre-delay|LP Low-pass filter|LF Low shelf frequency|LG Low shelf gain|HF High shelf frequency|HG High shelf gain|PF Peak frequency|PG Peak gain|PQ Peak Q|GAIN Gain|OUTG Output gain|MIX Dry and wet mix"
		+ "|FLTF Filter frequency|FLTW Filter width|FLTQ Filter Q|FILTF Filter frequency|FILTW Filter width|LFOS LFO speed|LFOD LFO depth|LFOM LFO shape mix|SPD LFO speed|DEPTH LFO depth|SHMIX LFO shape mix");
	/* the track's effects and routing (pid 8-23) */
	const TRACK = list("AMD Amplitude modulation depth|AMF Amplitude modulation frequency|EQF EQ frequency|EQG EQ gain|FLTF Filter frequency|FLTW Filter width|FLTQ Filter Q|SRR Sample rate reduction|DIST Distortion|VOL Volume|PAN Pan|DEL Delay send|REV Reverb send|LFOS LFO speed|LFOD LFO depth|LFOM LFO shape mix");
	const MDS = {
		"TRX-S2": list("POWR Power|NTUN Noise tuning|NTYP Noise type"), "TRX-CP": list("RICH Richness|HARD Hard claps|TONE Tone"), "TRX-CL": list("ENH Tone enhancement|TUNE Detune"), "TRX-SD": list("TUNE Detune"),
		"TRX-MA": list("ATT Attack length|SUS Sustain length|HARD Hardness"), "TRX-CY": list("DEC Decay|SIZE Cymbal size"), "TRX-CB": list("BUMP Pitch bump"), "P-I-SD": list("RDEC Rattle decay"), "P-I-RS": list("RDEC Rattle decay"),
		"P-I-MT": list("SIZE Drum size|TUNE Skin tuning"), "P-I-MA": list("SIZE Maraca size|HARD Grain hardness"), "EFM-RS": list("HPF High-pass filter"), "NFX-EV": list("RING Ring modulation|DEL Delay before the attack"), "NFX-CO": list("SIDE Side chain"),
		"CTR-RE": list("MOD Delay time modulation depth|MFRQ Delay time modulation frequency|FB Delay feedback"), "CTR-GB": list("DEC Reverb decay|DAMP High damping|GATE Gate time"), "INP-GA": list("VOL Input volume|HLD Gate hold time|DEC Gate decay|ATCK Gate attack"), "INP-GB": list("VOL Input volume|HLD Gate hold time|DEC Gate decay|ATCK Gate attack")
	};
	/* ---- the Monomachine: the pages all machines have, then a machine's SYN page ---- */
	const LFO = list("PAGE Target page|DEST Target|TRIG Trig mode|WAVE Waveform|MULT Speed multiplier|SPD Speed|INTL Interlace|DPTH Depth");
	const PAGES = [null, list("ATK Attack|HOLD Hold time|DEC Decay|REL Release|DIST Distortion|VOL Volume|PAN Pan|PORT Portamento"),
		list("BASE Filter base|WDTH Filter width|HPQ High-pass filter Q|LPQ Low-pass filter Q|ATK Filter attack|DEC Filter decay|BOFS Envelope to filter base|WOFS Envelope to filter width"),
		list("EQF EQ frequency|EQG EQ gain|SRR Sample rate reduction|DTIM Delay time|DSND Delay send|DFB Delay feedback|DBAS Delay filter base|DWID Delay filter width"),
		LFO, LFO, LFO, list("LEN Note length|VEL Velocity|PB Pitch bend|PCHG Program change|CC1 Controller 1|CC2 Controller 2|CC3 Controller 3|CC4 Controller 4")];
	const MM = list("TUNE Tuning|ST Stereo|RED Noise colour|STON Stereo on|PW Pulse width|PWAD Pulse width sweep|PWRS Pulse width restart|WAVE Waveform|MOD Modulation type|MSRC Modulation source|MFRQ Modulation frequency|UNIL Unison level|UNIW Unison width|UNIX Extended unison level"
		+ "|SUBX Extra sub level|SUB1 Sub 1 level|SUB2 Sub 2 level|WP Wave phase|WPM Wave phase sweep|WPRS Wave phase restart|SYNC Hard sync|SFRQ Sync frequency|PTCH Pitch|STRT Start point|RTRG Retrigs|RTIM Retrig time|TONE Tone"
		+ "|VOC1 Vowel 1|VOC2 Vowel 2|V-SW Vowel switch|VOIC Voice type|CONS Consonant|CLEN Consonant length|CVOL Consonant volume|PCH2 Pitch 2|PCH3 Pitch 3|PCH4 Pitch 4|CHRL Chorus level|CHRW Chorus width|WAV1 Waveform 1|WAV2 Waveform 2|MIX Mix|TIME Glide time|BR1 Bit reduction 1|BR2 Bit reduction 2|WID Pitch distance|REC Recording|RAND Random start|LOOP Loop length|KEY Key tracking|REV Backwards");
	const op = "1FRQ Modulator 1 frequency|2FRQ Modulator 2 frequency|3FRQ Modulator 3 frequency|1FIN Modulator 1 fine tuning|1FB Modulator 1 feedback|2FB Modulator 2 feedback|1ENV Modulator 1 volume and envelope|2ENV Modulator 2 volume and envelope|3ENV Modulator 3 volume and envelope"
		+ "|1VOL Modulator 1 volume and feedback|2VOL Modulator 2 volume and feedback|1FEN Modulator 1 frequency envelope|1VEN Modulator 1 volume envelope";
	const FM = list(op), FX = list("INP Input level|MIX Dry and wet mix|DEC Decay|DAMP Damping|GATE Gate time|HP High-pass filter|LP Low-pass filter|DEL Delay time|DEP Depth|SPD Speed|FB Feedback|WID Stereo width|ATK Attack|REL Release|THRS Threshold|RAT Ratio|GAIN Make-up gain|RMS Level measuring speed|WAVE Waveform|EXT External signal|CNTR Centre phase");
	function md(machine, name, pid) {
		const own = MDS[machine];
		if (/^CTR-(AL|8P)$/.test(machine)) { const m = /^(?:SYN|P)(\d)$/.exec(name); if (m) return `Control ${m[1]}`; const p = /^P(\d)(TR|PA)$/.exec(name); if (p) return `Control ${p[1]}: ${p[2] === "TR" ? "track" : "parameter"}`; }
		if (machine === "MID" || /^MID-/.test(machine)) { const m = /^CC(\d)([DV])$/.exec(name); if (m) return `Controller ${m[1]}: ${m[2] === "D" ? "number" : "value"}`; }
		return pid >= 8 && TRACK[name] || own && own[name] || MD[name] || "";
	}
	function mm(machine, name, pid) {
		const page = PAGES[pid >> 3]; if (page) return page[name] || "";
		return /^FX-/.test(machine) ? FX[name] || "" : /^FM\+/.test(machine) && FM[name] || MM[name] || "";
	}
	return { of: (isMm, machine, name, pid = 0) => !name ? "" : (isMm ? mm : md)(String(machine || ""), String(name).split("·").pop(), pid) };
})();
if (typeof module !== "undefined") module.exports = { ValueNames };
