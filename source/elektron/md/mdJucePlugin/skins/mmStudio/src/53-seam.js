/* ===== The seam as data (P6; DESIGN-REVIEW-2026-10-02 finding 16) =====
   The one list of the calls a host implements (window.MMHost; 55-host.js says what each means) and of the members
   the view gives a host (window.MMView, 130-main.js). The page checks its host and its view against it when it
   starts; sync-mmstudio-skin.py reads the same JSON for its checks of mmAdapter.js and the mockup (the calls the
   mockup makes and the members the adapter uses are in the lists); mmViewTest.js checks the loaded page's MMHost
   and MMView against it, both ways. Add a call or a member here first. */
const MM_SEAM={
 "host":[
  "ownsClock","engineLabels","notes","start","commit","intent","library","undo","redo","history","playing","settled","kitMark","working","starters","hear","redraw","togglePlay",
  "selectPattern","kit","tempo","mutes","keyMode","record","chain","chainClear","seqMode","loadSong","saveSong","waiting",
  "sendNow","sounds","waves","keepSounds","selected","soundValues","playKey","keyUp","transport","noteOn","noteOff","joy","learning","learnTarget","learnBind","learnAdd","learnInvert","learnRemove","knobTurn","modulators",
  "engine","chooseRom","removeRom","useRom","romManage","syxChoose","syxExport","syxStart","syxStop","syxPlace","syxExportInfo","machineReset","revealRom",
  "recheck","firstRun","bootScreen","renderPst","menu","audioDoc","audioSend","audioMeter","mixMeters","globalSlot","memory","extras","follow","autoReceive",
  "waveList","waveChoose","waveLoad","waveRename","waveCopy","waveErase","waveUndo","waveSendNow"],
 "view":[
  "audible","mutedFor","more","soloed","engReady","asgT","tLabel","noteName","pname","machName","kitName","gated","busy","sel","mode",
  "playing","step","tempo","engineState","kitState","learnTarget","learning","ctlSetup","show","startEmpty",
  "setPatternSlot","setKitSlot","setReading","setTempo","setSolo","setInput","setPlaying","setStep","setPausedStep","setSongRow","setSongSteps","setEng","dlgOpen",
  "setEngineLabel","setEngineTip","setEngines","setAudioEntry","setExtras","setMemory","setFollow","setAutoReceive","selectTrack","clearLearnTarget","setMapping","setLearn","setModulation",
  "setCtlSetup","disable","setRecord","setRecLock","setLcd","setKeyDown","setMidiHeld","setPst","closeFirmwareDialog","bootRom",
  "bootInstalled","syxPreview","syxProgress","syxExported","syxExportInfo","render","renderTop","drawLib","toast","ask","redraw","movePH",
  "setPos","flashTracks","goWs","clickStep","autoRange","kitSave","redrawAudio","audioLevel","audioStats","openAudio","mixLevels","mixMetersAgain","mixMeterState","setWaves","setWaveFile","setSounds"]};
