# The Machinedrum and Monomachine Editors' plug-ins (doc/modern-ux/UPSTREAM.md).
#
# Included once from this folder's CMakeLists.txt, after its skin globs and before its binary data:
# the editors' version, sources, page files and icons go in here as values upstream's own lines
# then use. What needs the plug-in targets (libraries, definitions, bundle steps, tests) runs at the
# end of the folder (cmake_language DEFER), after upstream's lines made them.

# The Machinedrum and Monomachine Editors have their own release version, apart from
# Gearmulator's (the bundles, the AU version, the installers and the site use it).
set(MDMM_EDITOR_VERSION 0.9.1)
# What a test build is called, shown beside the version ("" in a release); the ids, the bundles and the update check
# keep to the version.
set(MDMM_EDITOR_EDITION "1.0 RC6")
string(REPLACE "." ";" _mdmmVersionParts "${MDMM_EDITOR_VERSION}")
list(GET _mdmmVersionParts 0 _mdmmVersionMajor)
list(GET _mdmmVersionParts 1 _mdmmVersionMinor)
list(GET _mdmmVersionParts 2 _mdmmVersionPatch)
foreach(_mdmmPrefix PROJECT mdJucePlugin CMAKE_PROJECT)
	set(${_mdmmPrefix}_VERSION ${MDMM_EDITOR_VERSION})
	set(${_mdmmPrefix}_VERSION_MAJOR ${_mdmmVersionMajor})
	set(${_mdmmPrefix}_VERSION_MINOR ${_mdmmVersionMinor})
	set(${_mdmmPrefix}_VERSION_PATCH ${_mdmmVersionPatch})
endforeach()
unset(_mdmmPrefix)
unset(_mdmmVersionParts)
unset(_mdmmVersionMajor)
unset(_mdmmVersionMinor)
unset(_mdmmVersionPatch)

# The version as code: one generated file (mdmmVersion.h), rewritten only when the version changes, instead of a
# definition on every file of both plug-ins (a bump rebuilt all of them, JUCE's modules included).
configure_file(mdmmVersion.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/mdmmVersion.cpp @ONLY)
add_library(mdmmVersion STATIC ${CMAKE_CURRENT_BINARY_DIR}/mdmmVersion.cpp mdmmVersion.h)
target_include_directories(mdmmVersion PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
set_property(TARGET mdmmVersion PROPERTY FOLDER "Elektron")

# The editor page is the only UI.
list(APPEND SOURCES
	mdEditorPages.cpp mdEditorPages.h
	mdDeskHost.cpp mdDeskHost.h
	mdStandaloneApp.cpp
	mdDiagnosticsZip.cpp mdDiagnosticsZip.h mdDiagnosticsSave.cpp mdDiagnosticsSave.h
	mdBootDiagnostics.cpp mdBootDiagnostics.h mdCpuLoad.h mdOutputLevel.h mdMixMeters.h mdMidiIn.h mdMachineMemory.h
	mdMachineMemoryService.cpp mdMachineMemoryService.h mdMachineMemoryDevice.cpp mdMachineMemoryDevice.h
	mdMachineFacts.cpp mdMachineFacts.h
	mdProcessArch.cpp mdProcessArch.h mdRosettaNotice.h
	mdDeskSession.cpp mdDeskSession.h
	mdMidiLearnCommands.cpp mdMidiLearnCommands.h
	mdLearnRouter.cpp mdLearnRouter.h mdLearnTable.h
	mdLinkClock.h mdLinkFollower.h mdLinkSession.h
	mdControlKnobs.cpp mdControlKnobs.h
	mdPageEditor.cpp mdPageEditor.h mdPageZoom.h mdEditorMenu.h mdNoticeBook.h mdDroppedFiles.h
	mdRomInstall.cpp mdRomInstall.h
	mdSettingsMigration.cpp mdSettingsMigration.h
	mdSoundsFile.cpp mdSoundsFile.h mdKeyTrack.h mdOwnEngineFeed.h
	mdSessionMd.cpp mdSessionMm.cpp mdSessions.h mdSyxSession.h mdSyxWaves.h mdSyxWork.h
	mdFactorySource.cpp mdFactorySource.h mdFactoryReset.h
	mdStudioLink.cpp mdStudioLink.h
	mdNativeDevice.cpp mdNativeDevice.h
	mdOriginalSounds.cpp mdOriginalSounds.h
	mdWebPageHost.cpp mdWebPageHost.h
	mmStudioLink.cpp mmStudioLink.h
	$<$<PLATFORM_ID:Darwin>:mdStudioWebZoom.mm> mdWebFocus.h
	$<$<PLATFORM_ID:Darwin>:mdBackgroundRun.mm> mdBackgroundRun.h
	$<$<PLATFORM_ID:Darwin>:mdWebFileDrop.mm> mdWebFileDrop.h
	$<$<PLATFORM_ID:Windows>:mdWebView2Page.cpp>
	mdWebView2Page.h mdWebView2Window.h
	mdAudioMidiLink.cpp mdAudioMidiLink.h mdMidiPortRefusal.h mdMachineMidiOut.h mdMidiLoop.h mdMidiHotplug.h
	mdMicPermission.h $<IF:$<PLATFORM_ID:Darwin>,mdMicPermission.mm,mdMicPermissionOther.cpp>
	mdUpdater.cpp mdUpdater.h
	mdFileActions.h mdFileMenu.h
	mdWavRender.cpp mdWavRender.h
	mdMenuLook.h

	skins/mdStudio/mdStudio.rml
	skins/mdStudio/mdStudio.html
	skins/mdStudio/mdDesk.css
	skins/mdStudio/mdDeskApp.js skins/mdStudio/mdDeskSoundGroups.js skins/mdStudio/mdDeskTop.js skins/mdStudio/mdDeskSeq.js
	skins/mdStudio/mdDeskSound.js skins/mdStudio/mdDeskEditors.js skins/mdStudio/mdDeskMix.js skins/mdStudio/mdDeskSampler.js
	skins/mdStudio/mdDeskSong.js skins/mdStudio/mdDeskPicker.js skins/mdStudio/mdDeskControl.js skins/mdStudio/mdDeskGenUi.js skins/mdStudio/mdDeskLaneTools.js
	skins/mdStudio/mdDeskComforts.js skins/mdStudio/mdDeskSelect.js skins/mdStudio/mdDeskRom.js skins/mdStudio/mdDeskDrive.js skins/mdStudio/mdDeskGestures.js skins/mdStudio/mdDeskRender.js
	skins/mdStudio/mdOverrides.css
	skins/mdStudio/mdDeskModel.js
	skins/mdStudio/mdDeskGen.js
	skins/mdStudio/mdDeskMod.js
	skins/mmStudio/mmStudio.rml
	skins/mmStudio/mmStudio.html
	skins/mmStudio/mmStudio.css
	skins/mmStudio/mmOverrides.css
	skins/mmStudio/mmMockup.js
	skins/mmStudio/mmConvert.js
	skins/mmStudio/mmAdapter.js
	skins/mmStudio/mmView.js
	skins/mmStudio/mmViewTest.js
	skins/mmStudio/mmConvertTest.js
	skins/mmStudio/mmKeysTest.js
	skins/mmStudio/mmGenTest.js
	skins/mmStudio/mmRollTest.js
	skins/mmStudio/mmLockLaneTest.js
	skins/mmStudio/mmSoundTest.js
	skins/mmStudio/mmSelfTest.js
	skins/mmStudio/mmJourneys.js
	skins/mdStudio/mdDeskSelfTest.js
	skins/mdStudio/mdDeskJourneys.js
	skins/shared/deskJourney.js
	skins/mdStudio/mdDeskModelTest.js
	skins/mdStudio/mdDeskGenTest.js
	skins/mdStudio/mdDeskKeysTest.js
	skins/mdStudio/mdDeskPageTest.js
	skins/mdStudio/mdDeskLive.js
	skins/mdStudio/mdDeskLibrary.js
	skins/mdStudio/mdDeskKeys.js
	skins/mdStudio/mdDeskTransport.js
	skins/mdStudio/mdDeskGlobal.js
	skins/shared/deskGlobal.js skins/shared/deskGlobal.css
	skins/mdStudio/mdDeskAudio.js
	skins/shared/deskModal.js skins/shared/deskModal.css skins/shared/deskModalTest.js skins/shared/deskMenu.js skins/shared/deskMenuTest.js
	skins/shared/deskTransport.js skins/shared/deskTransport.css skins/shared/deskTransportTest.js
	skins/shared/deskSounds.js skins/shared/deskSounds.css skins/shared/deskSoundsTest.js
	skins/shared/deskCaps.js
	skins/shared/deskBoot.js skins/shared/deskBoot.css skins/shared/deskBootTest.js
	skins/shared/deskSyx.js skins/shared/deskSyx.css skins/shared/deskSyxTest.js
	skins/shared/deskAudio.js skins/shared/deskAudio.css skins/shared/deskAudioSelfTest.js
	skins/shared/deskLcd.css skins/shared/deskFonts.css skins/shared/deskTokens.css
	skins/shared/deskBridge.js skins/shared/deskBridgeTest.js
	skins/shared/deskDrop.js skins/shared/deskDropTest.js
	skins/shared/deskDocs.js
	skins/shared/deskOverlay.js skins/shared/deskOverlayTest.js
	skins/shared/deskGen.js skins/shared/deskGenTest.js skins/shared/deskGenBar.js skins/shared/deskGenBar.css skins/shared/deskGenDialog.css skins/shared/deskLaneShapes.js skins/shared/deskLaneShapesTest.js skins/shared/deskSoundLayout.js skins/shared/deskSoundLayoutTest.js skins/shared/deskSound.css
	skins/shared/deskKeys.js skins/shared/deskKeysTest.js skins/shared/deskKeymapTest.js skins/shared/deskKeyView.js skins/shared/deskKeyView.css skins/shared/deskKeyViewTest.js skins/shared/deskSongSlots.js skins/shared/deskSongMarksTest.js skins/shared/deskSongSlots.css skins/shared/deskWhat.js skins/shared/deskWhat.css skins/shared/deskWhatTest.js skins/shared/deskValueNames.js skins/shared/deskWords.js skins/shared/deskUndoTest.js skins/shared/deskBeat.js skins/shared/deskBeatTest.js skins/shared/deskFiles.js skins/shared/deskFilesTest.js skins/shared/deskMutes.js skins/shared/deskMutesTest.js skins/shared/deskScales.js skins/shared/deskScalesTest.js skins/shared/deskShelf.js skins/shared/deskShelf.css skins/shared/deskShelfTest.js skins/shared/deskWordsTest.js
	skins/shared/deskTogglePaint.js skins/shared/deskTogglePaintTest.js
	skins/shared/deskSelect.js skins/shared/deskSelectTest.js
	skins/shared/deskValueEdit.js skins/shared/deskValueEdit.css skins/shared/deskValueEditTest.js
	skins/shared/deskCompat.js skins/shared/deskCompatTest.js
	skins/shared/deskZoom.js
	skins/shared/deskAbout.js skins/shared/deskAboutTest.js
	skins/shared/deskCpu.js skins/shared/deskCpu.css skins/shared/deskCpuTest.js skins/shared/deskTopFit.css skins/shared/deskTopFit.js
	skins/shared/deskVolume.js skins/shared/deskVolume.css skins/shared/deskVolumeTest.js
	skins/shared/deskTrig.js skins/shared/deskTrig.css)

# P6: the editors' diagnostics (the log of the web view, the window chrome and the session's
# state, and the pages' self-tests: mdDeskSelfTest.js, mmSelfTest.js) observe the editors. Off by
# default for every generator and configuration (single- and multi-config), so a release package
# has none of it; a test or development build turns it on (-Dgearmulator_MDMM_DIAGNOSTICS=ON).
option(gearmulator_MDMM_DIAGNOSTICS "The Machinedrum/Monomachine Editors' diagnostics log and self-tests" OFF)
if(gearmulator_MDMM_DIAGNOSTICS)
	list(APPEND SOURCES mdDiagnostics.cpp mdDiagnostics.h $<$<PLATFORM_ID:Darwin>:mdOsKeys.mm> mdOsKeys.h)
endif()
# DESIGN-edit-flow.md: the edit-flow driver (mdEditFlowDriver.h) replays the page's messages into the
# plug-in's session when GEARMULATOR_EDITFLOW_DRIVE is set, for mdVst3EditFlowHost. A test build only.
option(gearmulator_MDMM_EDITFLOW_DRIVER "The Machinedrum/Monomachine Editors' edit-flow driver (test builds)" OFF)
if(gearmulator_MDMM_EDITFLOW_DRIVER)
	list(APPEND SOURCES mdEditFlowDriver.cpp mdEditFlowDriver.h mdEditFlowCounters.h)
endif()

# Developer convenience (macOS): after each build, copy the editors' VST3 and AU bundles to the user's
# plug-in folders and the standalone apps to ~/Applications. OFF by default: it overwrites whatever
# release is installed there. Never on in CI or for release packages.
option(MDMM_INSTALL_DEV_PLUGINS "Copy the built editors to ~/Library/Audio/Plug-Ins and ~/Applications after each build (macOS, developers only)" OFF)

# The pages in the plug-ins' binary data. The stylesheets are the generated
# ones only (mdDesk.css, mmStudio.css: the sync scripts concatenate the mockups', the shared ones and
# mdOverrides.css / mmOverrides.css into them). The editor finds a page file by its name, so the shared
# files (skins/shared/, named desk*) sit beside each page's own.
# The Machinedrum page loads the shared scripts as files; the Monomachine page has them inside
# mmMockup.js (sync-mmstudio-skin.py) but for the bridge.
set(MD_SHARED_PAGE_FILES
	"skins/shared/deskModal.js" "skins/shared/deskMenu.js" "skins/shared/deskTransport.js" "skins/shared/deskSounds.js" "skins/shared/deskCaps.js" "skins/shared/deskBoot.js" "skins/shared/deskSyx.js" "skins/shared/deskBridge.js"
	"skins/shared/deskDrop.js" "skins/shared/deskDocs.js" "skins/shared/deskOverlay.js" "skins/shared/deskGen.js" "skins/shared/deskGenBar.js" "skins/shared/deskLaneShapes.js" "skins/shared/deskSoundLayout.js"
	"skins/shared/deskKeys.js" "skins/shared/deskKeyView.js" "skins/shared/deskSongSlots.js" "skins/shared/deskWhat.js" "skins/shared/deskValueNames.js" "skins/shared/deskWords.js" "skins/shared/deskBeat.js" "skins/shared/deskFiles.js" "skins/shared/deskMutes.js" "skins/shared/deskShelf.js" "skins/shared/deskTogglePaint.js" "skins/shared/deskSelect.js" "skins/shared/deskValueEdit.js"
	"skins/shared/deskAudio.js" "skins/shared/deskGlobal.js" "skins/shared/deskCompat.js" "skins/shared/deskZoom.js" "skins/shared/deskAbout.js" "skins/shared/deskCpu.js" "skins/shared/deskVolume.js" "skins/shared/deskTopFit.js" "skins/shared/deskTrig.js")
file(GLOB MD_SKIN_ASSETS CONFIGURE_DEPENDS
	"skins/mdStudio/*.rml" "skins/mdStudio/*.html" "skins/mdStudio/mdDesk.css" "skins/mdStudio/*.js"
	"skins/mdStudio/fonts/*.woff2" "skins/mdStudio/fonts/*.ttf")
list(APPEND MD_SKIN_ASSETS ${MD_SHARED_PAGE_FILES})
file(GLOB MM_SKIN_ASSETS CONFIGURE_DEPENDS
	"skins/mmStudio/*.rml" "skins/mmStudio/*.html" "skins/mmStudio/mmStudio.css"
	"skins/mmStudio/mmMockup.js" "skins/mmStudio/mmConvert.js" "skins/mmStudio/mmAdapter.js" "skins/mmStudio/mmView.js"
	# shared with the Machinedrum Editor: the page bridge, the document store and its overlays, the OFL fonts
	"skins/shared/deskBridge.js" "skins/shared/deskDocs.js" "skins/shared/deskOverlay.js" "skins/mdStudio/fonts/*.ttf"
	# the older-WebKit rewrite (B-001), first in the page's <head>; the page's zoom keys
	"skins/shared/deskCompat.js" "skins/shared/deskZoom.js"
	# the version the page shows (0.3.4), the CPU meter beside it (I-018)
	"skins/shared/deskAbout.js" "skins/shared/deskCpu.js" "skins/shared/deskVolume.js" "skins/shared/deskTopFit.js"
	# files dropped on the window (macOS): what the page does with them
	"skins/shared/deskDrop.js")
# The tests are not the page, named one by one, not by a file-name pattern: the node tests never
# ship, the self-tests only with the diagnostics. A test that was renamed or moved stops the
# configure, so it cannot slip into the glob. The MM glob lists its page files already.
set(MD_NODE_TESTS "skins/mdStudio/mdDeskModelTest.js" "skins/mdStudio/mdDeskGenTest.js" "skins/mdStudio/mdDeskKeysTest.js" "skins/mdStudio/mdDeskPageTest.js")
# the AUDIO / MIDI panel's self-test (shared, diagnostics only) goes with the MD page's self-tests, and so do the
# user journeys (the shared runner deskJourney.js and each page's journeys)
set(MD_SELF_TESTS "skins/mdStudio/mdDeskSelfTest.js" "skins/shared/deskAudioSelfTest.js"
	"skins/mdStudio/mdDeskJourneys.js" "skins/shared/deskJourney.js")
set(MM_SELF_TESTS "skins/mmStudio/mmSelfTest.js" "skins/mmStudio/mmJourneys.js" "skins/shared/deskJourney.js")
# the MM glob names its page files, so its node tests (mmConvertTest.js, mmKeysTest.js, mmGenTest.js, mmRollTest.js, mmLockLaneTest.js, mmSoundTest.js,
# mmViewTest.js and its fixture) never ship; checked to be there
set(MM_NODE_TESTS "skins/mmStudio/mmConvertTest.js" "skins/mmStudio/mmKeysTest.js" "skins/mmStudio/mmGenTest.js" "skins/mmStudio/mmRollTest.js" "skins/mmStudio/mmLockLaneTest.js" "skins/mmStudio/mmSoundTest.js"
	"skins/mmStudio/mmViewTest.js" "skins/mmStudio/mmViewFixture.json")
# the shared page files' node tests (never in a glob, so never shipped); checked to be there
set(SHARED_NODE_TESTS "skins/shared/deskGenTest.js" "skins/shared/deskOverlayTest.js" "skins/shared/deskBridgeTest.js"
	"skins/shared/deskTogglePaintTest.js" "skins/shared/deskSongMarksTest.js" "skins/shared/deskSelectTest.js" "skins/shared/deskKeysTest.js" "skins/shared/deskModalTest.js" "skins/shared/deskMenuTest.js" "skins/shared/deskTransportTest.js" "skins/shared/deskSoundsTest.js" "skins/shared/deskCompatTest.js"
	"skins/shared/deskKeymapTest.js" "skins/shared/deskKeyViewTest.js" "skins/shared/deskAboutTest.js" "skins/shared/deskCpuTest.js" "skins/shared/deskVolumeTest.js"
	"skins/shared/deskSyxTest.js" "skins/shared/deskUndoTest.js" "skins/shared/deskDropTest.js" "skins/shared/deskSoundLayoutTest.js" "skins/shared/deskWhatTest.js" "skins/shared/deskBeatTest.js" "skins/shared/deskFilesTest.js" "skins/shared/deskShelfTest.js" "skins/shared/deskMutesTest.js" "skins/shared/deskScalesTest.js" "skins/shared/deskWordsTest.js" "skins/shared/deskBootTest.js"
	"skins/shared/deskJourneyTiersTest.js" "skins/shared/deskValueEditTest.js")
foreach(test ${MD_NODE_TESTS} ${MD_SELF_TESTS} ${MM_SELF_TESTS} ${MM_NODE_TESTS} ${SHARED_NODE_TESTS} ${MD_SHARED_PAGE_FILES})
	if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${test}")
		message(FATAL_ERROR "${test} is not there: update the editors' test lists in ${CMAKE_CURRENT_LIST_FILE}")
	endif()
endforeach()
foreach(test ${MD_NODE_TESTS} ${MD_SELF_TESTS})
	list(REMOVE_ITEM MD_SKIN_ASSETS "${CMAKE_CURRENT_SOURCE_DIR}/${test}")
endforeach()
if(gearmulator_MDMM_DIAGNOSTICS)
	list(APPEND MD_SKIN_ASSETS ${MD_SELF_TESTS})
	list(APPEND MM_SKIN_ASSETS ${MM_SELF_TESTS})
endif()

# The product names, the vendor and the old (0.3.1) names: scripts/mdmm-product.env, the one place they are set
# (the packaging scripts source the same file). MDMM_PRODUCT_NAME_MD / _MM name the bundles, the executables and
# the plug-in a DAW lists (upstream's createJucePlugin takes them in this folder's CMakeLists.txt).
set(_mdmmProductEnv "${CMAKE_CURRENT_LIST_DIR}/../../../../scripts/mdmm-product.env")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_mdmmProductEnv}")
file(STRINGS "${_mdmmProductEnv}" _mdmmProductLines REGEX "^MDMM_[A-Z_]+=\".*\"$")
foreach(_mdmmLine ${_mdmmProductLines})
	string(REGEX MATCH "^(MDMM_[A-Z_]+)=\"(.*)\"$" _mdmmMatch "${_mdmmLine}")
	set(${CMAKE_MATCH_1} "${CMAKE_MATCH_2}")
endforeach()
foreach(_mdmmKey MDMM_PRODUCT_NAME_MD MDMM_PRODUCT_NAME_MM MDMM_VENDOR MDMM_WEBSITE MDMM_LEGACY_NAME_MD MDMM_LEGACY_NAME_MM
		MDMM_AU_SUBTYPE_MD MDMM_AU_SUBTYPE_MM MDMM_AU_MANUFACTURER
		MDMM_LEGACY_AU_SUBTYPE_MD MDMM_LEGACY_AU_SUBTYPE_MM MDMM_LEGACY_AU_MANUFACTURER)
	if(NOT ${_mdmmKey})
		message(FATAL_ERROR "${_mdmmKey} missing from ${_mdmmProductEnv}")
	endif()
endforeach()
# The plug-in identity (the AU codes, and from them the VST3 class IDs): JUCE wants four characters, the plug-in
# code with exactly one upper-case letter (the first, for GarageBand), the manufacturer with at least one (Apple
# keeps the all-lower-case ones). It must not be the codes up to 0.5.x, the original Gearmulator MD / MM's (B-048).
foreach(_mdmmKey MDMM_AU_SUBTYPE_MD MDMM_AU_SUBTYPE_MM)
	if(NOT "${${_mdmmKey}}" MATCHES "^[A-Z][a-z0-9][a-z0-9][a-z0-9]$")
		message(FATAL_ERROR "${_mdmmKey} (${${_mdmmKey}}) is not one upper-case letter and three lower-case letters or digits")
	endif()
endforeach()
if(NOT "${MDMM_AU_MANUFACTURER}" MATCHES "^[A-Za-z0-9][A-Za-z0-9][A-Za-z0-9][A-Za-z0-9]$" OR NOT "${MDMM_AU_MANUFACTURER}" MATCHES "[A-Z]")
	message(FATAL_ERROR "MDMM_AU_MANUFACTURER (${MDMM_AU_MANUFACTURER}) is not four letters or digits with an upper-case one")
endif()
if("${MDMM_AU_SUBTYPE_MD}" STREQUAL "${MDMM_AU_SUBTYPE_MM}")
	message(FATAL_ERROR "the two editors' AU subtypes are the same (${MDMM_AU_SUBTYPE_MD})")
endif()
if("${MDMM_AU_MANUFACTURER}" STREQUAL "${MDMM_LEGACY_AU_MANUFACTURER}")
	message(FATAL_ERROR "MDMM_AU_MANUFACTURER is still the old ${MDMM_LEGACY_AU_MANUFACTURER} (the original Gearmulator plug-ins' code)")
endif()
unset(_mdmmProductEnv)
unset(_mdmmProductLines)
unset(_mdmmLine)
unset(_mdmmMatch)
unset(_mdmmKey)

# Per-target juce_add_plugin arguments (juce.cmake passes them last, so they win over upstream's):
# - the app icons (doc/modern-ux/icons, built with build-icons.sh);
# - the maker a DAW shows (AU "Future Native Audio: Machinedrum Editor", the VST3 vendor, the Windows file details)
#   instead of upstream's "Gearmulator Preview". The data folder keeps that name (mdPluginProcessor.cpp,
#   g_dataFolderVendor), and the VST3 class IDs and AU codes come from the codes below, not from names;
# - the microphone prompt's text and the Bluetooth one (B-155: CoreMIDI's Bluetooth pairing window takes the app down on
#   macOS without NSBluetoothAlwaysUsageDescription in the Info.plist);
# - the local network prompt's text (Ableton Link in the standalone apps finds the others on the network, macOS 15 asks);
# - the LV2 URI as it was with the old product name (it would otherwise follow the name).
foreach(_mdmmTarget md mm)
	string(TOUPPER "${_mdmmTarget}" _mdmmUpper)
	set(GEARMULATOR_PLUGIN_EXTRA_ARGS_${_mdmmTarget}JucePlugin
		ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/icons/${_mdmmTarget}-1024.png"
		ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/icons/${_mdmmTarget}-32.png"
		COMPANY_NAME "${MDMM_VENDOR}"
		COMPANY_WEBSITE "${MDMM_WEBSITE}"
		COMPANY_COPYRIGHT "Copyright (C) The Usual Suspects (Gearmulator), joelanders and NativeKloud Consulting Radoslaw Dymacz. GNU GPL v3."
		MICROPHONE_PERMISSION_TEXT "${MDMM_PRODUCT_NAME_${_mdmmUpper}} uses audio input to process external instruments."
		BLUETOOTH_PERMISSION_ENABLED TRUE
		BLUETOOTH_PERMISSION_TEXT "${MDMM_PRODUCT_NAME_${_mdmmUpper}} connects to Bluetooth MIDI devices (keyboards, controllers)."
		PLIST_TO_MERGE "<plist><dict><key>NSLocalNetworkUsageDescription</key><string>${MDMM_PRODUCT_NAME_${_mdmmUpper}} finds Ableton Live and other Link apps on your network.</string></dict></plist>"
		LV2URI "http://theusualsuspects.lv2/Gearmulator${_mdmmUpper}")
endforeach()
unset(_mdmmTarget)
unset(_mdmmUpper)

# The editors' own bundle identifiers (doc/release/SIGNING.md, "Identifiers"), on the app, the VST3 and the AU
# alike (JUCE gives every format of a target the same one). Upstream's local.gearmulator.preview.GearmulatorMD/MM
# belong to upstream's builds: with the same identifier LaunchServices opened whichever it found, and a signed
# app's identifier is what its permissions (microphone) are tied to. The VST3 class IDs and the AU
# type/subtype/manufacturer come from the four-character codes, not from this or from the names.
set(GEARMULATOR_PLUGIN_BUNDLE_ID_mdJucePlugin "com.nativekloud.machinedrum-editor")
set(GEARMULATOR_PLUGIN_BUNDLE_ID_mmJucePlugin "com.nativekloud.monomachine-editor")

# The editors' own manufacturer code (scripts/mdmm-product.env, MDMM_AU_MANUFACTURER) instead of upstream's GmPv,
# through juce.cmake's hook; the plug-in codes (MDMM_AU_SUBTYPE_MD / _MM) are createJucePlugin's argument in this
# folder's CMakeLists.txt. Together they are the AU's codes and the VST3 class IDs: their own, so the original
# Gearmulator MD / MM (GmPv Tmdr / Tmno) can stay installed beside the editors (B-048).
set(GEARMULATOR_PLUGIN_MANUFACTURER_CODE_mdJucePlugin "${MDMM_AU_MANUFACTURER}")
set(GEARMULATOR_PLUGIN_MANUFACTURER_CODE_mmJucePlugin "${MDMM_AU_MANUFACTURER}")

# Ableton Link (source/3rdparty/link, GPL-2.0-or-later) for the standalone apps' SYNC (mdLinkClock.h): header only, and
# only mdLinkClock.cpp sees it and its asio.
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../../3rdparty/link/modules/asio-standalone/include/asio.hpp")
	message(FATAL_ERROR "source/3rdparty/link is not there: git submodule update --init --recursive")
endif()
include("${CMAKE_CURRENT_SOURCE_DIR}/../../../3rdparty/link/AbletonLinkConfig.cmake")
add_library(mdLink STATIC mdLinkClock.cpp mdLinkClock.h mdLinkFollower.h)
target_link_libraries(mdLink PRIVATE Ableton::Link)
target_include_directories(mdLink PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
set_target_properties(mdLink PROPERTIES POSITION_INDEPENDENT_CODE ON FOLDER "Elektron")
if(WIN32)
	target_compile_definitions(mdLink PRIVATE _WIN32_WINNT=0x0A00 NOMINMAX)
	target_link_libraries(mdLink PRIVATE avrt iphlpapi ws2_32)	# avrt: Link asks for its thread's priority and names no library
endif()

function(mdmm_plugin_targets)
	foreach(plugin_target mdJucePlugin mmJucePlugin)
		target_link_libraries(${plugin_target} PRIVATE elektronData mdDataLink mdDesk mmDesk deskHost deskWire mdNative mdLink)
		if(APPLE)
			target_link_libraries(${plugin_target} PRIVATE "-framework AVFoundation")	# mdMicPermission.mm
		endif()
		# public: mdPageEditor.h includes mdUpdater.h, and the tests that build on the plug-in include both
		target_link_libraries(${plugin_target} PUBLIC mdmmUpdate mdOsPatch)
		# the version (mdmmVersion.h): the update check, the page's ?version=, the About box
		target_link_libraries(${plugin_target} PUBLIC mdmmVersion)
		target_compile_definitions(${plugin_target} PUBLIC
			# jucePluginEditorLib/standaloneApp.h: native title bar and menu bar (P4).
			JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1
			# The names the code shows (mdPluginProcessor.cpp, mdStandaloneApp.cpp): scripts/mdmm-product.env.
			"MDMM_PRODUCT_NAME_MD=\"${MDMM_PRODUCT_NAME_MD}\""
			"MDMM_PRODUCT_NAME_MM=\"${MDMM_PRODUCT_NAME_MM}\""
			# the editor menu's first line and the standalone's About box (mdAbout.h)
			"MDMM_VENDOR=\"${MDMM_VENDOR}\""
			"MDMM_WEBSITE=\"${MDMM_WEBSITE}\""
			# the plug-in codes the processor reports (mdPluginProcessor.cpp, makeProcessorProperties)
			"MDMM_AU_SUBTYPE_MD=\"${MDMM_AU_SUBTYPE_MD}\""
			"MDMM_AU_SUBTYPE_MM=\"${MDMM_AU_SUBTYPE_MM}\""
			MDMM_DIAGNOSTICS=$<BOOL:${gearmulator_MDMM_DIAGNOSTICS}>
			MDMM_EDITFLOW_DRIVER=$<BOOL:${gearmulator_MDMM_EDITFLOW_DRIVER}>)

		# JUCE gives its version definitions (JucePlugin_Version, _VersionString, _VersionCode: the version a host
		# is told), and upstream's juce.cmake its PluginVersionMajor/Minor/Patch, to every file of the shared code
		# and of what links it, so a bump rebuilt both plug-ins whole, JUCE's modules included. They go to the files
		# that use them instead: the format wrappers (VST3, AU, Standalone: the versions hosts read), the two of
		# ours that name JucePlugin_VersionString (mdPluginProcessor.cpp, mdStandaloneApp.cpp through
		# standaloneApp.h; mdRecordMenu.cpp is in the _Standalone target). A file that names them without having
		# them does not compile.
		set(_mdmmJuceVersionDefinitions "")
		set(_mdmmVersionDefinition "^(JucePlugin_Version(String|Code)?|PluginVersion(Major|Minor|Patch))=")
		foreach(_mdmmProperty COMPILE_DEFINITIONS INTERFACE_COMPILE_DEFINITIONS)
			get_target_property(_mdmmDefinitions ${plugin_target} ${_mdmmProperty})
			if(NOT _mdmmDefinitions)
				continue()
			endif()
			set(_mdmmVersionOnes ${_mdmmDefinitions})
			list(FILTER _mdmmVersionOnes INCLUDE REGEX "${_mdmmVersionDefinition}")
			list(APPEND _mdmmJuceVersionDefinitions ${_mdmmVersionOnes})
			list(FILTER _mdmmDefinitions EXCLUDE REGEX "${_mdmmVersionDefinition}")
			set_property(TARGET ${plugin_target} PROPERTY ${_mdmmProperty} ${_mdmmDefinitions})
		endforeach()
		list(REMOVE_DUPLICATES _mdmmJuceVersionDefinitions)
		list(LENGTH _mdmmJuceVersionDefinitions _mdmmCount)
		if(NOT _mdmmCount EQUAL 6)
			message(FATAL_ERROR "${plugin_target}: expected six version definitions (JUCE's three, juce.cmake's three), found: ${_mdmmJuceVersionDefinitions}")
		endif()
		# JUCE's default ARA factory ID ends in the version (<bundle id>.arafactory.<version>) and is a definition on
		# every file too; the editors are no ARA plug-ins (JucePlugin_Enable_ARA=0), so it keeps the bundle ID only.
		get_target_property(_mdmmBundleId ${plugin_target} JUCE_BUNDLE_ID)
		set_property(TARGET ${plugin_target} PROPERTY JUCE_ARA_FACTORY_ID "\"${_mdmmBundleId}.arafactory\"")
		get_target_property(_mdmmWrappers ${plugin_target} JUCE_ACTIVE_PLUGIN_TARGETS)
		foreach(_mdmmWrapper IN LISTS _mdmmWrappers)
			target_compile_definitions(${_mdmmWrapper} PRIVATE ${_mdmmJuceVersionDefinitions})
		endforeach()
	endforeach()
	# both plug-ins have the same version; their shared files are compiled once per plug-in with these
	set_property(SOURCE mdPluginProcessor.cpp mdStandaloneApp.cpp
		APPEND PROPERTY COMPILE_DEFINITIONS ${_mdmmJuceVersionDefinitions})
	unset(_mdmmJuceVersionDefinitions)
	unset(_mdmmDefinitions)
	unset(_mdmmVersionOnes)
	unset(_mdmmWrappers)
	unset(_mdmmCount)
	unset(_mdmmBundleId)
	unset(_mdmmVersionDefinition)

	if(APPLE)
		# The standalone apps' Record menu (mdRecordMenu.h): its sources and ScreenCaptureKit go
		# into the _Standalone targets alone, so the VST3 and AU neither build nor link them.
		# ScreenCaptureKit is weak (macOS 12.3+; the deployment target is 10.13): the menu says
		# what it needs on an older Mac.
		set_source_files_properties(mdScreenRecorder.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
		foreach(app_target mdJucePlugin_Standalone mmJucePlugin_Standalone)
			if(NOT TARGET ${app_target})
				continue()
			endif()
			target_sources(${app_target} PRIVATE
				${CMAKE_CURRENT_SOURCE_DIR}/mdRecordMenu.cpp ${CMAKE_CURRENT_SOURCE_DIR}/mdRecordMenu.h
				${CMAKE_CURRENT_SOURCE_DIR}/mdScreenRecorder.mm ${CMAKE_CURRENT_SOURCE_DIR}/mdScreenRecorder.h)
			target_link_libraries(${app_target} PRIVATE
				"-weak_framework ScreenCaptureKit" "-framework AVFoundation" "-framework CoreMedia")
		endforeach()

		foreach(plugin_target
			mdJucePlugin_VST3 mmJucePlugin_VST3
			mdJucePlugin_AU mmJucePlugin_AU
			mdJucePlugin_Standalone mmJucePlugin_Standalone)
			if(NOT TARGET ${plugin_target})
				continue()
			endif()
			# The app icon on the VST3 and AU bundles too: JUCE copies Icon.icns into every
			# bundle but names it in the Info.plist of the standalone only.
			if(plugin_target MATCHES "^(md|mm)JucePlugin_(VST3|AU)$")
				add_custom_command(TARGET ${plugin_target} POST_BUILD
					COMMAND /bin/sh -c "/usr/libexec/PlistBuddy -c 'Delete :CFBundleIconFile' \"$1\" 2>/dev/null; /usr/libexec/PlistBuddy -c 'Add :CFBundleIconFile string Icon.icns' \"$1\"" sh
						"$<TARGET_BUNDLE_DIR:${plugin_target}>/Contents/Info.plist"
					COMMENT "App icon on ${plugin_target}"
					VERBATIM
				)
			endif()
			# Finder and the Dock cache a bundle's icon by its folder date: touch the bundle so
			# a rebuilt app with a new icon shows it (P5: the MD app showed none).
			add_custom_command(TARGET ${plugin_target} POST_BUILD
				COMMAND /usr/bin/touch "$<TARGET_BUNDLE_DIR:${plugin_target}>"
				VERBATIM
			)
			# Upstream's ad-hoc signing ran before these steps changed the Info.plist: sign the
			# completed bundle again.
			add_custom_command(TARGET ${plugin_target} POST_BUILD
				COMMAND /usr/bin/codesign --force --deep --sign -
					"$<TARGET_BUNDLE_DIR:${plugin_target}>"
				COMMENT "Ad-hoc signing the editor's ${plugin_target} bundle"
				VERBATIM
			)
			if(MDMM_INSTALL_DEV_PLUGINS)
				if(plugin_target MATCHES "_VST3$")
					set(_mdmmInstallDir "$ENV{HOME}/Library/Audio/Plug-Ins/VST3")
				elseif(plugin_target MATCHES "_AU$")
					set(_mdmmInstallDir "$ENV{HOME}/Library/Audio/Plug-Ins/Components")
				else()
					set(_mdmmInstallDir "$ENV{HOME}/Applications")
				endif()
				add_custom_command(TARGET ${plugin_target} POST_BUILD
					COMMAND ${CMAKE_COMMAND} -E make_directory "${_mdmmInstallDir}"
					COMMAND /bin/sh -c "rm -rf \"$1/$(basename \"$2\")\" && cp -R \"$2\" \"$1/\"" sh
						"${_mdmmInstallDir}" "$<TARGET_BUNDLE_DIR:${plugin_target}>"
					COMMENT "Installing ${plugin_target} to ${_mdmmInstallDir} (MDMM_INSTALL_DEV_PLUGINS)"
					VERBATIM
				)
				unset(_mdmmInstallDir)
			endif()
		endforeach()
	endif()

	# Windows (mdmmWindowsWebView.cmake): the WebView2 SDK's headers and static loader.
	if(TARGET mdmmWebView2)
		foreach(plugin_target mdJucePlugin mmJucePlugin)
			target_link_libraries(${plugin_target} PRIVATE mdmmWebView2)
		endforeach()
	endif()

	# Linux (mdmmLinuxWebView.cmake): the webkit2gtk and GTK shims beside the standalone and the VST3 module,
	# found through $ORIGIN (dlopen searches the run path of the object that calls it).
	if(TARGET mdmmLinuxWebkitShim)
		foreach(plugin_target mdJucePlugin_VST3 mmJucePlugin_VST3 mdJucePlugin_Standalone mmJucePlugin_Standalone)
			if(NOT TARGET ${plugin_target})
				continue()
			endif()
			set_property(TARGET ${plugin_target} PROPERTY BUILD_RPATH "\$ORIGIN")
			add_dependencies(${plugin_target} mdmmLinuxWebkitShim mdmmLinuxGtkShim)
			add_custom_command(TARGET ${plugin_target} POST_BUILD
				COMMAND ${CMAKE_COMMAND} -E copy_if_different
					"$<TARGET_FILE:mdmmLinuxWebkitShim>" "$<TARGET_FILE:mdmmLinuxGtkShim>"
					"$<TARGET_FILE_DIR:${plugin_target}>"
				COMMENT "Web view shims beside ${plugin_target}"
				VERBATIM
			)
		endforeach()
	endif()

	if(NOT BUILD_TESTING)
		return()
	endif()

	# jucePluginEditorLib/standaloneApp.h: native title bar and menu bar (P4).
	if(TARGET mdAudioIoLayoutTest)
		target_compile_definitions(mdAudioIoLayoutTest PRIVATE JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1)
	endif()

	# The fork's hooks in upstream's Processor (jucePluginLib/processor.*, doc/modern-ux/UPSTREAM.md): the host latency
	# after a resampler mode change, and no MIDI learn translator while MIDI mapping is off. No firmware.
	add_executable(mdProcessorHooksTest mdProcessorHooksTest.cpp)
	target_link_libraries(mdProcessorHooksTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules juce::juce_opengl)
	target_include_directories(mdProcessorHooksTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdProcessorHooksTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	add_test(NAME mdProcessorHooksTest COMMAND mdProcessorHooksTest)
	set_tests_properties(mdProcessorHooksTest PROPERTIES LABELS "UnitTest;AudioIo" TIMEOUT 120)
	set_property(TARGET mdProcessorHooksTest PROPERTY FOLDER "Elektron/test")

	add_executable(mdRomInstallTest mdRomInstallTest.cpp mdRomInstall.cpp ../mdLib/mdosupdate.cpp)
	target_include_directories(mdRomInstallTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
	target_link_libraries(mdRomInstallTest PRIVATE mdOsPatch juce::juce_core)
	target_compile_definitions(mdRomInstallTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_STANDALONE_APPLICATION=1 JUCE_USE_CURL=0)
	add_test(NAME mdRomInstallTest COMMAND mdRomInstallTest)
	set_tests_properties(mdRomInstallTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdRomInstallTest PROPERTY FOLDER "Elektron/test")

	# 1.0 review M5 (Save Diagnostics): the zip a user sends (mdDiagnosticsZip.h, pure over juce_core): the logs, the
	# text and the settings go in; a fake ROM and a fake machine-memory file beside them do not. No ROM.
	add_executable(mdDiagnosticsZipTest mdDiagnosticsZipTest.cpp mdDiagnosticsZip.cpp mdDiagnosticsZip.h)
	target_include_directories(mdDiagnosticsZipTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
	target_link_libraries(mdDiagnosticsZipTest PRIVATE juce::juce_core)
	target_compile_definitions(mdDiagnosticsZipTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_STANDALONE_APPLICATION=1 JUCE_USE_CURL=0)
	add_test(NAME mdDiagnosticsZipTest COMMAND mdDiagnosticsZipTest)
	set_tests_properties(mdDiagnosticsZipTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdDiagnosticsZipTest PROPERTY FOLDER "Elektron/test")

	# The original sounds a package carries behind its binary or in its bundle (mdOriginalSounds.h).
	add_executable(mdOriginalSoundsTest mdOriginalSoundsTest.cpp mdOriginalSounds.cpp mdOriginalSounds.h)
	target_link_libraries(mdOriginalSoundsTest PRIVATE juce::juce_core mdNative)
	target_compile_definitions(mdOriginalSoundsTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_STANDALONE_APPLICATION=1 JUCE_USE_CURL=0)
	add_test(NAME mdOriginalSoundsTest COMMAND mdOriginalSoundsTest)
	set_tests_properties(mdOriginalSoundsTest PROPERTIES LABELS "UnitTest" TIMEOUT 60)
	set_property(TARGET mdOriginalSoundsTest PROPERTY FOLDER "Elektron/test")

	# The editors' own settings files: the one-time copy from upstream's names (mdSettingsMigration.h).
	add_executable(mdSettingsMigrationTest mdSettingsMigrationTest.cpp mdSettingsMigration.cpp)
	target_include_directories(mdSettingsMigrationTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
	target_link_libraries(mdSettingsMigrationTest PRIVATE juce::juce_core)
	target_compile_definitions(mdSettingsMigrationTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_STANDALONE_APPLICATION=1 JUCE_USE_CURL=0)
	add_test(NAME mdSettingsMigrationTest COMMAND mdSettingsMigrationTest)
	set_tests_properties(mdSettingsMigrationTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdSettingsMigrationTest PROPERTY FOLDER "Elektron/test")

	# The person's sounds for our own Monomachine, one file for every project (mdSoundsFile.h).
	add_executable(mdSoundsFileTest mdSoundsFileTest.cpp mdSoundsFile.cpp)
	target_include_directories(mdSoundsFileTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
	target_link_libraries(mdSoundsFileTest PRIVATE elektronData juce::juce_core)
	target_compile_definitions(mdSoundsFileTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_STANDALONE_APPLICATION=1 JUCE_USE_CURL=0)
	add_test(NAME mdSoundsFileTest COMMAND mdSoundsFileTest)
	set_tests_properties(mdSoundsFileTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdSoundsFileTest PROPERTY FOLDER "Elektron/test")

	# A MIDI keyboard on the selected track (mdKeyTrack.h) and the overload guard's readings (mdOwnEngineFeed.h), both pure.
	add_executable(mdKeyTrackTest mdKeyTrackTest.cpp mdKeyTrack.h mdOwnEngineFeed.h)
	add_test(NAME mdKeyTrackTest COMMAND mdKeyTrackTest)
	set_tests_properties(mdKeyTrackTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdKeyTrackTest PROPERTY FOLDER "Elektron/test")

	# Rosetta: whether the editor runs translated (mdProcessArch.h, pure, no JUCE: also builds as an x86_64 program
	# for a run under Rosetta) and its notice with "Don't show again" kept in the config (mdRosettaNotice.h).
	# I-018: the CPU meter's measurement (mdCpuLoad.h, pure: the audio thread's totals, the smoother's reading)
	add_executable(mdCpuLoadTest mdCpuLoadTest.cpp mdCpuLoad.h)
	find_package(Threads REQUIRED)
	target_link_libraries(mdCpuLoadTest PRIVATE Threads::Threads)
	add_test(NAME mdCpuLoadTest COMMAND mdCpuLoadTest)
	set_tests_properties(mdCpuLoadTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdCpuLoadTest PROPERTY FOLDER "Elektron/test")

	# I-021: the LCD's output meter and volume (mdOutputLevel.h, pure: the volume's range, a block's peak, the meter)
	add_executable(mdOutputLevelTest mdOutputLevelTest.cpp mdOutputLevel.h)
	target_link_libraries(mdOutputLevelTest PRIVATE Threads::Threads)
	add_test(NAME mdOutputLevelTest COMMAND mdOutputLevelTest)
	set_tests_properties(mdOutputLevelTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdOutputLevelTest PROPERTY FOLDER "Elektron/test")

	# I-024: the machine memory file's frame and when it is written (mdMachineMemory.h, pure; no ROM)
	add_executable(mdMachineMemoryTest mdMachineMemoryTest.cpp mdMachineMemory.h)
	target_link_libraries(mdMachineMemoryTest PRIVATE mdLib)
	target_include_directories(mdMachineMemoryTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../..)
	add_test(NAME mdMachineMemoryTest COMMAND mdMachineMemoryTest)
	set_tests_properties(mdMachineMemoryTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdMachineMemoryTest PROPERTY FOLDER "Elektron/test")

	# 0.6 (GLOBAL › LEARN, I-002): the notes from outside for the page's midiIn message (mdMidiIn.h, pure)
	add_executable(mdMidiInTest mdMidiInTest.cpp mdMidiIn.h)
	add_test(NAME mdMidiInTest COMMAND mdMidiInTest)
	set_tests_properties(mdMidiInTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdMidiInTest PROPERTY FOLDER "Elektron/test")

	# I-070 (0.9.0, AUTO RECEIVE): which host SysEx is a Monomachine dump, and the audio thread's inbox for them (mdHostDumps.h, pure)
	add_executable(mdHostDumpsTest mdHostDumpsTest.cpp mdHostDumps.h)
	target_link_libraries(mdHostDumpsTest PRIVATE Threads::Threads)
	add_test(NAME mdHostDumpsTest COMMAND mdHostDumpsTest)
	set_tests_properties(mdHostDumpsTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdHostDumpsTest PROPERTY FOLDER "Elektron/test")

	# I-032 (0.8, WP9): the Mix page's output meters (mdMixMeters.h, pure: peak and RMS per channel of the three pairs; no allocation; no ROM)
	add_executable(mdMixMetersTest mdMixMetersTest.cpp mdMixMeters.h)
	target_link_libraries(mdMixMetersTest PRIVATE Threads::Threads)
	add_test(NAME mdMixMetersTest COMMAND mdMixMetersTest)
	set_tests_properties(mdMixMetersTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdMixMetersTest PROPERTY FOLDER "Elektron/test")

	# 0.8 (WP3): the MIDI monitor's counts (mdMidiMonitor.h, pure: by direction, type, channel; no allocation; no ROM)
	add_executable(mdMidiMonitorTest mdMidiMonitorTest.cpp mdMidiMonitor.h)
	target_link_libraries(mdMidiMonitorTest PRIVATE Threads::Threads)
	add_test(NAME mdMidiMonitorTest COMMAND mdMidiMonitorTest)
	set_tests_properties(mdMidiMonitorTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdMidiMonitorTest PROPERTY FOLDER "Elektron/test")

	# 0.8 (MIDI Learn L1, doc/midilearn/DESIGN-learn-0.8.md "Tests" 1-3): the realtime router (mdLearnRouter.h, pure:
	# a stand-in parameter, no JUCE, no ROM). The values, override, any channel, learning pulled by the message thread,
	# no allocation on the audio path; then two threads under stress, and the same under ThreadSanitizer (macOS, that
	# target only).
	add_executable(mdLearnRouterTest mdLearnRouterTest.cpp mdLearnRouter.cpp mdLearnRouter.h mdLearnTable.h)
	target_include_directories(mdLearnRouterTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_link_libraries(mdLearnRouterTest PRIVATE deskCore Threads::Threads)
	add_test(NAME mdLearnRouterTest COMMAND mdLearnRouterTest)
	set_tests_properties(mdLearnRouterTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdLearnRouterTest PROPERTY FOLDER "Elektron/test")

	add_executable(mdLearnRouterStressTest mdLearnRouterStressTest.cpp mdLearnRouter.cpp mdLearnRouter.h mdLearnTable.h)
	target_include_directories(mdLearnRouterStressTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_link_libraries(mdLearnRouterStressTest PRIVATE deskCore Threads::Threads)
	add_test(NAME mdLearnRouterStressTest COMMAND mdLearnRouterStressTest 2)
	set_tests_properties(mdLearnRouterStressTest PROPERTIES LABELS "UnitTest" TIMEOUT 60)
	set_property(TARGET mdLearnRouterStressTest PROPERTY FOLDER "Elektron/test")

	# ThreadSanitizer: the stress test's sources instrumented, nothing else (deskCore is linked for a header's enum
	# only). macOS with Clang, where TSan works out of the box; halt_on_error makes a report fail the test.
	if(APPLE AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
		add_executable(mdLearnRouterStressTestTsan mdLearnRouterStressTest.cpp mdLearnRouter.cpp mdLearnRouter.h mdLearnTable.h)
		target_include_directories(mdLearnRouterStressTestTsan PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
		target_link_libraries(mdLearnRouterStressTestTsan PRIVATE deskCore Threads::Threads)
		target_compile_options(mdLearnRouterStressTestTsan PRIVATE -fsanitize=thread -O1 -g -fno-omit-frame-pointer)
		target_link_options(mdLearnRouterStressTestTsan PRIVATE -fsanitize=thread)
		add_test(NAME mdLearnRouterStressTestTsan COMMAND mdLearnRouterStressTestTsan 2)
		set_tests_properties(mdLearnRouterStressTestTsan PROPERTIES LABELS "UnitTest" TIMEOUT 120
			ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1:abort_on_error=1")
		set_property(TARGET mdLearnRouterStressTestTsan PROPERTY FOLDER "Elektron/test")
	endif()

	# 0.8 (WP4): the AUDIO / MIDI panel's MIDI loop warning (B-154) and input note (B-155) (mdMidiLoop.h, pure; no ROM)
	# Why a kit is called edited: the log's line
	add_executable(mdKitTraceTest mdKitTraceTest.cpp mdKitTrace.h)
	target_link_libraries(mdKitTraceTest PRIVATE elektronData)
	target_include_directories(mdKitTraceTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
	add_test(NAME mdKitTraceTest COMMAND mdKitTraceTest)
	set_tests_properties(mdKitTraceTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdKitTraceTest PROPERTY FOLDER "Elektron/test")

	add_executable(mdMidiLoopTest mdMidiLoopTest.cpp mdMidiLoop.h)
	add_test(NAME mdMidiLoopTest COMMAND mdMidiLoopTest)
	set_tests_properties(mdMidiLoopTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdMidiLoopTest PROPERTY FOLDER "Elektron/test")

	# 0.8 (I-053): the remembered MIDI inputs and output when a device is plugged in or out (mdMidiHotplug.h, pure; no ROM)
	add_executable(mdMidiHotplugTest mdMidiHotplugTest.cpp mdMidiHotplug.h)
	add_test(NAME mdMidiHotplugTest COMMAND mdMidiHotplugTest)
	set_tests_properties(mdMidiHotplugTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdMidiHotplugTest PROPERTY FOLDER "Elektron/test")

	# Ableton Link: when the machine starts, stops and how it holds the session's beat (pure; no ROM, no network)
	add_executable(mdLinkFollowerTest mdLinkFollowerTest.cpp mdLinkFollower.h)
	add_test(NAME mdLinkFollowerTest COMMAND mdLinkFollowerTest)
	set_tests_properties(mdLinkFollowerTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdLinkFollowerTest PROPERTY FOLDER "Elektron/test")

	# Ableton Link: LINK on and off, the global set and set back, the page's transport (mdLinkSession.h), and two clocks on
	# this computer's own network (skipped where there is none)
	add_executable(mdLinkClockTest mdLinkClockTest.cpp mdLinkSession.h)
	target_link_libraries(mdLinkClockTest PRIVATE mdLink deskCore elektronData juce_plugin_modules)
	target_include_directories(mdLinkClockTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdLinkClockTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	add_test(NAME mdLinkClockTest COMMAND mdLinkClockTest)
	set_tests_properties(mdLinkClockTest PROPERTIES LABELS "UnitTest" SKIP_RETURN_CODE 77 TIMEOUT 120
		RESOURCE_LOCK AbletonLink)
	set_property(TARGET mdLinkClockTest PROPERTY FOLDER "Elektron/test")

	# 0.8 (I-053): the link's hot-plug callback republishes the document and logs the plugs (fake port lists; no ROM)
	add_executable(mdAudioMidiLinkTest mdAudioMidiLinkTest.cpp)
	target_link_libraries(mdAudioMidiLinkTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules juce::juce_opengl)
	target_include_directories(mdAudioMidiLinkTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdAudioMidiLinkTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	add_test(NAME mdAudioMidiLinkTest COMMAND mdAudioMidiLinkTest)
	set_tests_properties(mdAudioMidiLinkTest PROPERTIES LABELS "UnitTest;AudioIo" TIMEOUT 120)
	set_property(TARGET mdAudioMidiLinkTest PROPERTY FOLDER "Elektron/test")

	# 0.8 (WP4, B-155): the built standalone apps' Info.plist carries the Bluetooth and the microphone usage keys
	# (read with plutil; macOS only; skipped, 77, when the apps are not built)
	if(APPLE AND TARGET mdJucePlugin_Standalone AND TARGET mmJucePlugin_Standalone)
		add_test(NAME mdmmStandalonePlistTest COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/../../../../scripts/check_mdmm_standalone_plist.sh
			"$<TARGET_BUNDLE_DIR:mdJucePlugin_Standalone>" "$<TARGET_BUNDLE_DIR:mmJucePlugin_Standalone>")
		set_tests_properties(mdmmStandalonePlistTest PROPERTIES LABELS "UnitTest" SKIP_RETURN_CODE 77 TIMEOUT 60)
	endif()

	add_executable(mdProcessArchTest mdProcessArchTest.cpp mdProcessArch.cpp)
	# the diagnostics builds' GEARMULATOR_MDMM_FAKE_ROSETTA
	target_compile_definitions(mdProcessArchTest PRIVATE MDMM_DIAGNOSTICS=1)
	add_test(NAME mdProcessArchTest COMMAND mdProcessArchTest)
	set_tests_properties(mdProcessArchTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdProcessArchTest PROPERTY FOLDER "Elektron/test")

	add_executable(mdRosettaNoticeTest mdRosettaNoticeTest.cpp mdProcessArch.cpp)
	# juceUiLib/messageRoute.h
	target_include_directories(mdRosettaNoticeTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	# elektronJson: mdNoticeBook.h
	target_link_libraries(mdRosettaNoticeTest PRIVATE juce::juce_data_structures elektronJson)
	target_compile_definitions(mdRosettaNoticeTest PRIVATE
		JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_STANDALONE_APPLICATION=1 JUCE_USE_CURL=0)
	add_test(NAME mdRosettaNoticeTest COMMAND mdRosettaNoticeTest)
	set_tests_properties(mdRosettaNoticeTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdRosettaNoticeTest PROPERTY FOLDER "Elektron/test")

	add_executable(mdWindowFitTest mdWindowFitTest.cpp)
	target_include_directories(mdWindowFitTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	add_test(NAME mdWindowFitTest COMMAND mdWindowFitTest)
	set_tests_properties(mdWindowFitTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdWindowFitTest PROPERTY FOLDER "Elektron/test")

	# The Windows editors' decisions as plain values, tested on every system: B-029 and B-022, what the WebView2
	# controller does when the page's window changes (mdWebView2Window.h); B-037, what the AUDIO / MIDI panel says
	# when a MIDI port did not open (mdMidiPortRefusal.h).
	add_executable(mdWindowsPolicyTest mdWindowsPolicyTest.cpp mdWebView2Window.h mdMidiPortRefusal.h)
	add_test(NAME mdWindowsPolicyTest COMMAND mdWindowsPolicyTest)
	set_tests_properties(mdWindowsPolicyTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdWindowsPolicyTest PROPERTY FOLDER "Elektron/test")

	# The page bridge's transport (mdPageBridge.h, pure): long batches in pieces, the outbox split into numbered calls,
	# Linux's files written in order (FileOutbox) and its reload after a drop; the notice route
	# (juceUiLib/messageRoute.h): a sink per window; and a window's notices and their answers (mdNoticeBook.h).
	add_executable(mdPageBridgeTest mdPageBridgeTest.cpp)
	target_link_libraries(mdPageBridgeTest PRIVATE elektronJson)
	target_include_directories(mdPageBridgeTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_SOURCE_DIR}/../../..)	# ../../..: juceUiLib/messageRoute.h
	add_test(NAME mdPageBridgeTest COMMAND mdPageBridgeTest)
	set_tests_properties(mdPageBridgeTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdPageBridgeTest PROPERTY FOLDER "Elektron/test")

	# I-008: the editor's menu as data (mdEditorMenu.h): the page's editorMenu message and the numbers its entries run by
	add_executable(mdEditorMenuTest mdEditorMenuTest.cpp mdEditorMenu.h)
	target_link_libraries(mdEditorMenuTest PRIVATE elektronJson)
	target_include_directories(mdEditorMenuTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
	add_test(NAME mdEditorMenuTest COMMAND mdEditorMenuTest)
	set_tests_properties(mdEditorMenuTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdEditorMenuTest PROPERTY FOLDER "Elektron/test")

	# Files dropped on the window (mdDroppedFiles.h): what each is, the drop and drag messages and the drop commands
	# against both contracts, the book of the last drop's files
	add_executable(mdDroppedFilesTest mdDroppedFilesTest.cpp mdDroppedFiles.h)
	target_link_libraries(mdDroppedFilesTest PRIVATE elektronJson)
	target_include_directories(mdDroppedFilesTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
	target_compile_definitions(mdDroppedFilesTest PRIVATE
		MDDESK_SCHEMA="${CMAKE_CURRENT_SOURCE_DIR}/../../../../doc/modern-ux/md-data-contract.schema.json"
		MMDESK_SCHEMA="${CMAKE_CURRENT_SOURCE_DIR}/../../../../doc/modern-ux/mm-data-contract.schema.json")
	add_test(NAME mdDroppedFilesTest COMMAND mdDroppedFilesTest)
	set_tests_properties(mdDroppedFilesTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdDroppedFilesTest PROPERTY FOLDER "Elektron/test")

	# Files dropped on the window, macOS (mdWebFileDrop.mm): the web view's dragging methods route a drag of files from
	# outside the page to the window's view and every other drag to the web view's own (run on plain views, no window)
	if(APPLE)
		add_executable(mdWebFileDropTest mdWebFileDropTest.mm mdWebFileDrop.mm mdWebFileDrop.h)
		target_link_libraries(mdWebFileDropTest PRIVATE "-framework AppKit")
		add_test(NAME mdWebFileDropTest COMMAND mdWebFileDropTest)
		set_tests_properties(mdWebFileDropTest PROPERTIES LABELS "UnitTest")
		set_property(TARGET mdWebFileDropTest PROPERTY FOLDER "Elektron/test")
	endif()

	# 0.3.4: the editor menu's first line and the About box: the build's product names and version (mdAbout.h)
	add_executable(mdAboutTest mdAboutTest.cpp mdAbout.h)
	target_link_libraries(mdAboutTest PRIVATE mdmmVersion)
	target_compile_definitions(mdAboutTest PRIVATE
		"MDMM_PRODUCT_NAME_MD=\"${MDMM_PRODUCT_NAME_MD}\"" "MDMM_PRODUCT_NAME_MM=\"${MDMM_PRODUCT_NAME_MM}\""
		"MDMM_VENDOR=\"${MDMM_VENDOR}\"" "MDMM_WEBSITE=\"${MDMM_WEBSITE}\"")
	add_test(NAME mdAboutTest COMMAND mdAboutTest)
	set_tests_properties(mdAboutTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET mdAboutTest PROPERTY FOLDER "Elektron/test")

	# P6: the Machinedrum page's model (the pure view and the optimistic overlay), when node is here.

	find_program(GEARMULATOR_NODE node)
	if(GEARMULATOR_NODE)
		add_test(NAME mdDeskModelPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/mdStudio/mdDeskModelTest.js)
		set_tests_properties(mdDeskModelPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# the generators (DESIGN-generators.md): pure, pinned; the shared ones, then the MD's roles and mutation
		add_test(NAME deskGenPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskGenTest.js)
		set_tests_properties(deskGenPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		add_test(NAME mdDeskGenPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/mdStudio/mdDeskGenTest.js)
		set_tests_properties(mdDeskGenPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# the shared document store and optimistic layers (DESIGN-UNIFY.md phase 0)
		# the page bridge's transport (BridgeTransport in skins/shared/deskBridge.js): URLs and pieces
		add_test(NAME deskBridgePageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskBridgeTest.js)
		set_tests_properties(deskBridgePageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		add_test(NAME deskOverlayPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskOverlayTest.js)
		set_tests_properties(deskOverlayPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# the drag across the M and S keys (both editors): which keys a drag changes
		add_test(NAME deskTogglePaintPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskTogglePaintTest.js)
		set_tests_properties(deskTogglePaintPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# I-039: the marks on a song row's cell (both editors): tempo, mutes, transpose
		add_test(NAME deskSongMarksPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskSongMarksTest.js)
		set_tests_properties(deskSongMarksPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# I-022: a typed value (both editors): what a text becomes, what is refused, the field, the gesture and its wiring
		add_test(NAME deskValueEditPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskValueEditTest.js)
		set_tests_properties(deskValueEditPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# the keys' one gating rule (both editors): no page shortcut behind an open dialog or panel
		add_test(NAME deskKeysPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskKeysTest.js)
		set_tests_properties(deskKeysPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# both editors' key maps as data (DESIGN-keymap.md K0): ids, the MD / MM parity, doc/modern-ux/keymap.json and the guide's tables
		add_test(NAME deskKeymapPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskKeymapTest.js)
		set_tests_properties(deskKeymapPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# the keyboard view (K-view): every dispatched key drawn in its layer, legends per OS, page filter, search, piano
		add_test(NAME deskKeyViewPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskKeyViewTest.js)
		set_tests_properties(deskKeyViewPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# the question dialog's queue (both editors): nothing replaces it, a plug-in notice is always answered
		add_test(NAME deskModalPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskModalTest.js)
		set_tests_properties(deskModalPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# the SysEx import panel (both editors): the machine's slot grids, the counts, Shift-click ranges, the report per slot
		add_test(NAME deskSyxPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskSyxTest.js)
		set_tests_properties(deskSyxPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# files dropped on the window (both editors): what each kind becomes, in order, the ROM's question, the notes,
		# the frame
		add_test(NAME deskDropPageTest
			COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskDropTest.js)
		set_tests_properties(deskDropPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# I-008: the menu drawn in the page (placement, keys, the editor menu's message and picks) and its wiring
		add_test(NAME deskMenuPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskMenuTest.js)
		set_tests_properties(deskMenuPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		add_test(NAME deskTransportPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskTransportTest.js)
		set_tests_properties(deskTransportPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# the pages on an older WebKit (B-001, macOS 12): the stylesheets without color-mix() and :focus-visible
		add_test(NAME deskCompatPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskCompatTest.js)
		set_tests_properties(deskCompatPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# selected steps (both editors, DESIGN-step-selection.md): the selection as a value, the select gesture, the keys, the step menu
		add_test(NAME deskSelectPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskSelectTest.js)
		set_tests_properties(deskSelectPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# 0.5 slice 5: the Sound page's rows and the GEN / MUTATE bars, one source for both editors
		add_test(NAME deskSoundLayoutPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskSoundLayoutTest.js)
		set_tests_properties(deskSoundLayoutPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# the version both pages show is the one this build compiles in (MDMM_EDITOR_VERSION)
		add_test(NAME deskAboutPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskAboutTest.js ${MDMM_EDITOR_VERSION} "${MDMM_EDITOR_EDITION}")
		set_tests_properties(deskAboutPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# the preview's scenarios (doc/modern-ux/scenarios) against the data contract: no ROM, no browser
		add_test(NAME mdmmScenariosPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_SOURCE_DIR}/scripts/mdmm-scenario.mjs --check)
		set_tests_properties(mdmmScenariosPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# I-018: the CPU meter (what it shows for each state, the details' lines, the meter beside the version, its wiring)
		add_test(NAME deskCpuPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskCpuTest.js)
		set_tests_properties(deskCpuPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# I-021: the LCD's output meter and volume (the meter's ballistics, the volume's drag, wheel and reset, its wiring)
		add_test(NAME deskVolumePageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskVolumeTest.js)
		set_tests_properties(deskVolumePageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# 0.6 wave 4: COPY / PASTE / CLEAR what (the dialog, the remembered ticks, the go key's words, both pages load it)
		add_test(NAME deskWhatPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskWhatTest.js)
		add_test(NAME deskUndoPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskUndoTest.js)
		add_test(NAME deskBeatPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskBeatTest.js)
		add_test(NAME deskFilesPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskFilesTest.js)
		add_test(NAME deskShelfPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskShelfTest.js)
		add_test(NAME deskSoundsPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskSoundsTest.js)
		set_tests_properties(deskSoundsPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		add_test(NAME deskMutesPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskMutesTest.js)
		add_test(NAME deskScalesPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskScalesTest.js)
		add_test(NAME deskWordsPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskWordsTest.js)
		add_test(NAME deskBootPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskBootTest.js)
		set_tests_properties(deskWhatPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# the MD page's wiring on its own scripts: solo and the machine's mutes, renders held by a gesture, prepared mutes
		add_test(NAME mdDeskPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/mdStudio/mdDeskPageTest.js)
		set_tests_properties(mdDeskPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# where each journey runs (deskJourney.js TIERS: page, machine, host) and the selector's ~tiers (doc/release/DEV-CYCLE.md)
		add_test(NAME deskJourneyTiersPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/shared/deskJourneyTiersTest.js)
		set_tests_properties(deskJourneyTiersPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
		# the Monomachine page's documents and view (DESIGN-UNIFY.md phase 1): the derived view, echoes by command id
		add_test(NAME mmViewPageTest COMMAND ${GEARMULATOR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/skins/mmStudio/mmViewTest.js)
		set_tests_properties(mmViewPageTest PROPERTIES LABELS "UnitTest;Page" TIMEOUT 60)
	endif()

	# P4: the editor's setup (MDSK chunk) round-trips with the plug-in state.
	add_executable(mdDeskSetupStateTest mdDeskSetupStateTest.cpp)
	target_link_libraries(mdDeskSetupStateTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules
		juce::juce_opengl)
	target_include_directories(mdDeskSetupStateTest PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdDeskSetupStateTest PRIVATE
		JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	add_test(NAME mdDeskSetupStateTest COMMAND mdDeskSetupStateTest)
	# MallocScribble: a use of freed memory (the teardown check) crashes instead of passing by luck.
	set_tests_properties(mdDeskSetupStateTest PROPERTIES LABELS "UnitTest" TIMEOUT 120 ENVIRONMENT "MallocScribble=1")
	set_property(TARGET mdDeskSetupStateTest PROPERTY FOLDER "Elektron/test")

	# DESIGN-edit-flow.md: one small edit through the real processor, every hop counted (manual: needs a ROM).
	add_executable(mdEditFlowPluginTest mdEditFlowPluginTest.cpp)
	target_link_libraries(mdEditFlowPluginTest PRIVATE mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules juce::juce_opengl)
	target_include_directories(mdEditFlowPluginTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdEditFlowPluginTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	set_property(TARGET mdEditFlowPluginTest PROPERTY FOLDER "Elektron/test")

	# DESIGN-edit-flow.md: a built VST3 bundle in a real host, real-time audio blocks, the bundle's
	# edit-flow driver playing the page (manual: needs the ROM and gearmulator_MDMM_EDITFLOW_DRIVER).
	# macOS only: it finds the bundle and the ROM the Mac way (CoreFoundation).
	if(APPLE)
		juce_add_console_app(mdVst3EditFlowHost PRODUCT_NAME "mdVst3EditFlowHost")
		target_sources(mdVst3EditFlowHost PRIVATE mdVst3EditFlowHost.cpp)
		target_link_libraries(mdVst3EditFlowHost PRIVATE juce::juce_audio_processors juce::juce_events)
		target_compile_definitions(mdVst3EditFlowHost PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_PLUGINHOST_VST3=1
			JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JUCE_STANDALONE_APPLICATION=1)
		set_property(TARGET mdVst3EditFlowHost PROPERTY FOLDER "Elektron/test")
	endif()

	# P5: the app modulators in the processor, no editor (manual: needs the ROM).
	add_executable(mdSessionFirmwareTest mdSessionFirmwareTest.cpp)
	target_link_libraries(mdSessionFirmwareTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules
		juce::juce_opengl)
	target_include_directories(mdSessionFirmwareTest PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdSessionFirmwareTest PRIVATE
		JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1
		MDDESK_SCHEMA="${CMAKE_CURRENT_SOURCE_DIR}/../../../../doc/modern-ux/md-data-contract.schema.json")
	set_property(TARGET mdSessionFirmwareTest PROPERTY FOLDER "Elektron/test")
	# P6: in ctest; it skips (77) without GEARMULATOR_MD_FIRMWARE_BIN in the environment.
	add_test(NAME mdSessionFirmwareTest COMMAND mdSessionFirmwareTest)
	set_tests_properties(mdSessionFirmwareTest PROPERTIES LABELS "Integration;FirmwareTest" SKIP_RETURN_CODE 77 TIMEOUT 300)

	# A kit nobody edited is never called edited and a pattern pick asks nothing about it, per machine. In ctest on factory
	# memory (it skips, 77, without the ROM); by hand on a saved state: mdKitCleanFirmwareTest mm <file>.
	add_executable(mdKitCleanFirmwareTest mdKitCleanFirmwareTest.cpp)
	target_link_libraries(mdKitCleanFirmwareTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules
		juce::juce_opengl)
	target_include_directories(mdKitCleanFirmwareTest PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdKitCleanFirmwareTest PRIVATE
		JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	set_property(TARGET mdKitCleanFirmwareTest PROPERTY FOLDER "Elektron/test")
	foreach(m md mm)
		add_test(NAME mdKitCleanFirmwareTest_${m} COMMAND mdKitCleanFirmwareTest ${m})
		set_tests_properties(mdKitCleanFirmwareTest_${m} PROPERTIES LABELS "Integration;FirmwareTest" SKIP_RETURN_CODE 77 TIMEOUT 600)
	endforeach()

	# B-003: the first start without the UW factory cache shows one start-up, not two, and keeps the cache.
	# In ctest; it skips (77) without GEARMULATOR_MD_FIRMWARE_BIN in the environment.
	add_executable(mdFirstStartFirmwareTest mdFirstStartFirmwareTest.cpp)
	target_link_libraries(mdFirstStartFirmwareTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules
		juce::juce_opengl)
	target_include_directories(mdFirstStartFirmwareTest PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdFirstStartFirmwareTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	set_property(TARGET mdFirstStartFirmwareTest PROPERTY FOLDER "Elektron/test")
	add_test(NAME mdFirstStartFirmwareTest COMMAND mdFirstStartFirmwareTest)
	set_tests_properties(mdFirstStartFirmwareTest PROPERTIES LABELS "Integration;FirmwareTest" SKIP_RETURN_CODE 77 TIMEOUT 900)

	# The +Drive on the firmware, through the plug-in: created, formatted, in the project and in a file, removed.
	# In ctest; it skips (77) without GEARMULATOR_MD_FIRMWARE_BIN in the environment.
	add_executable(mdPlusDriveSessionFirmwareTest mdPlusDriveSessionFirmwareTest.cpp)
	target_link_libraries(mdPlusDriveSessionFirmwareTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules
		juce::juce_opengl)
	target_include_directories(mdPlusDriveSessionFirmwareTest PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdPlusDriveSessionFirmwareTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	set_property(TARGET mdPlusDriveSessionFirmwareTest PROPERTY FOLDER "Elektron/test")
	add_test(NAME mdPlusDriveSessionFirmwareTest COMMAND mdPlusDriveSessionFirmwareTest)
	set_tests_properties(mdPlusDriveSessionFirmwareTest PROPERTIES LABELS "Integration;FirmwareTest" SKIP_RETURN_CODE 77 TIMEOUT 1200)

	# I-024: the machine memory on the firmware: a kit saved in one session is there in the next, a project wins, START
	# FROM FACTORY MEMORY, a damaged file. In ctest; each skips (77) without its ROM in the environment.
	add_executable(mdMachineMemoryFirmwareTest mdMachineMemoryFirmwareTest.cpp)
	target_link_libraries(mdMachineMemoryFirmwareTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules
		juce::juce_opengl)
	target_include_directories(mdMachineMemoryFirmwareTest PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdMachineMemoryFirmwareTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	set_property(TARGET mdMachineMemoryFirmwareTest PROPERTY FOLDER "Elektron/test")
	foreach(m md mm)
		add_test(NAME mdMachineMemoryFirmwareTest_${m} COMMAND mdMachineMemoryFirmwareTest ${m})
		set_tests_properties(mdMachineMemoryFirmwareTest_${m} PROPERTIES LABELS "Integration;FirmwareTest" SKIP_RETURN_CODE 77 TIMEOUT 1200)
	endforeach()

	# Wave 6: Reset machine > Factory reset's source, a second machine from the ROM read on its own thread (mdFactorySource.h).
	# In ctest; it skips (77) without GEARMULATOR_MD_FIRMWARE_BIN in the environment.
	add_executable(mdFactorySourceFirmwareTest mdFactorySourceFirmwareTest.cpp mdFactorySource.cpp)
	target_link_libraries(mdFactorySourceFirmwareTest PRIVATE mdLib elektronData)
	target_include_directories(mdFactorySourceFirmwareTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	set_property(TARGET mdFactorySourceFirmwareTest PROPERTY FOLDER "Elektron/test")
	add_test(NAME mdFactorySourceFirmwareTest COMMAND mdFactorySourceFirmwareTest)
	# The same as a file, for the native engine's start content (scripts/mdmm-original-content.py). By hand, never in a package.
	add_executable(mdFactoryContentTool mdFactoryContentTool.cpp mdFactorySource.cpp)
	target_link_libraries(mdFactoryContentTool PRIVATE mdLib elektronData)
	target_include_directories(mdFactoryContentTool PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	set_property(TARGET mdFactoryContentTool PROPERTY FOLDER "Elektron/test")
	set_tests_properties(mdFactorySourceFirmwareTest PROPERTIES LABELS "Integration;FirmwareTest" SKIP_RETURN_CODE 77 TIMEOUT 900)

	# A machine without its ROM is not an error: the session says "missing", the page's card takes the ROM,
	# and the machine starts in place. The plain runs need no ROM; "install" needs the user's own (skips, 77, without).
	# The apps' menu bar and menus as we draw them (mdMenuLook.h)
	add_executable(mdMenuLookTest mdMenuLookTest.cpp mdMenuLook.h)
	target_link_libraries(mdMenuLookTest PRIVATE juce_plugin_modules juce::juce_opengl)
	target_include_directories(mdMenuLookTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdMenuLookTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	set_property(TARGET mdMenuLookTest PROPERTY FOLDER "Elektron/test")
	add_test(NAME mdMenuLookTest COMMAND mdMenuLookTest ${CMAKE_CURRENT_SOURCE_DIR}/skins/mdStudio/fonts)
	set_tests_properties(mdMenuLookTest PROPERTIES LABELS "UnitTest" TIMEOUT 60)

	# Export as WAV by our own engine (mdWavRender.h)
	add_executable(mdWavRenderTest mdWavRenderTest.cpp mdWavRender.cpp mdWavRender.h)
	target_link_libraries(mdWavRenderTest PRIVATE mdNative elektronData)
	set_property(TARGET mdWavRenderTest PROPERTY FOLDER "Elektron/test")
	add_test(NAME mdWavRenderTest COMMAND mdWavRenderTest)
	set_tests_properties(mdWavRenderTest PROPERTIES LABELS "UnitTest" TIMEOUT 240)

	add_executable(mdSessionNoRomTest mdSessionNoRomTest.cpp)
	target_link_libraries(mdSessionNoRomTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules
		juce::juce_opengl)
	target_include_directories(mdSessionNoRomTest PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdSessionNoRomTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	set_property(TARGET mdSessionNoRomTest PROPERTY FOLDER "Elektron/test")
	foreach(m md mm)
		add_test(NAME mdSessionNoRomTest_${m} COMMAND mdSessionNoRomTest ${m})
		set_tests_properties(mdSessionNoRomTest_${m} PROPERTIES LABELS "Integration" TIMEOUT 120)
		add_test(NAME mdSessionNoRomSilentTest_${m} COMMAND mdSessionNoRomTest ${m} silent)
		set_tests_properties(mdSessionNoRomSilentTest_${m} PROPERTIES LABELS "Integration" TIMEOUT 120)
		add_test(NAME mdSessionNoRomManageFirmwareTest_${m} COMMAND mdSessionNoRomTest ${m} manage)
		set_tests_properties(mdSessionNoRomManageFirmwareTest_${m} PROPERTIES LABELS "Integration;FirmwareTest" SKIP_RETURN_CODE 77 TIMEOUT 400)
		add_test(NAME mdSessionNoRomChoiceFirmwareTest_${m} COMMAND mdSessionNoRomTest ${m} choice)
		set_tests_properties(mdSessionNoRomChoiceFirmwareTest_${m} PROPERTIES LABELS "Integration;FirmwareTest" SKIP_RETURN_CODE 77 TIMEOUT 400)
		add_test(NAME mdSessionNoRomInstallFirmwareTest_${m} COMMAND mdSessionNoRomTest ${m} install)
		set_tests_properties(mdSessionNoRomInstallFirmwareTest_${m} PROPERTIES LABELS "Integration;FirmwareTest" SKIP_RETURN_CODE 77 TIMEOUT 300)
	endforeach()

	# Ableton Link through both whole editors on our own engine, in one session on this computer (no ROM; skipped where
	# they do not find each other)
	add_executable(mdLinkEngineTest mdLinkEngineTest.cpp)
	target_link_libraries(mdLinkEngineTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules
		juce::juce_opengl)
	target_include_directories(mdLinkEngineTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdLinkEngineTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	add_test(NAME mdLinkEngineTest COMMAND mdLinkEngineTest)
	set_tests_properties(mdLinkEngineTest PROPERTIES LABELS "Integration" SKIP_RETURN_CODE 77 TIMEOUT 180 RUN_SERIAL TRUE
		RESOURCE_LOCK AbletonLink)
	add_test(NAME mdLinkEngineFirmwareTest COMMAND mdLinkEngineTest firmware)
	set_tests_properties(mdLinkEngineFirmwareTest PROPERTIES LABELS "Integration;FirmwareTest" SKIP_RETURN_CODE 77 TIMEOUT 600 RUN_SERIAL TRUE
		RESOURCE_LOCK AbletonLink)
	set_property(TARGET mdLinkEngineTest PROPERTY FOLDER "Elektron/test")

	# T7-T16 of our own engine through the whole Monomachine app: a note on track 12, saved, opened again (no ROM)
	add_executable(mmMoreTracksSessionTest mmMoreTracksSessionTest.cpp)
	target_link_libraries(mmMoreTracksSessionTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules
		juce::juce_opengl)
	target_include_directories(mmMoreTracksSessionTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mmMoreTracksSessionTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	add_test(NAME mmMoreTracksSessionTest COMMAND mmMoreTracksSessionTest)
	set_tests_properties(mmMoreTracksSessionTest PROPERTIES LABELS "Integration" TIMEOUT 180)
	set_property(TARGET mmMoreTracksSessionTest PROPERTY FOLDER "Elektron/test")

	# Ableton Link and the ROM's Monomachine: PLAY at any time after LINK on (its new GLOBAL is stored seconds before the machine
	# runs on it). Skips (77) without GEARMULATOR_MM_FIRMWARE_BIN, and with another Link app on the network.
	add_executable(mdLinkFirmwareTest mdLinkFirmwareTest.cpp)
	target_link_libraries(mdLinkFirmwareTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules
		juce::juce_opengl)
	target_include_directories(mdLinkFirmwareTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdLinkFirmwareTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	add_test(NAME mdLinkFirmwareTest COMMAND mdLinkFirmwareTest)
	set_tests_properties(mdLinkFirmwareTest PROPERTIES LABELS "Integration;FirmwareTest" SKIP_RETURN_CODE 77 TIMEOUT 1200 RUN_SERIAL TRUE
		RESOURCE_LOCK AbletonLink)
	set_property(TARGET mdLinkFirmwareTest PROPERTY FOLDER "Elektron/test")

	# What a DAW can map (Ableton Configure, a Rack macro, Push): the host parameter list and a page edit as
	# begin / value / end on the message thread. No ROM.
	add_executable(mdAutomationHostGestureTest mdAutomationHostGestureTest.cpp)
	target_link_libraries(mdAutomationHostGestureTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules
		juce::juce_opengl)
	target_include_directories(mdAutomationHostGestureTest PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdAutomationHostGestureTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	set_property(TARGET mdAutomationHostGestureTest PROPERTY FOLDER "Elektron/test")
	foreach(m md mm)
		add_test(NAME mdAutomationHostGestureTest_${m} COMMAND mdAutomationHostGestureTest ${m})
		set_tests_properties(mdAutomationHostGestureTest_${m} PROPERTIES LABELS "Integration" TIMEOUT 120)
	endforeach()

	# 0.8 (MIDI Learn L2): a learned CC on the firmware (DESIGN-learn-0.8.md "Tests" 4): the learned parameter and the machine
	# follow it, the firmware's own target of that (channel, CC) does not move, learning consumes its CCs. In ctest; each skips
	# (77) without its ROM in the environment.
	add_executable(mdLearnFirmwareTest mdLearnFirmwareTest.cpp)
	target_link_libraries(mdLearnFirmwareTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules
		juce::juce_opengl)
	target_include_directories(mdLearnFirmwareTest PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdLearnFirmwareTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	set_property(TARGET mdLearnFirmwareTest PROPERTY FOLDER "Elektron/test")
	foreach(m md mm)
		add_test(NAME mdLearnFirmwareTest_${m} COMMAND mdLearnFirmwareTest ${m})
		set_tests_properties(mdLearnFirmwareTest_${m} PROPERTIES LABELS "Integration;FirmwareTest" SKIP_RETURN_CODE 77 TIMEOUT 600)
	endforeach()

	# B-037: the machine's own MIDI out at the host (mdMachineMidiOut.h): the route as values, then the processor with
	# each machine's firmware (it skips, 77, without GEARMULATOR_MD_FIRMWARE_BIN / GEARMULATOR_MM_FIRMWARE_BIN)
	add_executable(mdMachineMidiOutTest mdMachineMidiOutTest.cpp mdMachineMidiOut.h)
	target_link_libraries(mdMachineMidiOutTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib juce_plugin_modules
		juce::juce_opengl)
	target_include_directories(mdMachineMidiOutTest PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/../../..)
	target_compile_definitions(mdMachineMidiOutTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	set_property(TARGET mdMachineMidiOutTest PROPERTY FOLDER "Elektron/test")
	add_test(NAME mdMachineMidiOutTest COMMAND mdMachineMidiOutTest)
	set_tests_properties(mdMachineMidiOutTest PROPERTIES LABELS "UnitTest" TIMEOUT 60)
	foreach(m md mm)
		add_test(NAME mdMachineMidiOutFirmwareTest_${m} COMMAND mdMachineMidiOutTest ${m})
		set_tests_properties(mdMachineMidiOutFirmwareTest_${m} PROPERTIES
			LABELS "Integration;FirmwareTest" SKIP_RETURN_CODE 77 TIMEOUT 400)
		# WP2 (PLAN-0.8, B-121, B-154): the host's transport and clock through the processor with a scripted play
		# head, the host's Program Change, the machine's MIDI out fed back into its in
		add_test(NAME mdTransportFirmwareTest_${m} COMMAND mdMachineMidiOutTest ${m} transport)
		set_tests_properties(mdTransportFirmwareTest_${m} PROPERTIES
			LABELS "Integration;FirmwareTest" SKIP_RETURN_CODE 77 TIMEOUT 1500)
	endforeach()

	# 1.0: the whole editor on HW MIDI, in real time, with our own machine at the other end of the cable (no ROM). By
	# hand also through the computer's MIDI, on virtual ports of its own: mdHwMidiCableTest <md|mm> virtual
	add_executable(mdHwMidiCableTest mdHwMidiCableTest.cpp)
	target_link_libraries(mdHwMidiCableTest PRIVATE
		mdJucePlugin jucePluginEditorLib mdLib mdNative juce_plugin_modules
		juce::juce_opengl)
	target_include_directories(mdHwMidiCableTest PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/../../.. ${CMAKE_CURRENT_SOURCE_DIR}/../..)
	target_compile_definitions(mdHwMidiCableTest PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	set_property(TARGET mdHwMidiCableTest PROPERTY FOLDER "Elektron/test")
	foreach(m md mm)
		add_test(NAME mdHwMidiCableTest-${m} COMMAND mdHwMidiCableTest ${m})
		set_tests_properties(mdHwMidiCableTest-${m} PROPERTIES LABELS "UnitTest;Midi" TIMEOUT 120)
	endforeach()

	# The built bundles carry the identity in scripts/mdmm-product.env (the AU codes, the VST3 class IDs that follow
	# from them, the bundle identifiers) and not the codes up to 0.5.x, the original Gearmulator MD / MM's (B-048).
	# Read-only: it looks at the products folder, installs nothing (no auval: that needs the AU registered).
	find_package(Python3 COMPONENTS Interpreter QUIET)
	if(Python3_Interpreter_FOUND AND TARGET mdJucePlugin_VST3 AND TARGET mmJucePlugin_VST3)
		set(_mdmmIdentityArgs "${GEARMULATOR_JUCE_PRODUCTS_ROOT}/$<CONFIG>")
		if(APPLE AND TARGET mdJucePlugin_AU AND TARGET mmJucePlugin_AU)
			list(APPEND _mdmmIdentityArgs --require-au)
		endif()
		add_test(NAME mdmmIdentityTest COMMAND ${Python3_EXECUTABLE}
			${CMAKE_CURRENT_SOURCE_DIR}/../../../../scripts/check_mdmm_plugin_ids.py ${_mdmmIdentityArgs})
		set_tests_properties(mdmmIdentityTest PROPERTIES LABELS "UnitTest" TIMEOUT 60)
	endif()
endfunction()

cmake_language(DEFER CALL mdmm_plugin_targets)
