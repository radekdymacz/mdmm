cmake_minimum_required(VERSION 3.22)
project(mdNativeEngine CXX)

# The Native Groovebox engine (engine/, see PROVENANCE.md): sources, no data of the original machines.
set(FNA_VENDORED
	engine/third_party/mutable/elements/dsp/exciter.cc
	engine/third_party/mutable/elements/dsp/multistage_envelope.cc
	engine/third_party/mutable/elements/dsp/ominous_voice.cc
	engine/third_party/mutable/elements/dsp/part.cc
	engine/third_party/mutable/elements/dsp/resonator.cc
	engine/third_party/mutable/elements/dsp/string.cc
	engine/third_party/mutable/elements/dsp/tube.cc
	engine/third_party/mutable/elements/dsp/voice.cc
	engine/third_party/mutable/elements/resources_tables.cc
	engine/third_party/mutable/plaits/dsp/chords/chord_bank.cc
	engine/third_party/mutable/plaits/dsp/engine/additive_engine.cc
	engine/third_party/mutable/plaits/dsp/engine/bass_drum_engine.cc
	engine/third_party/mutable/plaits/dsp/engine/chord_engine.cc
	engine/third_party/mutable/plaits/dsp/engine/fm_engine.cc
	engine/third_party/mutable/plaits/dsp/engine/grain_engine.cc
	engine/third_party/mutable/plaits/dsp/engine/hi_hat_engine.cc
	engine/third_party/mutable/plaits/dsp/engine/modal_engine.cc
	engine/third_party/mutable/plaits/dsp/engine/noise_engine.cc
	engine/third_party/mutable/plaits/dsp/engine/particle_engine.cc
	engine/third_party/mutable/plaits/dsp/engine/snare_drum_engine.cc
	engine/third_party/mutable/plaits/dsp/engine/string_engine.cc
	engine/third_party/mutable/plaits/dsp/engine/swarm_engine.cc
	engine/third_party/mutable/plaits/dsp/engine/virtual_analog_engine.cc
	engine/third_party/mutable/plaits/dsp/engine/waveshaping_engine.cc
	engine/third_party/mutable/plaits/dsp/engine2/chiptune_engine.cc
	engine/third_party/mutable/plaits/dsp/engine2/phase_distortion_engine.cc
	engine/third_party/mutable/plaits/dsp/engine2/string_machine_engine.cc
	engine/third_party/mutable/plaits/dsp/engine2/virtual_analog_vcf_engine.cc
	engine/third_party/mutable/plaits/dsp/engine2/wave_terrain_engine.cc
	engine/third_party/mutable/plaits/dsp/physical_modelling/modal_voice.cc
	engine/third_party/mutable/plaits/dsp/physical_modelling/resonator.cc
	engine/third_party/mutable/plaits/dsp/physical_modelling/string.cc
	engine/third_party/mutable/plaits/dsp/physical_modelling/string_voice.cc
	engine/third_party/mutable/plaits/resources_tables.cc
	engine/third_party/mutable/rings/dsp/fm_voice.cc
	engine/third_party/mutable/rings/dsp/part.cc
	engine/third_party/mutable/rings/dsp/resonator.cc
	engine/third_party/mutable/rings/dsp/string.cc
	engine/third_party/mutable/rings/resources.cc
	engine/third_party/mutable/stmlib/dsp/units.cc
	engine/third_party/mutable/stmlib/utils/random.cc
)
set(FNA_OWN
	engine/fnaEngine.cpp
	engine/fnaEngineLive.cpp
	engine/fnaEngineMachines.cpp
	engine/fnaEngineMdControl.cpp
	engine/fnaEngineMdSample.cpp
	engine/fnaEngineMixer.cpp
	engine/fnaEnginePool.cpp
	engine/fnaEngineRender.cpp
	engine/fnaEngineVoices.cpp
	engine/fnaFlac.cpp
	engine/fnaMachineAdapters.cpp
	engine/fnaMachineKnobs.cpp
	engine/fnaMiPhys.cpp
	engine/fnaOriginalSamples.cpp
	engine/fnaMiPhysElements.cc
	engine/fnaMiPhysElementsData.cc
	engine/fnaMiPhysRings.cc
	engine/fnaPlaitsWaveStub.cpp
	engine/fnaRecordings.cpp
	engine/fnaSequencer.cpp
	engine/fnaSequencerMd.cpp
	engine/fnaSession.cpp
	engine/fnaStream.cpp
	libs/fna-analog/src/analog.cpp)
# The recordings of REC-PLAY (recordings/README.md, public domain).
include(recordings/make.cmake)
fna_embed_recordings(${CMAKE_CURRENT_SOURCE_DIR}/recordings ${CMAKE_CURRENT_BINARY_DIR}/fnaRecordingsData.cpp)
add_library(fnaEngine STATIC ${FNA_OWN} ${FNA_VENDORED} ${CMAKE_CURRENT_BINARY_DIR}/fnaRecordingsData.cpp)
# Places for the original machines' data instead of the data: the tables are empty arrays, and a block that a program finds at its
# start fills them (mdNative/nativeOriginalData.h). Until then the engine plays its own sounds. The default where none of the
# three folders below is there; ON leaves them out also when they are.
set(slotsDefault ON)
foreach(d originalSamples originalTables originalContent)
	if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${d})
		set(slotsDefault OFF)
	endif()
endforeach()
option(MDMM_ORIGINAL_SLOTS "Places for the original data, filled when a program starts" ${slotsDefault})
if(MDMM_ORIGINAL_SLOTS)
	message(STATUS "Native engine: with places for the original data")
	set(MDMM_ORIGINAL_SAMPLES OFF)
	set(MDMM_ORIGINAL_TABLES OFF)
	set(MDMM_ORIGINAL_CONTENT OFF)
	set(slots "")
	set(slotHeaders "")
	file(GLOB headers RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/engine/romTables CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/engine/romTables/*.h)
	foreach(h ${headers})
		file(READ ${CMAKE_CURRENT_SOURCE_DIR}/engine/romTables/${h} text)
		string(REGEX MATCHALL "inline FNA_TABLE std::array<[^>\n]*> [A-Za-z0-9_]+[ \t]*\r?\n#if FNA_ROM_TABLES" found "${text}")
		string(REGEX MATCHALL "std::array<" all "${text}")
		list(LENGTH found foundCount)
		list(LENGTH all allCount)
		if(NOT foundCount EQUAL allCount)
			message(FATAL_ERROR "${h}: a table slot this file does not know how to read")
		endif()
		foreach(f ${found})
			string(REGEX REPLACE "^inline FNA_TABLE std::array<[^>]*> ([A-Za-z0-9_]+).*" "SLOT(\\1)\n" f "${f}")
			string(APPEND slots "${f}")
		endforeach()
		string(APPEND slotHeaders "#include \"romTables/${h}\"\n")
	endforeach()
	file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/slots/fnaTableSlots.h CONTENT "${slotHeaders}" @ONLY)
	file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/slots/fnaTableSlots.inc CONTENT "${slots}" @ONLY)
	target_include_directories(fnaEngine PUBLIC ${CMAKE_CURRENT_BINARY_DIR}/slots)
	target_compile_definitions(fnaEngine PUBLIC FNA_TABLE_SLOTS=1)
endif()
# The original machines' recorded samples: a folder of its own with its own licence (scripts/mdmm-original-samples.py makes
# it, PROVENANCE.md), compiled in when it is there. Without it the engine plays its own sounds.
option(MDMM_ORIGINAL_SAMPLES "Compile originalSamples/ in when the folder is there" ON)
if(MDMM_ORIGINAL_SAMPLES AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/originalSamples/originalSamples.cpp)
	message(STATUS "Native engine: with the original samples")
	target_sources(fnaEngine PRIVATE originalSamples/originalSamples.cpp)
	target_compile_definitions(fnaEngine PRIVATE FNA_ORIGINAL_SAMPLES=1)
endif()
# The original machines' tables and attack sounds: a folder of its own with its own licence (scripts/mdmm-original-tables.py
# makes it, PROVENANCE.md), compiled into the slots of engine/romTables/ when it is there. Without it the engine computes
# its own. PUBLIC: the engine's headers hold the slots, and every file must see the same.
option(MDMM_ORIGINAL_TABLES "Compile originalTables/ in when the folder is there" ON)
if(MDMM_ORIGINAL_TABLES AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/originalTables/README.md)
	message(STATUS "Native engine: with the original tables")
	target_compile_definitions(fnaEngine PUBLIC FNA_ROM_TABLES=1)
endif()
set_target_properties(fnaEngine PROPERTIES POSITION_INDEPENDENT_CODE ON FOLDER "Elektron")
target_compile_features(fnaEngine PUBLIC cxx_std_17)
target_include_directories(fnaEngine PUBLIC engine libs/fna-analog/include PRIVATE libs/fna-analog/third_party/chowdsp_wdf)
target_include_directories(fnaEngine SYSTEM PUBLIC engine/third_party/mutable)
# stmlib picks its host build (no ARM assembly) with TEST
set_source_files_properties(${FNA_VENDORED} PROPERTIES COMPILE_DEFINITIONS TEST=1)
# a sanitizer build cannot prove the machine table while it compiles (fnaMachineAdapters.cpp): it checks it as it runs
if(CMAKE_CXX_FLAGS MATCHES "-fsanitize")
	target_compile_definitions(fnaEngine PRIVATE FNA_SANITIZE_BUILD=1)
endif()
if(MSVC)
	target_compile_definitions(fnaEngine PUBLIC _USE_MATH_DEFINES NOMINMAX)
	target_compile_options(fnaEngine PRIVATE /fp:precise)
else()
	# the engine is written for IEEE arithmetic with no fused multiply-add: the tree's -Ofast would change it
	target_compile_options(fnaEngine PRIVATE -fno-fast-math -ffp-contract=off)
	set_source_files_properties(${FNA_VENDORED} PROPERTIES COMPILE_OPTIONS -w)
endif()

# A Machinedrum and a Monomachine in software on that engine (mdNative/): what the editors play when there is no ROM.
add_library(mdNative STATIC
	mdNative/nativeMachinedrum.cpp mdNative/nativeMachinedrum.h mdNative/nativeMachinedrumRecord.cpp
	mdNative/nativeMachines.cpp mdNative/nativeMachines.h
	mdNative/nativeStarter.cpp
	mdNative/nativeStarterSets.cpp mdNative/nativeStarterSets.h
	mdNative/nativePresets.cpp mdNative/nativePresets.h mdNative/nativePresetVolumes.h mdNative/nativeSounds.cpp mdNative/nativeSounds.h mdNative/nativeSoundLoudness.h
	mdNative/nativeWaves.cpp mdNative/nativeWaves.h
	mdNative/nativeOriginalContent.cpp mdNative/nativeOriginalContent.h mdNative/nativeOriginalData.cpp mdNative/nativeOriginalData.h
	mdNative/nativeMonomachine.cpp mdNative/nativeMonomachine.h mdNative/nativeMonomachineRecord.cpp
	mdNative/nativeMonoStarter.cpp
	mdNative/nativeArp.h mdNative/nativeClock.h mdNative/nativeSongEdit.h mdNative/nativeUnread.h)
# The original machines' factory kits, patterns and songs: a folder of its own with its own licence
# (scripts/mdmm-original-content.py makes it from the user's ROM), compiled in when it is there. Without it the machines
# start with this project's own.
option(MDMM_ORIGINAL_CONTENT "Compile originalContent/ in when the folder is there" ON)
if(MDMM_ORIGINAL_CONTENT AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/originalContent/originalContent.cpp)
	message(STATUS "Native machines: with the original factory kits, patterns and songs")
	target_sources(mdNative PRIVATE originalContent/originalContent.cpp)
	target_compile_definitions(mdNative PRIVATE MDMM_ORIGINAL_CONTENT=1)
endif()
target_link_libraries(mdNative PUBLIC elektronData PRIVATE fnaEngine mdLib)
target_include_directories(mdNative PUBLIC mdNative ${CMAKE_CURRENT_SOURCE_DIR}/../md ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_compile_features(mdNative PUBLIC cxx_std_17)
set_target_properties(mdNative PROPERTIES POSITION_INDEPENDENT_CODE ON)
# the engine's inline functions are compiled here too: the same arithmetic as in the library
if(MSVC)
	target_compile_options(mdNative PRIVATE /fp:precise)
else()
	target_compile_options(mdNative PRIVATE -fno-fast-math -ffp-contract=off)
endif()
set_property(TARGET mdNative PROPERTY FOLDER "Elektron")

if(BUILD_TESTING)
	add_executable(nativeMachinedrumTest mdNative/nativeMachinedrumTest.cpp)
	target_link_libraries(nativeMachinedrumTest PRIVATE mdNative fnaEngine)
	set_property(TARGET nativeMachinedrumTest PROPERTY FOLDER "Elektron/test")
	foreach(part machines protocol kitLinks lentKits trackPeaks trigs plays lockedFilter slideCutOff recording recordedOnce chains lastMoment songChanges song solos clock state ram played blocks resampling samples content sets sounds)
		add_test(NAME nativeMachinedrumTest-${part} COMMAND nativeMachinedrumTest ${part})
		set_tests_properties(nativeMachinedrumTest-${part} PROPERTIES LABELS "UnitTest" TIMEOUT 600)
	endforeach()
	add_executable(nativeMonomachineTest mdNative/nativeMonomachineTest.cpp)
	target_link_libraries(nativeMonomachineTest PRIVATE mdNative fnaEngine)
	set_property(TARGET nativeMonomachineTest PROPERTY FOLDER "Elektron/test")
	foreach(part machines protocol plays linkedArps lfosOverKits originalBehaviour noteStarts notes recording waves songChanges song solos midi clock state starter blocks perform arps samples content moreTracks secondSounds extras chords trackPeaks recordings trackVoices keysLetGo voicesForTheLoad stopTwice echoes ownDrums valuesReachVoices)
		add_test(NAME nativeMonomachineTest-${part} COMMAND nativeMonomachineTest ${part})
		set_tests_properties(nativeMonomachineTest-${part} PROPERTIES LABELS "UnitTest" TIMEOUT 600)
	endforeach()
	foreach(part presetReleases presetSounds)	# minutes, so in eight programs
		foreach(share RANGE 7)
			add_test(NAME nativeMonomachineTest-${part}-${share} COMMAND nativeMonomachineTest ${part} ${share} 8)
			set_tests_properties(nativeMonomachineTest-${part}-${share} PROPERTIES LABELS "UnitTest" TIMEOUT 1200)
		endforeach()
	endforeach()
	add_executable(nativeOriginalDataTest mdNative/nativeOriginalDataTest.cpp)
	target_link_libraries(nativeOriginalDataTest PRIVATE mdNative fnaEngine)
	set_property(TARGET nativeOriginalDataTest PROPERTY FOLDER "Elektron/test")
	add_test(NAME nativeOriginalDataTest COMMAND nativeOriginalDataTest)
	set_tests_properties(nativeOriginalDataTest PROPERTIES LABELS "UnitTest" TIMEOUT 300)
	# the editor's desk and the machine together, as the browser version has them
	add_executable(webDeskTest ../web/webDeskTest.cpp ../web/webDesk.cpp ../web/webDesk.h ../web/webMachine.cpp ../web/webMachine.h ../web/webWire.h)
	target_link_libraries(webDeskTest PRIVATE mdNative fnaEngine mdDesk mmDesk deskHost elektronData deskWire)
	set_property(TARGET webDeskTest PROPERTY FOLDER "Elektron/test")
	add_test(NAME webDeskTest COMMAND webDeskTest)
	set_tests_properties(webDeskTest PROPERTIES LABELS "UnitTest" TIMEOUT 900)
	# each editor on its HW MIDI engine and a machine at the far end of a cable that loses, cuts, damages and doubles messages
	add_executable(nativeCableTest mdNative/nativeCableTest.cpp)
	target_link_libraries(nativeCableTest PRIVATE mdNative fnaEngine mdDesk mmDesk elektronData deskWire)
	set_property(TARGET nativeCableTest PROPERTY FOLDER "Elektron/test")
	foreach(part md mm)
		add_test(NAME nativeCableTest-${part} COMMAND nativeCableTest ${part})
		set_tests_properties(nativeCableTest-${part} PROPERTIES LABELS "UnitTest" TIMEOUT 900)
	endforeach()
endif()
