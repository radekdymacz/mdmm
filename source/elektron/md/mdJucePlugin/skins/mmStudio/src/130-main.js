
/* ===== Undo / redo: the host's, one step per gesture (the plug-in's core; in the browser mockup the demo host's snapshots,
   mm-mockup/demo/54-demo.js). A gesture ends on the events below, unless a drag, a hold or a GEN run or MUTATE trial holds it. ===== */
function commit(){if(laneDraw||rollDrag||selDrag||drag||active||arpDrag||rotHold)return;genStale();if(genHeld())return;if(HOST.commit)HOST.commit()}
function undo(){genEnd();if(Beat.undo())return;if(HOST.undo)HOST.undo()}
function redo(){genEnd();if(Beat.redo())return;if(HOST.redo)HOST.redo()}
["pointerup","keyup","click","change"].forEach(ev=>document.addEventListener(ev,()=>setTimeout(()=>{if(ev!=="keyup"||!ValueRun.on)commit()},0)));	/* the arrows' run of one value goes on */

/* ===== COPY CLEAR PASTE, per workspace, as the manual scopes them =====
   The machine's clipboard is the core's (copySteps, copySound, copyRow); the page keeps what it copied too (CLIP), to
   say what a paste would do and to show it at once. */
let CLIP=null;
/* the copied page into track t's steps a..b (its notes, slides and locks); the locks of parameters its machine has not are skipped (their count) */
function pastePage(t,a,b){const tr=trk(t);for(let i=a;i<b;i++){tr.steps[i]=CLIP.steps[i-a]&&JSON.parse(JSON.stringify(CLIP.steps[i-a]));tr.slide.delete(i);clearStepLocks(t,i)}CLIP.slide.forEach(x=>{if(x+a<b)tr.slide.add(x+a)});
 let skip=0;CLIP.locks.forEach(([pid,st])=>{if(!pname(t,pid)){skip++;return}st.forEach(([s,v])=>{if(s+a<b)setLock(t,pid,s+a,v,true)})});return skip}
/* copied steps (a selection: one track's or a block's, not COPY PAGE) pasted with no step selected: their first step on
   step a of track t, only the copied steps, as the Machinedrum pastes; the rest of the page stays (no "to": the core
   puts the block down, its own length). False (and why) when no row lands on a track of its kind. */
function pasteCopied(t,a){const land=StepSel.landing(clipSize(),rowT(t),a,rowsT().length,S.len);
 if(!CLIP.rows.slice(0,land.n).some((r,k)=>r.midi===isMidiT(trkOn(rowT(t)+k)))){toast("Synth steps paste onto synth tracks, MIDI steps onto MIDI tracks.");return false}
 edit("pasteSteps",{t,from:a});toast(`Pasted ${CLIP.rows.length>1?CLIP.rows.length+" tracks, ":""}${land.to-land.from} step(s) at step ${a+1} of ${tLabel(t)}.`);return true}
/* ASSIGN's rows of a track as intents: page, dest and add of each tab's two rows, and its switches */
function editAssign(t,A){Object.entries(A.tabs).forEach(([tab,rows])=>rows.forEach((r,row)=>edit("assign",{t,src:ASRC[tab],row,page:r.pg,dest:r.d,add:r.add-64})));
 edit("assign",{t,mirror:!!A.mirr,hpf:!!A.hpf,lpf:!!A.lpf})}
function secAction(kind){const t=sndT(),tr=trk(t);
 if(S.ws==="seq"){
  /* a selection of steps (77-select.js) is what copy and clear take, and where paste puts the copied block (the marked tracks take a paste first) */
  if(S.stepSel&&(kind!=="paste"||!S.marks.size)&&(kind==="copy"?selCopy():kind==="clear"?selClear():selPaste()))return;
  const[a,b]=vis(),where=`${tLabel(t)}, steps ${a+1}–${b}`;
  if(kind==="copy"){CLIP=Object.assign(clipOf({t:rowT(t),n:1,from:a,to:b}),{whole:true});edit("copySteps",{t,from:a,to:b});toast("COPY PAGE: "+where+".");return}
  if(kind==="clear"){for(let i=a;i<b;i++){tr.steps[i]=null;tr.slide.delete(i);clearStepLocks(t,i)}edit("clearSteps",{t,from:a,to:b});render();toast("CLEAR PAGE: "+where+".");return}
  if(kind==="paste"){if(S.marks.size){pasteToMany();return}if(CLIP?.rows&&!CLIP.whole){pasteCopied(t,a);return}if(CLIP?.type!=="page"){toast("Copy a track page first.");return}if(CLIP.midi!==isMidiT(t)){toast("Track pages paste between synth tracks or between MIDI tracks.");return}
   const skip=pastePage(t,a,b);edit("pasteSteps",{t,from:a,to:b});render();toast("PASTE PAGE into "+where+"."+(skip?" "+skip+" lock(s) skipped: this machine has no such parameter.":""));return}}
 if(S.ws==="sound"&&!isMidiT(t)){if(kind==="copy"){{const b=!isSecondT(t)&&more()?trk(secondT(t)):null;CLIP={type:"machine",m:tr.m,v:copy(tr.v),second:b&&copy({m:b.m,name:b.name,lev:b.lev,v:b.v})}};edit("copySound",{t});toast("COPY MACHINE: "+tr.m+" and all seven DATA pages.");return}
  if(kind==="clear"){tr.m="GND-SIN";tr.name=machName("GND-SIN");tr.v={SYN:synDefaults("GND-SIN"),AMP:[...DEFV.AMP],FLT:[...DEFV.FLT],EFX:[...DEFV.EFX],LF1:[...DEFV.LFO],LF2:[...DEFV.LFO],LF3:[...DEFV.LFO],...(isSecondT(t)?{MIX:tr.v.MIX,TEX:tr.v.TEX}:{})};if(!isSecondT(t)&&more())Object.assign(trk(secondT(t)),newSecond());edit("clearSound",{t});render();toast("CLEAR MACHINE: "+tLabel(t)+" is GND-SIN again.");return}
  if(kind==="paste"){if(CLIP?.type!=="machine"){toast("Copy a machine first.");return}tr.m=CLIP.m;tr.name=machName(CLIP.m);tr.v={...copy(CLIP.v),...(isSecondT(t)?{MIX:tr.v.MIX,TEX:tr.v.TEX}:{})};if(!isSecondT(t)&&more())Object.assign(trk(secondT(t)),newSecond(),CLIP.second?copy(CLIP.second):{});edit("pasteSound",{t});render();toast("PASTE MACHINE: "+CLIP.m+" onto "+tLabel(t)+".");return}}
 if(S.ws==="perform"){const A=S.tracks[asgT()];if(kind==="copy"){CLIP={type:"assign",a:JSON.parse(JSON.stringify(A.assign))};toast("Copied the assign tabs of "+tLabel(asgT())+".");return}
  if(kind==="clear"){A.assign=newAssign();editAssign(asgT(),A.assign);render();return}if(kind==="paste"){if(CLIP?.type!=="assign"){toast("Copy an assign first.");return}A.assign=JSON.parse(JSON.stringify(CLIP.a));editAssign(asgT(),A.assign);render();toast("Pasted the assign tabs.");return}}
 if(S.ws==="song"){const i=S.songSel,r=S.song[i];if(kind==="copy"){if(r.type==="end"){toast("END cannot be copied.");return}CLIP={type:"row",row:JSON.parse(JSON.stringify(r))};edit("copyRow",{i});toast("Copied row "+String(i+1).padStart(3,"0")+".");return}
  if(kind==="clear"){songAction("del");return}if(kind==="paste"){if(CLIP?.type!=="row"){toast("Copy a song row first.");return}if(S.song.length>=200){toast("A song holds 200 rows.");return}const at=r.type==="end"?i:i+1;S.song.splice(at,0,JSON.parse(JSON.stringify(CLIP.row)));S.songSel=at;edit("pasteRow",{i:at});render();return}}
 toast("Copy, clear and paste work in Pattern (page), Kit (machine), Perform (assign) and Song (row).")}

/* ===== First run: firmware needed ===== */
function firstRun(){if(HOST.firstRun)return HOST.firstRun();ask(`<div class="lcdbig">MONOMACHINE FIRMWARE NEEDED</div>
 <p>Monomachine Editor runs the real Monomachine operating system. Elektron's firmware cannot ship with the app, so you add the one from your own machine.</p>
 <ol class="recvsteps"><li>Dump the <b>OS 1.32B</b> flash image from your Monomachine (8 MiB, <span class="mono">.bin</span>).</li><li>Choose it here. The editor checks its size and fingerprint.</li><li>It stays on this computer only.</li></ol>
 <label class="drop" id="drop" tabindex="0"><input type="file" id="romfile" accept=".bin" hidden><span id="droptxt">Click to choose the .bin</span></label>
 <p class="hint">SFX-6, SFX-60 MKI and MKII use the same OS. The MKII adds the user waveforms and the DigiPRO draw machines.</p>`,[["Close preview","cream",()=>{}]],"first",{key:"firstRun"})}
function checkRom(f){const t=$("#droptxt");if(!f)return;const ok=f.size===8388608;t.textContent=ok?`✓ ${f.name}: 8 MiB. In the real app: check the OS 1.32B fingerprint, then start.`:`✗ ${f.name}: ${(f.size/1048576).toFixed(2)} MiB. The OS 1.32B image is exactly 8 MiB.`;$("#drop").classList.toggle("ok",ok);$("#drop").classList.toggle("bad",!ok)}

/* ===== LCD line 2 ===== */
function l2step(k,d,fine){
 if(k==="len"){S.len=lenStep(S.len,d,fine);edit("length",{v:S.len})}
 if(k==="mult"){const o=["1X","2X","3/4X","3/2X"];S.mult=o[(o.indexOf(S.mult)+d+4)%4];edit("speed",{v:S.mult})}
 if(k==="swing"){S.swingAmt=clamp(S.swingAmt+d,50,80);edit("swing",{v:S.swingAmt})}
  if(k==="ptrn"){S.patTrn=clamp(S.patTrn+d,0,127);edit("transpose",{v:S.patTrn-64})}
 if(k==="route"){S.routing=ROUTES[(ROUTES.indexOf(S.routing)+d+3)%3];edit("routing",{v:S.routing})}
 if(k==="side"){setSide(S.side==="midi"?"int":"midi");return}
 if(k==="seqmode"){seqMode(!S.plays.songMode);return}
 if(k==="dbl"){if(!fine)doublePattern();return}
 if(k==="pmode"){const o=PMODES.map(p=>p[0]);S.mode=o[(o.indexOf(S.mode)+d+4)%4]}
 render()}
let l2drag=null;
document.addEventListener("pointerdown",e=>{const el=e.target.closest(".l2.ed");if(!el)return;const k=el.dataset.l2;if(k==="swing"||k==="ptrn"){l2drag={k,y:e.clientY,v:k==="swing"?S.swingAmt:S.patTrn,moved:false};el.setPointerCapture(e.pointerId);e.preventDefault()}});
document.addEventListener("pointermove",e=>{if(!l2drag)return;if(e.buttons===0&&e.pointerType==="mouse"){l2drag=null;return}const d=Math.round((l2drag.y-e.clientY)/4);if(d)l2drag.moved=true;if(l2drag.k==="swing")S.swingAmt=clamp(l2drag.v+d,50,80);else S.patTrn=clamp(l2drag.v+d,0,127);renderSub()});
document.addEventListener("pointerup",()=>{if(!l2drag)return;const k=l2drag;l2drag=null;if(!k.moved)l2step(k.k,1);else{if(k.k==="swing")edit("swing",{v:S.swingAmt});else edit("transpose",{v:S.patTrn-64});render()}});
document.addEventListener("click",e=>{const el=e.target.closest(".l2.ed");if(!el)return;const k=el.dataset.l2;if(k!=="swing"&&k!=="ptrn")l2step(k,e.shiftKey?-1:1)});
document.addEventListener("wheel",e=>{const el=e.target.closest(".l2.ed");if(!el)return;e.preventDefault();if(el.dataset.l2==="seqmode")return;turned("l2 "+el.dataset.l2);l2step(el.dataset.l2,(e.deltaY||e.deltaX)<0?1:-1,true)},{passive:false});

/* P7, as the MD Editor (v54): Shift + M prepares a mute ("+" unmute, "X" mute, blinking); the prepared
   mutes apply together when Shift comes up. Leaving the window drops them. */
const ARMED=new Map();
function showArmed(){$$(".ms.m[data-mute]").forEach(b=>{const p=ARMED.get(+b.dataset.mute);b.classList.toggle("prep",p!=null);if(p!=null)b.dataset.prep=p?"X":"+";else delete b.dataset.prep})}
document.addEventListener("keyup",e=>{if(e.key!=="Shift"||!ARMED.size)return;ARMED.forEach((m,i)=>{trk(i).mute=m});ARMED.clear();tx();if(HOST.mutes)HOST.mutes(soloFacts());render()});
addEventListener("blur",()=>{ARMED.clear();showArmed()});
/* As the MD Editor: a drag across the M (or S) keys paints them (shared/deskTogglePaint.js), rail, Mix and the
   Perform page's mutes alike: the pressed key toggles where the pointer goes down and its new state is the paint;
   every other key of its kind on the same side (synth or MIDI) the pointer crosses becomes that, once.
   Every point between two pointer events is looked at (no key skipped on a fast drag); the page's mutes go out
   once per event through HOST.mutes, which sends only the tracks that differ from the machine's (FieldExpectation).
   A click is a one-key paint and the click after the press is the gesture's; the keyboard's click and Shift-click
   (prepare) stay the click's. msPaint: {group, value, seen, at} or null. */
let msPaint=null,msClickEaten=false;
function msKeyAt(el){const b=el?.closest?.("[data-mute],[data-solo],[data-gmute]");if(!b||b.disabled||b.closest("[data-na]"))return null;
 const kind=b.dataset.mute!=null?"mute":b.dataset.solo!=null?"solo":"gmute",i=+b.dataset[kind];if(!trk(i))return null;return{group:kind+(isMidiT(i)?":midi":":synth"),kind,i}}
const msOn=k=>!!trk(k.i)[k.kind==="solo"?"solo":"mute"];
function msSet(k,on){trk(k.i)[k.kind==="solo"?"solo":"mute"]=on}
function msSend(){tx();if(HOST.mutes)HOST.mutes(soloFacts());render()}
addEventListener("pointerdown",e=>{msClickEaten=false;if(e.button!==0||e.shiftKey||e.altKey||e.metaKey||e.ctrlKey)return;const k=msKeyAt(e.target);if(!k)return;
 const r=TogglePaint.begin(k.group,k.i,msOn(k));msPaint=Object.assign(r.paint,{at:{x:e.clientX,y:e.clientY}});msClickEaten=true;
 try{document.body.setPointerCapture(e.pointerId)}catch(_){}e.preventDefault();msSet(k,r.change);msSend()},true);
document.addEventListener("pointermove",e=>{if(!msPaint)return;if(e.buttons===0&&e.pointerType==="mouse"){endMsPaint();return}let sent=false;
 const co=e.getCoalescedEvents?.()||[];for(const ev of co.length?co:[e]){const at={x:ev.clientX,y:ev.clientY};
  for(const pt of TogglePaint.points(msPaint.at,at)){const k=msKeyAt(document.elementFromPoint(pt.x,pt.y));if(!k)continue;const r=TogglePaint.visit(msPaint,k.group,k.i,msOn(k));
   if(r.paint!==msPaint)msPaint=Object.assign(r.paint,{at:msPaint.at});if(r.change!=null){msSet(k,r.change);sent=true}}
  msPaint=Object.assign({},msPaint,{at})}
 if(sent)msSend()});
function endMsPaint(){if(!msPaint)return;msPaint=null;setTimeout(()=>{msClickEaten=false},0)}
document.addEventListener("pointerup",endMsPaint);document.addEventListener("pointercancel",endMsPaint);addEventListener("blur",endMsPaint);
addEventListener("click",e=>{if(!msClickEaten)return;msClickEaten=false;e.stopImmediatePropagation();e.preventDefault()},true);
/* ===== Pointer input in the workspace ===== */
let drag=null,joyDrag=null,splitDrag=null,arpDrag=null;
const main=$("#main");
/* the Multi map dialog (#mappop, 110-perform.js) holds value boxes of its own: the pointer, wheel and key handlers of #main serve it too */
const onMain=(t,f,o)=>{for(const el of [main,$("#mappop")])el?.addEventListener(t,f,o);$("#rail").addEventListener(t,e=>{if(e.target.closest?.(".railfx"))f(e)},o)};/* and the values under the tracks (92-presets.js) */
onMain("pointerdown",e=>{
 if(S.learn){const el=e.target.closest(".pc[data-g]");if(el&&(PAGES.includes(el.dataset.g)||el.dataset.g==="MID")){e.preventDefault();e.stopPropagation();const t=el.dataset.t!=null?+el.dataset.t:S.sel;S.learnT={t,pid:el.dataset.g+"."+el.dataset.n};toast(`Target: ${tLabel(t)} ${pidLabel(t,S.learnT.pid)}. Now turn a knob on your controller, or press 1-8 for a knob row.`);if(HOST.learnTarget)HOST.learnTarget({...S.learnT});return}}
 const h=e.button===0&&e.target.closest(".lfohandle");if(h){cordStart(e,h);return}
 const pk=e.button===0&&e.target.closest('canvas[data-ed="dktrn"]');if(pk){trnDown(pk,e);e.preventDefault();return}
 const roll=e.target.closest("canvas.roll");if(roll){roll.setPointerCapture(e.pointerId);rollDown(roll,e);e.preventDefault();return}
 const c=e.target.closest("canvas.ed");if(c){const ed=ED[c.dataset.ed],r=c.getBoundingClientRect(),hh=ed.whole?null:nearest(c,e),area=hh?null:ed.area?.(r.width,r.height,e.clientX-r.left);if(!hh&&!area||e.button>0)return;active={c,k:hh?.k,area,x:e.clientX,y:e.clientY,all:e.altKey&&!isMidiT(S.sel)&&!isSecondT(sndT())};if(active.all)allTip();c.setPointerCapture(e.pointerId);e.preventDefault();redraw();return}
 const el=e.target.closest(".pc[data-g],.fader[data-g]");if(el&&ValueEdit.isOpenClick(e)){e.preventDefault();ValueEdit.open(el,ValueBox);return}
 if(el){const t=el.dataset.t!=null?+el.dataset.t:S.sel;drag={el,x:e.clientX,y:e.clientY,v:getV(el),vert:el.classList.contains("fader")&&(el.querySelector(".tr")?.getBoundingClientRect().height||150),hz:el.classList.contains("hz")&&el.getBoundingClientRect().width,mx:maxOf(ref(el)[2]),all:e.altKey&&!isMidiT(t)&&!isSecondT(t)&&PAGES.includes(el.dataset.g)};if(drag.all)allTip();el.setPointerCapture(e.pointerId);el.classList.add("act");e.preventDefault();return}
 if(laneDown(e))return;
 const ac=e.target.closest(".ac");if(ac){if(e.button!==0||e.ctrlKey||e.metaKey)return;const k=+ac.dataset.ac,a=trk(S.sel).arp;if(k>=a.len){a.len=k+1;edit("arp",{t:S.sel,field:"length",v:a.len});renderArp();return}arpDrag={k,y:e.clientY,moved:false};$("#arptrack").setPointerCapture(e.pointerId);e.preventDefault();return}
 if(e.target.closest("#joy")){joyDrag=S.jx.edit?"reg":true;$("#joy").setPointerCapture(e.pointerId);if(joyDrag==="reg")jxRegStart(e);else joyAt(e);e.preventDefault();return}
 if(e.target.closest("#splitm")){splitDrag=true;$("#splitm").setPointerCapture(e.pointerId);e.preventDefault();return}
 const key=e.target.closest(".kb [data-key]");if(key){kbDown=true;$("#kb").setPointerCapture(e.pointerId);playKey(+key.dataset.key);e.preventDefault()}});
onMain("pointermove",e=>{
 if(e.buttons===0&&e.pointerType==="mouse"&&dragging()){endDrag(e);return}
 if(cord){cordMove(e);return}
 const roll=e.target.closest?.("canvas.roll")||(rollDrag&&$("#roll"));if(roll&&(rollDrag||e.target===roll)){rollMove(roll,e);if(rollDrag)return}
 if(active){const r=active.c.getBoundingClientRect(),hh=active.area?areaDrag(active,e):ED[active.c.dataset.ed].handles(r.width,r.height,active.c).find(h=>h.k===active.k);if(hh){active.moved=!hh.quiet;const before=active.all?pagesCopy(S.sel):null,was={},menvWas={...S.menv};if(!isMidiT(S.sel))for(const k of new Set([...synthT(),sndT()]))was[k]=pagesCopy(k);hh.drag(clamp(e.clientX-r.left,0,r.width),clamp(e.clientY-r.top,0,r.height));if(before)controlAllFrom(S.sel,before);
  /* a screen's handle moves kit values: their param intents; MULTI ENV's its own */
  if(!editParams(was))editMenv(menvWas);else lfoFollowDrag(was);syncControls();redraw()}return}
 if(drag){const fine=e.shiftKey?.25:1,scale=drag.mx<16?drag.mx/127*1.6:1;/* a horizontal bar (the Mix PAN): its width is the whole range */
  const d=drag.vert?(drag.y-e.clientY)*drag.mx/drag.vert:/* a fader: its track is the whole range, so the cap stays under the pointer */drag.hz?(Math.abs(e.clientX-drag.x)>=Math.abs(drag.y-e.clientY)?(e.clientX-drag.x)*drag.mx/drag.hz:drag.y-e.clientY):((e.clientX-drag.x)+(drag.y-e.clientY))/2;if(d)drag.moved=true;setV(drag.el,drag.v+d*fine*scale);return}
 if(laneDraw){laneAt(e);return}
 if(arpDrag){const a=trk(S.sel).arp,dd=Math.round((arpDrag.y-e.clientY)/4);if(Math.abs(dd)>0||arpDrag.moved){arpDrag.moved=true;a.ofs[arpDrag.k]=clamp((arpDrag.v0??(arpDrag.v0=a.ofs[arpDrag.k]))+dd,-24,24);renderArp()}return}
 if(joyDrag){if(joyDrag==="reg")jxRegMove(e);else joyAt(e);return}
 if(splitDrag){const kb=$("#kb").getBoundingClientRect(),[lo,hi]=kbRange(),whites=[];for(let n=lo;n<=hi;n++)if(!isBlack(n))whites.push(n);const i=clamp(Math.round((e.clientX-kb.left)/kb.width*KB_WHITE_COUNT),1,whites.length-1);if(S.multi.splitKey!==whites[i]){S.multi.splitKey=whites[i];$("#kb").innerHTML=renderKb();$("#splitm").setPointerCapture?.(e.pointerId)}return}
 if(kbDown){const k=document.elementFromPoint(e.clientX,e.clientY)?.closest(".kb [data-key]");if(k&&KBLIT.mouse!==+k.dataset.key)playKey(+k.dataset.key);return}
 const c=e.target.closest?.("canvas.ed");if(c)c.style.cursor=ED[c.dataset.ed]?.cursor?.(c,e)||(ED[c.dataset.ed]?.whole?"move":nearest(c,e)?"grab":ED[c.dataset.ed]?.area?.(1,1,0)?"ns-resize":"default");
 /* the kit line is grabbed with a vertical arrow */
 const ln=$("#lane");if(ln)ln.classList.toggle("kithot",!e.altKey&&!e.shiftKey&&!!kitHit(e))});
/* a drag anywhere on a screen (ED.x.area: {x, y}, each {k, drag(pixels)}): its first 5 pixels say whether it goes sideways or up and
   down, and it stays with that one, so that no drag changes both */
function areaDrag(a,e){const dx=e.clientX-a.x,dy=a.y-e.clientY;if(!a.axis){if(Math.max(Math.abs(dx),Math.abs(dy))<5)return null;const k=Math.abs(dx)>Math.abs(dy)?"x":"y";if(!a.area[k])return null;a.axis=k;a.k=a.area[k].k}
 const d=a.axis==="x"?dx:dy;return{quiet:a.area[a.axis].quiet,drag:()=>a.area[a.axis].drag(d-Math.sign(d)*4)}}
function allTip(){if(S.allTold)return;S.allTold=1;toast("Control All: this value moves on every synth track by the same amount (MIDI tracks stay).")}
function endDrag(e){trnUp();if(cord){cordEnd(e);return}if(rollDrag)rollUp();const moved=active?.moved||drag?.moved;if(active){active=null;redraw()}if(drag){drag.el.classList.remove("act");drag=null}if(moved)hearChange();endLaneDraw();
 if(kbDown&&HOST.keyUp)HOST.keyUp();
 if(arpDrag){const a=trk(S.sel).arp,k=arpDrag.k;if(!arpDrag.moved){a.rhy[k]=!a.rhy[k];renderArp()}edit("arp",{t:S.sel,field:"step",i:k,v:a.rhy[k]?clamp(64+a.ofs[k]):255});arpDrag=null}
 if(joyDrag){const reg=joyDrag==="reg";joyDrag=false;if(reg)jxRegEnd();else jxHandUp()}
 if(splitDrag){splitDrag=false;edit("multiTrig",{splitKey:S.multi.splitKey});render()}if(kbDown){kbDown=false;setKeyDown(null,null)}}
/* P7: a gesture ends wherever the button comes up. A render during a drag (a pattern load, the machine's
   documents) removes the element that held the pointer, and its pointerup then lands outside #main: the drag
   stayed on and every mouse move edited the value (the kit showed "edited" after each pattern load). So the end
   is heard on the whole document, a move with no button down ends it too, and so does leaving the window. */
document.addEventListener("pointerup",endDrag);document.addEventListener("pointercancel",endDrag);
window.addEventListener("blur",()=>{if(dragging())endDrag({clientX:-1,clientY:-1})});
const dragging=()=>!!(drag||active||laneDraw||arpDrag||joyDrag||splitDrag||rollDrag||selDrag||kbDown||cord||trnHeld);
function joyAt(e){const r=$("#joy").getBoundingClientRect();joySet(clamp((e.clientX-r.left)/r.width*2-1,-1,1),clamp(1-(e.clientY-r.top)/r.height*2,-1,1))}
/* the stick at (x, y), one way in for the hand, HOLD and RANDOM (I-061): the knob, the info line and HOST.joy, which
   sends it to the machine as it always did (the adapter's rate-limited, coalesced MIDI) */
function joySet(x,y,t){S.joy={x,y};const k=$("#knobj");if(k){k.style.left=(50+S.joy.x*42)+"%";k.style.top=(50-S.joy.y*42)+"%"}
 const tr=S.tracks[asgT()],A=tr.assign,rows=A.tabs[S.asTab];if(!S.asTab.startsWith("JOY")){if(HOST.joy)HOST.joy(S.joy,t);return}const amt=S.asTab==="JOY U"?Math.max(0,S.joy.y):S.asTab==="JOY D"?Math.max(0,-S.joy.y):A.mirr?S.joy.x:Math.max(0,S.joy.x);
 $("#kbinfo")&&($("#kbinfo").textContent=rows.map(r=>`${LPAGES[r.pg]} ${destNames(asgT(),r.pg)[r.d]} ${Math.round((r.add-64)*amt)>=0?"+":""}${Math.round((r.add-64)*amt)}`).join(" · "));tx();if(HOST.joy)HOST.joy(S.joy,t)}
function renderArp(){const el=$("#arptrack");if(!el)return;const a=trk(S.sel).arp;el.innerHTML=arpCells(a);el.style.gridTemplateColumns=arpCols(a);const c2=$("#arpcap");if(c2)c2.textContent="Rhythm + offset · "+a.len+" steps";$$(".mrowg .rowst").length&&0;redraw()}
onMain("keydown",e=>{if(kitNudge(e))return;const ac=e.target.closest?.(".ac[data-ac]");if(!ac||!["Enter"," "].includes(e.key)||e.ctrlKey||e.metaKey||e.altKey)return;e.preventDefault();e.stopPropagation();if(e.repeat||S.learn)return;const k=+ac.dataset.ac,a=trk(S.sel).arp;commit();a.rhy[k]=!a.rhy[k];edit("arp",{t:S.sel,field:"step",i:k,v:a.rhy[k]?clamp(64+a.ofs[k]):255});commit();renderArp();$(`#arptrack [data-ac="${k}"]`)?.focus()});
/* I-022: a value typed (shared/deskValueEdit.js): ⌘-click a value box or fader, or Enter on one that has the focus. What
   may be typed is what the box shows (a list's names, a signed value as -64 to +63, PAN as L12 / C / R5 or the number);
   one edit, its own undo step (commit before and after) */
const ValueBox={range:el=>[0,maxOf(ref(el)[2])],
 shown(el,v){const m=ref(el)[2],own=fmt(m,v);return el.classList.contains("pan")&&m.signed?[v===64?"C":(v<64?"L":"R")+Math.abs(v-64),own]:own},
 get:el=>getV(el),set(el,v){commit();setV(el,v);commit()},
 find:el=>{const q=Object.entries(el.dataset).filter(([k])=>["g","n","t","i","src","li"].includes(k)).map(([k,v])=>`[data-${k}="${CSS.escape(v)}"]`).join("");return $("#main")?.querySelector(q)||$("#rail .railfx")?.querySelector(q)||$("#mappop")?.querySelector(q)||null},
 say:t=>toast(t)};
onMain("wheel",e=>{
 const el=e.target.closest(".pc[data-g],.fader[data-g]");if(el){e.preventDefault();const d=(e.deltaY||e.deltaX)<0?1:-1;turned(el);stepV(el,d*(e.shiftKey?10:1));return}
 const st=e.target.closest(".mst");if(st){const t=+st.dataset.t,s=+st.dataset.s,x=trk(t).steps[s];if(!x?.n)return;e.preventDefault();const d=((e.deltaY||e.deltaX)<0?1:-1)*(e.shiftKey?12:1);turned("note "+t+"|"+s);x.n=x.n.map(n=>clamp(n+d));editStep(t,s);refreshRow(t);return}
 const roll=e.target.closest("canvas.roll[data-big]");if(roll){e.preventDefault();const t=+roll.dataset.t;S.rollLoT[t]=clamp((S.rollLoT[t]??S.rollLo)+((e.deltaY)<0?1:-1)*(e.shiftKey?12:2),0,127-ROWS);redraw()}},{passive:false});
onMain("dblclick",e=>{const el=e.target.closest(".pc[data-g],.fader[data-g]");if(el&&!ValueEdit.isOpenClick(e)&&DoubleClick.still()){const m=ref(el)[2];/* I-052: a Mix level goes back to the kit default, 100, as on the Machinedrum Editor */setV(el,el.dataset.g==="lev"?LEV_DEF:m.def??(m.en?0:64))}});
onMain("keydown",e=>{const el=e.target.closest("[data-g]");if(!el)return;if(e.key==="Enter"&&!e.metaKey&&!e.ctrlKey&&!e.altKey&&el.matches(".pc,.fader")){e.preventDefault();ValueEdit.open(el,ValueBox);return}const d={ArrowRight:1,ArrowUp:1,ArrowLeft:-1,ArrowDown:-1,PageUp:10,PageDown:-10}[e.key];if(d==null)return;e.preventDefault();turned(el);stepV(el,d*(e.shiftKey?10:1))});

/* ===== Clicks ===== */
function autoRange(t){const ns=trk(t).steps.flatMap(x=>x?.n||[]);if(!ns.length)return;const lo=Math.min(...ns),hi=Math.max(...ns),cur=S.rollLoT[t];if(cur==null||lo<cur||hi>cur+ROWS-1)S.rollLoT[t]=clamp(Math.round((lo+hi)/2)-Math.floor(ROWS/2),0,127-ROWS)}
/* MIDI mapping (the CONTROL workspace and LEARN) is hidden until the host says it is on (the learn document's
   "enabled", mmAdapter.js); the mockup on its own shows it. */
function setMapping(on){S.mapping=!!on;{const t=$("#controlkey"),k=$("#learnkey");if(t)t.hidden=!on;if(k)k.hidden=!on}if(!on){S.learn=false;S.learnT=null;document.body.classList.remove("learn");if(S.ws==="control")S.ws="seq"}}
function toggleControlPage(){if(!S.mapping)return;if(S.ws==="control")goWs(S.wsBeforeControl&&S.wsBeforeControl!=="control"?S.wsBeforeControl:"seq");else{S.wsBeforeControl=S.ws;goWs("control")}}
function goWs(ws){if(ws==="control"&&!S.mapping)return;S.ws=ws;select(sideT(S.sel,(ws==="seq"||ws==="sound")&&S.side==="midi"))}
/* Midi -> Synth in POLY selects the machine's own POLY track, not the one beside it (the M2 would pick T2): only a person's own
   track pick moves POLY (polyFollows), and a rail switch is no pick */
function setSide(sd){S.side=sd;select(sd==="int"&&S.mode==="poly"&&S.polyT!=null?S.polyT:sideT(S.sel,sd==="midi"))}
function select(t){S.sel=t;stepFocus();autoRange(t);const pg=S.lane.split(".")[0];if(isMidiT(t)){if(pg!=="MID"){S.lane="MID.1";S.lanePage="MID"}}else if(pg==="MID"||!pname(t,S.lane)){S.lane="FLT.1";S.lanePage="FLT"}render()}
document.addEventListener("click",e=>{
 const mu=e.target.closest("[data-mute]"),so=e.target.closest("[data-solo]");
 if(mu||so){const i=+(mu||so).dataset[mu?"mute":"solo"],t=trk(i);if(mu&&e.shiftKey){ARMED.has(i)?ARMED.delete(i):ARMED.set(i,!t.mute);showArmed();return}if(mu)t.mute=!t.mute;else t.solo=!t.solo;tx();if(HOST.mutes)HOST.mutes(soloFacts());render();return}
 const gm=e.target.closest("[data-gmute]");if(gm){const t=trk(+gm.dataset.gmute);t.mute=!t.mute;tx();if(HOST.mutes)HOST.mutes(soloFacts());render();return}
 const sd=e.target.closest("[data-side]");if(sd){setSide(sd.dataset.side);return}
 const dk=e.target.closest("[data-dock]");if(dk){S.dock=dk.dataset.dock;rerenderSeq();return}
 const sdk=e.target.closest("[data-snddock]");if(sdk){S.dock=sdk.dataset.snddock;goWs("seq");return}
 const nd=e.target.closest("[data-node]");if(nd){S.sel=+nd.dataset.node;render();return}
 const sel=e.target.closest("[data-sel]");if(sel&&!e.target.closest("button,select,.pc,.fader")){const t=+sel.dataset.sel,rail=!!sel.closest("#rail");select(t);if(rail)hearTrack(t);return}
 const lp=e.target.closest("[data-lpage]");if(lp){S.lanePage=lp.dataset.lpage;const n=pnames(S.sel,S.lanePage);S.lane=S.lanePage+"."+Math.max(0,trackLockPids(S.sel).filter(x=>x.startsWith(S.lanePage+".")).map(x=>+x.split(".")[1])[0]??0);if(!n.length){S.lane="FLT.1";S.lanePage="FLT"}render();return}
 const ch=e.target.closest("[data-lane]");if(ch){S.lane=ch.dataset.lane;render();return}
 if(e.target.closest("#lockLane")){lockCurrent();return}
 if(e.target.closest("#clearLane")){if(e.altKey){clearTrackLocks(S.sel);return}S.locks.delete(lkKey(S.sel,S.lane));edit("clearLane",{t:S.sel,...pidArgs(S.lane)});render();return}
 if(e.target.closest('canvas[data-ed="dktrn"]'))return;	/* the plate plays on pointerdown (trnDown) */
 const sg=e.target.closest(".seg[data-set] button,.dkrow[data-set] button");if(sg){const k=sg.parentElement.dataset.set,v=sg.dataset.v,tr=trk(S.sel);
  if(k==="arpmode"){tr.arp.MODE=+v;edit("arp",{t:S.sel,field:"mode",v:+v});render();return}if(k==="arpplay"){tr.arp.PLAY=+v;edit("arp",{t:S.sel,field:"play",v:+v});render();return}
  if(k==="scale"){tr.tr.SCALE=+v;edit("transpose",{t:S.sel,scale:+v});render();return}
  if(k==="trigpos"){tr.trigpos=v===""?null:+v;edit("trigPos",{t:S.sel,v:tr.trigpos});render();return}if(k==="mch"){tr.ch=+v;edit("midiTrack",{t:S.sel-6,ch:+v-1});render();return}if(k==="port"){tr.port=+v;edit("portamento",{t:S.sel,v:+v?"legato":"always"});render();return}
  if(k==="ltrig"){editTrack(sndT(),()=>{V(sg.parentElement.dataset.l)[2]=+v});render();return}
  if(k==="routing"){S.routing=v;edit("routing",{v});render();return}
  if(k==="mtmode"){S.multi.mode=+v;edit("multiTrig",{mode:+v});render();return}if(k==="astab"){S.asTab=v;render();return}if(k==="astrk"){S.sel=+v;render();return}
  if(k==="loopkind"){const r=S.song[S.songSel];r.type=v;if(v==="halt")r.to=S.songSel;if(v==="jump"&&r.to<=S.songSel)r.to=Math.min(S.song.length-1,S.songSel+1);if(v==="loop"){if(!r.count)r.count=2;if(r.to>=S.songSel)r.to=Math.max(0,S.songSel-1)}editRow();render();return}}
 const at=e.target.closest("[data-arptrig]");if(at){const a=trk(S.sel).arp,k=at.dataset.arptrig;a[k]=a[k]?0:1;edit("arp",{t:S.sel,field:"trigs",v:(a.amp?1:0)|(a.flt?2:0)|(a.lfo?4:0)});render();return}
 const lg=e.target.closest("[data-leg]");if(lg){const l=trk(S.sel).leg,k=lg.dataset.leg;l[k]=l[k]?0:1;edit("legato",{t:S.sel,env:{amp:"amp",flt:"filter",lfo:"lfo"}[k],on:!!l[k]});render();return}
 
 const rl=e.target.closest("[data-roll]");if(rl){S.rollLo=clamp(S.rollLo+ +rl.dataset.roll,0,127-ROWS);render();return}
 if(e.target.closest("#ghost")){S.ghost=!S.ghost;render();return}
 const lw=e.target.closest("[data-lwave]");if(lw){editTrack(sndT(),()=>{V(lw.dataset.lwave)[3]=+lw.dataset.w});render();return}
 const gt=e.target.closest("[data-goto]");if(gt){S.ws="sound";S.side="int";select(+gt.dataset.goto);return}
 const bs=e.target.closest("[data-bus]");if(bs){const t=+bs.dataset.t,tr=S.tracks[t];tr.out[bs.dataset.bus]=!tr.out[bs.dataset.bus];edit("route",{t,out:(tr.out.AB?1:0)|(tr.out.CD?2:0)|(tr.out.EF?4:0)});render();return}
 const pmk=e.target.closest("[data-pmode]");if(pmk){S.mode=pmk.dataset.pmode;S.polyT=S.mode==="poly"?asgT():null;if(HOST.keyMode)HOST.keyMode(S.mode,asgT());if(S.mode==="poly")toast("POLY: "+tLabel(asgT())+(more()?" now plays chords, on tracks that are free in this pattern. The other tracks play on.":" now plays six voices. The other tracks are silent until you leave POLY."));render();return}
 const so2=e.target.closest("[data-strk]");if(so2){S.multi.splitTrack=clamp(S.multi.splitTrack+ +so2.dataset.strk,2,6);edit("multiTrig",{splitTrack:S.multi.splitTrack-1});render();return}
 const tm=e.target.closest("[data-tim]");if(tm){S.multi.timing=clamp(S.multi.timing+ +tm.dataset.tim,0,6);edit("multiTrig",{timing:S.multi.timing});render();return}
 const kf=e.target.closest("[data-kbfollow]");if(kf){S.kbFollow=!S.kbFollow;perfPrefs();render();return}
 const jx=e.target.closest("[data-jx]");if(jx){jxClick(jx.dataset.jx,+(jx.dataset.d||0));return}
 const ko=e.target.closest("[data-kboct]");if(ko){S.kbOct=clamp(S.kbOct+ +ko.dataset.kboct,KBOCT[0],KBOCT[1]);render();return}
 const bd=e.target.closest("[data-band]");if(bd){S.mmapSel=+bd.dataset.band;render();return}
 const mr=e.target.closest("tr[data-mrow]");if(mr&&!e.target.closest("button,.pc,.kselbtn")){S.mmapSel=+mr.dataset.mrow;render();return}
 const mh=e.target.closest("[data-mhi]");if(mh){const i=+mh.dataset.i,r=S.mmap[i],lo=i?S.mmap[i-1].hi+1:0,nx=S.mmap[i+1];r.hi=clamp(r.hi+ +mh.dataset.mhi,lo,nx?nx.hi-1:127);edit("multiMap",{i,hi:r.hi});render();return}
 const md=e.target.closest("[data-mdel]");if(md){const i=+md.dataset.mdel;if(S.mmap.length<2)return;S.mmap.splice(i,1);if(i===S.mmap.length)S.mmap[i-1].hi=127;S.mmapSel=Math.max(0,i-1);edit("multiMapDelete",{i});render();return}
 if(e.target.closest("[data-madd]")){const i=S.mmapSel,r=S.mmap[i],lo=i?S.mmap[i-1].hi+1:0;if(r.hi-lo<1){toast("A one-key range cannot be split.");return}const mid=Math.floor((lo+r.hi)/2);S.mmap.splice(i,0,{...r,hi:mid});edit("multiMapSplit",{i});render();return}
 const mi=e.target.closest("[data-mirr]");if(mi){const A=S.tracks[asgT()].assign;A.mirr=!A.mirr;edit("assign",{t:asgT(),mirror:A.mirr});render();return}
 const kg=e.target.closest("[data-keytrk]");if(kg){keyTrackGo(+kg.dataset.keytrk);return}
 const kt=e.target.closest("[data-ktrk]");if(kt){const A=S.tracks[asgT()].assign,k=kt.dataset.ktrk;A[k]=!A[k];edit("assign",{t:asgT(),[k]:A[k]});render();return}
 const pl=e.target.closest(".pl");if(pl&&S.ws==="seq"){const k=+pl.dataset.plp;if(k<pages16()){S.page=k;S.viewAll=false;render()}return}
 if(e.target.closest("#pgall")){S.viewAll=!S.viewAll;render();return}
 if(e.target.closest("#pgfollow")){S.follow=!S.follow;render();return}
 if(e.target.closest("#rolllen")){stepRollLen(e.shiftKey);return}
 if(S.ws==="song"){
  const bk=e.target.closest("[data-bank]");if(bk){S.bank=+bk.dataset.bank;render();return}
  const cp=e.target.closest("[data-chainpad]");if(cp){chainPad(+cp.dataset.chainpad);return}
  const ca=e.target.closest("[data-chain]");if(ca){if(!ca.disabled)chainAct(ca.dataset.chain);return}
  if(e.target.closest("[data-songloop]")){songLoop();return}
  const ap=e.target.closest("[data-addpat]");if(ap){if(S.song.length>=200){toast("A song holds 200 rows.");return}const at2=SongLoop.next(S.song,S.songSel);S.song.splice(at2,0,{pat:+ap.dataset.addpat,rep:1});songRetarget(j=>j<at2?j:j+1);S.songSel=at2;edit("rowInsert",{i:at2,row:S.song[at2]});render();return}
  const rmk=e.target.closest("[data-rowmarks]");if(rmk){S.songSel=+rmk.closest(".scell").dataset.row;S.songMore=true;render();return}
  const rw=e.target.closest(".scell:not(.empty),.db[data-row]");if(rw){S.songSel=+rw.dataset.row;render();return}
  const ra=e.target.closest("[data-rowact]");if(ra){songAction(ra.dataset.rowact);return}
  const stp=e.target.closest("[data-step]");if(stp){songStep(stp.dataset.step,+stp.dataset.d*(e.shiftKey?10:1));return}
  const tt=e.target.closest("[data-ttr]");if(tt){const r=S.song[S.songSel];r.ttr=r.ttr||T64();const k=+tt.dataset.ttr;while(r.ttr.length<=k)r.ttr.push(64);r.ttr[k]=clamp(r.ttr[k]+ +tt.dataset.d,0,127);editRow();render();return}
  const mk=e.target.closest("[data-rowmute]");if(mk){const r=S.song[S.songSel],k=+mk.dataset.rowmute;r.mutes=r.mutes||[];r.mutes=r.mutes.includes(k)?r.mutes.filter(x=>x!==k):[...r.mutes,k];editRow();render();return}
  if(e.target.closest("[data-bpmkeep]")){const r=S.song[S.songSel];rowTempo(S.songSel,r.bpm?undefined:Math.round(S.bpm));render();return}
  if(e.target.closest("[data-rowmore]")){S.songMore=!S.songMore;render();return}
  if(e.target.closest("[data-fullpat]")){const r=S.song[S.songSel];delete r.ofs;delete r.len;editRow();render();return}
  if(e.target.closest("[data-inf]")){const r=S.song[S.songSel];r.count=r.count===Infinity?2:Infinity;editRow();render();return}}
 const dl=e.target.closest("[data-dlg]");if(dl){const d=$("#dlg"),f=d._btns[+dl.dataset.dlg][2];d.hidden=true;f();return}
 if(e.target.id==="dlg"){$("#dlg").hidden=true;return}
 if(e.target.closest("#drop")&&!e.target.closest("input")){$("#romfile").click();return}
 if(e.target.closest("#undo")){undo();return}if(e.target.closest("#redo")){redo();return}
 const sc=e.target.closest("[data-sec]");if(sc){if(e.altKey&&sc.dataset.sec==="clear")clearPattern();else secAction(sc.dataset.sec);return}
 if(e.target.closest("#syncf.warn")){sendDialog();return}
 if(e.target.closest("#kitPrev,#kitNext")){kitStep(e.target.closest("#kitNext")?1:-1);return}
 if(e.target.closest("#kitf")){Shelf.press("kit",e);return}
 if(e.target.closest("#pat")){Shelf.press("pat",e);return}
 if(e.target.closest("#learnkey")){if(!S.learn&&LD().paused){toast("LEARN is paused: "+LD().paused);return}S.learn=!S.learn;S.learnT=null;document.body.classList.toggle("learn",S.learn);renderTop();if(S.learn)toast("LEARN: click a value and turn a knob on your controller (or press 1-8 for a knob row), or click a key and press a pad.");if(HOST.learning)HOST.learning(S.learn);return}
 if(e.target.closest("#controlkey")){toggleControlPage();return}
 const tb=e.target.closest("#tabs button");if(tb){goWs(tb.dataset.ws);return}
 if(e.target.closest("#play")){if(e.shiftKey)pauseToggle();else playButton();return}
 if(e.target.closest("#rec")){if(e.shiftKey||stepOn()){stepRecord();return}liveRecord();return}
 if(e.target.closest("#patPrev")){goPattern((S.queued??S.pat)-1);return}
 if(e.target.closest("#patNext")){goPattern((S.queued??S.pat)+1);return}});
document.addEventListener("change",e=>{if(["kgroot","kgscale"].includes(e.target.id)){gridPick(e.target.id,e.target.value);return}const id=e.target.id,v=e.target.value,tr=trk(S.sel);
 if(id==="romfile"){checkRom(e.target.files[0]);return}
 if(id==="engsel"){if(v==="global"){e.target.value=S.engine;openGlobal();return}if(v==="audio"){e.target.value=S.engine;openAudio();return}if(v==="rom"){e.target.value=S.engine;if(HOST.romManage)HOST.romManage();else firstRun();return}
  if(v==="import"||v==="export"||v==="reset"||v.startsWith("file-")){e.target.value=S.engine;if(!Files.menu(v))Syx.menu(v);return}
  if(v==="extras"){e.target.value=S.engine;if(HOST.extras)HOST.extras(!ExtraFx.on(S.caps));return}
  if(v==="memoryKeep"){e.target.value=S.engine;if(HOST.memory)HOST.memory("keep");return}
  if(v==="plate"){e.target.value=S.engine;{const k=Object.keys(PLATES);setPlate(k[(k.indexOf(S.plate)+1)%k.length])}return}
  if(v==="followPlayed"){e.target.value=S.engine;if(HOST.follow)HOST.follow();return}
  if(v==="autoReceive"){e.target.value=S.engine;if(HOST.autoReceive)HOST.autoReceive();return}
  S.engine=v;S.pend=0;renderPst();if(HOST.engine)HOST.engine(v);else startEngine(v);return}
 let m=id.match(/^lp(\d)$/);if(m){lfoPick("LF"+m[1]);editTrack(sndT(),()=>{const l=V("LF"+m[1]);l[0]=+v;l[1]=0});render();return}
 m=id.match(/^ld(\d)$/);if(m){lfoPick("LF"+m[1]);editTrack(sndT(),()=>{V("LF"+m[1])[1]=+v});render();return}
 m=id.match(/^inp(\d+)$/);if(m){S.tracks[+m[1]].inp=v;edit("input",{t:+m[1],v:Math.max(0,INPUTS.indexOf(v))});render();return}
 m=id.match(/^asp(\d)$/);if(m){const r=S.tracks[asgT()].assign.tabs[S.asTab][+m[1]];r.pg=+v;r.d=0;edit("assign",{t:asgT(),src:ASRC[S.asTab],row:+m[1],page:r.pg,dest:0});render();return}
 m=id.match(/^asd(\d)$/);if(m){S.tracks[asgT()].assign.tabs[S.asTab][+m[1]].d=+v;edit("assign",{t:asgT(),src:ASRC[S.asTab],row:+m[1],dest:+v});return}
 m=id.match(/^mpat(\d+)$/);if(m){S.mmap[+m[1]].pat=+v;edit("multiMap",{i:+m[1],pat:mmapFw("pat",+v)});render();return}
 if(id==="trigpos"){tr.trigpos=v===""?null:+v;edit("trigPos",{t:S.sel,v:tr.trigpos});render();return}
 if(id==="mch"){tr.ch=+v;edit("midiTrack",{t:S.sel-6,ch:+v-1});render();return}});

/* ===== Keys: the Machinedrum Editor's mnemonic map (DESIGN-generators.md §5, MM-PORT-PLAN.md b), every key an
   entry of Keys (56-keys.js). LEARN's knob digits are its own (capture: while a value waits for its knob, 1-8 are
   knobs, not workspaces). ===== */
document.addEventListener("keydown",e=>{if(!(S.learn&&S.learnT&&/^[1-8]$/.test(e.key))||e.metaKey||e.ctrlKey||e.altKey||e.target.closest?.("input,select,textarea"))return;e.preventDefault();e.stopImmediatePropagation();learnBind(+e.key)},true);
function leaveLearn(){S.learn=false;document.body.classList.remove("learn");renderTop();if(HOST.learning)HOST.learning(false)}
Keys.bind({id:"close-dialog",short:"Close",scope:"any",keys:["Escape"],group:"Anywhere",does:"Close the dialog",when:()=>dialogOpen(),field:true,run:()=>{$("#dlg").hidden=true}});
Keys.bind({id:"undo",short:"Undo",scope:"any",keys:["Z"],mod:"cmd",group:"Anywhere",does:"Undo",modal:"panel",run:()=>undo()});
Keys.bind({id:"redo",short:"Redo",scope:"any",keys:["Z"],mod:"cmd+shift",group:"Anywhere",does:"Redo",modal:"panel",run:()=>redo()});
Keys.bind({id:"redo-y",short:"Redo",scope:"any",keys:["Y"],mod:"cmd",group:"Anywhere",does:"Redo",modal:"panel",run:()=>redo()});
Keys.bind({id:"copy",short:"Copy",scope:"any",keys:["C"],mod:"cmd",group:"Anywhere",does:"Copy (Pattern: the selected steps, or the page shown of the track; Kit: the machine; Perform: the assign; Song: the row)",run:()=>secAction("copy")});
Keys.bind({id:"paste",short:"Paste",scope:"any",keys:["V"],mod:"cmd",group:"Anywhere",does:"Paste (Pattern: at the selected step, the block from its first step and track; into every track marked for paste)",run:()=>secAction("paste")});
Keys.bind({id:"leave-learn",short:"Leave LEARN",scope:"control",keys:["Escape"],group:"Anywhere",does:"Leave LEARN",mapping:true,when:()=>S.mapping&&S.learn,run:()=>leaveLearn()});
Keys.bind({id:"learn-knob",scope:"control",keys:["1 – 8"],group:"Anywhere",does:"LEARN: the value clicked gets that knob row's CC",mapping:true});
Keys.bind({id:"audio-settings",short:"Audio / MIDI",scope:"any",keys:[","],group:"Anywhere",does:"AUDIO / MIDI settings (also in the engine menu)"});
Keys.bind({id:"play-stop",short:"Play / stop",scope:"any",keys:["Space"],group:"Transport",does:"Play / stop (paused: go on from the step)",run:()=>playButton()});
Keys.bind({id:"record",short:"Record",scope:"any",keys:["Space"],code:"Space",mod:"alt",group:"Transport",does:"Live recording (RECORD + PLAY): Alt + play, the other Alt that is not \"all\". Again: recording off",run:()=>liveRecord()});
["seq","sound","mix","perform","song"].forEach((ws,i)=>Keys.bind({id:"workspace-"+(i+1),scope:"any",keys:[String(i+1)],group:"Workspaces",does:["Pattern","Kit","Mix","Perform","Song"][i],run:()=>goWs(ws)}));
Keys.bind({id:"workspace-6",scope:"any",keys:["6"],group:"Workspaces",does:"Control (the CONTROL key in Setup: the MIDI mapping page; again leaves it)",mapping:true,when:()=>S.mapping,run:()=>toggleControlPage()});
Keys.bind({id:"page-prev-next",short:"Page − / Page +",scope:"seq",keys:["[","]"],group:"Pattern",does:"Previous / next page",when:()=>S.ws==="seq"&&pages16()>1,run:e=>{const n=pages16();S.viewAll=false;S.page=(S.page+(e.key==="]"?1:-1)+n)%n;render()}});
Keys.bind({id:"delete",short:"Clear selected / Clear selected",scope:"seq song",keys:["Delete","Backspace"],group:"Pattern",does:"Clear the selected steps; with none selected nothing (the Clear key clears the page shown, ⌥Delete the pattern). Song: delete the row",when:()=>(S.ws==="song"||S.ws==="seq")&&S.recMode!=="step"&&S.recMode!=="live",
 run:()=>S.ws==="song"?songAction("del"):S.stepSel?secAction("clear"):toast(Modifiers.say("Nothing selected: ⌘-click or ⌘-drag steps first. The Clear key clears the page shown, ⌥Delete the whole pattern."))});
Keys.bind({id:"clear-pattern",short:"Clear pattern / Clear pattern",scope:"seq",keys:["Delete","Backspace"],mod:"alt",group:"All",does:"Pattern: clear the whole pattern: every track's notes, slides and locks (one undo step)",when:()=>S.ws==="seq",run:()=>clearPattern()});
Keys.bind({id:"clr-key-all",scope:"seq",area:"Tracks",keys:["Clear key"],mod:"alt",group:"All",does:"Click: clear the whole pattern, every track's notes, slides and locks (one undo step)"});
Keys.bind({id:"song-row",short:"Row − / Row +",scope:"song",keys:["ArrowLeft","ArrowRight"],group:"Song",does:"Previous / next row",when:()=>S.ws==="song",run:e=>{S.songSel=clamp(S.songSel+(e.key==="ArrowRight"?1:-1),0,S.song.length-1);render()}});
Keys.bind({id:"value-up-down",short:"Value + / Value −",scope:"any",keys:["ArrowUp","ArrowDown"],group:"Values",does:"A focused value, tempo or bar: one step (⇧: ×10, tempo: fine)"});
Keys.bind({id:"value-left-right",short:"Value − / Value +",scope:"any",keys:["ArrowLeft","ArrowRight"],group:"Values",does:"A focused value: one step"});
Keys.bind({id:"control-all",scope:"sound mix",area:"Values",keys:["drag a value"],mod:"alt",group:"All",does:"Control All: move that value on every synth track (an editor feature; the Monomachine has no such key)"});
Keys.bind({id:"mkey-prepare",scope:"any",area:"Tracks",keys:["M key"],mod:"shift",group:"Anywhere",does:"Click: prepare that track's mute (+ / X); applied when ⇧ is let go"});
Keys.bind({id:"ms-paint",scope:"any",area:"Tracks",keys:["drag M / S keys"],group:"Anywhere",does:"Mute (solo) or unmute every track the drag crosses, as the first key became"});
Keys.bind({id:"roll-chord",scope:"seq",area:"Roll",keys:["roll"],mod:"shift",group:"Pattern",does:"Click: a chord note on the step"});
Keys.bind({id:"roll-paint",scope:"seq",area:"Roll",keys:["roll"],group:"Pattern",does:"Click an empty step: a note there, as long as the Len key says; drag it up or down for its pitch, sideways to paint that note on every empty step crossed (the last one as long as the Len key says; one undo step)."});
Keys.bind({id:"roll-erase",scope:"seq",area:"Roll",keys:["roll"],mod:"alt",group:"Pattern",does:"Click: delete a note and the NOTE OFF that ends it, the earlier note runs on to the next trig or NOTE OFF, as on the machine (drag on: every step crossed loses its notes, one undo step), or a NOTE OFF on an empty step"});
Keys.bind({id:"roll-delete-note",scope:"seq",area:"Roll",keys:["note"],group:"Pattern",does:"Click a note: delete it (one undo step). Drag it: move it. To select it: ⌘-click (then ↑ / ↓ its pitch, ⇧ an octave)"});
Keys.bind({id:"lane-draw",scope:"seq",area:"Lock lane",keys:["lock lane"],group:"Pattern",does:"Drag over the bars: lock the lane's parameter on each step with a trig"});
Keys.bind({id:"lane-erase",scope:"seq",area:"Lock lane",keys:["lock lane"],mod:"alt",group:"Pattern",does:"Drag: erase locks"});
Keys.bind({id:"lane-clear-all",scope:"seq",area:"Lock lane",keys:["lock lane clear"],mod:"alt",group:"Pattern",does:"Click: clear every lock of the track (all its parameters)"});

/* a control surface: nothing selects on a drag but the text fields (the stylesheet has user-select none on the body,
   text on the fields); selectstart is refused outside them too (WebKit, the plug-in's engine) */
const textField=el=>!!el?.closest?.("input,textarea,select,[contenteditable]:not([contenteditable=false]),.selectable");
document.addEventListener("selectstart",e=>{if(!textField(e.target))e.preventDefault()},true);
document.addEventListener("dragstart",e=>{if(e.target.closest?.("img,svg,canvas")&&!e.target.closest?.("[draggable=true]"))e.preventDefault()},true);

/* BPM: drag or arrows */
/* wave 2, change on release (the TEMPO window's tick, or ⌥ held at the press): the LCD shows the drag, the tempo goes at the release */
let bpmHeld=false;	/* the tempo is dragged: renders wait for it (busyNow) */
(()=>{const b=$("#bpm");let d=null;b.addEventListener("pointerdown",e=>{if(tempoLocked())return;d={y:e.clientY,v:S.bpm,late:e.altKey||DeskTransport.delayed()};bpmHeld=true;b.setPointerCapture(e.pointerId)});
 const release=()=>{const was=d;d=null;bpmHeld=false;if(was&&was.late&&S.tempoDraft!=null){const v=S.tempoDraft;S.tempoDraft=null;setTempo(v)}else S.tempoDraft=null;showHeld()};
 b.addEventListener("pointermove",e=>{if(!d)return;if(e.buttons===0&&e.pointerType==="mouse"){release();return}const v=clamp(Math.round((d.v+(d.y-e.clientY)*(e.shiftKey?.1:.5))*10)/10,30,300);
  if(d.late){if(v!==S.tempoDraft){S.tempoDraft=v;renderTop()}return}S.bpm=v;if(HOST.tempo)HOST.tempo(S.bpm);renderTop();if(S.playing)restartClock()});
 /* the release may land outside the key (its capture lost) or never come: it holds renders (bpmHeld), so it ends on all of them */
 b.addEventListener("pointerup",()=>release());document.addEventListener("pointerup",()=>{if(d)release()});document.addEventListener("pointercancel",()=>{if(d)release()});
 document.addEventListener("pointermove",e=>{if(d&&e.buttons===0&&e.pointerType==="mouse")release()});addEventListener("blur",()=>{if(d)release()});b.addEventListener("keydown",e=>{const k={ArrowUp:1,ArrowDown:-1}[e.key];if(!k)return;e.preventDefault();if(tempoLocked())return;S.bpm=clamp(S.bpm+k*(e.shiftKey?.1:1),30,300);if(HOST.tempo)HOST.tempo(S.bpm);renderTop();if(S.playing)restartClock()})})();


/* ===== Engine status (from the MD Editor v48): the LCD says what the engine is doing; editing waits until it is ready ===== */
const ENG={...{norom:["NO ROM","off"],loading:["LOADING ROM","blink"],boot:["BOOTING OS","blink"],ready:["EMU OS 1.32B","on"],hwwait:["HW CONNECT","blink"],hwready:["HW MIDI","on"],hwnone:["HW NO MIDI","off"],error:["ROM ERROR","off"]},...HOST.engineLabels};
let engT=[];
/* Whether the machine takes input: machine.input when a host has said (S.input, set through
   setInput), as the MD page gates (V.input) -- not the engine label (S.eng), whose lifecycle map
   has no "takes input in hwLost" case and so used to disagree with the core. The standalone
   mockup has no host to call setInput, so S.input stays null and this falls back to the label. */
function engReady(){return S.input!=null?S.input:(S.eng==="ready"||S.eng==="hwready")}
function setInput(on){const v=!!on;if(S.input===v)return;S.input=v;refreshEngGate()}
/* the REC/PLAY keys and the "engwait" dimming follow engReady(), on any change that could move it */
function refreshEngGate(){const ready=engReady();document.querySelector(".lcdpanel").classList.toggle("engwait",!ready);document.body.classList.toggle("engwait",!ready);
 ["rec","play"].forEach(id=>{const k=document.getElementById(id);if(k)k.disabled=!ready})}
/* a host's words for what an engine state means: the label's tooltip */
function setEngineTip(st,tip){const e=ENG[st];if(!e||e[2]===tip)return;ENG[st]=[e[0],e[1],tip];if(S.eng===st)setEng(st)}
function setEng(st){S.eng=st;const[txt,led]=ENG[st],b=document.querySelector(".lcdeng"),l=document.getElementById("engled");if(!b)return;
 b.querySelector("span").textContent=txt;l.className="led "+(led==="on"?"on":led==="blink"?"on blink":"");
 refreshEngGate();
 /* P7: the start-up card over the whole window until the machine takes input; NO ROM and ROM ERROR are its first-run states */
 Boot.update({state:{norom:"missing",unsupported:"unsupported",loading:"loading",boot:"booting"}[st]||"ready",machine:"Monomachine",
  own:ENG.ready[0]==="NATIVE ENGINE"||(ENG.ready.length>2?false:undefined)});	/* a host's label has its words with it; before it the engine is not known */
 /* HW MIDI with no machine answering: a card over the dimmed workspace says what to do (deskBoot.js) */
 Boot.midi({state:{hwwait:"connecting",hwnone:"lost"}[st]||null,machine:"Monomachine",text:ENG[st][2]});
 const kn=$("#kitname"),sv=$("#save");if(kn)kn.textContent=st==="hwwait"?"—":kitName(S.kit);if(sv)sv.style.visibility=st==="hwwait"?"hidden":"";
 bootScreen(st==="boot");
 b.title=ENG[st][2]||(engReady()?"Engine: running. Click to switch emulator or hardware, or load another ROM.":"Engine: "+txt.toLowerCase()+". Editing starts when it is ready.")}
/* while BOOTING OS the LCD shows a firmware-style start-up screen (the text is the editor's, not a copy of the ROM's) */
let bootT=[];function bootScreen(on){if(HOST.bootScreen)return HOST.bootScreen(on);const el=$("#bootscr");if(!el)return;
 /* P7: the example boot's screen is drawn into the start-up card: the editor's own text, not the ROM's */
 if(on){let f=0;const tk=()=>{if(S.eng!=="boot")return;f++;const b=new Uint8Array(1024);const px=(x,y)=>{b[y*16+(x>>3)]|=0x80>>(x&7)};for(let x=0;x<128;x++){px(x,0);px(x,63)}for(let y=0;y<64;y++){px(0,y);px(127,y)}for(let x=10;x<Math.min(118,10+f*6);x++)for(let y=28;y<36;y++)px(x,y);Boot.lcd(b);bootT.push(setTimeout(tk,70))};tk()}
 if(!HOST.bootScreen)return;bootT.forEach(clearTimeout);bootT=[];el.classList.toggle("on",on);if(!on)return;$("#bsmk").textContent=S.plate==="mk1"?"SFX-60":"SFX-60 MKII";
 const steps=[["OS 1.32B · TESTING MEMORY",15],["BATTERY RAM · 128 KITS",40],["128 PATTERNS · 24 SONGS",65],[S.plate==="mk1"?"DSP · FACTORY WAVES":"DSP · 64 DIGIPRO WAVES",85],["STARTING SEQUENCER",100]];
 steps.forEach(([t,f],i)=>bootT.push(setTimeout(()=>{$("#bstxt").textContent=t;$("#bsbar").style.width=f+"%"},i*210)))}
function startEngine(kind){engT.forEach(clearTimeout);engT=[];if(S.playing)togglePlay();
 if(kind==="hw"){setEng("hwwait");engT.push(setTimeout(()=>{setEng("hwready");toast("Hardware mode: sound edits go out as CCs; pattern and song edits wait for SYSEX RECV")},900));return}
 setEng("loading");engT.push(setTimeout(()=>setEng("boot"),700));engT.push(setTimeout(()=>{setEng("ready");toast("Emulator ready: the real OS 1.32B is running")},1800))}
/* ===== Transport ===== */
let clock=null;
function tick(){const prev=S.step;S.step=(S.step+1)%S.len;ctlTick();if(S.step===0){const q=S.queued??chainWrap();if(q!=null){applyPattern(q);return}}stepShown(prev)}
/* the playhead, POSITION, the page LEDs and the lamps at S.step (the step before it was prev). B-036, as the Machinedrum
   Editor's B-014: per step only the soft playhead moves (#phcol, from cached geometry) and POSITION, the page LEDs and
   the tempo LED change; no step cell is marked (their glows repainted a column of cells every step), no canvas is
   redrawn (they draw no playhead), and following the playhead to another page rebuilds the sequencer only */
let stepPage=-1;
function stepShown(prev){if(S.step===prev)return;MutePads.step();Drums.step();const pp=Math.floor(S.step/16);
 if(pp!==stepPage){stepPage=pp;$$(".pl").forEach(b=>b.classList.toggle("plnow",+b.dataset.plp===pp&&S.playing))}
 if(S.follow&&S.ws==="seq"&&!S.viewAll&&pp!==S.page&&!laneDraw&&!menuOpen()){S.page=pp;followPage()}
 $("#tempoled").classList.toggle("on",S.step%4===0);setPos();queueMicrotask(movePH);
 if(S.ws==="perform"){const act=synthT().filter(i=>{const st=S.tracks[i].steps[S.step];return st&&!st.off&&st.a&&audible(i)&&(S.mode!=="poly"||more()||i===asgT())});flashTracks(act)}
 if(S.ws==="mix"&&S.playing&&S.step>=0)DeskTrig.light(synthT().filter(i=>{const st=S.tracks[i].steps[S.step];return st&&!st.off&&st.a&&audible(i)}));
 if((S.ws==="seq"||S.ws==="sound")&&S.playing&&S.step>=0){const own=side().filter(i=>{const st=trk(i).steps[S.step];return st&&!st.off&&(isMidiT(i)||st.a)&&audible(i)});railLamps(own);railLamps(fwdTargets(own).filter(i=>side().includes(i)),"trig2")}}
/* I-028 (Discord 2026-10-12): on Sequence and Sound a rail track's number lights while its trig plays (the step
   telemetry and the pattern, no audio), as the Perform page's lamps; every lamp of a step in one frame */
const RailLamps={due:null,off:new Map()};
/* I-031: cls "trig2" (a second colour) lights a track that plays because another track's trig forwards to it (the kit's
   Trig position, trigpos: the source's own trig makes the target play, and on to that track's own target) */
function railLamps(ts,cls="trig"){if(!ts.length)return;const first=!RailLamps.due;RailLamps.due=RailLamps.due||new Map();for(const i of ts)RailLamps.due.set(i+cls,[i,cls]);if(!first)return;
 requestAnimationFrame(()=>{const due=RailLamps.due;RailLamps.due=null;for(const[k,[i,c]]of due){const l=$(`#rail .th[data-sel="${i}"]`);if(!l)continue;l.classList.add(c);clearTimeout(RailLamps.off.get(k));RailLamps.off.set(k,setTimeout(()=>$(`#rail .th[data-sel="${i}"]`)?.classList.remove(c),110))}})}
function fwdTargets(own){const out=new Set();for(const i of own){let c=i;for(let h=0;h<16;h++){const j=isMidiT(c)?null:trk(c).trigpos;if(j==null||j===i||out.has(j))break;out.add(j);c=j}}return[...out].filter(j=>!own.includes(j)&&audible(j))}
/* the playhead's page while following: the sequencer only (renderPage's work for it), not the whole page */
function followPage(){const sl=$("#seqscroll")?.scrollLeft||0;renderSeq();const sc=$("#seqscroll");if(sc){sc.scrollLeft=sl;const l=$("#lanescroll");if(l)l.scrollLeft=sl}enhanceSelects($("#main"));movePH(false)}
function stepMs(){const m={"1X":1,"2X":2,"3/4X":.75,"3/2X":1.5}[S.mult];return 60000/S.bpm/4/m}
function restartClock(){if(HOST.ownsClock)return;clearInterval(clock);clock=setInterval(tick,stepMs())}
/* Soft playhead (as the MD Editor, v45): one ink-tinted column over the roll, the ENV/SLIDE/SWING
   rows and the lock lane that glides from step to step. It jumps without animation on a wrap, a
   page flip or a scroll, and fades out on stop. It lives on <body> in viewport coordinates, so the
   roll's and the lane's scrollers both carry it (movePH(false) on scroll and resize). */
let phX=null,phGeo=null;
/* the playhead's geometry, read once per layout (a render, a scroll, a resize: movePH(false)), not every step (B-036:
   no forced layout read per step) */
function phGeom(){const seq=$("#seq"),sc=$("#seqscroll");if(!seq||!sc)return null;if(phGeo&&phGeo.seq===seq)return phGeo;
 const v=sc.getBoundingClientRect(),top=(seq.querySelector(".nlane.big")||seq).getBoundingClientRect().top,
  lane=$("#lane"),under=lane&&lane.getClientRects().length?lane.getBoundingClientRect():null,
  end=Math.min(($("#tlanes")||seq).getBoundingClientRect().bottom,sc.getBoundingClientRect().bottom),bot=under?under.bottom:end,cols={};
 seq.querySelectorAll(".ruler .rul[data-s]").forEach(c=>{const r=c.getBoundingClientRect();cols[c.dataset.s]={left:r.left,right:r.right,width:r.width}});
 return phGeo={seq,v,top,bot,cols,gap:under&&under.top>end?[end-top+6,under.top-top]:null}}
function movePH(glide=true){let ph=document.getElementById("phcol");if(!glide){phGeo=null;stepPage=-1}
 const g=S.playing&&S.step>=0&&S.ws==="seq"?phGeom():null,r=g?g.cols[S.step]:null;
 if(!r){if(ph)ph.style.opacity="0";phX=null;return}
 if(!ph){ph=document.createElement("div");ph.id="phcol";ph.setAttribute("aria-hidden","true");document.body.appendChild(ph);phX=null}
 const v=g.v,top=g.top,bot=g.bot;
 const jump=!glide||phX==null||r.left<phX;
 ph.style.transition=jump?"opacity .15s":`transform ${Math.round(Math.min(stepMs()*.85,140))}ms cubic-bezier(.2,.7,.3,1),opacity .15s`;
 ph.style.width=r.width+"px";ph.style.top=(top-3)+"px";ph.style.height=(bot-top+6)+"px";ph.style.transform=`translateX(${r.left}px)`;
 /* two pieces, the grid and the lock lane: the lane's title and tools between them stay clear (the outline is 3 px wide) */
 const w=r.width+3,h=bot-top+9,q=g.gap;ph.style.clipPath=q?`path("M-3 -3H${w}V${q[0]}H-3ZM-3 ${q[1]}H${w}V${h}H-3Z")`:"";
 ph.style.opacity=r.right>v.left+1&&r.left<v.right-1?"1":"0";phX=r.left}
addEventListener("scroll",()=>{if(S.playing)movePH(false)},true);addEventListener("resize",()=>{if(S.playing)movePH(false)});
/* paused: the step the pause holds */
function setPos(){const at=S.playing&&S.step>=0?S.step:S.paused&&S.paused.step>=0?S.paused.step:-1;$("#pos").textContent=at>=0?String(Math.floor(at/16)+1).padStart(2,"0")+"."+String(at%16+1).padStart(2,"0"):"--.--"}
/* A host's transport (P6): the machine's step and whether it plays, shown. */
function setStep(step){if(step===S.step)return;const prev=S.step;S.step=step;stepShown(prev)}
/* B-104: paused, the step the machine holds (the key reaches it a moment after the click): POSITION and CONTINUE's step */
function setPausedStep(step){if(!S.paused||step<0||S.paused.step===step)return;S.paused.step=step;setPos()}
function setPlaying(on){if(S.playing===on)return;if(!on)jxStopRandom();S.playing=on;Drums.show();if(on)S.paused=null;if(!on){$$(".pl").forEach(b=>b.classList.remove("plnow"));$("#tempoled").classList.remove("on");$$(".ph").forEach(c=>c.classList.remove("ph"));S.step=-1}setPos();renderTop();redraw();movePH(false);markSongRow()}
function togglePlay(){if(HOST.togglePlay)return HOST.togglePlay();if(!S.playing&&S.eng&&!engReady())return;S.playing=!S.playing;clearInterval(clock);$$(".pl").forEach(b=>b.classList.remove("plnow"));$("#tempoled").classList.remove("on");$$(".ph").forEach(c=>c.classList.remove("ph"));if(S.playing){S.step=-1;tick();restartClock()}else S.queued=null;setPos();renderTop();redraw();movePH(false)}

/* ===== Render ===== */
/* The focused value keeps the focus across a render (its element is a new one then): its keys stay its own (↑ ↓ step
   it, the key map's promise), also when the machine's read-back of the step it just sent redraws the workspace. */
const FOCUS_KEYS=["g","n","t","i","l","gv"];
function focusedValue(){const el=document.activeElement,d=el&&el.dataset;if(!d||(d.g==null&&d.gv==null)||!el.closest("#main,.railfx"))return null;return FOCUS_KEYS.filter(k=>d[k]!=null).map(k=>`[data-${k}="${d[k]}"]`).join("")}
function render(){const f=focusedValue();renderPage();if(f){const el=(document.querySelector("#main "+f)||document.querySelector(".railfx "+f));if(el&&document.activeElement!==el)el.focus({preventScroll:true})}}
function renderPage(){closePicker();closeK();const sl=$("#seqscroll")?.scrollLeft||0;renderTop();{const m=(S.ws==="seq"||S.ws==="sound")&&S.side==="midi";S.sel=sideT(S.sel,m)}const full=["mix","perform","song","control"].includes(S.ws);
 $("#body").className="body "+(full?"full ":"")+"ws-"+S.ws;document.documentElement.classList.toggle("songpage",S.ws==="song");$("#rail").hidden=full;if(!full)renderRail();renderSub();
 ({control:renderControl,seq:renderSeq,sound:renderSound,mix:renderMix,perform:renderPerform,song:renderSong})[S.ws]();if(S.ws!=="perform")closeMap();
 const sc=$("#seqscroll");if(sc){sc.scrollLeft=sl;const l=$("#lanescroll");if(l)l.scrollLeft=sl}enhanceSelects($("#main"));if(S.learn)document.body.classList.add("learn");movePH(false);polyFollows();mixMetersSync();HOST.selected?.(asgT())}
/* 0.6 wave 9 (B-064): POLY plays the machine's track in focus; the synth track the person selects here (rail, Assign's
   1-6) is the one that plays it: a new selection while in POLY moves it (the host presses that TRACK key) */
/* the Multi envelope's "choose Multi trig" rings that key while pointed at (no :has(): macOS 12's WebKit) */
for(const[ev,on]of[["pointerover",true],["pointerout",false]])document.addEventListener(ev,e=>{if(e.target.closest?.(".menvto"))$('[data-pmode="multi"]')?.classList.toggle("ring",on)});
function polyFollows(){if(S.mode!=="poly"){S.polyT=null;return}
 /* the machine's track is not known yet (POLY read back, the focus still on its way): nothing pressed; a MIDI track
    selected: POLY stays where it is (MIDI tracks have no voices) */
 if(S.polyT==null||isMidiT(S.sel))return;const t=asgT();if(S.polyT===t)return;S.polyT=t;if(HOST.keyMode)HOST.keyMode("poly",t)}
function setPlate(v,quiet){S.plate=v;document.documentElement.dataset.plate=v;try{localStorage.setItem("mmeditor.plate",v)}catch(_){}
 if(quiet){}else if(v==="mk1"){const bad=S.tracks.filter(t=>MACH[t.m].mk2);if(bad.length)toast(`MKI: ${bad.map(t=>t.m).join(", ")} needs a MKII. It would load as nothing on a MKI.`);else toast("MKI: the light-blue LCD; no user waveforms, no DPRO-DDRW or DPRO-DENS.")}
 else if(v==="mk2")toast("MKII: the bluish-white LCD, plus user waveforms and the DigiPRO draw machines.");
 else if(v==="mk2d")toast("MKII DARK: the MKII on a black plate, as the Machinedrum Editor's.");
 render();redraw()}
/* the first time: dark where the computer is, as the Machinedrum Editor */
(()=>{let v=null;try{v=localStorage.getItem("mmeditor.plate")}catch(_){}if(!PLATES[v])v=matchMedia("(prefers-color-scheme: dark)").matches?"mk2d":"mk2";S.plate=v;document.documentElement.dataset.plate=v})();
document.fonts&&document.fonts.ready.then(()=>{if(S.ws==="seq"){fitLane();drawSlides()}redraw();alignLock()});
if(window.ResizeObserver)new ResizeObserver(()=>{if(S.ws==="seq"){fitLane();alignLock()}}).observe(document.getElementById("main"));
addEventListener("resize",()=>{if(S.ws==="seq"){fitLane();drawSlides();alignLock()}redraw()});

/* deep links: #ws=sound&t=3&dock=arp&plate=mk1&mode=multi */
(()=>{const q=new URLSearchParams(location.hash.slice(1));if(PLATES[q.get("plate")]){S.plate=q.get("plate");document.documentElement.dataset.plate=S.plate}if(q.get("ws"))S.ws=q.get("ws");if(q.get("side")==="midi")S.side="midi";{const k=sideT(q.get("t")?+q.get("t")-1:0,(S.ws==="seq"||S.ws==="sound")&&S.side==="midi"),t=trk(k)?k:0;S.sel=t;select(t)}if(q.get("dock"))S.dock=q.get("dock");if(q.get("mode"))S.mode=q.get("mode");if(q.get("mt"))S.multi.mode=+q.get("mt");if(q.get("all"))S.viewAll=true;autoRange(S.sel)})();
/* ===== The view's side for a host (P6) =====
   A host reads the view through values (never its state) and sets it through named setters; what
   its engine cannot do it says with disable(capability, reason). */
const NA_SEL={
 midiMutes:[6,7,8,9,10,11].flatMap(t=>[`[data-mute="${t}"]`,`[data-solo="${t}"]`,`[data-gmute="${t}"]`]).join(","),
 transport:"#play",playFrom:'[data-rowact="from"]',panic:'[data-mid="panic"]',poly:'[data-pmode="poly"]',multiTrig:'[data-set="mtmode"] button,[data-strk],[data-tim],#splitm',
 multiMap:'.maprow [data-mhi],.maprow select,.maprow .kselbtn,.maprow .pc,[data-mdel],[data-madd],[data-band],[data-mapopen]',
 portamento:'[data-set="port"] button',gridRecord:"#rec",chains:'[data-chainpad],[data-chain]',
 panelKeys:'[data-ga="dperase"]'};	/* 0.9 wave 2: the DigiPRO card's Erase is the machine's panel (HW MIDI: on the machine) */
const NA_CARD={multiMap:".mapsum"};	// a card that also says the reason in words
/* capabilities with no control of their own here: they say how the machine is read */
const NA_INFO=["recvSession","lcd","workingKitMemory","telemetry"];
const NA={},READING={pattern:new Set(),kit:new Set()},READ_NOTE="Still reading this slot from the machine.";
function markNa(){
 /* one routine for both editors (shared/deskCaps.js): this page's look is [data-na], and a card that says why */
 DeskCaps.mark({controls:NA_SEL,reason:cap=>NA[cap]||"",attr:"na",cards:NA_CARD,all:$$,one:$});
 for(const[kind,attr] of [["pattern","ps"],["kit","ks"]])for(const el of $$(`#libpop .${attr}[data-${attr}]`)){const miss=READING[kind].has(+el.dataset[attr]);
  if(miss!==(el.dataset.na==="1")){if(miss){el.dataset.na="1";el.title=READ_NOTE}else delete el.dataset.na}}}
let naQueued=false;
/* new controls only: POSITION and other words that change while it plays bring none */
new MutationObserver(l=>{if(!naQueued&&l.some(m=>[...m.addedNodes].some(n=>n.nodeType===1))){naQueued=true;queueMicrotask(()=>{naQueued=false;markNa()})}}).observe(document.body,{childList:true,subtree:true});
DeskCaps.guard({attr:"na",events:["pointerdown","click","change","wheel","keydown","dragstart"],say:t=>toast(t)});
function disable(cap,why){NA[cap]=why||"";markNa()}
function setReading(kind,slots){READING[kind]=new Set(slots);markNa()}
/* start with nothing: no example kit, pattern, song or mappings. machineOnly (an engine reset): only the machine's
   state goes (kit, pattern, song, slots, transport); the Control workspace (CC sources, links, MIDI track targets)
   is the page's and the plug-in's, and stays */
function startEmpty(machineOnly){applyKit({...clearedKit(),multi:S.multi});S.tracks.forEach(t=>t.name=machName(t.m));applyPat(emptyPat(16));S.song=[{type:"end"}];S.songSel=0;
 S.kits=Array.from({length:128},()=>({name:"",empty:true,data:null}));S.patInfo=Array.from({length:128},()=>({has:false,len:16}));S.patKit=Array(128).fill(0);S.patData={};S.workName="";
 S.kit=0;S.pat=0;S.queued=null;S.playing=false;S.step=-1;if(machineOnly)return;S.ctl.links=[];S.ctl.sources=S.ctl.sources.filter(x=>x.kind==="cc")}
function setPatternSlot(p,{data,kit,has,len}){S.patKit[p]=kit;S.patInfo[p]={has,len};if(p===S.pat)applyPat(data);else S.patData[p]=data}
function setKitSlot(k,{name,empty,data}){S.kits[k]={name,empty,data}}
/* ===== The machine's documents, shown (DESIGN-UNIFY.md 4.3-4.5, phase 1) =====
   A host's view of the documents (mmView.js: derived from the documents it holds, with the documents and the
   values the page sent over them until they are answered) reaches S here, and nowhere else: show(v) is the
   one writer of S's document members. A member the view does not have yet (undefined) is left as it is; one
   equal to what was shown last is not written again, so a gesture under way keeps its objects and its value
   (what it sent is what the view shows anyway). What is written is a copy: S is the gestures' to change, the
   view never is. all: write every member again (a reset, an edit that was not taken). The drawing waits while
   a gesture or a menu is open (a render would close a menu under the person) and comes with the next show
   once they are closed; the state itself is always current. The mutes are the machine's unless a solo holds
   that the page mutes for (S.soloByEngine: our own engine keeps it beside them). */
let SHOWN={},showLater=false;
const KIT_F=["m","name","v","lev","out","inp","trigpos","port","leg","assign"],MIDI_KIT_F=["v","cc","ch","name"],SEQ_F=["steps","slide","swing","arp","tr"];
const isSet=x=>x instanceof Set,isMap=x=>x instanceof Map;
function sameV(a,b){if(a===b)return true;if(a==null||b==null||typeof a!=="object"||typeof b!=="object")return false;
 if(isSet(a)||isSet(b))return isSet(a)&&isSet(b)&&a.size===b.size&&[...a].every(x=>b.has(x));
 if(isMap(a)||isMap(b))return isMap(a)&&isMap(b)&&a.size===b.size&&[...a].every(([k,x])=>b.has(k)&&sameV(x,b.get(k)));
 if(Array.isArray(a)!==Array.isArray(b))return false;const ka=Object.keys(a),kb=Object.keys(b);return ka.length===kb.length&&ka.every(k=>sameV(a[k],b[k]))}
function copyV(x){if(isSet(x))return new Set(x);if(isMap(x))return new Map([...x].map(([k,y])=>[k,copyV(y)]));if(Array.isArray(x))return x.map(copyV);
 if(x&&typeof x==="object")return Object.fromEntries(Object.entries(x).map(([k,y])=>[k,copyV(y)]));return x}
function show(v,all){
 if(all)SHOWN={};
 let doc=false,top=false,seq=false;
 if(v){const was=SHOWN;SHOWN=v;
  /* o[k] = a copy of x, unless the view has none or showed the same last time */
  if(v.tracks&&setSynthTracks(v.tracks.length>6?16:6)){SHOWN=was;show(v,true);return}
  const put=(o,k,x,y)=>{if(x===undefined||sameV(x,y))return false;o[k]=copyV(x);return true};
  for(const[k,f] of [["tracks",[...KIT_F,...SEQ_F]],["second",KIT_F],["midi",[...MIDI_KIT_F,...SEQ_F]]])if(v[k])v[k].forEach((x,t)=>{const y=was[k]?.[t]||{};for(const n of f)if(put(S[k][t],n,x[n],y[n])){doc=true;if(SEQ_F.includes(n))seq=true}});
  for(const k of["len","mult","swingAmt","patTrn","locks"])if(put(S,k,v[k],was[k])){doc=true;seq=true}
  for(const k of["multi","menv","routing","plays","perTrack"])if(put(S,k,v[k],was[k]))doc=true;
  if(put(S,"glob",v.glob,was.glob)&&GP.open)drawGlobal();
  if(put(S,"workName",v.workName,was.workName))top=true;
  for(const k of["pat","kit","queued","bpm","hostTempo"])if(put(S,k,v[k],was[k]))top=true;
  if(v.kitState!==undefined&&v.kitState!==was.kitState){setKitState(v.kitState);top=true}
  if(v.patSlot&&!sameV(v.patSlot,was.patSlot)){S.patKit[v.patSlot.p]=v.patSlot.kit;S.patInfo[v.patSlot.p]={has:v.patSlot.has,len:v.patSlot.len}}
  if(put(S,"song",v.song,was.song)||v.song!==undefined&&v.songSlot!==was.songSlot){S.songSlot=v.songSlot;S.songSel=Math.min(S.songSel||0,S.song.length-1);doc=true}
  if(put(S,"songs",v.songs,was.songs)&&S.ws==="song")doc=true;	/* the song slots' names are on the Song page only: the 24 songs read at the start redraw no other */
  if(put(S,"mmap",v.mmap,was.mmap)){S.mmapSel=Math.min(S.mmapSel||0,S.mmap.length-1);doc=true}
  /* the machine's own mutes (by track number; null: not known). The machine can come before the kit: T7-T16 are not there
     yet then, and get theirs when they are, since setSynthTracks shows the whole view again */
  const solo=allTr().some(x=>x.solo);
  if(v.mutes&&solo&&!S.soloByEngine&&songRowNow()>=0&&String(v.mutes)!==String(was.mutes))soloHold();
  if(v.mutes&&(!solo||S.soloByEngine))v.mutes.forEach((m,i)=>{if(m!=null&&trk(i)&&m!==was.mutes?.[i]&&!!trk(i).mute!==m){trk(i).mute=m;doc=true}});
  /* POLY is the machine's audio mode; the keyboard's other modes are the page's */
  if(v.poly!=null&&v.poly!==was.poly){const m=v.poly?"poly":S.mode==="poly"?"normal":S.mode;if(m!==S.mode){S.mode=m;doc=true}}
  if(v.polyVoices!=null&&v.polyVoices!==S.polyVoices){S.polyVoices=v.polyVoices;if(S.mode==="poly")doc=true}
  /* 0.6 wave 9: POLY's track is the machine's track in focus. The page follows it (a reload, POLY or TRACK pressed on
     the machine, a refused move): its track is selected, and nothing is pressed for it (polyFollows) */
  if(S.mode==="poly"&&v.focus!=null&&trk(v.focus)&&v.focus!==S.polyT){S.polyT=v.focus;if(asgT()!==v.focus)S.sel=isMidiT(S.sel)&&(S.ws==="seq"||S.ws==="sound")?sideT(v.focus,true):v.focus;doc=true}
  if(doc)pruneLocks();
  if(seq)autoRange(S.sel)}
 if(top)renderTop();
 if(!doc&&!showLater)return;
 if(busyNow()){showLater=true;return}
 showLater=false;render();drawLib()}
/* busy: a gesture, or a menu open (a render would close it under the person: the drawing waits for it, as for a drag).
   1.0: also a GEN or MUTATE value dragged (gvDrag), the tempo dragged (bpmHeld), the rotate presses while Alt is down
   (rotHold) and a run of wheel notches on a lock (wheelHeld): each draws its own change in place, and a document that
   lands meanwhile would rebuild the grid at every one (the 1.0 review: about 50 % WebContent on the MD page) */
const busyNow=()=>{try{return !!(S.genEnding||drag||laneDraw||rollDrag||selDrag||active||arpDrag||l2drag||joyDrag||splitDrag||cord||kbDown||gvDrag||bpmHeld||rotHold||wheelHeld())||menuOpen()}catch(_){return false}};
/* the render a gesture held (showLater) once it ends: the gestures that draw in place call it at their end */
function showHeld(){if(showLater&&!busyNow()){showLater=false;render();drawLib()}}
/* RECORD as the machine is in it: "off" | "grid" | "live" | "step" (wave 7: STEP RECORDING, at = the step the next note
   writes, -1 unknown). S.rec: the notes played are recorded (LIVE RECORDING), what the edits that must wait ask. */
function setRecord(mode,at=-1){const was=S.recMode;S.recMode=mode;S.rec=mode==="live";document.body.classList.toggle("liverec",S.rec);S.stepAt=mode==="step"?at:-1;if(mode!=="step")S.stepT=null;if(mode!=="live")eraseUp();
 if(was!==mode)renderTop();else if(mode==="step")stepDraw();
 const b=$("#rec");if(b)b.title=mode==="step"?"STEP RECORDING: play a note to write the step under the cursor. → a rest, ← back, Delete clears the step. Click (or Esc): done.":mode==="live"?"LIVE RECORDING: play the keyboard; the notes are recorded to the nearest step. Hold Delete to erase the selected track's notes as they play. Click to stop recording.":mode==="grid"?"GRID RECORDING: the machine's TRIG keys write steps. Click to leave.":"Live recording: the notes you play are recorded; stopped, the pattern starts too (Alt+Space). ⇧-click (stopped): step recording."}
/* an engine state's LCD label: [text, led "on" | "blink" | "off", tooltip] */
function setEngineLabel(st,label){ENG[st]=label;if(S.eng===st)setEng(st)}
/* a host's engine map ([{id, label, available, reason}]) in the engine menu, before the menu's own entries */
function setEngines(list,current){const sel=$("#engsel");if(!sel)return;const own=["audio","global","rom","file-open","file-save","file-save-as","import","export","reset","extras","memoryKeep","followPlayed","autoReceive","plate"];
 for(const o of [...sel.options])if(!own.includes(o.value)&&!list.some(e=>e.id===o.value))o.remove();
 const first=[...sel.options].find(o=>own.includes(o.value))||null;
 for(const e of list){let o=sel.querySelector(`option[value="${e.id}"]`);if(!o){o=document.createElement("option");o.value=e.id}sel.insertBefore(o,first);o.textContent=e.label;o.disabled=!e.available;o.title=e.available?"":e.reason||""}
 if(current){sel.value=current;S.engine=current}}
/* EXTRA EFFECTS as the machine document says it (capabilities): the menu, and what the Kit and Control pages show */
function setExtras(caps){const was=JSON.stringify([ExtraFx.on(S.caps),ExtraFx.used(S.caps)]);S.caps=caps;ExtraFx.entry(caps);
 if(JSON.stringify([ExtraFx.on(caps),ExtraFx.used(caps)])!==was&&(S.ws==="sound"||S.ws==="control"))render()}
/* I-024: the engine menu's KEEP MEMORY as the host says ({keep, available, saved, note}), only where the host keeps a
   machine memory file (doc/modern-ux/DESIGN-machine-memory.md); RESET MACHINE… offers starting from factory memory (S.mem) */
function setMemory(m){S.mem=m;const k=document.querySelector('#engsel option[value="memoryKeep"]');if(!k)return;
 k.hidden=!m.available;k.textContent="KEEP MEMORY: "+(m.keep?"ON":"OFF");k.dataset.saved=m.saved?"1":"0";
 k.title=m.note||(m.keep?"New sessions without a DAW project start with what you saved on the machine. Click to turn it off.":"New sessions start from factory memory. Click to keep what you save on the machine for new sessions.")}
/* I-003: the engine menu's FOLLOW PLAYED TRACK as the host says (on / off); shown once the host has said. The host
   selects the track a MIDI controller played (selectTrack: the click on a track) */
function setFollow(on){const k=document.querySelector('#engsel option[value="followPlayed"]');if(!k)return;
 k.hidden=false;k.textContent="FOLLOW PLAYED TRACK: "+(on?"ON":"OFF");
 k.title=on?"The selected track follows the last track played from a MIDI controller. Click to turn it off.":"Click to make the selected track follow the last track played from a MIDI controller."}
/* I-070: the engine menu's AUTO RECEIVE as the host says (on / off; shown once the host has said; hw: the real machine
   needs its own SYSEX RECV, so the entry says it does nothing there) */
function setAutoReceive(on,hw){const k=document.querySelector('#engsel option[value="autoReceive"]');if(!k)return;
 k.hidden=false;k.textContent="AUTO RECEIVE: "+(on?"ON":"OFF");
 k.title=(hw?"Hardware MIDI: open SYSEX RECV on the machine yourself; this switch acts on the emulator. ":"")+(on?"A kit, pattern, song or global dump from the DAW's MIDI goes to the machine through SYSEX RECV, as IMPORT SYSEX sends it. Click to turn it off.":"Off: as on the hardware, the Monomachine takes a dump from MIDI only on GLOBAL › FILE › SYSEX RECV. Click so that a kit, pattern, song or global dump from the DAW lands by itself.")}
/* I-003: the host's selectTrack: at most one selection per frame (the last note's track); a question open or LEARN
   waiting for its note leaves the selection where it is */
const FOLLOW={t:0,raf:0};
function followSelect(t){FOLLOW.t=t;if(FOLLOW.raf)return;FOLLOW.raf=requestAnimationFrame(()=>{FOLLOW.raf=0;
 if(FOLLOW.t===S.sel||!$("#dlg").hidden||GP.learn!=null)return;
 /* a MIDI track is on the rail's other side */
 S.side=isMidiT(FOLLOW.t)?"midi":"int";select(FOLLOW.t)})}
/* the AUDIO / MIDI entry of the engine menu: only where the host has the devices (a standalone) */
function setAudioEntry(on){const o=document.querySelector('#engsel option[value="audio"]');if(o)o.hidden=o.disabled=!on;Boot.midiRefresh()}
/* the app sources and their links as the host's engine took them (ctlSetup() shape); the knob rows stay */
function setCtlSetup({sources,links}){const cc=S.ctl.sources.filter(x=>x.kind==="cc"),old=S.ctl.sources,ids=new Set(sources.map(x=>x.id));
 S.ctl.sources=[...cc,...sources.map(x=>({...x,val:old.find(o=>o.id===x.id)?.val??64}))];
 /* only links from the app sources: a link from any other id (an old page's knob link) is left out, the plug-in's mappings are the knob rows' */
 S.ctl.links=links.filter(l=>ids.has(l.src));
 if(!srcById(S.ctl.sel))S.ctl.sel=S.ctl.sources[0]?.id;if(S.ws==="control")render()}
/* the app sources as the host's engine runs them: their values ({id: 0-127}) and the CC rate */
function setModulation({values,ccPerSecond}){for(const sr of S.ctl.sources)if(values[sr.id]!=null)sr.val=values[sr.id];S.ctl.rate=ccPerSecond;if(S.ws==="control")ctlRefresh()}
const copy=o=>JSON.parse(JSON.stringify(o));
/* a host's own LCD picture: the machine's screen, 128 x 64, one bit a pixel in rows of 16 bytes
   (a Uint8Array); null: back to the editor's fields, cross-faded */
let lcdFadeT=0;
function setLcd(bits){const el=$("#bootscr");if(!el)return;clearTimeout(lcdFadeT);
 /* P7: the firmware's screen goes to the start-up card; the header's LCD stays itself */
 if(bits&&bits.length>=1024){Boot.lcd(bits);return}
 if(bits&&bits.length>=1024){let c=el.querySelector("canvas.fwlcd");if(!c){c=document.createElement("canvas");c.className="fwlcd";c.width=128;c.height=64;el.appendChild(c)}
  const g=c.getContext("2d"),cs=getComputedStyle(el);g.fillStyle=cs.getPropertyValue("--lcd").trim()||"#b7c79a";g.fillRect(0,0,128,64);g.fillStyle=cs.getPropertyValue("--ink").trim()||"#1d2a1a";
  for(let y=0;y<64;y++)for(let xb=0;xb<16;xb++){const b=bits[y*16+xb];if(b)for(let k=0;k<8;k++)if(b&(0x80>>k))g.fillRect(xb*8+k,y,1,1)}
  el.classList.remove("fading");el.classList.add("on","fw");return}
 if(!el.classList.contains("fw"))return;el.classList.add("fading");lcdFadeT=setTimeout(()=>el.classList.remove("on","fw","fading"),460)}
const dialogOpen=()=>!$("#dlg").hidden;
/* the firmware screen (an ask with class "first" and the firmware text) closes when the host has a firmware again */
/* the firmware runs: the no-ROM screen goes, shown or still waiting behind another dialog (only it: the SYSEX RECV
   steps share its look, so the dialog is named by its key, Dlg in deskModal.js) */
function closeFirmwareDialog(){Dlg.drop("firstRun")}
/* SysEx import and export: the host's file dialogs and document writes; the example shows a pretend file */
Syx.host={machine:"Monomachine",factory:true,samples:false,ownEngine:()=>S.eng==="ready"&&S.engine==="own",
 choose:()=>{if(HOST.syxChoose)return HOST.syxChoose();Syx.preview({ok:true,file:"example.syx",model:"Monomachine",fullBackup:false,problemCount:0,problems:[],items:{kit:[{slot:0,name:"SUPERWAVES",overwrites:true}],pattern:[{slot:0,name:"A01",kit:0,overwrites:true}],song:[],global:[]}})},
 start:(k,s,o)=>{if(HOST.syxStart)return HOST.syxStart(k,s,o);Syx.progress({phase:"done",done:2,total:2,running:false,text:"2 imported (example).",report:{taken:2,items:[]}})},
 stop:()=>{if(HOST.syxStop)return HOST.syxStop()},
 /* 0.6 (wave 6): SPECIFIC place, the export's kinds and ranges (DigiPRO waveforms too), Reset machine… (empty; factory
    from a second Monomachine started from the ROM since 0.9.1) */
 place:p=>{if(HOST.syxPlace)return HOST.syxPlace(p);Syx.preview({ok:true,file:"example.syx",model:"Monomachine",place:p,items:{kit:[{slot:p.kit??0,from:p.kit?0:undefined,name:"SUPERWAVES",overwrites:!p.kit}],pattern:[{slot:p.pattern??0,from:p.pattern?0:undefined,name:"A01",kit:0,overwrites:!p.pattern}],song:[],global:[]}})},
 exportInfo:()=>{if(HOST.syxExportInfo)return HOST.syxExportInfo();Syx.exportInfo({type:"syxExportInfo",model:"Monomachine",kinds:{kit:{slots:128,held:128,used:8,first:0,last:7},pattern:{slots:128,held:128,used:8,first:0,last:7},song:{slots:24,held:24,used:3,first:0,last:2},global:{slots:8,held:8,used:8,first:0,last:7},wave:{slots:64}},playing:{pattern:0,kit:0}})},
 exportSave:r=>{if(HOST.syxExport)return HOST.syxExport(r);toast("In the app: a save dialog, then "+(r.playing?"the "+r.playing.join(" and the ")+" playing now":r.kinds?r.kinds.join(", "):"every document")+" as one .syx.")},
 reset:h=>{if(HOST.machineReset)return HOST.machineReset(h);toast("In the app: the "+h+" reset runs in the SysEx panel (example).")},
 memory:()=>S.mem||null,factoryMemory:()=>{if(HOST.memory)HOST.memory("factory")},
 ask:(h,b)=>ask(h,b),say:t=>toast(t)};
/* the start-up card's keys: the host's native file chooser and ROM folder (the ROM stays on this computer); the
   example pretends an install */
Boot.host={chooseRom:()=>{if(HOST.chooseRom)return HOST.chooseRom();Boot.rom({ok:true,text:"\u2713 Monomachine OS 1.32B found (example)"});setTimeout(()=>startEngine("emu"),900)},
 revealRom:()=>{if(HOST.revealRom)return HOST.revealRom();toast("In the app: the ROM folder opens in Finder.")},
 recheck:()=>{if(HOST.recheck)return HOST.recheck();startEngine("emu")},
 removeRom:i=>{if(HOST.removeRom)return HOST.removeRom(i)},useRom:n=>{if(HOST.useRom)return HOST.useRom(n)},say:t=>toast(t)};
/* the editor's menu (a host's): right-click anywhere the page has no menu of its own (DeskMenu.wantsEditor, I-008) */
document.addEventListener("contextmenu",e=>{if(!HOST.menu||!DeskMenu.wantsEditor(e))return;e.preventDefault();HOST.menu(e.clientX,e.clientY)});
window.MMView={
 /* values */
 audible,mutedFor,more,soloed:()=>allTr().some(x=>x.solo),engReady,asgT,tLabel,noteName,pname,machName,kitName,
 gated:()=>Object.keys(NA_SEL),
 busy:busyNow,
 sel:()=>S.sel,mode:()=>S.mode,playing:()=>S.playing,step:()=>S.step,tempo:()=>S.bpm,engineState:()=>S.eng,kitState:()=>S.kitState,
 learnTarget:()=>S.learn&&S.learnT?{...S.learnT}:null,learning:()=>!!S.learn,ctlSetup,
 /* setters */
 /* the machine's documents: show(view) is the one writer of S's document members (DESIGN-UNIFY.md phase 1); the
    library's other slots keep their own cheap setters; setTempo is the BPM gesture's own write (the self-test's) */
 show,startEmpty,setPatternSlot,setKitSlot,setReading,setSolo,setTempo:bpm=>{S.bpm=bpm},
 setInput,setPlaying,setStep,setPausedStep,setSongRow:r=>{S.songRow=r;markSongRow()},
 setSongSteps:n=>{S.songSteps=n;const st=document.getElementById("arrstate");if(st&&st.textContent!==arrState())st.textContent=arrState()},
 setEng,dlgOpen:()=>!$("#dlg").hidden,setEngineLabel,setEngineTip,setEngines,setAudioEntry,setExtras,setMemory,clearLearnTarget:()=>{S.learnT=null},setMapping,setLearn,setModulation,setCtlSetup,disable,
 setRecord,setRecLock,
 setFollow,setAutoReceive,selectTrack:followSelect,setLcd,setKeyDown,setMidiHeld,setPst,closeFirmwareDialog,bootRom:r=>Boot.rom(r),bootInstalled:o=>Boot.showInstalled(o),syxPreview:m=>Syx.preview(m),syxProgress:m=>Syx.progress(m),syxExported:m=>Syx.exported(m),syxExportInfo:m=>Syx.exportInfo(m),
 /* calls */
 render,renderTop,drawLib,toast,ask,redraw,movePH,setPos,flashTracks,goWs,clickStep,autoRange,kitSave,
 redrawAudio:()=>{if(AP.open)drawAudio()},audioLevel,audioStats,openAudio,mixLevels,mixMetersAgain,mixMeterState,setWaves,setWaveFile,setSounds:m=>Presets.take(m)};
/* the view gives exactly the seam's members (53-seam.js) */
{const have=Object.keys(window.MMView),odd=[...MM_SEAM.view.filter(k=>!have.includes(k)),...have.filter(k=>!MM_SEAM.view.includes(k))];if(odd.length)console.warn("MMView and 53-seam.js differ: "+odd.join(", "))}
/* The self-tests (a diagnostics build's bundle sets window.MMDiagnostics before this script) play the
   user through the view's state and run the panel's own test; a release page exports neither. */
if(window.MMDiagnostics)Object.assign(window.MMDiagnostics,{S,audioSelfTest});
setMapping(!window.MMHost);render();if(HOST.start)HOST.start();else startEngine("emu");{const lb=new URLSearchParams(location.hash.slice(1)).get("lib");if(lb)setTimeout(()=>openLib(lb),2000)}
