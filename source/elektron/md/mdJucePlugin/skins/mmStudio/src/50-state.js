
/* ===== State ===== */
const $=q=>document.querySelector(q),$$=q=>[...document.querySelectorAll(q)];
function clamp(v,a=0,b=127){return Math.max(a,Math.min(b,v))}
const newArp=()=>({MODE:0,PLAY:1,SPD:6,RNGE:1,OJMP:0,amp:1,flt:1,lfo:1,len:8,rhy:Array(16).fill(true),ofs:Array(16).fill(0)});
/* the engine menu's PLATE key goes round these; only mk1 is another model (no user waveforms, no DPRO-DDRW or DENS) */
const PLATES={mk1:"MKI",mk2:"MKII",mk2d:"MKII DARK"};
const newAssign=()=>({mirr:true,hpf:true,lpf:true,tabs:{"JOY RL":[{pg:3,d:1,add:88},{pg:2,d:5,add:64}],"JOY U":[{pg:5,d:7,add:94},{pg:3,d:3,add:64}],"JOY D":[{pg:3,d:0,add:40},{pg:2,d:5,add:64}],VEL:[{pg:2,d:5,add:84},{pg:3,d:7,add:64}],KEY:[{pg:3,d:0,add:64},{pg:3,d:1,add:64}]}});
const LEV_DEF=100;/* the level a new track has (newTrack, the cleared kit) */
/* B-175, B-176: the firmware's own start values per machine (mmNewKitDefaultsFirmwareTest, 0x5B with init): raw bytes, an enumeration's index; unused slots 0 */
const SYNDEF={"GND-GND":[0,0,0,0,0,0,0,0],"GND-SIN":[0,0,0,0,0,0,0,64],"GND-NOIS":[0,0,0,0,0,0,0,64],"SID-6581":[0,0,1,0,0,0,64,64],"SWAVE-SAW":[0,0,0,0,0,0,0,64],"SWAVE-PULS":[0,0,0,0,64,0,0,64],"SWAVE-ENS":[63,63,63,0,64,0,127,64],"DPRO-WAVE":[0,0,0,1,0,0,0,64],"DPRO-BBOX":[64,0,0,0,0,0,0,0],"DPRO-DDRW":[0,64,0,0,0,0,0,64],"DPRO-DENS":[63,63,63,0,0,0,0,64],"FM+STAT":[60,64,80,30,80,64,98,64],"FM+PAR":[60,64,80,64,102,80,98,64],"FM+DYN":[64,64,64,64,74,80,30,64],"VO-6":[64,64,1,0,0,64,64,64],"REC-PLAY":[0,0,32,64,127,0,0,64],"FX-THRU":[0,0,0,0,0,0,0,64],"FX-REVERB":[64,2,127,32,0,127,0,64],"FX-CHORUS":[64,64,64,127,0,0,127,64],"FX-DYNAMIX":[64,64,64,127,0,0,0,64],"FX-RINGMOD":[0,0,0,0,0,0,0,64],"FX-PHASER":[64,64,64,127,45,0,0,64],"FX-FLANGER":[64,64,64,127,45,0,0,64]};
function synDefaults(m){return[...(SYNDEF[m]||[0,0,0,0,0,0,0,0])]}
function newTrack(m,name){return{m,name,v:{SYN:synDefaults(m),AMP:[...DEFV.AMP],FLT:[...DEFV.FLT],EFX:[...DEFV.EFX],LF1:[...DEFV.LFO],LF2:[...DEFV.LFO],LF3:[...DEFV.LFO]},
 lev:100,out:{AB:true,CD:false,EF:false},inp:"NEIBOR",mute:false,solo:false,steps:Array(64).fill(null),slide:new Set(),swing:new Set([1,3,5,7,9,11,13,15].flatMap(x=>[x,x+16,x+32,x+48])),
 arp:newArp(),tr:{TRACK:64,SCALE:0,KEY:0},trigpos:null,port:0,leg:{amp:1,flt:1,lfo:1},assign:newAssign()}}
function newMidi(ch){return{m:"MIDI",name:"MIDI "+ch,ch,v:{MID:[...DEFV.MID]},cc:[74,71,1,10],mute:false,solo:false,steps:Array(64).fill(null),slide:new Set(),swing:new Set([1,3,5,7,9,11,13,15].flatMap(x=>[x,x+16,x+32,x+48])),arp:newArp(),tr:{TRACK:64,SCALE:0,KEY:0}}}
const note=(n,bits=[1,1,1])=>({n:Array.isArray(n)?n:[n],a:bits[0],f:bits[1],l:bits[2]});

const S={ws:"seq",sel:0,side:"int",len:16,mult:"1X",swingAmt:50,playing:false,step:-1,bpm:120,pat:0,kit:0,kitState:"clean",queued:null,trigSel:"ALL",
 lane:"FLT.1",lanePage:"FLT",locks:new Map(),patTrn:64,routing:"3xSTEREO+AB=MIX",glob:{slot:0,base:0,span:6,auto:8,multiTrig:6,multiMap:7,clockIn:false,transportIn:false},plate:"mk2",engine:"emu",pend:0,patSent:"live",rec:false,
 mode:"normal",songs:{names:Array(24).fill(""),rows:Array(24).fill(0),slot:0,current:0},multi:{mode:0,splitKey:60,splitTrack:3,timing:4},menv:{ATK:0,DEC:127,SUS:127,REL:127,PORT:0},kbOct:3,kbFollow:true,jx:{hold:false,rand:false,edit:false,speed:5,reg:{x0:-1,y0:-1,x1:1,y1:1}},
 mmap:[{hi:47,pat:0,ofs:0,len:0,trn:64,tim:4},{hi:59,pat:1,ofs:0,len:16,trn:64,tim:4},{hi:71,pat:0,ofs:0,len:0,trn:69,tim:4},{hi:127,pat:2,ofs:8,len:8,trn:64,tim:1}],mmapSel:1,
 gmutes:null,rollLo:36,ghost:true,asTab:"JOY RL",joy:{x:0,y:0},
 /* whether the machine takes input (machine.input); null while no host has said (the standalone
    mockup, which has no host), so engReady() falls back to the engine label (S.eng) */
 input:null};
/* The page starts empty, as MMView.startEmpty leaves it (130-main.js): six sine tracks, no notes, no locks, every
   pattern on kit 1. The machine's documents fill it (MMView.show); the browser mockup's example is its own
   (doc/modern-ux/mm-mockup/demo/126-example.js), never the plug-in's. */
S.tracks=Array.from({length:6},()=>newTrack("GND-SIN",machName("GND-SIN")));
/* Our own engine plays sixteen synth tracks (the view's tracks say it: setSynthTracks); a real machine and its OS six.
   Track numbers, on the whole page: 0-5 T1-T6, 6-11 M1-M6, 12-21 T7-T16. S.tracks is kept by track number, so with
   sixteen it has no entries 6-11 (map, forEach, some and filter pass over them). */
/* A track's sound B (our own engine): a machine with pages and a level of its own, numbered 24 + the track's place, in
   S.second. It has the track's steps; its pages MIX and TEX go with both sounds. */
const secondT=t=>24+placeT(t),isSecondT=t=>t>=24,ownerT=t=>t<24?t:t<30?t-24:t-18;
function newSecond(){const x=newTrack("GND-SIN",machName("GND-SIN"));x.v.MIX=[...SECDEF.MIX];x.v.TEX=[...SECDEF.TEX];return x}
/* the sound the Sound page shows: the track's own, or its sound B (S.sndB) */
const sndT=()=>S.sndB&&S.ws==="sound"&&more()&&!isMidiT(S.sel)?secondT(S.sel):S.sel;
S.second=[];S.sndB=false;S.sndAB=false;/* both sounds selected: the dice rolls both */
function setSynthTracks(n){const now=S.tracks.length>6?16:6;if(n===now)return false;
 if(n===6)S.tracks.length=6;else for(let t=12;t<22;t++)S.tracks[t]=newTrack("GND-SIN",machName("GND-SIN"));
 for(const k of[...S.locks.keys()])if(+k.split("|")[0]>=12)S.locks.delete(k);S.stepSel=null;S.marks?.clear();
 S.second=[];if(n!==6)for(const t of synthT())S.second[secondT(t)]=newSecond();
 if(S.sel>=12&&n===6)S.sel=0;return true}
S.midi=[1,2,3,4,5,6].map(k=>newMidi([10,3,4,5,6,7][k-1]));
S.patKit=Array(128).fill(0);

/* ===== Model helpers ===== */
const isMidiT=t=>t>=6&&t<12;
const trk=t=>isMidiT(t)?S.midi[t-6]:t>=24?S.second[t]:S.tracks[t];
const placeT=t=>t<6?t:t-6;	/* a synth track's place, 0-15 */
const tLabel=t=>t>=24?tLabel(ownerT(t))+" B":isMidiT(t)?"M"+(t-5):"T"+(placeT(t)+1);
const more=()=>S.tracks.length>6;	/* are there T7-T16? */
const synthT=()=>more()?[0,1,2,3,4,5,12,13,14,15,16,17,18,19,20,21]:[0,1,2,3,4,5],midiT=()=>[6,7,8,9,10,11];
const allT=()=>[...Array(more()?22:12).keys()],allTr=()=>allT().map(trk);	/* by track number */
const beforeT=t=>t===12?5:t-1;	/* the synth track before t (NEIBOR, PRCH) */
/* the track a switch between the synth and the MIDI side selects: M1-M6 under T1-T6, T7-T12, T13-T16 */
const sideT=(t,midi)=>midi===isMidiT(t)?t:midi?6+placeT(t)%6:t-6;
function side(){return(S.ws==="seq"||S.ws==="sound")&&S.side==="midi"?midiT():synthT()}
function pagesOf(t){return isMidiT(t)?["MID"]:PAGES}
function pnames(t,pg){if(pg==="SYN")return MACH[trk(t).m].p;return FIXED[pg]}
function pname(t,pid){const[pg,i]=pid.split(".");return pnames(t,pg)[+i]||null}
function pidLabel(t,pid){const[pg]=pid.split(".");return pg+" "+pname(t,pid)}
function destNames(t,pidx){const pg=LPAGES[pidx];if(pg==="PTCH")return PTCHD;if(pg==="MID")return FIXED.MID;const a=[...pnames(t,pg)].map(n=>n||"—");while(a.length<8)a.push("—");return a}
function meta(t,pg,i){const tr=trk(t),name=pnames(t,pg)[i];
 if(pg.startsWith("LF")){if(i===0)return{name,en:LPAGES};if(i===1)return{name,en:destNames(t,tr.v[pg][0])};if(i===2)return{name,en:LTRIG};if(i===3)return{name,en:LWAVE};if(i===4)return{name,en:LMULT};return{name,max:127}}
 if(SECPG[pg])return{name,def:SECDEF[pg][i],...({"MIX.1":{en:BLENDS},"MIX.3":{en:MOVES},"MIX.7":{en:VOICES},"TEX.1":{en:NOISES},"TEX.3":{en:SLOWS}}[pg+"."+i]||{max:127})};
 if(pg==="SYN"){const tab=TAB[tr.m+"."+name];if(tab)return{name,max:127,tab};const en=EN[tr.m+"."+name]||EN[name];if(en)return{name,en}}
 return{name,max:127,signed:SIGNED.has(name)}}
/* LEN (P7): a click steps a page and goes round (16 32 48 64 16 ...), shift-click back; a scroll one step, 2-64.
   It used to stop at 64: a click on the factory patterns' LEN 64 did nothing. */
function lenStep(len,d,fine){if(fine)return clamp(len+d,2,64);const p=Math.ceil(len/16)+d;return(((p-1)%4+4)%4+1)*16}
const maxOf=m=>m.en?m.en.length-1:m.max;
function fmt(m,v){if(v==null)return"—";if(m.tab){const e=tabAt(m.tab,v);return e.n?e.t+" "+e.n:e.t}if(m.en)return m.en[clamp(v,0,m.en.length-1)];if(m.signed){const d=v-64;return(d>0?"+":"")+d}return String(v)}
function getP(t,pid){const[pg,i]=pid.split(".");return trk(t).v[pg]?.[+i]}
function lkKey(t,pid){return t+"|"+pid}
/* the lock rows a track shares: the machine's 62 for its twelve tracks, 62 more for T7-T12 and for T13-T16 */
const lockPool=t=>t<12?0:t<18?1:2,LOCKPOOL=["over all twelve tracks","over T7 to T12","over T13 to T16"];
function locksUsed(t){const p=lockPool(t);let n=0;for(const k of S.locks.keys())if(lockPool(+k.split("|")[0])===p)n++;return n}
function setLock(t,pid,s,v,quiet){const k=lkKey(t,pid);if(!S.locks.has(k)){if(locksUsed(t)>=62){if(!quiet)toast("All 62 locked parameters are in use. Clear one before you lock a new parameter.");return false}S.locks.set(k,new Map())}S.locks.get(k).set(s,v);return true}
function stepLocked(t,s){for(const[k,m] of S.locks)if(+k.split("|")[0]===t&&m.has(s))return true;return false}
function trackLockPids(t){return[...S.locks.keys()].filter(k=>+k.split("|")[0]===t).map(k=>k.split("|")[1])}
function clearStepLocks(t,s){for(const[k,m] of [...S.locks])if(+k.split("|")[0]===t){m.delete(s);if(!m.size)S.locks.delete(k)}}
/* the machine's mute of track t. S.soloByEngine: our own engine keeps the solo beside its mutes; else the page mutes for it */
function mutedFor(t){return S.soloByEngine?!!trk(t).mute:!audible(t)}
function audible(t){if(S.soloAway/* the solo is on the other machine (a page with both) */)return false;const all=allTr(),any=all.some(x=>x.solo);return any?trk(t).solo:!trk(t).mute}
function stepKind(st){if(!st)return null;if(st.off)return"off";if(st.a&&st.f&&st.l)return"full";if(!st.a&&!st.f&&!st.l)return"trigless";return"part"}
/* LED colour the way the hardware shows it for the current TRIG SELECT */
function lampOf(t,st){if(!st)return"";if(st.off)return"y";if(isMidiT(t))return"r";const k=S.trigSel;if(k==="ALL")return stepKind(st)==="full"?"r":"g";const b={AMP:"a",FLT:"f",LFO:"l"}[k];return st[b]?"r":"g"}
function lastNote(t,s){const tr=trk(t);for(let k=s-1;k>=-S.len;k--){const st=tr.steps[(k+S.len)%S.len];if(st?.n)return st.n[0]}return isMidiT(t)?60:48}
const patName=p=>"ABCDEFGH"[p>>4]+String((p&15)+1).padStart(2,"0");
const kitName=k=>"K"+String(k+1).padStart(2,"0")+" "+((k===S.kit?S.workName:S.kits[k].name)||"EMPTY");
