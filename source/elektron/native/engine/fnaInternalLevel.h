#pragma once
// Gain staging constants (CLAUDE.md "Gain staging", docs/MIXER.md "Gain staging"). Two scales (normal levels, 2026-11-01):
//  * the WORD scale: the MD/MM internal level the recovered DSP works at (quarter scale; a default hit peaks near -24 dBFS). Voices, track chains and
//    every recovered block (master front + MD EQ + Dynamix, the recovered Delay / Reverb returns, the DA + ANALOG model) run on it;
//  * the MIX level: the mix graph (strips, inserts, faders, buses, returns, meters) runs wordToMix (x4, +12.04 dB) above it, so a default hit peaks
//    near -12 dBFS like a normal plug-in. The track handover (Engine::mixBlock) is the one place the level goes up; each recovered block sits inside
//    a word-scale wrap (x mixToWord in, x wordToMix out). Both factors are powers of two, so the move is exact in float (the f32 null, docs/MIXER.md).
// The final output level is unchanged: the DA + ANALOG make-up (AnalogOut::daMakeupDb, +20 dB on the word scale) is +7.96 dB from the mix level.
namespace fna
{
    namespace mix
    {
        inline constexpr float wordToMix = 4.0f;    // word scale -> mix level (+12.04 dB), exact in float
        inline constexpr float mixToWord = 0.25f;   // mix level -> word scale
        inline constexpr float mixLiftDb = 12.041200f;   // 20 log10(4)
        // A default hit (kick-like, kit defaults, VOL / LEVEL 100) peaks near this level at the track's word-scale output (before the handover). It is the median of the 78 shipped machines (docs/MIXER.md (Output level: is the web edition too quiet because of a scaling bug?)).
        inline constexpr float internalNominalDbfs = -24.0f;
        // The same hit at the mix level (the track meter, the strips, the inserts): about -12 dBFS.
        inline constexpr float mixNominalDbfs = internalNominalDbfs + mixLiftDb;
        // The level-dependent processors (saturators, clippers, tube / valve / tape kinds, ButterComp2) were voiced with tracks peaking near -10 dBFS (the old AutoMix
        // median). LevelAligned (fnaMixProcessor.h) runs such a processor at that level: x up by insertAlignDb from the WORD scale in, down by the same out, so the signal level
        // through the insert is unchanged and its operating point is the voiced one. At the mix level the pair is up insertAlignDb - mixLiftDb (insertAlignGain x mixToWord)
        // and down by its inverse (insertAlignInverse x wordToMix): the same operating point to the bit. Net gain 0 dB; this is a calibration, not a boost.
        inline constexpr float insertAlignDb = 14.0f;
        inline constexpr float insertAlignGain = 5.0118723f;      // 10^(insertAlignDb / 20), a literal so no libm runs in the audio callback
        inline constexpr float insertAlignInverse = 0.19952623f;  // 10^(-insertAlignDb / 20)
        // Gain fix 4 (2026-10-29, docs/MIXER.md (Gain staging: engine and DSP)): this pair is THE one mechanism for every level-dependent processor, wherever it sits: insert kinds and
        // return kinds (makeInsert / makeReturn wrap the flagged rows), the strip comp (ChannelStrip::process), the master De-esser threshold
        // (DeEsserProcessor::thresholdDb) and the Console7 summing reference (summingReference). Nothing else corrects for the internal level.
        // Our own (non-MD) sample engines, MULTI and WAVE, produce full-scale floats where the recovered MD voices produce quarter-scale words. A normalised sample (0.9 peak) played at the
        // defaults peaked at -17.6 dBFS at the track tap; this trim (applied at the engine's own gain, not in the mix) puts it at the internal reference.
        inline constexpr float ownEngineTrimDb = -6.0f;
        inline constexpr float ownEngineTrimGain = 0.50118723f;   // 10^(ownEngineTrimDb / 20), a literal so no libm runs in the audio callback
    }
}
