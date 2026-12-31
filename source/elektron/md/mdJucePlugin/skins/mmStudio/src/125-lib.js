
/* ===== Kit library + Pattern chooser (from the MD Editor v50), adapted to the Monomachine =====
   MM: 128 kits (plus the UNDO KIT), 128 patterns in 8 banks A-H of 16, kit names 11 characters (SysEx 0x55).
   Every MM pattern recalls its kit (1-18); there is no CLASSIC mode. A kit or pattern DUMP is only taken on
   GLOBAL > FILE > SYSEX RECV, so every write that is a dump goes through the RECV / SEND flow.
   With a host the slot ops are its machine's intents (HOST.library: kitCopy, kitPaste, kitCopyTo, kitClear, kitRename,
   patCopy, patPaste, patCopyTo, patClear, DESIGN-UNIFY.md phase 7): its core asks before one loses something, and
   the slots come back as its documents (MMView.setKitSlot, setPatternSlot). On its own the example engine's library
   below plays them, with its own questions. */
var LIB={open:null,sel:0,renaming:null,drag:null,sig:""};
const clone=o=>structuredClone(o);	/* keeps S.tracks' gap (50-state.js) */
const nn=k=>String(k+1).padStart(2,"0");
const escH=s=>String(s).replace(/[&<>"]/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;"}[c]));
const KNAME=11;
/* Name characters: SysEx 0x55 takes 11 ASCII bytes (7-bit). Which of them the MM font draws is not checked, so the mockup keeps to a safe set. */
const KBAD=/[^A-Z0-9 \-.\/+&!?'#*():]/g;
/* kit content (1-18): machines + all DATA pages, LFOs, MIDI page, routing, trig and multi-trig settings, multi env, name */
function captureKit(){return clone({tracks:S.tracks.map(t=>({m:t.m,name:t.name,v:t.v,lev:t.lev,out:t.out,inp:t.inp,trigpos:t.trigpos,port:t.port,leg:t.leg,assign:t.assign})),second:S.second.map(t=>({m:t.m,name:t.name,v:t.v,lev:t.lev,out:t.out,inp:t.inp,trigpos:t.trigpos,port:t.port,leg:t.leg,assign:t.assign})),midi:S.midi.map(t=>({v:t.v,cc:t.cc,ch:t.ch,name:t.name})),multi:S.multi,menv:S.menv})}
/* the kit the empty start is made of; the browser mockup's example makes it its own (demo/126-example.js) */
let FACTORY=captureKit();
const FKM=[["SWAVE-PULS","FM+STAT","SID-6581","DPRO-WAVE","GND-NOIS","FX-CHORUS"],["VO-6","SWAVE-ENS","FM+DYN","DPRO-BBOX","SID-6581","FX-REVERB"]];
function setMach(d,i,m){const t=d.tracks[i];t.m=m;t.v.SYN=synDefaults(m);t.name=machName(m);t.inp=isFx(m)?(i?"NEIBOR":"INP AB"):t.inp}
function factoryKit(k){const d=clone(FACTORY);if(!k)return d;const set=FKM[k%2];d.tracks.forEach((t,i)=>{if((k+i)%3===0)setMach(d,i,set[i]);Object.values(t.v).forEach(a=>a.forEach((x,j)=>a[j]=clamp(x+(k*37+i*11+j*5)%21-10)))});return d}
function clearedKit(){const d=clone(FACTORY),now=captureKit();d.tracks.length=now.tracks.length;now.tracks.forEach((t,i)=>{if(!d.tracks[i])d.tracks[i]=t});d.tracks.forEach((t,i)=>{t.m="GND-SIN";t.name="Sine";t.v={SYN:synDefaults("GND-SIN"),AMP:[...DEFV.AMP],FLT:[...DEFV.FLT],EFX:[...DEFV.EFX],LF1:[...DEFV.LFO],LF2:[...DEFV.LFO],LF3:[...DEFV.LFO]};t.lev=100;t.out={AB:true,CD:false,EF:false};t.inp="NEIBOR";t.trigpos=null});return d}
S.kits=Array.from({length:128},()=>({name:"",empty:true,data:null}));S.workName="";
function kitData(k){const s=S.kits[k];return s.data?clone(s.data):s.empty?clearedKit():factoryKit(k)}
function pruneLocks(){for(const k of [...S.locks.keys()]){const[t,p]=k.split("|");if(!pname(+t,p))S.locks.delete(k)}if(!pname(S.sel,S.lane)){S.lane=isMidiT(S.sel)?"MID.1":"FLT.1";S.lanePage=S.lane.split(".")[0]}}
function applyKit(d){d=clone(d);S.tracks.forEach((t,i)=>{if(d.tracks[i])Object.assign(t,d.tracks[i])});S.second.forEach((t,i)=>Object.assign(t,d.second?.[i]||newSecond()));S.midi.forEach((t,i)=>Object.assign(t,d.midi[i]));S.multi=d.multi;S.menv=d.menv;pruneLocks()}
/* pattern content (1-53): notes, locks, kit link, MIDI notes, arp / transpose / swing / slide per track; plus scale setup */
const packSeq=t=>({steps:t.steps,slide:[...t.slide],swing:[...t.swing],arp:t.arp,tr:t.tr});
function capturePat(){return clone({len:S.len,mult:S.mult,swingAmt:S.swingAmt,patTrn:S.patTrn,tr:allTr().map(packSeq),locks:[...S.locks].map(([k,m])=>[k,[...m]])})}
function emptyPat(len){return{len,mult:"1X",swingAmt:50,patTrn:64,tr:allT().map(()=>({steps:Array(64).fill(null),slide:[],swing:[1,3,5,7,9,11,13,15].flatMap(x=>[x,x+16,x+32,x+48]),arp:newArp(),tr:{TRACK:64,SCALE:0,KEY:0}})),locks:[]}}
function applyPat(d){d=clone(d);S.len=d.len;S.mult=d.mult;S.swingAmt=d.swingAmt;S.patTrn=d.patTrn;allTr().forEach((t,i)=>{const x=d.tr[i];if(!x)return;t.steps=x.steps;t.slide=new Set(x.slide);t.swing=new Set(x.swing);t.arp=x.arp;t.tr=x.tr});S.locks=new Map(d.locks.map(([k,m])=>[k,new Map(m)]));pruneLocks()}
S.patInfo=Array.from({length:128},()=>({has:false,len:16}));S.patData={};
const curHas=()=>allTr().some(t=>t.steps.slice(0,S.len).some(Boolean));
const linked=k=>Array.from({length:128},(_,p)=>p).filter(p=>S.patKit[p]===k&&hasPat(p));
const kDisp=k=>k===S.kit?S.workName:S.kits[k].name;

/* what each action does, in plain words */
const KTIP={
 load:"Load this kit: it plays now. Changes you did not save are lost; UNDO KIT brings them back",
 save:"Save the kit in its own slot. UNDO KIT holds what was there before",
 saveas:"Save the kit in this slot and go on with it. The old slot keeps what it had",
 copy:"Copy the kit. For the kit that plays: as it sounds now, with changes you did not save",
 paste:"Put the copied kit in this slot. In the slot of the kit that plays, load it to hear it",
 clear:"Empty this kit: a plain sine on every track, all pages at their start",
 rename:"Give the kit a new name. For the kit that plays, SAVE keeps the name",
 reload:"Load the kit again as it was saved. Your changes are lost; UNDO KIT brings them back",
 undo:"Bring back the kit that the last load or save replaced. It plays again, not saved yet. Changes you did not save in the kit that plays are lost",
 drag:"Drag onto another slot to copy it"};
const PTIP={
 kit:"The kit this pattern uses. For the pattern that plays, the new kit loads at once; the editor asks first when you have changes that are not saved",
 go:"Play this pattern with its kit. While another one plays, it starts at the end of that pattern",
 now:"Play this pattern now, without waiting for the end (Shift+click). While playing there is a short gap",
 copy:"Copy the pattern: notes, locks, MIDI notes, arp, transpose, swing, slide and the kit it uses",
 paste:"Put the copied pattern in this slot",
 clear:"Remove all notes and locks. The kit stays"};

function kitSlot(k){const cur=k===S.kit,st=S.kits[k],empty=st.empty&&!cur,name=kDisp(k),lp=linked(k),ed=cur&&S.kitState==="edited";
 const links=lp.length?lp.slice(0,3).map(patName).join(" ")+(lp.length>3?" +"+(lp.length-3):""):empty?"":"no pattern";
 const tip=`K${nn(k)} ${name||(empty?"(empty)":"(no name)")}${cur?" · current kit, "+(ed?"edited: not saved on the machine":"saved"):""} · ${lp.length?"linked to "+lp.map(patName).join(" "):"no pattern links to it (the machine marks it with a star)"}. ${cur?"":"Click loads it ("+KTIP.load+"); Alt+click only selects it. "}${KTIP.drag}`;
 const nm=LIB.renaming===k?`<input class="lsin" id="lsin" maxlength="${KNAME}" value="${escH(name)}" aria-label="Kit name, up to ${KNAME} characters" spellcheck="false" autocomplete="off">`:empty&&!name?"EMPTY":escH(name||"(no name)")+(!lp.length&&!empty?"*":"");
 return`<button class="ls ks${empty?" empty":""}${cur?" cur":""}${ed?" edited":""}" data-ks="${k}" draggable="${LIB.renaming===k?"false":"true"}" aria-selected="${k===LIB.sel}" title="${escH(tip)}"><span class="lsh"><b>K${nn(k)}</b>${cur?`<em><i class="led${ed?" on":""}"></i>${ed?"ed":"ok"}</em>`:""}</span><span class="lsn">${nm}</span><span class="lsl">${links}</span></button>`}
function drawKitLib(){const k=LIB.sel,cur=S.kit,ed=S.kitState==="edited",empty=S.kits[k].empty&&k!==cur,dis=c=>c?" disabled":"";
 return`<div class="libhead"><span class="cap">Kit library</span><span class="lcdchip">K${nn(cur)} ${escH(S.workName||"EMPTY")} · ${ed?"edited":"saved"}</span><span class="note">128 slots. Every pattern recalls its kit. Writes go through SYSEX RECV.</span>${helpDot("Click loads · arrows move, Enter loads · Alt+click selects · click the name of the selected kit (or F2) to rename · Delete clears · drag a slot onto another to copy · Cmd+Z undoes · Esc closes")}<button class="libx" data-la="close" aria-label="Close" title="Close (Esc)">${rowIcon("close")}</button></div>
 <div class="libacts"><div class="grp"><span class="ilab">Current K${nn(cur)}</span><button data-la="save" title="${KTIP.save}">Save</button><button class="danger" data-la="reload"${dis(!ed)} title="${KTIP.reload}">Reload</button><button data-la="undokit"${NA.panelKeys?` disabled title="${NA.panelKeys}"`:` title="${KTIP.undo}"`}>UNDO KIT</button></div>
  <div class="grp"><span class="ilab">Slot K${nn(k)}</span><button data-la="load"${dis(k===cur&&!ed)} title="${k===cur?"Already the current kit. Enter reloads it when it is edited. ":""}${KTIP.load} (Enter)">Load</button><button data-la="saveas"${dis(k===cur)} title="${k===cur?"This is the current slot: use Save. ":""}${KTIP.saveas}">Save as K${nn(k)}</button>
  <button class="ikey" data-la="copy" aria-label="Copy" title="Copy: ${KTIP.copy} (Cmd+C)">${rowIcon("copy")}</button><button class="ikey" data-la="paste" aria-label="Paste"${dis(LCLIP?.type!=="kit")} title="Paste: ${LCLIP?.type==="kit"?"Paste K"+nn(LCLIP.from)+" "+escH(LCLIP.name)+". ":"Copy a kit first. "}${KTIP.paste} (Cmd+V)">${rowIcon("paste")}</button>
  <button class="ikey danger" data-la="clear" aria-label="Clear"${dis(empty)} title="Clear: ${KTIP.clear} (Delete)">${rowIcon("clear")}</button></div></div>
 <div class="libgrid kits" aria-label="128 kit slots">${Array.from({length:128},(_,i)=>kitSlot(i)).join("")}</div>
 <div class="libfoot"><span class="fw" title="The machine keeps one UNDO KIT as the first entry of its kit list: the kit lost to the last load or overwrite (1-20). UNDO KIT loads it. The editor's own undo works on top of it.">UNDO KIT: the kit lost last</span></div>`}
function patSlot(p){const cur=p===S.pat,q=p===S.queued&&!cur,has=hasPat(p);
 const tip=`${patName(p)} · ${has?patLen(p)+" steps · kit "+kitName(S.patKit[p]):"empty"}${cur?" · current":""}${q?" · queued: starts at the pattern end":""}. Click queues, Shift+click switches now. Drag onto another slot to copy.`;
 return`<button class="ls ps${has?"":" empty"}${cur?" cur":""}${q?" q":""}" data-ps="${p}" draggable="${has}" aria-selected="${p===LIB.sel}" title="${escH(tip)}"><b>${patName(p)}</b><span>${has?patLen(p)+" · K"+nn(S.patKit[p]):"EMPTY"}</span></button>`}
function drawPatLib(){const p=LIB.sel,cur=S.pat,dis=c=>c?" disabled":"";
 const rows=[..."ABCDEFGH"].map((b,i)=>`<button class="bank lbank${i===cur>>4?" on":""}" data-lb="${i}" title="Bank ${b} (key ${b})"><i class="led"></i>${b}</button>`+Array.from({length:16},(_,j)=>patSlot(i*16+j)).join("")).join("");
 return`<div class="libhead"><span class="cap">Patterns</span><span class="lcdchip">${patName(cur)} · ${S.len} steps · K${nn(S.patKit[cur])}${S.queued!=null&&S.queued!==cur?" → "+patName(S.queued):""}</span><span class="note">8 banks × 16. ${S.playing?"Playing: a new pattern starts at the pattern end.":"Stopped: a click switches at once."} Factory presets sit in A-D, E-H start empty.</span>${helpDot("Arrows move · A–H jump to a bank · Enter queues · Shift+click or Now switches now · Alt+click selects · Delete clears · drag a slot onto another to copy · Esc closes")}<button class="libx" data-la="close" aria-label="Close" title="Close (Esc)">${rowIcon("close")}</button></div>
 <div class="libacts"><div class="grp"><span class="ilab">Slot ${patName(p)}</span><button data-la="go"${dis(p===cur&&S.queued==null)} title="${PTIP.go} (Enter)">${S.playing?"Queue":"Go"}</button><button data-la="now"${dis(p===cur&&S.queued==null)} title="${PTIP.now}">Now</button>
  <button class="ikey" data-la="copy" aria-label="Copy" title="Copy: ${PTIP.copy} (Cmd+C)">${rowIcon("copy")}</button><button class="ikey" data-la="paste" aria-label="Paste"${dis(LCLIP?.type!=="pat")} title="Paste: ${LCLIP?.type==="pat"?"Paste "+patName(LCLIP.from)+". ":"Copy a pattern first. "}${PTIP.paste} (Cmd+V)">${rowIcon("paste")}</button><button class="ikey danger" data-la="clear" aria-label="Clear"${dis(!hasPat(p))} title="Clear: ${PTIP.clear} (Delete)">${rowIcon("clear")}</button>
  <span class="ilab" title="${PTIP.kit}">Kit</span><select id="patkit" aria-label="The kit ${patName(p)} plays" title="${PTIP.kit}">${Array.from({length:128},(_,k)=>`<option value="${k}"${S.patKit[p]===k?" selected":""}>${escH(kitName(k))}</option>`).join("")}</select></div></div>
 <div class="libgrid pats" aria-label="128 patterns">${rows}</div>
 <div class="libfoot"><span class="fw" title="${PTIP.go}">Queued = blinking</span></div>`}
let LCLIP=null;
function libSig(){return[LIB.open,LIB.sel,LIB.renaming,S.pat,S.queued,S.kit,S.kitState,S.workName,S.playing,S.len,LCLIP?.type,LCLIP?.from,hasPat(S.pat),S.patKit.join(),S.kits.map(k=>k.name+(k.empty?0:1)).join("|"),S.patInfo.map(x=>+x.has+"."+x.len).join()].join("~")}
function drawLib(focus){Shelf.draw();if(!LIB.open||LIB.drag)return;const sig=libSig(),pop=$("#libpop"),had=focus||pop.contains(document.activeElement);
 if(sig===LIB.sig&&pop.firstChild){if(focus&&!pop.contains(document.activeElement))libFocus();return}
 /* a slot that arrives while a name is typed redraws the list: the text and the caret stay */
 const was=LIB.renaming!=null&&LIB.renaming===LIB.typed?$("#lsin"):null,typed=was&&[was.value,was.selectionStart,was.selectionEnd];
 LIB.sig=sig;LIB.typed=LIB.renaming;
 pop.innerHTML=LIB.open==="kit"?drawKitLib():drawPatLib();enhanceSelects(pop);pop.dataset.kind=LIB.open;pop.setAttribute("aria-label",LIB.open==="kit"?"Kit library":"Pattern chooser");
 const inp=$("#lsin");if(inp){inp.focus({preventScroll:true});if(typed){inp.value=typed[0];inp.setSelectionRange(typed[1],typed[2])}else inp.select();return}if(had)libFocus()}
function libFocus(){const pop=$("#libpop"),el=pop.querySelector(".ls[aria-selected=true]");if(!el)return;el.focus({preventScroll:true});
 if(pop.scrollHeight>pop.clientHeight){const a=el.getBoundingClientRect(),b=pop.getBoundingClientRect();if(a.top<b.top)pop.scrollTop-=b.top-a.top+8;else if(a.bottom>b.bottom)pop.scrollTop+=a.bottom-b.bottom+8}}
function placeLib(){const pop=$("#libpop"),r=$(".lcdpanel").getBoundingClientRect(),top=Math.max(16,r.bottom+8);pop.style.top=(top+scrollY)+"px";pop.style.maxHeight=Math.max(240,innerHeight-top-12)+"px";pop.style.left=Math.max(16,(document.documentElement.clientWidth-pop.offsetWidth)/2+scrollX)+"px"}
function openLib(kind){if(!engReady()){toast("The engine is not ready yet.");return}closePicker();closeK();if(LIB.open)closeLib(false);LIB.open=kind;LIB.sel=kind==="kit"?S.kit:(S.queued??S.pat);LIB.renaming=null;$("#libpop").hidden=false;drawLib();placeLib();libFocus();$(kind==="kit"?"#kitf":"#pat").setAttribute("aria-expanded","true")}
function closeLib(back){if(!LIB.open)return;const k=LIB.open;LIB.open=null;LIB.sig="";LIB.renaming=null;LIB.drag=null;$("#libpop").hidden=true;const t=$(k==="kit"?"#kitf":"#pat");t.setAttribute("aria-expanded","false");Shelf.mark();if(back)t.focus()}
function toggleLib(kind){LIB.open===kind?closeLib(false):openLib(kind)}
addEventListener("resize",()=>{if(LIB.open)placeLib()});
function relinkCur(k){S.patKit[S.pat]=k}

/* ----- kit actions (all editor state, so all undoable) ----- */
function kitLoad(k){if(HOST.kit)return HOST.kit("load",k);if(k===S.kit){if(S.kitState==="edited")kitReload();else toast(kitName(k)+" is already the current kit.");return}
 const go=()=>{S.kit=k;applyKit(kitData(k));S.workName=S.kits[k].name;relinkCur(k);setKitState("clean");demoRebase(true);tx();render();drawLib(true);toast("Loaded "+kitName(k)+". "+patName(S.pat)+" now uses it.")};
 if(S.kitState==="edited"){ask(`Load <b>${kitName(k)}</b>? Your edits to <b>${kitName(S.kit)}</b> are not saved on the machine. Without saving, they go to its UNDO KIT.`,[["Save and load","cream",()=>{saveKit();go()}],["Load without saving","danger",go],["Cancel","",()=>drawLib(true)]]);return}go()}
/* ‹ › on the KIT field (I-041): the previous / next of the 128 kits, loaded as a click in the kit chooser loads it (over unsaved edits the machine asks first) */
function kitStep(d){if(!engReady())return;kitLoad((S.kit+d+128)%128)}
function kitSave(){saveKit();drawLib(true)}
function kitSaveAs(k){if(HOST.kit&&k!==S.kit&&S.engine==="own"&&!READING.kit.has(k)){const go=()=>{if(!Beat.saveAs(k))HOST.kit("saveAs",k)};
  if(S.kits[k].empty)go();else ask(`Write over <b>${escH(kitName(k))}</b>? What it holds is replaced.`,[["Write over","danger",go],["Cancel","",()=>{}]]);return}
 if(HOST.kit)return HOST.kit("saveAs",k);if(k===S.kit){kitSave();return}
 const go=()=>{const from=S.kit;S.kits[k]={name:S.workName,empty:false,data:captureKit()};S.kit=k;relinkCur(k);setKitState("clean");demoRebase(true);tx();render();drawLib(true);toast("Saved as "+kitName(k)+". It is now the current kit; K"+nn(from)+" keeps its saved version.")};
 if(!S.kits[k].empty){ask(`Overwrite <b>${kitName(k)}</b> with the current kit <b>${kitName(S.kit)}</b>? The machine keeps the overwritten kit in its UNDO KIT.`,[["Overwrite","danger",go],["Cancel","",()=>drawLib(true)]]);return}go()}
function kitSrc(k){return k===S.kit?{from:k,name:S.workName,empty:false,data:captureKit()}:{from:k,name:S.kits[k].name,empty:S.kits[k].empty,data:S.kits[k].data?clone(S.kits[k].data):null}}
/* the page's copy is what Paste offers: with a machine it says "Copied" itself, and a copy it refused leaves the one before */
function libCopied(op,args,src){const had=LCLIP;LCLIP=src;if(!HOST.library)return false;HOST.library(op,args,ok=>{if(!ok&&LCLIP===src){LCLIP=had;drawLib()}});drawLib(true);return true}
function kitCopy(k){if(libCopied("kitCopy",{k},{type:"kit",...kitSrc(k)}))return;drawLib(true);toast("Copied "+kitName(k)+(k===S.kit&&S.kitState==="edited"?" with its unsaved edits.":"."))}
function kitPut(k,src,verb){if(src.from===k){toast("That is the same slot.");return}
 if(READING.kit.has(k)){toast(READ_NOTE);return}
 if(HOST.library){HOST.library(verb==="Paste"?"kitPaste":"kitCopyTo",verb==="Paste"?{k}:{from:src.from,to:k});return}
 const go=()=>{S.kits[k]={name:src.name,empty:src.empty,data:src.data?clone(src.data):src.empty?null:kitData(src.from)};if(k===S.kit){applyKit(kitData(k));S.workName=S.kits[k].name;setKitState("clean")}exampleDump();demoRebase(true);render();drawLib(true);toast(verb+" K"+nn(src.from)+" into "+kitName(k)+" (kit dump through SYSEX RECV).")};
 const busy=!S.kits[k].empty||k===S.kit;if(busy){ask(`${verb} <b>K${nn(src.from)} ${escH(src.name||"EMPTY")}</b> over <b>${kitName(k)}</b>?${k===S.kit?" It is the current kit"+(S.kitState==="edited"?": its unsaved edits are lost.":", so it is loaded too."):""}`,[["Overwrite","danger",go],["Cancel","",()=>drawLib(true)]]);return}go()}
function kitPaste(k){if(LCLIP?.type!=="kit"){toast("Copy a kit first.");return}kitPut(k,LCLIP,"Paste")}
function kitClear(k){if(S.kits[k].empty&&k!==S.kit){toast(kitName(k)+" is already empty.");return}
 if(READING.kit.has(k)){toast(READ_NOTE);return}
 if(HOST.library){HOST.library("kitClear",{k});return}
 ask(`Clear <b>${kitName(k)}</b>?${k===S.kit?" It is the current kit: all tracks go back to GND-SIN"+(S.kitState==="edited"?" and the unsaved edits are lost.":"."):""}${linked(k).length?" "+linked(k).length+" pattern(s) link to it.":""}`,[["Clear kit","danger",()=>{S.kits[k]={name:"",empty:true,data:null};if(k===S.kit){applyKit(clearedKit());S.workName="";setKitState("clean")}exampleDump();demoRebase(true);render();drawLib(true);toast("Cleared K"+nn(k)+".")}],["Cancel","",()=>drawLib(true)]])}
function kitUndo(){if(HOST.kit)return HOST.kit("undo",S.kit);toast("The UNDO KIT is the machine's: this example has none.")}
function kitReload(){if(HOST.kit)return HOST.kit("reload",S.kit);if(S.kitState!=="edited"){toast(kitName(S.kit)+" matches its saved slot. Nothing to reload.");return}
 ask(`Reload <b>${kitName(S.kit)}</b> from the machine? Your edits go to its UNDO KIT.`,[["Reload (discard edits)","danger",()=>{applyKit(kitData(S.kit));S.workName=S.kits[S.kit].name;setKitState("clean");demoRebase(true);tx();render();drawLib(true);toast("Reloaded "+kitName(S.kit)+" from the machine.")}],["Cancel","",()=>drawLib(true)]])}
function startRename(k){if(LIB.open!=="kit")return;LIB.sel=k;LIB.renaming=k;drawLib(true)}
function finishRename(ok){const k=LIB.renaming;if(k==null)return;const v=$("#lsin")?.value||"";LIB.renaming=null;if(ok)kitRename(k,v);drawLib(true)}
function kitRename(k,name){const v=name.toUpperCase().replace(KBAD,"").slice(0,KNAME).trimEnd();if(v===kDisp(k))return;
 if(k===S.kit){S.workName=v;setKitState("edited");edit("kitName",{name:v});toast("The kit has a new name. SAVE keeps it.")}
  else if(READING.kit.has(k)){toast(READ_NOTE)}
  else if(HOST.library)HOST.library("kitRename",{k,name:v});
  else{const s=S.kits[k];if(s.empty&&!s.data)s.data=clearedKit();s.empty=false;s.name=v;exampleDump();demoRebase(true);toast("Renamed K"+nn(k)+" (kit dump through SYSEX RECV).")}renderTop()}
/* ----- pattern actions ----- */
function patSrc(p){return{from:p,has:hasPat(p),kit:S.patKit[p],data:p===S.pat?capturePat():clone(S.patData[p]||emptyPat(S.patInfo[p].len))}}
function patCopy(p){if(libCopied("patCopy",{p},{type:"pat",...patSrc(p)}))return;drawLib(true);toast("Copied "+patName(p)+": notes, locks, arp, transpose, swing, slide and its kit link.")}
function patPut(p,src,verb){if(src.from===p){toast("That is the same slot.");return}
 if(READING.pattern.has(p)){toast(READ_NOTE);return}
 if(HOST.library){HOST.library(verb==="Paste"?"patPaste":"patCopyTo",verb==="Paste"?{p}:{from:src.from,to:p});return}
 const go=()=>{const d=clone(src.data);S.patData[p]=d;S.patInfo[p]={has:src.has,len:d.len};S.patKit[p]=src.kit;if(p===S.pat)applyPat(d);exampleDump();demoRebase(true);render();drawLib(true);toast(verb+" "+patName(src.from)+" into "+patName(p)+" (pattern dump through SYSEX RECV).")};
 if(hasPat(p)){ask(`${verb} <b>${patName(src.from)}</b> over <b>${patName(p)}</b>? Its notes and locks are replaced.`,[["Overwrite","danger",go],["Cancel","",()=>drawLib(true)]]);return}go()}
function patPaste(p){if(LCLIP?.type!=="pat"){toast("Copy a pattern first.");return}patPut(p,LCLIP,"Paste")}
function patClear(p){if(!hasPat(p)){toast(patName(p)+" is already empty.");return}
 if(READING.pattern.has(p)){toast(READ_NOTE);return}
 if(HOST.library){HOST.library("patClear",{p});return}
 ask(`Clear <b>${patName(p)}</b>? Its notes and locks are removed. It keeps its kit link, as on the machine.`,[["Clear pattern","danger",()=>{const e=emptyPat(patLen(p));S.patData[p]=e;S.patInfo[p]={has:false,len:e.len};if(p===S.pat)applyPat(e);exampleDump();demoRebase(true);render();drawLib(true);toast("Cleared "+patName(p)+".")}],["Cancel","",()=>drawLib(true)]])}
/* MM-095: the kit a pattern plays (its link); over the pattern that plays the machine loads it at once (measured) */
function patKitSet(p,k){if(S.patKit[p]===k)return;if(HOST.library){HOST.library("patternKit",{p,v:k});return}S.patKit[p]=k;drawLib(true);toast(`${patName(p)} plays ${kitName(k)}.`)}
document.addEventListener("change",e=>{if(e.target.id==="patkit"&&LIB.open==="pat")patKitSet(LIB.sel,+e.target.value)});
function patGo(p,now){LIB.sel=p;goPattern(p,now);drawLib(true)}
function libAct(a){const k=LIB.sel,kit=LIB.open==="kit";
 ({close:()=>closeLib(true),load:()=>kitLoad(k),save:kitSave,saveas:()=>kitSaveAs(k),reload:kitReload,undokit:kitUndo,rename:()=>startRename(k),
   copy:()=>kit?kitCopy(k):patCopy(k),paste:()=>kit?kitPaste(k):patPaste(k),clear:()=>kit?kitClear(k):patClear(k),go:()=>patGo(k,false),now:()=>patGo(k,true)})[a]?.()}

Files.connect({say:t=>toast(t)});
/* ----- New beat and Duplicate (shared/deskBeat.js): the machine's commands, so only with a host ----- */
/* a kit that can be taken: no machine on any track (an unused slot, or every track silent or the plain sine of a cleared one), and no pattern with trigs plays it */
const kitFree=k=>{const d=S.kits[k];return k!==S.kit&&(d.empty||!!d.data&&d.data.tracks.every(t=>!t||t.m==="GND-SIN"||t.m==="GND-GND"))&&!S.patKit.some((q,p)=>q===k&&(hasPat(p)||Beat.elsewhere(p)))};
/* what an Undo takes back (shared/deskWords.js); a command has the desk's track number and a value's place on its page */
if(HOST.history)UndoWords.connect({drawn:()=>UndoWords.tips($("#undo"),$("#redo")),d:{mm:true,track:t=>tLabel(t).replace(/^T/,""),name:(t,pid)=>{const m=trk(t)?.m,g=[...PAGES,...Object.keys(SECPG)][pid>>3],n=SECPG[g]&&Presets.word(g,pid&7)?.toUpperCase()||(g&&m?g==="SYN"?MACH[m]?.p[pid&7]:FIXED[g][pid&7]:"");return ValueNames.of(true,m,n,pid)||n}},
 counts:()=>HOST.history(),recording:()=>!!S.rec});
if(HOST.playing){Beat.connect({kits:128,name:KNAME,loadOp:"loadKit",
 now:()=>({pat:HOST.playing(),queued:S.queued,playing:S.playing,song:!!S.plays.songMode,kit:S.kit,edited:S.kitState==="edited",links:true,undo:HOST.history().undo,redo:HOST.history().redo,take:HOST.history().take,waiting:HOST.waiting(),own:S.engine==="own"}),
 pattern:p=>({loaded:!READING.pattern.has(p),has:hasPat(p)}),kit:k=>({loaded:!READING.kit.has(k),free:kitFree(k),name:kDisp(k)}),
 settled:(kind,slot)=>HOST.settled(kind,slot),settle:()=>1000,mark:()=>HOST.kitMark(),working:()=>HOST.working(),bare:()=>S.tracks.filter((t,i)=>!isMidiT(i)).every(t=>t.m==="GND-SIN"||t.m==="GND-GND"),sets:()=>HOST.starters(),clock:()=>({playing:!!S.playing,rec:!!S.rec,step:S.step,ms:stepMs()}),
 line:[[0,36,2],[3,48,1],[6,36,2],[10,43,1],[12,39,3]].map(([n,note,l])=>[n,l*.9,()=>HOST.hear(note-48,true),()=>HOST.hear(note-48,false)]),say:t=>toast(t),changed:()=>{HOST.redraw();Shelf.draw()}});
 Keys.bind({id:"mute-pads",short:"Mute pads",scope:"any",keys:["M"],code:"KeyM",mod:"shift",group:"All",does:"Mute pads: every track under your fingers. Tap: mute, hold: solo",when:kbOn,run:()=>Shelf.press("mutes")});
 Keys.bind({id:"new-beat",short:"New beat",scope:"any",keys:["N"],code:"KeyN",group:"Anywhere",does:"New beat: the next free pattern, with a kit of its own",when:engReady,run:()=>Shelf.beat(false)});
 Keys.bind({id:"duplicate-pattern",short:"Duplicate pattern",scope:"any",keys:["N"],code:"KeyN",mod:"alt",group:"Anywhere",does:"Duplicate: the pattern and its kit into the next free pattern, which plays on from the pattern's end",when:engReady,run:()=>Shelf.beat(true)})}

/* ----- the shelf under the top bar (shared/deskShelf.js): the same slots and the same commands, 16 patterns and 16 kits at a time ----- */
Shelf.connect({kits:128,nameLength:KNAME,ready:engReady,now:()=>({pat:HOST.playing?.()??S.pat,queued:S.queued,playing:S.playing,song:!!S.plays.songMode,kit:S.kit,edited:S.kitState==="edited"}),
 pattern(p){const cur=p===S.pat,d=S.patData[p],tr=cur?allTr():d?d.tr:[];
  return{name:patName(p),loaded:!READING.pattern.has(p),has:hasPat(p),len:patLen(p),kit:S.patKit[p],steps:Array.from({length:16},(_,s)=>tr.some(t=>!!t.steps[s]))}},
 kit:k=>({name:kDisp(k),loaded:!READING.kit.has(k),empty:S.kits[k].empty}),
 goPattern:(p,now)=>goPattern(p,now),loadKit:k=>kitLoad(k),saveKit:()=>saveKit(),all:kind=>toggleLib(kind),resized:()=>{redraw();movePH(false)},
 clip:kind=>LCLIP?.type===kind?LCLIP.from:null,
 slot:(op,kind,i,from)=>(kind==="pat"?{copy:patCopy,paste:patPaste,clear:patClear,put:p=>patPut(p,patSrc(from),"Copy")}
  :{copy:kitCopy,paste:kitPaste,clear:kitClear,saveAs:kitSaveAs,put:k=>kitPut(k,kitSrc(from),"Copy"),rename:k=>kitRename(k,from)})[op](i),
 /* the mute pads: the user's mutes and solos of the synth tracks, as the M and S keys of the rail make them; a solo lets go of the MIDI side's */
 mutes:{name:"Monomachine",ready:engReady,tracks:()=>synthT().map(i=>[trk(i),i]).map(([t,i])=>({name:t.name||machName(t.m),empty:i>5&&t.m==="GND-SIN"&&!t.steps.slice(0,S.len).some(Boolean),tip:`${tLabel(i)} ${t.m} · ${t.name}`,muted:!!t.mute,solo:!!t.solo,can:true})),
  mute:list=>{list.forEach(([t,on])=>{trk(synthT()[t]).mute=on});mutesChanged()},solo:ts=>{synthT().forEach((n,t)=>{trk(n).solo=ts.includes(t)});mutesChanged()},allOn:()=>unmuteAll(),
  quiet:()=>!!S.soloAway,away(on){S.soloAway=on;render()},
  clock:()=>({playing:!!S.playing,step:S.step,len:S.len,ms:stepMs()})},
 tips:{now:escH(PTIP.now),save:escH(KTIP.save),kit:"Over unsaved edits the editor asks first"}});

/* ----- mouse ----- */
/* review 1 (B-094): every modal locks: a click outside the library no longer closes it (Esc, its close key) */
document.addEventListener("click",e=>{if(!LIB.open||!$("#libpop").contains(e.target)||e.target.closest?.("#lsin"))return;
 const a=e.target.closest("[data-la]");if(a){if(!a.disabled)libAct(a.dataset.la);return}
 /* a click loads the slot at once (LOAD KIT; over unsaved edits the machine asks first: Save and load, Load
    without saving, Cancel); the current kit is only selected (Reload, or Enter, reloads it); Alt+click selects
    without loading (MM-PORT-PLAN f, as the Machinedrum Editor) */
 const ks=e.target.closest("[data-ks]");if(ks){const k=+ks.dataset.ks;if(LIB.renaming!=null)finishRename(true);
  /* the name of the slot that is selected already: typed in place (EMPTY is no name: that click loads the slot) */
  if(k===LIB.sel&&!e.altKey&&!e.metaKey&&!e.ctrlKey&&e.target.closest(".lsn")&&(k===S.kit||!ks.classList.contains("empty"))&&$("#dlg").hidden){startRename(k);return}
  LIB.sel=k;drawLib(true);
  if(k!==S.kit&&!e.altKey&&!e.metaKey&&!e.ctrlKey&&e.detail<2)kitLoad(k);return}
 const ps=e.target.closest("[data-ps]");if(ps){if(e.altKey){LIB.sel=+ps.dataset.ps;drawLib(true);return}patGo(+ps.dataset.ps,e.shiftKey);return}	/* Alt+click: only selects (its Kit list, MM-095) */
 const lb=e.target.closest("[data-lb]");if(lb){LIB.sel=+lb.dataset.lb*16+(LIB.sel&15);drawLib(true)}});
/* the first click has loaded the slot: double-click renames it (unless the machine is asking) */
document.addEventListener("dblclick",e=>{const ks=e.target.closest("#libpop [data-ks]");if(ks&&!e.target.closest("#lsin")&&$("#dlg").hidden)startRename(+ks.dataset.ks)});
document.addEventListener("input",e=>{if(e.target.id!=="lsin")return;const i=e.target,c=i.selectionStart,v=i.value.toUpperCase().replace(KBAD,"").slice(0,KNAME);if(v!==i.value){i.value=v;i.setSelectionRange(Math.min(c,v.length),Math.min(c,v.length))}});
document.addEventListener("focusout",e=>{if(e.target.id==="lsin"&&LIB.renaming!=null)setTimeout(()=>{if(document.activeElement?.id!=="lsin")finishRename(true)},0)});
document.addEventListener("dragstart",e=>{const s=e.target.closest?.("#libpop .ls[data-ks],#libpop .ls[data-ps]");if(!s)return;LIB.drag={kit:"ks" in s.dataset,v:+(s.dataset.ks??s.dataset.ps)};s.classList.add("dragging");e.dataTransfer.effectAllowed="copy";try{e.dataTransfer.setData("text/plain",String(LIB.drag.v))}catch(_){}});
const libTarget=el=>el.closest?.(LIB.drag?.kit?"#libpop [data-ks]":"#libpop [data-ps]");
document.addEventListener("dragover",e=>{if(!LIB.drag)return;const t=libTarget(e.target);$$("#libpop .ls.over").forEach(x=>x!==t&&x.classList.remove("over"));if(!t)return;e.preventDefault();e.dataTransfer.dropEffect="copy";t.classList.add("over")});
document.addEventListener("drop",e=>{if(!LIB.drag)return;const t=libTarget(e.target),d=LIB.drag;LIB.drag=null;if(!t)return;e.preventDefault();const to=+(t.dataset.ks??t.dataset.ps);LIB.sel=to;
 if(d.kit)kitPut(to,kitSrc(d.v),"Copy");else patPut(to,patSrc(d.v),"Copy");drawLib(true)});
document.addEventListener("dragend",()=>{if(!LIB.drag&&!$$("#libpop .dragging").length)return;LIB.drag=null;drawLib(true)});
/* ----- keyboard (capture, so the panel owns its keys while it is open) ----- */
[["Enter on KIT or the pattern","","Open the shelf: 16 patterns and 16 kits under the top bar (Alt: the kit library / pattern chooser)"],["Arrows","","Move (kits: without loading)"],["Enter","","Kits: load (a click loads too; Alt+click only selects). Patterns: queue (⇧-click or Now: at once)"],
 ["A–H","","Patterns: jump to a bank"],["F2","","Kits: rename (or click the selected kit's name)"],["Delete","","Clear the slot"],
 ["C / V","cmd","Copy / paste the slot"],["Z","cmd","Undo a paste, clear or rename"],["Escape","","Close"]]
 .forEach(([k,m,d],i)=>Keys.bind({id:["lib-open","lib-move","lib-load","lib-bank","lib-rename","lib-clear","lib-copy-paste","lib-undo","lib-close"][i],scope:"library",keys:[k],mod:m,group:"Kit library, pattern chooser",does:d}));
document.addEventListener("keydown",e=>{
 if(!LIB.open){if(e.key==="Enter"&&(e.target.id==="kitf"||e.target.id==="pat")){e.preventDefault();e.stopImmediatePropagation();Shelf.press(e.target.id==="kitf"?"kit":"pat",e,true)}return}
 if(!$("#dlg").hidden||!$("#kpop").hidden)return; /* a question, or the Kit list open over the panel: its keys */
 if(e.target.id==="lsin"){if(e.key==="Enter"||e.key==="Escape"){e.preventDefault();finishRename(e.key==="Enter")}e.stopImmediatePropagation();return}
 if(e.key==="Enter"&&e.target.closest?.("#libpop button:not(.ls)")){e.stopImmediatePropagation();return} /* a button's own: Enter presses it */
 const mod=e.metaKey||e.ctrlKey,kit=LIB.open==="kit",n=128,cols=kit?getComputedStyle($("#libpop .libgrid.kits")).gridTemplateColumns.trim().split(/\s+/).length:16,key=e.key;let h=true;
 if(key==="Escape")closeLib(true);
 else if(!mod&&!e.altKey&&/^Arrow/.test(key)){LIB.sel=(LIB.sel+{ArrowLeft:-1,ArrowRight:1,ArrowUp:-cols,ArrowDown:cols}[key]+n)%n;drawLib(true)}
 else if(key==="Enter"){if(kit)kitLoad(LIB.sel);else patGo(LIB.sel,false)}
 else if(key==="F2"&&kit)startRename(LIB.sel);
 else if(key==="Delete"||key==="Backspace")(kit?kitClear:patClear)(LIB.sel);
 else if(mod&&(key==="c"||key==="C"))(kit?kitCopy:patCopy)(LIB.sel);
 else if(mod&&(key==="v"||key==="V"))(kit?kitPaste:patPaste)(LIB.sel);
 else if(mod&&(key==="z"||key==="Z")){e.shiftKey?redo():undo();drawLib(true)}
 else if(!kit&&!mod&&!e.altKey&&/^[a-h]$/i.test(key)){LIB.sel="abcdefgh".indexOf(key.toLowerCase())*16+(LIB.sel&15);drawLib(true)}
 else h=false;
 if(h){e.preventDefault();e.stopImmediatePropagation()}},true);
