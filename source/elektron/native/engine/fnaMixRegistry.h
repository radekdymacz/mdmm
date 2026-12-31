#pragma once
// The processor registry (docs/MIXER.md (Mixer design (Mixer DSP planning session, 2026-10-23; reviewed and decided 2026-10-23)) section 3): rows are appended, ids are never reused. A new kind is one file, one row
// here, one known-answer test. M3 holds the two recovered return kinds, M4 chorus / flanger / phaser (fx::AuxBus engines), M7 the master front slots (Volume, Foundation, Tone), M26 Space (Galactic3), M27 Plate (kPlate140), M28 Tape Echo (TapeDelay2), M29 Crush (DeRez3, a return and an insert kind), M30 Drum Punch (DrumSlam, an insert kind), M31 Tube (Tube2, an insert kind), M32 Filter (ZLowpass2, a return and an insert kind), M35 Soften (Slew3, an insert kind), M36 Valve (SingleEndedTriode, an insert kind), M37 Focus (Focus, an insert kind), M38 Distance (Distance), M40 Cassette (IronOxide5), M39 Wide Highs (Wider + Sidepass, kind 40), M44 De-mud (SmoothEQ2 low-mid band, kind 41), M41 Texture (Texturize) and M42 Air (Air2), all insert kinds, M43 Air / Distance (one knob over M42 and M38, an insert kind), Pitch (47, insert), Grain Delay (48, return), Repeat (49, insert) and Shimmer (50, return), RV1 to RV3 Space / Plate / Hall as track inserts (60, 61, 65), Hall (Verbity2, return 64), Spectral (67, an STFT insert on FX returns), Granular (68, insert), Fold (69, a wave folder insert) and Drive Rack (71, a multi-stage distortion insert with 103 knobs: eight macro knobs and the extended block); the rest of the master models follow.
#include "fnaAwDeRez3.h"
#include "fnaAwDrumSlam.h"
#include "fnaAwSlew3.h"
#include "fnaAwTriode.h"
#include "fnaAwFocus.h"
#include "fnaAwDistance.h"
#include "fnaAwCassette.h"
#include "fnaAwTexturize.h"
#include "fnaAwAir.h"
#include "fnaAwAirDistance.h"
#include "fnaAwWideHighs.h"
#include "fnaAwDeMud.h"
#include "fnaMixDuck.h"
#include "fnaMixAmpEnv.h"
#include "fnaMixSteel.h"
#include "fnaMixWorn.h"
#include "fnaMixPeq.h"
#include "fnaMixLowDuck.h"
#include "fnaMixCompressor.h"
#include "fnaMixClipDrive.h"
#include "fnaMixOverdrive.h"
#include "fnaMixFold.h"
#include "fnaMixDriveRack.h"
#include "fnaMixRetro.h"
#include "fnaMixSpectral.h"
#include "fnaMixGranular.h"
#include "fnaMixTapeStop.h"
#include "fnaMixDubEcho.h"
#include "fnaMixClapRoom.h"
#include "fnaMixLowAlign.h"
#include "fnaMixCutFilter.h"
#include "fnaMixDjFilter.h"
#include "fnaMixQuad.h"
#include "fnaMixPitch.h"
#include "fnaMixGrain.h"
#include "fnaMixRepeat.h"
#include "fnaMixShimmer.h"
#include "fnaMixVinyl.h"
#include "fnaAwTube2.h"
#include "fnaAwZLowpass2.h"
#include "fnaAwGalactic3.h"
#include "fnaAwKPlate140.h"
#include "fnaAwVerbity2.h"
#include "fnaMixReverbInserts.h"
#include "fnaAwTapeDelay2.h"
#include "fnaDynamixCandidate.h"
#include "fnaMixBusComp.h"
#include "fnaMixInserts.h"
#include "fnaMixKindTable.h"
#include "fnaMixMasterFront.h"
#include "fnaMixProcessor.h"
#include "fnaMixModReturns.h"
#include "fnaMixReturns.h"

#include <array>

namespace fna
{
    namespace mix
    {
        // Latency a return kind may report (frames on the internal grid); the registry refuses more (section 2).
        inline constexpr uint32_t maxReturnLatency = 64;

        inline const std::array<KindSpec, 72>& registry()
        {
            static const std::array<KindSpec, 72> rows{{
                {kindDelay,  "delay",  KindRole::Return, 0, nullptr, 0, 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<DelayReturn>(); }},
                {kindReverb, "reverb", KindRole::Return, 0, nullptr, 0, 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<ReverbReturn>(); }},
                {kindChorus,  "chorus",  KindRole::Return, 0, chorusParams.data(),  uint8_t(chorusParams.size()),  0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<ModReturn>(0); }},
                {kindFlanger, "flanger", KindRole::Return, 0, fullModParams.data(), uint8_t(fullModParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<ModReturn>(1); }},
                {kindPhaser,  "phaser",  KindRole::Return, 0, fullModParams.data(), uint8_t(fullModParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<ModReturn>(2); }},
                {kindVolume,     "volume",     KindRole::Master, 1, volumeParams.data(),     uint8_t(volumeParams.size()),     0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<VolumeProcessor>(); }},
                {kindFoundation, "foundation", KindRole::Master, 2, foundationParams.data(), uint8_t(foundationParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<FoundationProcessor>(); }},
                {kindTone,       "tone",       KindRole::Master, 3, toneParams.data(),       uint8_t(toneParams.size()),       0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<ToneProcessor>(); }},
                {kindResonance,  "resonance",  KindRole::Master, 4, resonanceParams.data(),  uint8_t(resonanceParams.size()),  0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<ResonanceProcessor>(); }},
                {kindThd,        "thd",        KindRole::Master, 5, thdParams.data(),        uint8_t(thdParams.size()),        0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<HarmonicProcessor>(); }},
                {kindComp,       "comp",       KindRole::Master, 6, compParams.data(),       uint8_t(compParams.size()),       DynamixCandidate::latencyFrames, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<BusCompProcessor>(); }},
                {kindStereo,     "stereo",     KindRole::Master, 7, stereoParams.data(),     uint8_t(stereoParams.size()),     0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<StereoProcessor>(); }},
                {kindDeEsser,    "deesser",    KindRole::Master, 8, deEsserParams.data(),    uint8_t(deEsserParams.size()),    0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<DeEsserProcessor>(); }},
                {kindInsertComp, "ins-comp", KindRole::Insert, 0, insertCompParams.data(), uint8_t(insertCompParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<InsertComp>(); }},
                {kindInsertEq,   "ins-eq3",  KindRole::Insert, 0, insertEqParams.data(),   uint8_t(insertEqParams.size()),   0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<InsertEq>(); }},
                {kindInsertSat,  "ins-sat",  KindRole::Insert, 0, insertSatParams.data(),  uint8_t(insertSatParams.size()),  0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<InsertSat>(); }},
                {kindInsertGate, "ins-gate", KindRole::Insert, 0, insertGateParams.data(), uint8_t(insertGateParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<InsertGate>(); }},
                {kindInsertClipper, "ins-clipper", KindRole::Insert, 0, nullptr, 0, clipperLatency, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<InsertClipper>(); }},
                {kindInsertTransient, "ins-transient", KindRole::Insert, 0, insertTransientParams.data(), uint8_t(insertTransientParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<InsertTransient>(); }},
                {kindInsertSubBoost, "ins-subboost", KindRole::Insert, 0, insertSubBoostParams.data(), uint8_t(insertSubBoostParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<InsertSubBoost>(); }},
                {kindInsertBite, "ins-bite", KindRole::Insert, 0, insertBiteParams.data(), uint8_t(insertBiteParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<InsertBite>(); }},
                {kindInsertBody, "ins-body", KindRole::Insert, 0, insertBodyParams.data(), uint8_t(insertBodyParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<InsertBody>(); }},
                {kindSpace, "space", KindRole::Return, 0, spaceParams.data(), uint8_t(spaceParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<SpaceReturn>(); }},
                {kindPlate, "plate", KindRole::Return, 0, plateParams.data(), uint8_t(plateParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<PlateReturn>(); }},
                {kindTapeEcho, "tape", KindRole::Return, 0, tapeEchoParams.data(), uint8_t(tapeEchoParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<TapeEchoReturn>(); }},
                {kindCrush, "crush", KindRole::Return, 0, crushParams.data(), uint8_t(crushParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<CrushProcessor>(); }},
                {kindInsertCrush, "ins-crush", KindRole::Insert, 0, crushParams.data(), uint8_t(crushParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<CrushProcessor>(); }},
                {kindInsertPunch, "ins-punch", KindRole::Insert, 0, punchParams.data(), uint8_t(punchParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<PunchProcessor>(); }},
                {kindInsertTube, "ins-tube", KindRole::Insert, 0, tubeParams.data(), uint8_t(tubeParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<TubeProcessor>(); }},
                {kindFilter, "filter", KindRole::Return, 0, filterParams.data(), uint8_t(filterParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<FilterProcessor>(); }},
                {kindInsertFilter, "ins-filter", KindRole::Insert, 0, filterParams.data(), uint8_t(filterParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<FilterProcessor>(); }},
                {kindInsertSoften, "ins-soften", KindRole::Insert, 0, softenParams.data(), uint8_t(softenParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<SoftenProcessor>(); }},
                {kindInsertValve, "ins-valve", KindRole::Insert, 0, valveParams.data(), uint8_t(valveParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<ValveProcessor>(); }},
                {kindInsertFocus, "ins-focus", KindRole::Insert, 0, focusParams.data(), uint8_t(focusParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<FocusProcessor>(); }},
                {kindInsertDistance, "ins-distance", KindRole::Insert, 0, distanceParams.data(), uint8_t(distanceParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<DistanceProcessor>(); }},
                {kindInsertCassette, "ins-cassette", KindRole::Insert, 0, cassetteParams.data(), uint8_t(cassetteParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<CassetteProcessor>(); }},
                {kindInsertTexture, "ins-texture", KindRole::Insert, 0, textureParams.data(), uint8_t(textureParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<TextureProcessor>(); }},
                {kindInsertAir, "ins-air", KindRole::Insert, 0, airParams.data(), uint8_t(airParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<AirProcessor>(); }},
                {kindInsertAirDistance, "ins-airdist", KindRole::Insert, 0, airDistanceParams.data(), uint8_t(airDistanceParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<AirDistanceProcessor>(); }},
                {kindInsertWideHighs, "ins-widehighs", KindRole::Insert, 0, wideHighsParams.data(), uint8_t(wideHighsParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<WideHighsProcessor>(); }},
                {kindInsertDeMud, "ins-demud", KindRole::Insert, 0, deMudParams.data(), uint8_t(deMudParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<DeMudProcessor>(); }},
                {kindInsertDuck, "ins-duck", KindRole::Insert, 0, insertDuckParams.data(), uint8_t(insertDuckParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<InsertDuck>(); }},
                {kindVinyl, "vinyl", KindRole::Return, 0, vinylParams.data(), uint8_t(vinylParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<VinylProcessor>(); }},
                {kindInsertVinyl, "ins-vinyl", KindRole::Insert, 0, vinylParams.data(), uint8_t(vinylParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<VinylProcessor>(); }},
                {kindInsertDjFilter, "ins-djfilter", KindRole::Insert, 0, djFilterParams.data(), uint8_t(djFilterParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<DjFilterProcessor>(); }},
                {kindQuad, "quad", KindRole::Return, 0, quadParams.data(), uint8_t(quadParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<QuadReturn>(); }},
                {kindInsertPitch, "ins-pitch", KindRole::Insert, 0, pitchParams.data(), uint8_t(pitchParams.size()), pitchMaxLatency, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<PitchProcessor>(); }},
                {kindGrain, "grain", KindRole::Return, 0, grainParams.data(), uint8_t(grainParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<GrainReturn>(); }},
                {kindInsertRepeat, "ins-repeat", KindRole::Insert, 0, repeatParams.data(), uint8_t(repeatParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<RepeatProcessor>(); }},
                {kindShimmer, "shimmer", KindRole::Return, 0, shimmerParams.data(), uint8_t(shimmerParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<ShimmerReturn>(); }},
                {kindInsertPeq, "ins-peq", KindRole::Insert, 0, peqParams.data(), uint8_t(peqParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<PeqProcessor>(); }},
                {kindInsertLowDuck, "ins-lowduck", KindRole::Insert, 0, lowDuckParams.data(), uint8_t(lowDuckParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<LowDuck>(); }},
                {kindInsertComp2, "ins-comp2", KindRole::Insert, 0, comp2Params.data(), uint8_t(comp2Params.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<Compressor2>(); }},
                {kindInsertClipDrive, "ins-clipdrive", KindRole::Insert, 0, clipDriveParams.data(), uint8_t(clipDriveParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<ClipDrive>(); }},
                {kindInsertTapeStop, "ins-tapestop", KindRole::Insert, 0, tapeStopParams.data(), uint8_t(tapeStopParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<TapeStop>(); }},
                {kindDubEcho, "dubecho", KindRole::Return, 0, dubEchoParams.data(), uint8_t(dubEchoParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<DubEchoReturn>(); }},
                {kindClapRoom, "claproom", KindRole::Return, 0, clapRoomParams.data(), uint8_t(clapRoomParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<ClapRoomReturn>(); }},
                {kindInsertLowAlign, "ins-lowalign", KindRole::Insert, 0, lowAlignParams.data(), uint8_t(lowAlignParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<LowAlign>(); }},
                {kindInsertCutFilter, "ins-cutfilter", KindRole::Insert, 0, cutFilterParams.data(), uint8_t(cutFilterParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<CutFilterProcessor>(); }},
                {kindInsertSpace, "ins-space", KindRole::Insert, 0, insertSpaceParams.data(), uint8_t(insertSpaceParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<SpaceInsert>(); }},
                {kindInsertPlate, "ins-plate", KindRole::Insert, 0, insertPlateParams.data(), uint8_t(insertPlateParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<PlateInsert>(); }},
                {kindInsertRetro, "ins-retro", KindRole::Insert, 0, retroParams.data(), uint8_t(retroParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<Retro>(); }},
                {kindHall, "hall", KindRole::Return, 0, hallParams.data(), uint8_t(hallParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<HallReturn>(); }},
                {kindInsertHall, "ins-hall", KindRole::Insert, 0, insertHallParams.data(), uint8_t(insertHallParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<HallInsert>(); }},
                {kindInsertOverdrive, "ins-overdrive", KindRole::Insert, 0, overdriveParams.data(), uint8_t(overdriveParams.size()), od::kLatency, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<Overdrive>(); }},
                {kindInsertSpectral, "ins-spectral", KindRole::Insert, 0, spectralParams.data(), uint8_t(spectralParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<SpectralProcessor>(); }},
                {kindInsertGranular, "ins-granular", KindRole::Insert, 0, granularParams.data(), uint8_t(granularParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<GranularProcessor>(); }},
                {kindInsertFold, "ins-fold", KindRole::Insert, 0, foldParams.data(), uint8_t(foldParams.size()), fd::kLatency, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<Fold>(); }},
                {kindInsertDriveRack, "ins-driverack", KindRole::Insert, 0, driveRackParams.data(), uint8_t(driveRackParams.size()), dr::kLatency, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<DriveRack>(); }},
                {kindInsertAmpEnv, "ins-ampenv", KindRole::Insert, 0, ampEnvParams.data(), uint8_t(ampEnvParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<AmpEnvInsert>(); }},
                {kindInsertWorn, "ins-worn", KindRole::Insert, 0, wornParams.data(), uint8_t(wornParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<Worn>(); }},
                {kindSteel, "steel", KindRole::Return, 0, steelParams.data(), uint8_t(steelParams.size()), 0, []() -> std::unique_ptr<MixProcessor> { return std::make_unique<Steel>(); }},
            }};
            return rows;
        }

        inline const KindSpec* findKind(const uint16_t kind)
        {
            for(const auto& row : registry()) if(row.kind == kind) return &row;
            return nullptr;
        }

        // Gain staging: the kinds whose sound depends on the absolute level run inside a LevelAligned pair (insertAlignDb, fnaInternalLevel.h), so they work at
        // the level they were voiced at (-10 dBFS tracks) while the mix stays at the internal level (-24). Measured 2026-10-29 (docs/MIXER.md (Gain staging: engine and DSP) "Effect levels"):
        // saturation, clipping, tube / valve / tape / dynamics (Comp, Sat, Clipper, Drum Punch, Tube, Filter, Soften, Valve, Focus, Cassette, Texture, Crush) and,
        // flagged with gain fix 4, Sub Boost (FathomFive's gain tracker: +2 dB at -10 dBFS, nothing at -24), Bite and Body (Mastering2's Skronk / Girth sine shapers),
        // Air (Air2's Silk bridge), Air / Distance, Wide Highs (the side shaper), Distance (slew), Vinyl (absolute noise and crackle floor), Plate (kPlate140 springback and clamp),
        // Tape Echo (the regen loop) and the Crush / Filter returns (the same code as their insert kinds). Linear kinds (EQ3, De-mud, DJ Filter, Space, the
        // modulation returns) and the threshold kinds with a dB knob (Gate, Duck, Transient) are not wrapped; those defaults were shifted instead.
        // The flag is a column of the one kind table (contract/schema/effect-kinds.json -> fnaMixKindTable.h); fnaBusInsertTest levelDependentKindsAtTheInternalLevel
        // proves every flagged kind is built aligned and every unflagged one is linear. Normal levels (2026-11-01): the graph runs wordToMix above the word scale the
        // alignment counts from (LevelAligned carries mixToWord / wordToMix); kinds with absolute floors and no level knob keep the word scale through WordScale.
        inline bool levelDependent(const uint16_t kind) { return kinds::levelDependent(kind); }

        // A processor of a Return kind, or null for an unknown kind, a kind of another role, or one that reports too much latency. A level-dependent kind is
        // aligned exactly like an insert, so an effect sounds the same as a return and as an insert.
        // The modulation returns (Chorus, Flanger, Phaser: the fx::AuxBus engines) keep the word scale like the AUX bus they share their code with (WordScale, normal
        // levels 2026-11-01): their silence and idle floors are absolute, so they run on the samples they were tuned on.
        inline std::unique_ptr<MixProcessor> makeReturn(const uint16_t kind)
        {
            const auto* row = findKind(kind);
            if(!row || row->role != KindRole::Return || row->maxLatencyFrames > maxReturnLatency) return nullptr;
            auto proc = row->make();
            if(kind == kindChorus || kind == kindFlanger || kind == kindPhaser) return std::make_unique<WordScale>(std::move(proc));
            return levelDependent(kind) ? std::make_unique<LevelAligned>(std::move(proc), insertAlignDb) : std::move(proc);
        }

        // A processor of an Insert kind, or null for an unknown kind or one of another role. Pitch keeps the word scale (WordScale, normal levels 2026-11-01): its
        // period search carries absolute floors (the SSD bias, the silence test), so it runs on the samples it was tuned on; it has no level knob to read.
        inline std::unique_ptr<MixProcessor> makeInsert(const uint16_t kind)
        {
            const auto* row = findKind(kind);
            if(!row || row->role != KindRole::Insert) return nullptr;
            auto proc = row->make();
            if(kind == kindInsertPitch) return std::make_unique<WordScale>(std::move(proc));
            return levelDependent(kind) ? std::make_unique<LevelAligned>(std::move(proc), insertAlignDb) : std::move(proc);
        }
    }
}
