/* ===== From the Machinedrum Editor (2026-10, MM-PORT-PLAN.md a-c): Alt as the global "all", the key map's
   track and transport keys, the home-row keyboard, and the small comforts. On the Monomachine every edit here
   is a change of the view's own state followed by its intent (edit(), the Machinedrum's ops: clearPattern,
   clearLocks, rotate, doublePattern, lock, pasteSteps, steps): one gesture is one undo step (a commit ends it). ===== */

/* ---- Alt, a global modifier: Alt + CLR (or Alt + Delete in Sequence) clears the whole pattern, Alt + the lock
   lane's clear key every lock of the selected track. While Alt is held the keys it changes say so. ---- */
S.alt=false;
function altLabels(){const c=$('[data-sec="clear"]');if(c){SecKeys.clearFace(c,S.alt);if(S.alt)c.title=`Clear the whole pattern ${patName(S.pat)}: every track's notes, slides and locks (one undo step)`}secLabels();
 const cl=$("#clearLane");if(cl){const t=S.alt?`Clear every lock of ${tLabel(S.sel)}`:`Clear ${pidLabel(S.sel,S.lane)} locks. Alt: every lock of ${tLabel(S.sel)}`;cl.title=t;cl.setAttribute("aria-label",t)}}
/* Alt seen up (any key or pointer event without it) also ends a rotate run: its keyup may never reach the page */
function showAlt(on){if(S.alt===on)return;S.alt=on;if(!on)rotEnd();document.body.classList.toggle("althold",on);altLabels();if(S.gen&&S.ws==="seq")genDraw();if(S.gen&&S.ws==="sound")renderMutStrip()}
addEventListener("keydown",e=>showAlt(e.altKey),true);addEventListener("keyup",e=>showAlt(e.altKey),true);addEventListener("blur",()=>showAlt(false));
document.addEventListener("pointermove",e=>showAlt(e.altKey),{passive:true,capture:true});
function clearPattern(){allTr().forEach(tr=>{tr.steps=tr.steps.map(()=>null);tr.slide=new Set()});S.locks.clear();edit("clearPattern",{});render();toast(`Cleared ${patName(S.pat)}: every track's notes, slides and locks.`)}
function clearTrackLocks(t){const n=trackLockPids(t).length;[...S.locks.keys()].forEach(k=>{if(+k.split("|")[0]===t)S.locks.delete(k)});if(!n){toast(tLabel(t)+" has no locks.");return}edit("clearLocks",{t});render();toast(`Cleared every lock of ${tLabel(t)} (${n} parameter${n>1?"s":""}).`)}

/* ---- the lock budget over the lock lane: the machine's 62 locked parameters in a pattern, pooled over all
   twelve tracks (manual 1-58), as the LCD's meter (dark from 52, blinking at 62) ---- */
function syncLockBudget(){const el=$("#lockbudget");if(!el)return;const n=locksUsed(S.sel);el.className="lockbudget"+(n>=62?" full":n>=52?" warn":"");el.innerHTML=`<b>${n}</b>/62`;
 el.title=`The Monomachine holds 62 locked parameters in a pattern, ${LOCKPOOL[lockPool(S.sel)]} (a track and a parameter with any lock counts once). ${n} in use, ${62-n} left.${n>=62?" Clear a lane before you lock a new parameter.":""}`}

/* ---- rotate: Alt + Left / Right (FUNCTION + arrows on the machine) moves the selected track's steps, slides
   and locks one step, wrapping at the length; swing stays on its steps (the groove, not the notes). The presses
   while Alt stays down are one undo step (rotHold holds the commit). ---- */
let rotHold=false;
/* the run ends: the render it held (busyNow) is made */
function rotEnd(){if(!rotHold)return;rotHold=false;showHeld()}
addEventListener("keyup",e=>{if(e.key==="Alt")rotEnd()},true);addEventListener("blur",rotEnd);
const seqKeys=()=>S.ws==="seq"&&!dialogOpen()&&$("#keyspop").hidden;
const rotStep=(s,by,len)=>((s+by)%len+len)%len;
function rotateTrack(by){const t=S.sel,tr=trk(t),len=S.len;if(len<2)return;
 const st=tr.steps.slice(0,len),sl=new Set();for(let s=0;s<len;s++){tr.steps[rotStep(s,by,len)]=st[s];if(tr.slide.has(s))sl.add(rotStep(s,by,len))}
 for(const s of tr.slide)if(s>=len)sl.add(s);tr.slide=sl;
 for(const[k,m] of S.locks){if(+k.split("|")[0]!==t)continue;const n=new Map();for(const[s,v] of m)n.set(s<len?rotStep(s,by,len):s,v);S.locks.set(k,n)}
 rotHold=true;edit("rotate",{t,by});rerenderSeq()}

/* ---- every-N fill: the step menu's Fill every 2nd / 4th from here (K7; it was ⌘-click in the roll, ⌘ selects now):
   every 2nd step from there to the end gets a note at that pitch (the row right-clicked, or the track's last);
   from a step with a note they go off, with their locks. A NOTE OFF is left alone. ---- */
function fillEvery(t,s,n,pitch){const tr=trk(t),end=S.len,on=!(tr.steps[s]&&!tr.steps[s].off);let ch=0;
 for(let k=s;k<end;k+=n){const st=tr.steps[k];if(st?.off)continue;if(on&&!st){tr.steps[k]=note(pitch);ch++}else if(!on&&st){tr.steps[k]=null;tr.slide.delete(k);clearStepLocks(t,k);ch++}}
 const nth=n===2?"2nd":"4th";if(!ch){toast(`${tLabel(t)} already has every ${nth} step ${on?"on":"off"} from step ${s+1}.`);return}
 edit("steps",{from:s,to:end,rows:[rangeRow(t,s,end)]});renderTop();rerenderSeq();toast(`${on?"Filled every":"Cleared every"} ${nth} step of ${tLabel(t)}, steps ${s+1}–${end}${on?" with "+noteName(pitch):""}.`)}

/* ---- the wheel over a lock-lane step with a trig moves its lock in the lane's parameter (from the kit value when
   it has none): 4 a notch (1 on a short list), ⇧ 1. A run of notches on one step is one undo step. The roll's own
   wheel stays the pitch scroll. ---- */
let wheelLock=false;
/* a value turned by the wheel or the arrows (shared/deskValueEdit.js): one step for a run on one control */
ValueRun.connect({begin:()=>commit(),end:()=>{commit();if(wheelLock){wheelLock=false;showHeld()}}});
const turned=el=>ValueRun.turn(typeof el==="string"?el:S.sel+":"+ValueRun.keyOf(el));
/* a run of notches on a lock holds the page's renders (busyNow) until it goes quiet */
const wheelHeld=()=>wheelLock&&ValueRun.on;
$("#main").addEventListener("wheel",e=>{const el=e.target.closest("#lane .lb");if(!el||S.ws!=="seq")return;const t=S.sel,s=+el.dataset.s,st=trk(t).steps[s],d=e.deltaY||(e.shiftKey?e.deltaX:0);
 if(!d||!st||st.off)return;e.preventDefault();const[pg,i]=S.lane.split("."),m=meta(t,pg,+i),mx=maxOf(m);
 turned("lock "+t+"|"+S.lane+"|"+s);wheelLock=true;
 const had=S.locks.get(lkKey(t,S.lane))?.get(s),cur=had??getP(t,S.lane)??0,v=m.tab?tabStep(m.tab,cur,d<0?1:-1):clamp(cur+(d<0?1:-1)*(e.shiftKey||mx<16?1:4),0,mx);if(had!=null&&v===had)return;
 if(!setLock(t,S.lane,s,v))return;edit("lock",{t,...pidArgs(S.lane),s,v});renderTop();renderLane();toast(`${pidLabel(t,S.lane)} ${fmt(m,v)} · ${tLabel(t)}, step ${s+1}`)},{passive:false});

/* ---- a ramp in the lock lane: ⇧-drag draws a straight line from the press to the pointer, shown as it moves; at
   the release every step with a trig under it is locked on the line, one gesture. ---- */
function lanePoint(e){const cells=$$("#lane .lb");if(!cells.length)return null;const el=cells.find(c=>e.clientX<c.getBoundingClientRect().right)||cells[cells.length-1],r=el.getBoundingClientRect(),{mx}=laneMeta();
 return{s:+el.dataset.s,v:clamp(Math.round((r.bottom-6-e.clientY)/(r.height-14)*mx),0,mx)}}
function rampPoints(){const d=laneDraw,tr=trk(S.sel);if(!d||!d.from)return[];const{mx}=laneMeta(),a=Math.min(d.from.s,d.to.s),b=Math.max(d.from.s,d.to.s),out=[];
 for(let s=a;s<=b;s++){const st=tr.steps[s];if(!st||st.off)continue;const v=d.to.s===d.from.s?d.to.v:d.from.v+(d.to.v-d.from.v)*(s-d.from.s)/(d.to.s-d.from.s);out.push([s,clamp(Math.round(v),0,mx)])}return out}
function rampAt(e){const p=lanePoint(e);if(!p)return;if(!laneDraw.from)laneDraw.from=p;laneDraw.to=p;renderLane();
 for(const[s,v] of rampPoints()){const el=document.querySelector(`#lane .lb[data-s="${s}"]`);if(!el)continue;el.querySelector("i")?.remove();el.insertAdjacentHTML("beforeend",barHTML(v));el.classList.add("ramp")}}
function rampSend(){let n=0;for(const[s,v] of rampPoints()){if(!setLock(S.sel,S.lane,s,v,n>0))break;edit("lock",{t:S.sel,...pidArgs(S.lane),s,v});n++}return n>0}

/* ---- double the pattern (LEN ×2 on LCD line 2): length × 2, the new half a copy of every track's steps, slides,
   swing and locks (64 steps is the longest) ---- */
function doublePattern(){const len=S.len;if(len*2>64){toast(`A pattern of ${len} steps cannot double: 64 steps is the longest.`);return}
 allTr().forEach(tr=>{for(let s=0;s<len;s++){tr.steps[s+len]=tr.steps[s]&&JSON.parse(JSON.stringify(tr.steps[s]));for(const set of[tr.slide,tr.swing])set.has(s)?set.add(s+len):set.delete(s+len)}});
 for(const m of S.locks.values()){for(let s=len;s<2*len;s++)m.delete(s);for(const[s,v] of[...m])if(s<len)m.set(s+len,v)}
 S.len=len*2;edit("doublePattern",{});render();toast(`Doubled ${patName(S.pat)}: ${len} to ${len*2} steps, the new half a copy.`)}

/* ---- paste to many: ⇧-click track headers to mark them, then ⌘V pastes what was copied into each one (from the
   page shown), one gesture: a copied page (COPY PAGE) as a page, copied steps (a selection) as only those steps, the
   rest of each page kept (the Machinedrum's paste). A plain click on a header, or Esc, unmarks them. (S.multi is
   MULTI TRIG here.) ---- */
S.marks=new Set();
function markToggle(t){S.marks.has(t)?S.marks.delete(t):S.marks.add(t);renderRail();const l=[...S.marks].sort((a,b)=>a-b).map(tLabel).join(" ");toast(S.marks.size?`⌘V pastes into ${l}`:"No tracks marked for paste")}
document.addEventListener("click",e=>{const th=e.target.closest("#rail .th[data-sel]");if(!th||e.target.closest("button,select,.pc,.fader")||S.ws!=="seq")return;
 if(e.shiftKey){e.preventDefault();e.stopImmediatePropagation();markToggle(+th.dataset.sel);return}if(S.marks.size)S.marks.clear()},true);
function pasteToMany(){const[a,b]=vis();if(!CLIP?.rows){toast("Copy a track page or some steps first.");return}const ts=[...S.marks].sort((x,y)=>x-y),ok=ts.filter(t=>isMidiT(t)===CLIP.rows[0].midi);
 const n=CLIP.whole?b-a:Math.min(CLIP.length,S.len-a);
 ok.forEach(t=>{if(CLIP.whole){pastePage(t,a,b);edit("pasteSteps",{t,from:a,to:b})}else edit("pasteSteps",{t,from:a})});if(ok.length)render()
 toast((ok.length?`Pasted steps ${a+1}–${a+n} into ${ok.map(tLabel).join(" ")} (one undo step).`:"")+(ok.length<ts.length?` ${ts.length-ok.length} marked track(s) skipped: steps paste between synth tracks or between MIDI tracks.`:""))}

/* ---- mutes from the keys: M the selected track, Alt+M every track (any audible: mute all; none: unmute all), 0
   unmutes and unsolos every track (also the rail's M/S OFF key). MIDI tracks only where the engine mutes them. ---- */
const muteOk=t=>!isMidiT(t)||!NA.midiMutes;
/* B-123: the solo (the soloed tracks' numbers) and, while one holds, the mutes the person set: what the plug-in keeps with the
   project (HOST.mutes(state) says it with every change; the plug-in says it back as MMView.setSolo) */
function soloFacts(){const ts=allTr(),solo=ts.flatMap((x,t)=>x.solo?[t]:[]);return{solo,mutes:solo.length?ts.flatMap((x,t)=>x.mute?[t]:[]):[]}}
function setSolo(tracks,mutes,byEngine){const ts=allTr(),any=tracks.length>0;S.soloByEngine=!!byEngine;ts.forEach((x,t)=>{x.solo=tracks.includes(t);if(any)x.mute=byEngine?!!(SHOWN.mutes?.[t]??mutes.includes(t)):mutes.includes(t)});render()}
function mutesChanged(say){tx();if(HOST.mutes)HOST.mutes(soloFacts());render();if(say&&!["seq","sound","mix","perform"].includes(S.ws))toast(say)}
function muteSel(){const t=S.sel;if(!muteOk(t)){toast(NA.midiMutes);return}const tr=trk(t);tr.mute=!tr.mute;mutesChanged(`${tr.mute?"Muted":"Unmuted"} ${tLabel(t)}`)}
function muteAllToggle(){const ts=allT().filter(muteOk),on=ts.some(t=>!trk(t).mute);ts.forEach(t=>trk(t).mute=on);mutesChanged();toast(on?"Every track muted (Alt+M again: unmute all)":"Every track unmuted")}
function unmuteAll(){const ts=allT(),away=S.soloAway;MutePads.others();/* the solo is one for both machines */if(!away&&!ts.some(t=>trk(t).solo||(trk(t).mute&&muteOk(t)))){toast("No track is muted or soloed.");return}ts.forEach(t=>{trk(t).solo=false;if(muteOk(t))trk(t).mute=false});mutesChanged();toast("Every track unmuted and unsoloed")}
document.addEventListener("click",e=>{if(e.target.closest("#allon"))unmuteAll()});

/* ---- tap tempo (manual p.36's TAP): the average of the last taps; live recording: RECORD + PLAY ---- */
const TAP=[];
function tapTempo(){if(tempoLocked()){TAP.length=0;return}const now=performance.now();if(TAP.length&&now-TAP[TAP.length-1]>2000)TAP.length=0;TAP.push(now);if(TAP.length>5)TAP.shift();
 if(TAP.length<2){toast("Tap tempo: keep tapping B");return}S.bpm=clamp(Math.round(60000/((TAP[TAP.length-1]-TAP[0])/(TAP.length-1))*10)/10,30,300);if(HOST.tempo)HOST.tempo(S.bpm);renderTop();if(S.playing)restartClock();toast("Tap tempo: "+S.bpm.toFixed(1)+" BPM")}
/* GRID RECORDING (the ▶ menu, a machine with TRIG keys): those keys write steps, the editor reads them back */
function gridRecord(){if(HOST.record)return HOST.record("grid");setRecord("grid")}
function liveRecord(){if(DeskClick.key())return;if(HOST.record)return HOST.record(true);S.rec=!S.rec;if(S.rec&&!S.playing)togglePlay();renderTop();if(S.rec)toast("LIVE RECORDING: the notes you play are recorded.")}

/* ---- the keyboard: two rows play the selected synth track chromatically, from any workspace, as a DAW's typing
   keyboard: A S D F G H J K L are the white keys C D E F G A B C D from C-3, W E · T Y U · O P the black keys above
   them (C♯ D♯ · F♯ G♯ A♯ · C♯ D♯; R and I sit where a piano has no black key) (Z / X: the octave, −4 to +6: the A key from MIDI 0 to 120, every note 0-127, I-040; ⇧B taps
   the tempo everywhere, B off Pattern, since T is F♯ here; MM-PORT-PLAN.md 2026-10-05), real MIDI notes on the track's own channel
   (GLOBAL › MIDI › CHANNELS: base + track), at KB.vel (C / V: 20 40 60 80 100 127; the machine hears it through
   ASSIGN › VEL). Each key is its own note on and off, so legato and the machine's note priority work as on a
   keyboard; while LIVE RECORDING the machine records them. MIDI tracks are not played (their notes go to the
   MIDI OUT only). Key repeat is ignored. ---- */
/* a key (its letter) to semitones above the A key's note */
const KEYS_PIANO={A:0,W:1,S:2,E:3,D:4,F:5,T:6,G:7,Y:8,H:9,U:10,J:11,K:12,O:13,L:14,P:15},KEYS_WHITE="ASDFGHJKL",KEYS_BLACK="WETYUOP",KEYS_OCT=[-4,6],KEYS_VELS=[20,40,60,80,100,127],KEYS_BASE=48;
const KB={oct:0,vel:100,held:new Map(),told:new Set()};
function keyVel(v,d){const up=KEYS_VELS.find(x=>x>v),down=[...KEYS_VELS].reverse().find(x=>x<v);return d>0?up??KEYS_VELS[KEYS_VELS.length-1]:down??KEYS_VELS[0]}
/* the keys that play and act on tracks: no dialog or panel open, no text field focused (the one rule of both editors, deskKeys.js) */
function kbOn(){return Keys.free()}
function kbTell(k,t){if(KB.told.has(k))return;KB.told.add(k);toast(t)}
function homeDown(e){if(e.repeat||KB.held.has(e.code))return;const t=S.sel,L=e.code.replace(/^Key/,""),d=gridOn()?Scales.letter(GRID.scale,L):null,k=KEYS_PIANO[L];if(k==null)return;
 if(isMidiT(t)){kbTell("midi","The keys play the synth tracks: a MIDI track's notes go to the MIDI OUT only.");return}
 const ns=d!=null?gridNotes(KEYS_BASE+12*KB.oct,d):[clamp(KEYS_BASE+12*KB.oct+k)],n=ns[0];if(n==null)return;if(!kbAnyHeld())kbFollow(n);KB.held.set(e.code,{t,n,ns});paintKb();ns.forEach((x,i)=>{if(!i)DeskClick.hit();keyNote(t,x,KB.vel)})}
function homeUp(code){const h=KB.held.get(code);if(!h)return;KB.held.delete(code);paintKb();const on=new Set([...KB.held.values()].flatMap(x=>x.t===h.t?x.ns:[]));h.ns.forEach(n=>{if(!on.has(n))keyNote(h.t,n,0)})}
/* a host plays the machine (the note intent: pitch in semitones from KEYS_BASE, C3); the example only shows the track's lamp */
/* a click on a track's name plays it once, while the machine stands */
function hearTrack(t){if(S.playing||S.rec||!trk(t)||isMidiT(t)||!Keys.free())return;const n=Drums.is(t)?Drums.note(t):clamp(KEYS_BASE+12*KB.oct);keyNote(t,n,KB.vel);setTimeout(()=>keyNote(t,n,0),350)}
/* on the Kit page, once a value was moved or MUTATE ran: the track plays once, while the machine stands */
function hearChange(){if(S.ws==="sound"&&!DeskClick.counting()){clearTimeout(hearChange.t);const t=S.sel;hearChange.t=setTimeout(()=>hearTrack(t),40)}}
document.addEventListener("contextmenu",e=>{const h=e.target.closest?.("#rail .th[data-sel],.strip6[data-sel]");if(!h||!engReady())return;
 const t=+h.dataset.sel,tr=trk(t),midi=isMidiT(t),page=S.ws==="seq"||S.ws==="sound"&&!midi;if(t!==S.sel)select(t);if(S.ws==="seq")clearSel();
 trackMenu(e,tLabel(t)+(midi?"":" "+tr.m),{what:S.ws==="mix"?"":S.ws==="sound"?"Sound":"Steps",mute:!!tr.mute,solo:!!tr.solo,
  can:id=>({hear:!S.playing&&!S.rec&&!midi,mute:muteOk(t),solo:muteOk(t),machine:!midi,sounds:!midi,copy:page,paste:page,clear:page,random:page})[id]!==false,
  run:id=>({hear:()=>hearTrack(t),mute:()=>document.querySelector(`#rail [data-mute="${t}"],.strip6 [data-mute="${t}"]`)?.click(),solo:()=>document.querySelector(`#rail [data-solo="${t}"],.strip6 [data-solo="${t}"]`)?.click(),
   machine:()=>{if(S.ws!=="sound"){S.ws="sound";render()}openPicker()},sounds:()=>{if(S.ws!=="sound"){S.ws="sound";render()}Presets.there()?Presets.open():SoundPick.open()},random:()=>randomise(false)}[id]||(()=>secAction(id)))()})},true);
function keyNote(t,n,vel){if(vel)Drums.played(t,n);if(vel&&S.ws==="mix"&&!isMidiT(t)&&audible(t))DeskTrig.light([t]);if(HOST.noteOn){const p=n-KEYS_BASE;return vel?HOST.noteOn(t,p,vel):HOST.noteOff(t,p)}if(vel){flashTracks([t]);kbTell("eg","Example: in the app the keys play the machine.")}}
function kbVel(d){KB.vel=keyVel(KB.vel,d);toast(`Keyboard velocity ${KB.vel}`)}
function kbOct(d){KB.oct=clamp(KB.oct+d,KEYS_OCT[0],KEYS_OCT[1]);toast(`Keyboard octave ${KB.oct>0?"+":""}${KB.oct}: A plays ${noteName(KEYS_BASE+12*KB.oct)} (MIDI ${KEYS_BASE+12*KB.oct})`)}
document.addEventListener("keyup",e=>homeUp(e.code));addEventListener("blur",()=>[...KB.held.keys()].forEach(homeUp));
Keys.bind({id:"piano-run",scope:"any",keys:[...KEYS_WHITE,...KEYS_BLACK],group:"Playing",hidden:true,field:true,when:kbOn,run:homeDown,does:""});
Keys.bind({id:"octave-down",scope:"any",keys:["Z"],group:"Playing",hidden:true,field:true,when:kbOn,run:()=>kbOct(-1),does:""});
Keys.bind({id:"octave-up",scope:"any",keys:["X"],group:"Playing",hidden:true,field:true,when:kbOn,run:()=>kbOct(1),does:""});
Keys.bind({id:"velocity-down",scope:"any",keys:["C"],group:"Playing",hidden:true,field:true,when:kbOn,run:()=>kbVel(-1),does:""});
Keys.bind({id:"velocity-up",scope:"any",keys:["V"],group:"Playing",hidden:true,field:true,when:kbOn,run:()=>kbVel(1),does:""});
Keys.bind({id:"piano-white",short:"Play",scope:"any",notes:"C D E F G A B C D",keys:["A S D F G H J K L"],group:"Playing",does:"Play the selected synth track: white keys C D E F G A B C D (with the scale grid on Perform: the notes of its scale), real notes on its MIDI channel, from any workspace. While live recording the machine records them"});
Keys.bind({id:"piano-black",short:"Play",scope:"any",notes:"C♯ D♯ F♯ G♯ A♯ C♯ D♯",keys:["W E T Y U O P"],group:"Playing",does:"The black keys above them: C♯ D♯ F♯ G♯ A♯ C♯ D♯, so the two rows play every semitone"});
Keys.bind({id:"octave",short:"Oct − / Oct +",scope:"any",keys:["Z","X"],group:"Playing",does:()=>`Octave down / up, −4 to +6: every note 0-127 (now ${KB.oct>0?"+":""}${KB.oct}: A is ${noteName(KEYS_BASE+12*KB.oct)}, MIDI ${KEYS_BASE+12*KB.oct}). Perform: the Octave stepper moves the on-screen keyboard over the same notes`});
Keys.bind({id:"velocity",short:"Vel − / Vel +",scope:"any",keys:["C","V"],group:"Playing",does:()=>`Velocity down / up: 20 40 60 80 100 127 (now ${KB.vel})`});

/* ---- the selected track's keys, the all keys, the step gestures ---- */
Keys.bind({id:"mute-track",short:"Mute",scope:"any",keys:["M"],code:"KeyM",group:"Selected track",does:"Mute or unmute the selected track",when:kbOn,run:()=>muteSel()});
Keys.bind({id:"mute-all",short:"Mute all",scope:"any",keys:["M"],code:"KeyM",mod:"alt",group:"All",does:"Mute every track; when none is audible, unmute every track",when:kbOn,run:()=>muteAllToggle()});
/* I-036: with exactly one note selected (a click on it selects it), ↑ / ↓ change its pitch a semitone, ⇧ an octave: the
   note's chord notes together, one undo step a press (the key's release commits). Without a note selected they stay the track move below. */
function pitchSel(){const x=S.stepSel;if(!x||x.n!==1||S.ws!=="seq")return null;const t=trkOn(x.t),tr=trk(t);let hit=-1,cnt=0;
 for(let s=x.from;s<Math.min(x.to,S.len);s++){const st=tr.steps[s];if(st&&!st.off&&st.n?.length){cnt++;hit=s}}return cnt===1?{t,s:hit}:null}
function pitchSelMove(d){const h=pitchSel();if(!h)return;const st=trk(h.t).steps[h.s],ns=st.n.map(n=>n+d);
 if(ns.some(n=>n<0||n>127)){toast(`${tLabel(h.t)} step ${h.s+1}: ${noteName(d>0?127:0)} is as far as it goes.`);return}
 st.n=ns;editStep(h.t,h.s);autoRange(h.t);rerenderSeq();toast(`${tLabel(h.t)} step ${h.s+1}: ${ns.map(noteName).join(" ")}`)}
Keys.bind({id:"note-pitch",short:"Note ↑ / ↓",scope:"seq",keys:["ArrowUp","ArrowDown"],group:"Pattern",does:"One note selected (click it): its pitch a semitone up / down, one undo step a press. Anything else selected: the track move below",
 when:()=>selKeys()&&!!pitchSel(),run:e=>pitchSelMove(e.key==="ArrowUp"?1:-1)});
Keys.bind({id:"note-octave",short:"Note ⇧↑ / ⇧↓",scope:"seq",keys:["ArrowUp","ArrowDown"],mod:"shift",group:"Pattern",does:"One note selected: its pitch an octave up / down",
 when:()=>selKeys()&&!!pitchSel(),run:e=>pitchSelMove(e.key==="ArrowUp"?12:-12)});
Keys.bind({id:"track-prev-next",short:"Track − / Track +",scope:"any",keys:["ArrowUp","ArrowDown"],group:"Selected track",does:"Select the previous / next track of the side shown (a focused value keeps ↑ / ↓ for itself). Pattern with selected steps: move the selection a track",
 when:()=>kbOn()&&$("#kpop").hidden&&S.ws!=="song",run:e=>{if(selKeys()){selMove(e.key==="ArrowDown"?1:-1,0);return}const sd=side(),i=sd.indexOf(S.sel);select(sd[((i<0?0:i)+(e.key==="ArrowDown"?1:sd.length-1))%sd.length])}});
Keys.bind({id:"tap-tempo",short:"Tap",scope:"any",keys:["B"],group:"Transport",does:"Tap tempo (the average of the last taps; T plays F♯ here).",when:kbOn,run:()=>tapTempo()});
/* ⇧B taps on every workspace, Sequence included: the one tap chord of both editors (Radek, 2026-10-10) */
Keys.bind({id:"tap-tempo-shift",short:"Tap",scope:"any",keys:["B"],mod:"shift",group:"Transport",does:"Tap tempo: ⇧B taps on every workspace of both editors",when:kbOn,run:()=>tapTempo()});
Keys.bind({id:"rotate",short:"Rotate ← / Rotate →",scope:"seq",keys:["ArrowLeft","ArrowRight"],mod:"alt",group:"Selected track",does:"Pattern: rotate the selected track one step earlier / later: notes, slides and locks, wrapping at the length. Presses while ⌥ is down are one undo step. The one Alt that is not \"all\": FUNCTION + arrows on the machine",when:seqKeys,run:e=>rotateTrack(e.key==="ArrowRight"?1:-1)});
Keys.bind({id:"unmute-all",short:"Unmute all",scope:"any",keys:["0"],group:"All",does:"Unmute and unsolo every track",when:kbOn,run:()=>unmuteAll()});
Keys.bind({id:"unmark-paste",short:"Unmark",scope:"seq",keys:["Escape"],group:"Pattern",does:"Unmark the tracks marked for paste",when:()=>seqKeys()&&S.marks.size>0,run:()=>{S.marks.clear();renderRail()}});
Keys.bind({id:"lockstep-wheel",scope:"seq",area:"Lock lane",keys:["wheel on a lock step"],group:"Pattern",does:"Move its lock in the lane's parameter, 4 a notch (⇧: 1)"});
Keys.bind({id:"lane-slide",scope:"seq",area:"Lock lane",keys:["lock's dot"],group:"Pattern",does:"Drag sideways: a slide to the next lock of this parameter, drawn as a ramp (the machine glides every parameter locked on the step; one undo step). Click the ramp's line: slide off. Up and down is the lock's value as before"});
Keys.bind({id:"lane-slide-band",scope:"seq",area:"Lock lane",keys:["lock bar"],mod:"shift",group:"Pattern",does:"Drag sideways out of a lock bar: a slide, a line to the cursor; drop on this parameter's next lock to set it (one undo step). Anywhere else, Esc or left of the start cancels. From a step without a lock the same drag is the ramp of locks"});
Keys.bind({id:"lane-lock-menu",scope:"seq",area:"Lock lane",keys:["right-click a step"],group:"Pattern",does:"Clear this parameter's lock, including a ghost lock on a step without a note, or toggle Slide. Alt-click also erases a lock"});
Keys.bind({id:"lane-kit-value",scope:"seq",area:"Lock lane",keys:["KIT handle"],group:"Pattern",does:"Drag the labelled KIT handle in the left gutter, or focus it and use the arrow keys, to edit the sound. The line across the steps is a reference; a plain click or vertical drag on a step edits its lock"});
Keys.bind({id:"lane-slide-cancel",short:"Cancel",hidden:true,scope:"seq",keys:["Escape"],group:"Pattern",does:"While drawing a slide in the lock lane: cancel it",when:()=>laneDraw?.band==="on",run:()=>bandEsc()});
Keys.bind({id:"lane-ramp",scope:"seq",area:"Lock lane",keys:["lock lane"],mod:"shift",group:"Pattern",does:"Drag from a step without a lock: paint a ramp of lock values (one undo step). Shift from an existing lock draws a slide instead"});
Keys.bind({id:"track-mark-paste",scope:"seq",area:"Tracks",keys:["track header"],mod:"shift",group:"Pattern",does:"Click: mark the track for paste; ⌘V then pastes into every marked track (one undo step)"});
