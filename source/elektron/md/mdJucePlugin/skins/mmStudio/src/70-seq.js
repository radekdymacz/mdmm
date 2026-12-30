
/* ===== Sequence (synth tracks) and MIDI SEQ (MIDI tracks) =====
   One object per step: a trig that carries its pitch (or chord), its NOTE OFF type,
   its envelope trig flags and its parameter locks. The overview shows every track;
   the note lane edits the selected track's trigs by pitch. What a trig has besides its note (the envelopes it fires,
   slide, swing, locks; a trigless trig; a NOTE OFF) is a small mark on it in the roll, set in the step menu (2026-10-12,
   Radek: "needs to be simple to use"). The MIDI sequencer is its own workspace with the same editor (its VEL row under the roll). */
S.page=0;S.viewAll=true;S.follow=false;S.dock="locks";	/* P7: all steps by default; PAGE pages, ALL goes back */
const pages16=()=>Math.ceil(S.len/16);
function vis(){if(S.viewAll)return[0,S.len];S.page=Math.min(S.page,pages16()-1);return[S.page*16,Math.min(S.len,S.page*16+16)]}
function steps(){const[a,b]=vis();return Array.from({length:b-a},(_,k)=>a+k)}
/* ALL shows 64 steps in the width: columns may shrink below 18 px there (no horizontal scroll at 1280 px).
   One 50 px gutter on the LEFT of every row, as a DAW's piano roll: the roll's keys, the A F L name, the lock lane's scale and the dock panels' scale all sit in it, so the step columns line up. */
function cols(){return`50px repeat(${steps().length},minmax(${S.viewAll?0:18}px,1fr))`}
const gapC=s=>s%16===0&&s!==vis()[0]?"gap":"";
/* MD Editor Sequence layout: rail = tracks + SYNTH/MIDI + lock parameter; main = page keys, ruler,
   ONE piano roll for the selected track (the height of the MD's 16-row grid; a trig's marks on its note), a MIDI
   track's VEL row, lock lane. */
const ROLL_H=16*28+15*3;
function th(t){const tr=trk(t),pt=S.polyT??S.sel,polyOff=S.mode==="poly"&&!more()&&t!==pt&&!isMidiT(t),chord=S.mode==="poly"&&t===pt&&!isMidiT(t);/* the chord badge is never cut: on the narrow rail the machine gives up its family name */return`<div class="th ${t===S.sel?"sel":""} ${S.ws==="seq"&&S.marks?.has(t)?"marked":""} ${trackSel(t)} ${audible(t)?"":"off"} ${polyOff?"poly-off":""}" data-sel="${t}">
 <div class="threw"><div class="sw"></div><div class="n ${isMidiT(t)?"fill":""}">${isMidiT(t)?tLabel(t):placeT(t)+1}</div><div class="nm" title="${polyOff?"Silent in POLY":S.mode==="poly"&&t===pt?`POLY: ${polyN()} voices`:tr.name}"><b title="${isMidiT(t)?"MIDI channel "+tr.ch:tr.m}">${isMidiT(t)?"CH"+String(tr.ch).padStart(2,"0"):chord&&S.ws==="seq"?tr.m.split(/[-+]/).pop():tr.m.replace("SWAVE-","SW-")}</b>${chord?`<em class="x6">×${polyN()}</em>`:""}</div>
 <button class="ms m ${ARMED.has(t)?"prep":""}" ${ARMED.has(t)?`data-prep="${ARMED.get(t)?"X":"+"}"`:""} data-mute="${t}" aria-pressed="${tr.mute}" aria-label="Mute ${tLabel(t)}">M</button><button class="ms s" data-solo="${t}" aria-pressed="${tr.solo}" aria-label="Solo ${tLabel(t)}">S</button>${S.ws==="seq"?`<button class="ms g${genIsKept(t)?" kept":""}" data-genopen="${t}" aria-label="GEN, ${tLabel(t)}" title="GEN: generate this track · ⌘-click: keep on ⌥R all${genIsKept(t)?" (kept now)":""}"><svg viewBox="0 0 16 16" aria-hidden="true"><rect x="2.5" y="2.5" width="11" height="11" rx="2.5"/><circle cx="5.6" cy="5.6" r=".9"/><circle cx="10.4" cy="5.6" r=".9"/><circle cx="8" cy="8" r=".9"/><circle cx="5.6" cy="10.4" r=".9"/><circle cx="10.4" cy="10.4" r=".9"/></svg><svg class="lk" viewBox="0 0 12 12" aria-hidden="true"><rect x="1.5" y="5.5" width="9" height="6" rx="1" fill="currentColor" stroke="none"/><path d="M3.5 5.5V4a2.5 2.5 0 0 1 5 0v1.5" fill="none" stroke="currentColor" stroke-width="1.6"/></svg></button>`:""}</div></div>`}
const pageKeys=()=>pageSeg(pages16(),S.page,!!S.viewAll,!!S.follow);
function lockPicker(t){const midi=isMidiT(t),list=pagesOf(t),d=dockOf(t);if(!list.includes(S.lanePage))S.lanePage=list[0];
 return`<div class="railparams ${d==="locks"?"":"dockrail"}"><div class="rphead"><span class="cap">${DOCKN[d]}</span></div><div class="pagetabs" role="group" aria-label="DATA page">${midi?`<button data-lpage="MID" aria-pressed="true" style="grid-column:1/-1"><i class="led"></i>MIDI PAGE</button>`:PAGES.map(p=>{const n=trackLockPids(t).filter(x=>x.startsWith(p+".")).length;return`<button data-lpage="${p}" aria-pressed="${S.lanePage===p}" aria-label="${PAGEN[p]}${n?", "+n+" locked":""}"><i class="led ${n&&S.lanePage!==p?"g on":""}"></i>${p}</button>`}).join("")}</div>
  <div class="pkcol">${pnames(t,S.lanePage).map((nm,i)=>{if(!nm)return`<span class="pk empty"></span>`;const pid=S.lanePage+"."+i,lm=S.locks.get(lkKey(t,pid)),n=lm?.size||0,gh=lm?[...lm.keys()].filter(x=>{const q=trk(t).steps[x];return !q||q.off}).length:0;return`<button class="pk ${n?"has":""}" data-lane="${pid}" aria-pressed="${pid===S.lane}" title="${valueName(S.lanePage,i,t)||nm}: ${n?n+" locked step"+(n>1?"s":"")+(gh?` (${gh} on steps without a trig)`:""):"no locks yet"}"><span class="pkn">${nm}</span>${n?`<i>${n}</i>`:""}</button>`}).join("")}${Array.from({length:8-pnames(t,S.lanePage).length},()=>`<span class="pk empty"></span>`).join("")}</div>${d==="locks"?"":`<div class="dockkeys" id="dockkeys">${dockKeys(t,d)}</div>`}</div>`}
/* B-120: a solo silences every other track, also those of the side the rail does not show; each side's key says when
   a solo holds on its tracks (S), so the M keys on the other side are not taken for dead */
function sideSw(){const so=ts=>ts.some(x=>x.solo),sign=on=>on?`<b class="sosign" aria-label="a solo holds here">S</b>`:"",tip=on=>on?". S: a solo holds on one of them, so every other track is silent":"";
 return`<div class="sidesw" role="group" aria-label="Sequencer side"><button data-side="int" aria-pressed="${S.side!=="midi"}" title="The ${more()?"sixteen":"six"} synth tracks${tip(so(S.tracks))}"><i class="led"></i>Synth${sign(so(S.tracks))}</button><button data-side="midi" aria-pressed="${S.side==="midi"}" title="The six MIDI sequencer tracks (FUNCTION + TRIG SELECT on the machine)${tip(so(S.midi))}"><i class="led"></i>MIDI${sign(so(S.midi))}</button></div>`}
function renderRail(){const r=$("#rail"),withSide=S.ws==="seq"||S.ws==="sound";
 const anyMs=allTr().some(x=>x.mute||x.solo);
 r.classList.toggle("sixteen",more()&&S.side!=="midi");document.body.classList.toggle("sixteen",more());r.innerHTML=`<div class="railhead">Track${muteKey()}<button class="iconkey allon" id="allon" ${anyMs?"":"disabled"} title="Unmute and unsolo every track (0)">M/S off</button>${withSide&&more()?sideSw():""}</div>`+side().map(th).join("")+(withSide&&!more()?`<div style="margin-top:4px">${sideSw()}</div>`:"")+(S.ws==="seq"?lockPicker(S.sel):"");altLabels()}
function rowStatus(t){const tr=trk(t),arp=tr.arp.MODE>0,trn=tr.tr.TRACK-64;return[arp?"ARP":"",!isMidiT(t)&&tr.tr.SCALE?["","FIX","MAJ","MIN"][tr.tr.SCALE]:(trn?(trn>0?"+":"")+trn:"")].filter(Boolean).join(" ")}
const ROLL_TIP=t=>`${tLabel(t)} notes. Click an empty place: a note of ${drawLen(t)===S.rollLen?MmRoll.say(S.rollLen):"to the next trig (the arpeggiator is on: no NOTE OFF, as a TRIG key writes it)"} (drag sideways paints) · drag a note's end: its length (new notes get it too; a ${isMidiT(t)?"MIDI note's LEN, 6 a step":"NOTE OFF where it ends"}) · drag a note: up or down its pitch, sideways to move it · shift-click adds a chord note · alt-click deletes a note (the earlier note runs on to the next trig or NOTE OFF), or sets a NOTE OFF on an empty step · ⌘-click or ⌘-drag selects steps · right-click: the step menu · scroll = pitch${isMidiT(t)?"":" · the keys on the left play the note"}${(()=>{const a=trk(t).arp;return a.MODE&&a.SPD?` · light notes: what the arpeggiator plays${a.PLAY===4?" (random order: outlined, the pitches vary)":""}`:""})()}`;
/* ===== Values while live recording (as the MD Editor's): the firmware locks the step that plays when a value arrives (CC; a
   step without a trig gets a trigless lock); the plug-in names it (machine.desk.recLock: track, page.value, step) and
   the trig row's cell and the lock lane's bar show it until the read-back brings the real lock. ===== */
let recLockKey="";
function markRecLock(){$$(".lkpend").forEach(c=>c.classList.remove("lkpend"));const l=S.recLock;if(!l||S.ws!=="seq"||l.t!==S.sel)return;
 const c=document.querySelector(`#tlanes .tlane.env [data-s="${l.s}"]`);if(c)c.classList.add("lkpend");
 if(S.lane===l.pid){const b=document.querySelector(`#lane .lb[data-s="${l.s}"]`);if(b)b.classList.add("lkpend")}}
function setRecLock(l){S.recLock=l||null;const key=l?l.t+":"+l.pid+":"+l.s:"";
 if(key&&key!==recLockKey)toast(`Locks ${tLabel(l.t)} ${pidLabel(l.t,l.pid)} on step ${l.s+1}: the step that plays when the value arrives.`);
 recLockKey=key;setTimeout(markRecLock,20)}
function renderSeq(){const t=S.sel,tr=trk(t),midi=isMidiT(t);dockOf(t);
 let h=`${actBar(rollKeysHtml(),pageKeys(),t,tLabel(t),stepLegend())}<div class="scroll" id="seqscroll"><div class="mstack ${S.viewAll?"all":""} ${midi?"midi":""}" id="seq"><div class="mrowg ruler" style="grid-template-columns:${cols()}"><div class="rul"></div>${steps().map(s=>`<div class="rul ${gapC(s)} ${rulSel(s)}" data-s="${s}">${s%4===0?s+1:""}</div>`).join("")}</div>
  <div class="nlane big"><canvas class="roll" data-ed="lane" data-t="${t}" data-big="1" title="${ROLL_TIP(t)}" aria-label="${ROLL_TIP(t)}"></canvas></div>
  ${midi?`<div class="tlanes" id="tlanes"><div class="tlane env" style="grid-template-columns:${cols()}" title="Velocity per note (VEL, lockable)"><span class="tlab">VEL</span>${steps().map(s=>{const st=tr.steps[s];const v=st&&!st.off?velOf(t,s):null;return`<span class="tc envc ${gapC(s)} ${v==null?"na":""} ${cellSel(s)}" data-s="${s}">${v!=null?`<i class="velbar" style="--v:${v/127*100}%" title="VEL ${v}"></i>`:""}</span>`}).join("")}</div></div>`:""}</div></div>
 <div class="lanewrap"><div class="lanetop">${dockTabs(t)}${S.dock==="locks"?`<span class="cap" title="The locks of ${tLabel(t)}"><b>${pidLabel(t,S.lane)}</b></span><span class="lockbudget" id="lockbudget"></span><div class="lanetools">${laneToolsHtml()}<span class="laneacts"><span id="lanekit"></span><button id="lockLane" class="akey aicon" aria-label="Lock the current value on the selected steps" title="Lock ${pidLabel(t,S.lane)} at its current value on the selected steps (the machine: hold the trig, click the knob)">${rowIcon("lock")}</button><button id="clearLane" class="akey aicon" aria-label="Clear these locks" title="Clear ${pidLabel(t,S.lane)} locks">${rowIcon("clear")}</button></span></div>`:(()=>{const[h,hl]=dockHelp(t,S.dock);return`<span class="lockbudget dkread" id="dkread">${dockRead(t,S.dock)}</span><span class="lanehelp dkhelp" title="${dkAttr(hl)}">${h}</span>`})()}</div>
  ${S.dock==="locks"?dockBody(t):`<div class="dockbody dk-${S.dock}" id="dock">${dockBody(t)}</div>`}</div>`;
 $("#main").innerHTML=h;secLabels();altLabels();document.body.classList.toggle("dockother",S.dock!=="locks");genDraw();fitLane();renderLane();syncScroll();syncControls();alignLock();syncLockBudget();markRecLock();stepDraw()}
/* as in the MD Editor: the rail's LOCK PARAMETER block starts on the line above the lock lane (the panel's top border) and ends
   at the lane's bottom; its title sits on the tabs' line, and its keys share the height from the tool row's top down */
function alignLock(){const rp=$("#rail .railparams"),lt=$(".lanetop"),sf=$("#main>.lanewrap"),ls=$("#lanescroll")||$("#main>.lanewrap>.dockbody"),tb=rp?.querySelector(".pagetabs"),hd=rp?.querySelector(".rphead");if(!rp||!lt||!sf||!ls||!tb||!hd||S.ws!=="seq")return;
 rp.style.marginTop="0px";rp.style.height="auto";hd.style.marginTop="0px";const z=pagePx(lt),box=e=>{const r=e.getBoundingClientRect();return{top:r.top*z,bottom:r.bottom*z,height:r.height*z}};
 /* sixteen synth tracks: the rows share the height above the lock lane */
 const rail=$("#rail"),r0=rail.querySelector(".th"),side=rail.querySelector(".sidesw");
 if(more()&&r0&&side){rail.style.removeProperty("--row16");const n=rail.querySelectorAll(".th").length;
  if(n>12)rail.style.setProperty("--row16",clamp((box(sf).top-box(r0).top-4)/n-2,16,28)+"px")}
 const top=box(sf).top,bot=box(ls).bottom,l=box(lt),keys=box($("#lane")||ls).top,gapR=parseFloat(getComputedStyle(rp).rowGap)||0;
 rp.style.marginTop=Math.max(0,top-box(rp).top)+"px";rp.style.height=Math.max(0,bot-top)+"px";
 hd.style.height=l.height+"px";hd.style.marginTop=(l.top-box(hd).top)+"px";
 tb.style.setProperty("margin-top",Math.max(0,keys-l.bottom-gapR)+"px","important");
 /* every tab: the panel's keys cover the LOCK PARAMETER keys area exactly */
 const dk=rp.querySelector(".dockkeys");if(dk){dk.style.top=(keys-box(rp).top-rp.clientTop)+"px";dk.style.bottom="0px"}}
/* the panel under the steps: the lock lane, or the track's arpeggiator, transpose and trig setup (MIDI tracks: the MIDI page) */
const DOCKN={locks:"Lock parameter",arp:"Arpeggiator",trn:"Transpose",trig:"Trig setup",midi:"MIDI page"};
/* the fourth tab is the kit's: TRIG SETUP on a synth track, the MIDI PAGE on a MIDI track (it stays the fourth when the track changes) */
function dockOf(t){const midi=isMidiT(t);if(S.dock==="midipage")S.dock="midi";if(!DOCKN[S.dock])S.dock="locks";if(S.dock==="midi"&&!midi)S.dock="trig";if(S.dock==="trig"&&midi)S.dock="midi";return S.dock}
/* a tab: its icon and a short word; the whole name is its tooltip */
const DOCK_ICON={locks:"lock",arp:"arp",trn:"transpose",trig:"trigset",midi:"midi"};
function dockTabs(t){const midi=isMidiT(t),tabs=[["locks","Locks"],["arp","Arp"],["trn","Trans"],midi?["midi","MIDI"]:["trig","Trig"]];
 return`<span class="docktabs" role="tablist">${tabs.map(([k,n])=>`<button role="tab" class="lkey" data-dock="${k}" aria-selected="${S.dock===k}" title="${DOCKN[k]}${S.dock===k&&k!=="locks"?`: ${dkAttr(dockHelp(t,k)[0])}`:""}">${rowIcon(DOCK_ICON[k])}${n}</button>`).join("")}</span>`}
function dockBody(t){if(S.dock==="locks")return`<div class="scroll" id="lanescroll"><div class="lanebox"><div class="lane" id="lane" style="grid-template-columns:${cols()}"></div><svg class="lanesvg" id="lanesvg"></svg></div></div>`;
 if(S.dock==="arp")return arpPanel(t);if(S.dock==="trn")return trnPanel(t);if(S.dock==="trig")return trigPanel(t);return midiPanel(t)}
/* the roll takes the stack width from CSS (.nlane width:0; min-width:100%), so the canvas bitmap size (dpr) never widens the grid */
function fitLane(){const g=$("#seq"),sc=$("#seqscroll");if(!g)return;$$("#seq canvas.roll").forEach(c=>c.style.width="");const d=$("#dock");if(d&&sc)d.style.width=sc.clientWidth+"px";redraw()}
/* MD v58/v59 lock lane: lockable steps are hardware keys with a vertical LED meter; no trig = a dim key.
   One barHTML for render and drag. Heights are fractions of the key's inner meter (key height minus 14 px). */
const IN="(100% - 14px)";
function laneMeta(){const t=S.sel,[pg,i]=S.lane.split(".");const m=meta(t,pg,+i);return{m,mx:maxOf(m),bip:!!m.signed}}
function barHTML(v){const{mx,bip}=laneMeta(),f=v/mx;if(bip)return f>=.5?`<i class="bp up" style="bottom:calc(6px + ${IN}*.5);height:max(2px,calc(${IN}*${(f-.5).toFixed(4)}))"></i>`:`<i class="bp dn" style="top:calc(8px + ${IN}*.5);height:max(2px,calc(${IN}*${(.5-f).toFixed(4)}))"></i>`;
 return`<i style="bottom:6px;height:max(2px,calc(${IN}*${f.toFixed(4)}))"></i>`}
function baseHTML(v,mx){return`<div class="base" style="bottom:calc(6px + ${IN}*${(v/mx).toFixed(4)})"></div>`}
/* I-035: a lock's value as a number at its bar's end (on hover and on a selected step), and the kit value on the kit
   line at the lane's right end, both as the knob shows it (fmt: a table's or list's name, a signed value as -64..+63).
   A bar's end is at 6px + IN*f for every kind of bar; the number sits above it, below it near the top or at the down
   end of a bipolar bar (the page's line: the kit line's grab, laneKitHit) */
function valueHTML(m,v,mx){const f=v/mx,below=m.signed?f<.5&&f>.05:f>.8;return`<span class="vl" style="bottom:calc(6px + ${IN}*${f.toFixed(4)} ${below?"- 13px":"+ 1px"})">${fmt(m,v)}</span>`}
function kitLabelAt(base,mx){const f=base/mx;return`calc(6px + ${IN}*${f.toFixed(4)} ${f>.85?"- 15px":"+ 3px"})`}
function kitLabelCls(base,mx){return base/mx>.85?"kvl fl":"kvl"}
function kitLabelHTML(m,base,mx){return`<span class="${kitLabelCls(base,mx)}" style="bottom:${kitLabelAt(base,mx)}">${fmt(m,base)}</span>`}
/* The kit has its own target, a value window in the tool row. A lock may equal the kit value: its bar must still edit the lock. */
function kitHandleHTML(m,base,mx){return`<button type="button" data-kitvalue class="kitvalue" aria-label="Kit value ${fmt(m,base)}" title="Kit value ${fmt(m,base)}: drag up or down to change the sound; the step columns edit locks"><small>Kit</small><b>${fmt(m,base)}</b></button>`}
function renderLane(){const lane=$("#lane");if(!lane)return;const t=S.sel,tr=trk(t),pid=S.lane,[pg,i]=pid.split("."),m=meta(t,pg,+i),mx=maxOf(m),lm=S.locks.get(lkKey(t,pid)),base=getP(t,pid);
 const sc=$("#lanescale");if(sc)sc.textContent=m.tab?`${m.tab[0].t}…${m.tab[m.tab.length-1].t}`:m.en?`${m.en[0]}…${m.en[mx]}`:m.signed?"−64…+63":"0–127";
 const last=steps().filter(s=>{const q=tr.steps[s];return q&&!q.off}).pop();
 lane.innerHTML=`<div class="lbscale"><b>${fmt(m,mx)}</b><b>${fmt(m,0)}</b></div>`+steps().map(s=>{const st=tr.steps[s],on=st&&!st.off,v=lm?.get(s);
  const ghost=!on&&v!=null;/* a lock on a step without a trig: kept and played: the Monomachine applies it on that step and holds it to the next trig (B-168, measured w13mmslide), the page draws it as a ghost bar because there is no trig */
  return`<div class="lb ${on||ghost?"":"none"} ${ghost?"ghost":""} ${on?"k-"+(isMidiT(t)?"full":stepKind(st)):""} ${gapC(s)} ${inSel(t,s)?"vsel":""} " data-s="${s}" title="${on?(v!=null?"Locked "+fmt(m,v)+" · right-click: Clear lock or Slide · drag its dot sideways to slide to the next lock":"Kit value "+fmt(m,base))+(isMidiT(t)?"":{full:" · all envelopes",part:" · some envelopes",trigless:" · trigless"}[stepKind(st)]||""):ghost?"Lock on a step without a trig: the machine plays it ("+fmt(m,v)+") from this step until the next trig. Alt-click or right-click > Clear lock removes it.":"No trig here: add one (a trigless trig with alt-click keeps the envelopes quiet)"}">${on?`${baseHTML(base,mx)}${m.signed?`<div class="mid"></div>`:""}${v!=null?barHTML(v)+valueHTML(m,v,mx):""}${s===last?kitLabelHTML(m,base,mx):""}`:ghost?`${baseHTML(base,mx)}${m.signed?`<div class="mid"></div>`:""}${barHTML(v)}${valueHTML(m,v,mx)}`:""}</div>`}).join("");
 const kh=$("#lanekit");if(kh)kh.innerHTML=pidArgs(pid).page>=0?kitHandleHTML(m,base,mx):"";
 requestAnimationFrame(drawSlides)}
function drawSlides(){const svg=$("#lanesvg"),lane=$("#lane");if(!svg||!lane)return;const t=S.sel,tr=trk(t),lm=S.locks.get(lkKey(t,S.lane));svg.innerHTML="";if(!lm)return;
 const[pg,i]=S.lane.split("."),mx=maxOf(meta(t,pg,+i)),box=lane.getBoundingClientRect(),ink=cssv("--ink",lane);let d="";const real=x=>{const q=tr.steps[x];return !!q&&!q.off},locked=[...lm.keys()].sort((a,b)=>a-b);/* a slide starts on a lock on a step with a trig and ends on the parameter's next lock, on a step with a trig or without one (measured on OS 1.32B, mmDeskFirmwareTest/gapProbes w13mmslide: a lock on an empty step is the glide's target, and holds) */
 locked.forEach(s=>{const pv=laneDraw?.pv===s;if(!real(s)||!tr.slide.has(s)&&!pv)return;const nx=locked.find(x=>x>s);if(nx==null)return;const a=lane.querySelector(`.lb[data-s="${s}"]`),b=lane.querySelector(`.lb[data-s="${nx}"]`);if(!a)return;
  const ra=a.getBoundingClientRect(),y=v=>ra.bottom-box.top-6-v/mx*(ra.height-14),xa=ra.left-box.left+ra.width/2;
  const xb=b?b.getBoundingClientRect().left-box.left+b.getBoundingClientRect().width/2:box.width;const ya=y(lm.get(s)),yb=y(lm.get(nx)),hl=cssv("--lcd",lane)||"#fff";/* drawn after the lane, so above the bars; a light halo under the ink line reads on a solid bar and on an empty step */const fl=ra.bottom-box.top-6;/* automation ramp: a translucent fill down to the lane floor, a solid line bar top to bar top, a light halo under it; drawn after the lane so it sits above the bars and reads on solid bars, empty and hatched steps. The slide mark itself is the roll's top mark row (rollTopMarks) */d+=`<path d="M${xa} ${ya} L${xb} ${yb} L${xb} ${fl} L${xa} ${fl} Z" fill="${hl}" fill-opacity=".45"/><path d="M${xa} ${ya} L${xb} ${yb} L${xb} ${fl} L${xa} ${fl} Z" fill="${ink}" fill-opacity=".18"/><path d="M${xa} ${ya} L${xb} ${yb}" fill="none" stroke="${hl}" stroke-width="5" stroke-linecap="round"/><path d="M${xa} ${ya} L${xb} ${yb}" fill="none" stroke="${ink}" stroke-width="2" stroke-linecap="round"${pv&&!tr.slide.has(s)?' stroke-dasharray="6 4"':""}/><circle cx="${xa}" cy="${ya}" r="4" fill="${ink}" stroke="${hl}" stroke-width="1.5"/><circle cx="${xb}" cy="${yb}" r="3" fill="${ink}" stroke="${hl}" stroke-width="1.5"/>`});
 const lv=bandLive();if(lv){/* the rubber band: from the lock to the cursor, a ring on the only target */const a=lane.querySelector(`.lb[data-s="${lv.s}"]`),ra=a&&a.getBoundingClientRect(),hl=cssv("--lcd",lane)||"#fff";
  if(ra){const y=v=>ra.bottom-box.top-6-v/mx*(ra.height-14),xa=ra.left-box.left+ra.width/2,ya=y(lm.get(lv.s)),xc=lv.cur.x-box.left,yc=lv.cur.y-box.top;
   d+=`<path d="M${xa} ${ya} L${xc} ${yc}" fill="none" stroke="${hl}" stroke-width="5" stroke-linecap="round"/><path d="M${xa} ${ya} L${xc} ${yc}" fill="none" stroke="${ink}" stroke-width="2" stroke-linecap="round"/><circle cx="${xa}" cy="${ya}" r="4" fill="${ink}" stroke="${hl}" stroke-width="1.5"/>`;
   const b=lv.nx!=null&&lane.querySelector(`.lb[data-s="${lv.nx}"]`);if(b){const rb=b.getBoundingClientRect(),xb=rb.left-box.left+rb.width/2,yb=y(lm.get(lv.nx));d+=`<circle cx="${xb}" cy="${yb}" r="9" fill="${hl}" fill-opacity=".6" stroke="${ink}" stroke-width="2"/><circle cx="${xb}" cy="${yb}" r="3" fill="${ink}"/>`}}}
 svg.setAttribute("viewBox",`0 0 ${box.width||1} ${box.height||1}`);svg.setAttribute("width",lane.offsetWidth);svg.setAttribute("height",lane.offsetHeight);svg.innerHTML=d}
function syncScroll(){const a=$("#seqscroll"),b=$("#lanescroll");if(!a||!b)return;a.onscroll=()=>{b.scrollLeft=a.scrollLeft};b.onscroll=()=>{a.scrollLeft=b.scrollLeft}}
function refreshRow(t){redraw();return;const gate={},am=ampSteps(t);noteSpans(t).forEach(sp=>{for(let k=sp.s;k<sp.e;k++)gate[k]=(k===sp.s?(sp.e-sp.s>1?"gs":"g1"):k===sp.e-1?"ge":"gm")+(k-sp.s>=am?" gd":"")});$$(`.mst[data-t="${t}"]`).forEach(b=>{const s=+b.dataset.s,st=trk(t).steps[s];b.className=stepCls(t,s);b.setAttribute("aria-pressed",!!st);b.title=stepTitle(t,s,st);b.innerHTML=`<span class="nt">${stepText(t,s,st)}</span>${gate[s]?`<span class="gt ${gate[s]}"></span>`:""}`})}
function rerenderSeq(){const sl=$("#seqscroll")?.scrollLeft||0;renderRail();renderSeq();const sc=$("#seqscroll");if(sc){sc.scrollLeft=sl;const l=$("#lanescroll");if(l)l.scrollLeft=sl}enhanceSelects($("#main"));movePH(false)}
function clickStep(t,s,e){const tr=trk(t),st=tr.steps[s];
 if(e.shiftKey){tr.steps[s]=st?.off?null:{off:1};handOff(t,s);if(!st?.off)clearStepLocks(t,s)}
 else if(e.altKey&&!isMidiT(t)){if(!st||st.off)tr.steps[s]={n:[lastNote(t,s)],a:0,f:0,l:0};else{const k=stepKind(st);Object.assign(st,k==="full"?{a:0,f:0,l:0}:{a:1,f:1,l:1})}}
 else{if(st&&!st.off){tr.steps[s]=null;clearStepLocks(t,s)}else tr.steps[s]=note(lastNote(t,s))}
 editStep(t,s);renderTop();if(t!==S.sel){S.sel=t;stepFocus();autoRange(t);render()}else rerenderSeq()}
let laneDraw=null;
function laneDown(e){const lb=e.target.closest?.(".lb"),kit=e.target.closest?.("[data-kitvalue]");if(!lb&&!kit&&e.target.id!=="lane")return false;
 /* Right-click and the platform's command/context modifiers must never paint before opening a menu. */
 if(e.button!==0||e.ctrlKey||e.metaKey)return true;
 if((lb||e.target.id==="lane")&&slideGrab(e)||kit&&kitGrab(e))return true;
 if(!lb)return false;laneDraw=e.shiftKey&&!e.altKey?{ramp:true,touched:false}:{erase:e.altKey,touched:false};$("#lane").setPointerCapture(e.pointerId);laneAt(e);e.preventDefault();return true}
/* ---- a slide drawn in the lock lane. The machine's slide is a flag on a step (the slide track): every parameter locked on that
   step glides to its own next lock, past trigs that do not lock it, and holds it there (manual, SLIDE; the Monomachine's rule
   measured, a trig between that does not lock it plays the kit value and the glide goes on from there). So the lane draws it
   from a lock's dot sideways to the next lock of this parameter, on a step with a trig or without: the drag only ever targets that step, whatever
   further the pointer goes. A press on the dot and a sideways drag sets the flag at the release (one undo step); a click on
   the ramp's line takes it away; a vertical drag from the dot is the lane's own (the lock's value, or the kit line). ---- */
const DOT_HIT=8,LINE_HIT=5,SLIDE_MOVE=4;
function slideNext(t,pid,s){const lm=S.locks.get(lkKey(t,pid));if(!lm)return null;return[...lm.keys()].filter(x=>x>s).sort((a,b)=>a-b)[0]??null}
function slidePt(el,v){const r=el.getBoundingClientRect(),{mx}=laneMeta();return{x:r.left+r.width/2,y:r.bottom-6-v/mx*(r.height-14)}}
function segDist(p,a,b){const dx=b.x-a.x,dy=b.y-a.y,l=dx*dx+dy*dy,k=l?clamp(((p.x-a.x)*dx+(p.y-a.y)*dy)/l,0,1):0;return Math.hypot(p.x-a.x-k*dx,p.y-a.y-k*dy)}
function slideKey(e){const lane=$("#lane");if(e.button!==0||e.altKey||!lane||!e.target.closest)return null;let el=e.target.closest(".lb");/* the gap between two keys is the lane itself: the key whose column it is */if(!el&&e.target===lane)el=$$("#lane .lb").find(c=>e.clientX<c.getBoundingClientRect().right);return el&&lane.contains(el)?el:null}
function slideDown(e){return{button:0,clientX:e.clientX,clientY:e.clientY,target:e.target,pointerId:e.pointerId,altKey:false,shiftKey:!!e.shiftKey,preventDefault(){}}}
/* the dot of a lock on a step with a trig, or the ramp line of a step that slides: which gesture a press begins */
function slideGrab(e){const el=slideKey(e);if(!el)return false;const t=S.sel,tr=trk(t),s0=+el.dataset.s,lm=S.locks.get(lkKey(t,S.lane));if(!lm||pidArgs(S.lane).page<0)return false;
 /* Shift on a lock bar (a trig and a lock on this parameter): the slide's rubber band; on any other step Shift is the lane's ramp of locks */
 if(e.shiftKey){const q=tr.steps[s0];if(!q||q.off||lm.get(s0)==null)return false;const r=el.getBoundingClientRect();
  laneDraw={band:"maybe",s:s0,down:slideDown(e),x0:r.left,x1:r.right,touched:false};$("#lane").setPointerCapture(e.pointerId);e.preventDefault();return true}
 const p={x:e.clientX,y:e.clientY},st=tr.steps[s0],v0=lm.get(s0);let mode=null,s=s0;
 if(st&&!st.off&&v0!=null){const d=slidePt(el,v0);if(Math.hypot(p.x-d.x,p.y-d.y)<=DOT_HIT)mode="slide"}
 if(!mode)for(const a of tr.slide){const nx=slideNext(t,S.lane,a),v=lm.get(a),ea=$(`#lane .lb[data-s="${a}"]`),eb=nx==null?null:$(`#lane .lb[data-s="${nx}"]`);if(!ea||!eb||v==null)continue;
  if(segDist(p,slidePt(ea,v),slidePt(eb,lm.get(nx)))<=LINE_HIT&&!(a===s0&&st&&!st.off&&Math.hypot(p.x-slidePt(ea,v).x,p.y-slidePt(ea,v).y)<=DOT_HIT)){mode="cut";s=a;break}}
 if(!mode)return false;
 laneDraw={[mode]:"maybe",s,down:slideDown(e),touched:false};$("#lane").setPointerCapture(e.pointerId);e.preventDefault();return true}
/* the Shift rubber band being drawn (the pointer is out of its column, not cancelled), or null */
function bandLive(){const d=laneDraw;return d&&d.band==="on"&&!d.esc&&d.cur&&d.cur.x>=d.x0?d:null}
function bandEsc(){if(laneDraw?.band==="on"){laneDraw.esc=true;drawSlides();toast("Slide cancelled")}}
function bandAt(e){const d=laneDraw,t=S.sel;
 if(d.band==="maybe"){
  if(e.clientX<d.x0||e.clientX>=d.x1)d.band="on";/* out of the column sideways: the slide */
  else return true}/* A Shift press on an existing lock stays a slide, including initial vertical jitter. */
 const nx=slideNext(t,S.lane,d.s);d.cur={x:e.clientX,y:e.clientY};d.nx=nx;
 if(!d.told&&e.clientX>=d.x0){d.told=1;toast(nx==null?"No later lock to slide to":`Drop on step ${nx+1}: this parameter's next lock`)}
 drawSlides();return true}
/* true when the event was the slide gesture's; false hands it back to the lane's own paint */
function slideAt(e){const d=laneDraw,t=S.sel;if(d.band)return bandAt(e);
 if(d.cut==="cancelled")return true;
 if(d.cut==="maybe"||d.slide==="maybe"){const dn=d.down,dx=e.clientX-dn.clientX,dy=e.clientY-dn.clientY;if(Math.hypot(dx,dy)<=SLIDE_MOVE)return true;
  if(d.cut==="maybe"){d.cut="cancelled";return true}/* Dragging an existing slide never paints locks underneath it. */
  if(Math.abs(dy)>Math.abs(dx)){/* up and down from the dot: edit that lock's value */
   laneDraw={erase:false,touched:false};if(!kitGrab(dn))laneAt(dn);laneAt(e);return true}
  d.slide="on"}
 if(d.slide!=="on")return false;
 const nx=slideNext(t,S.lane,d.s),right=e.clientX>d.down.clientX+SLIDE_MOVE,was=d.pv;d.pv=right&&nx!=null?d.s:null;
 if(right&&!d.told){d.told=1;toast(nx==null?"No later lock on this parameter to slide to":`Slides to step ${nx+1}, this parameter's next lock`)}
 if(was!==d.pv)drawSlides();return true}
/* the release: true when the slide gesture took it (a plain click on the dot is the lane's click, replayed) */
function slideEnd(){const d=laneDraw;if(!d||!(d.slide||d.cut||d.band))return false;const t=S.sel,tr=trk(t);$("#lane")?.classList.remove("kitdrag");
 if(d.band==="maybe"){laneDraw=null;return true}
 if(d.band){const live=bandLive(),nel=live&&live.nx!=null?$(`#lane .lb[data-s="${live.nx}"]`):null,nr=nel?.getBoundingClientRect(),hit=!!nr&&live.cur.x>=nr.left&&live.cur.x<nr.right;
  laneDraw=null;if(hit&&!tr.slide.has(d.s)){tr.slide.add(d.s);edit("slide",{t,s:d.s,on:true});commit();renderTop()}
  rerenderSeq();return true}
 if(d.slide==="maybe"){laneDraw={erase:false,touched:false};if(!kitGrab(d.down))laneAt(d.down);endLaneDraw();return true}
 if(d.cut==="maybe"){laneDraw=null;if(tr.slide.has(d.s)){tr.slide.delete(d.s);edit("slide",{t,s:d.s,on:false});toast(`Slide off on step ${d.s+1}: its locked values jump again.`)}commit();renderTop();rerenderSeq();return true}
 const was=d.pv;laneDraw=null;if(was!=null&&!tr.slide.has(d.s)){tr.slide.add(d.s);edit("slide",{t,s:d.s,on:true})}
 commit();renderTop();rerenderSeq();return true}
function laneAt(e){const lane=$("#lane");if(!lane)return;if(laneDraw.slide||laneDraw.cut||laneDraw.band){if(slideAt(e))return}if(laneDraw.kit==="maybe"){if(Math.abs(e.clientY-laneDraw.y0)<=KIT_MOVE)return;laneDraw.kit=true;$("#lane").classList.add("kitdrag");kitAt(e);return}if(laneDraw.kit){kitAt(e);return}if(laneDraw.ramp){rampAt(e);return}const el=document.elementFromPoint(e.clientX,e.clientY)?.closest(".lb");if(!el||!lane.contains(el))return;
 const s=+el.dataset.s,t=S.sel,st=trk(t).steps[s];if(!st||st.off){if(!(laneDraw.erase&&S.locks.get(lkKey(t,S.lane))?.has(s)))return}const[pg,i]=S.lane.split("."),mx=maxOf(meta(t,pg,+i));const r=el.getBoundingClientRect();const v=clamp(Math.round((r.bottom-6-e.clientY)/(r.height-14)*mx),0,mx);
 if(laneDraw.erase){const m=S.locks.get(lkKey(t,S.lane));if(!m?.has(s))return;m.delete(s);if(!m.size)S.locks.delete(lkKey(t,S.lane));edit("lock",{t,...pidArgs(S.lane),s,v:null})}
 else{if(S.locks.get(lkKey(t,S.lane))?.get(s)===v)return;if(!setLock(t,S.lane,s,v))return;edit("lock",{t,...pidArgs(S.lane),s,v})}
 el.querySelector("i")?.remove();if(!laneDraw.erase)el.insertAdjacentHTML("beforeend",barHTML(v));
 laneDraw.touched=true;renderTop();drawSlides()}
/* B-184: only the labelled KIT window edits the kit. The baseline inside every step is a reference, so a lock
   at, above or below it has the same hit target. A click on the handle without a drag changes nothing. */
const KIT_MOVE=3;
function kitHit(e){const el=e.target.closest?.("[data-kitvalue]");return $("#lane")&&el&&pidArgs(S.lane).page>=0?el:null}
function kitGrab(e){if(e.button!==0||e.altKey||e.shiftKey||!kitHit(e))return false;laneDraw={kit:"maybe",y0:e.clientY,v0:getP(S.sel,S.lane),touched:false};$("#lane").setPointerCapture(e.pointerId);e.preventDefault();return true}
function kitAt(e){const el=$("#lane .lb");if(!el)return;const t=S.sel,{m,mx}=laneMeta(),r=el.getBoundingClientRect(),[pg,i]=S.lane.split("."),v=clamp(Math.round(laneDraw.v0+(laneDraw.y0-e.clientY)/(r.height-14)*mx),0,mx);
 if(trk(t).v[pg][+i]===v)return;trk(t).v[pg][+i]=v;edit("param",{t,...pidArgs(S.lane),v});
 /* in place: the page's renders wait for the drag */
 $$("#lane .base").forEach(b=>b.style.bottom=`calc(6px + ${IN}*${(v/mx).toFixed(4)})`);const k=$("#lane .kvl");if(k){k.textContent=fmt(m,v);k.style.bottom=kitLabelAt(v,mx);k.className=kitLabelCls(v,mx)}
 const h=$("[data-kitvalue]");if(h){const b=h.querySelector?.("b");if(b)b.textContent=fmt(m,v);h.setAttribute("aria-label","Kit value "+fmt(m,v));h.title=`Kit value ${fmt(m,v)}: drag up or down to change the sound; the step columns edit locks`}
 syncControls();redraw()}
function endLaneDraw(){if(!laneDraw)return;if(slideEnd())return;const d=laneDraw;$("#lane")?.classList.remove("kitdrag");if(d.kit){laneDraw=null;rerenderSeq();return}if(d.ramp){rampSend();laneDraw=null;renderTop();rerenderSeq();return}laneDraw=null;if(d.touched)rerenderSeq()}
function kitNudge(e){if(!e.target.closest?.("[data-kitvalue]")||e.ctrlKey||e.metaKey||e.altKey)return false;const d={ArrowUp:1,ArrowRight:1,ArrowDown:-1,ArrowLeft:-1}[e.key];if(!d)return false;e.preventDefault();e.stopPropagation();const t=S.sel,{m,mx}=laneMeta(),[pg,i]=S.lane.split("."),v0=getP(t,S.lane),v=clamp(m.tab?tabStep(m.tab,v0,d):v0+d,0,mx);if(v===v0)return true;commit();trk(t).v[pg][+i]=v;edit("param",{t,...pidArgs(S.lane),v});commit();renderLane();$("[data-kitvalue]")?.focus();syncControls();redraw();return true}
/* Erase is also available without a modifier, including locks whose step has no note. */
function laneMenuItems(t,pid,s){const has=()=>S.locks.get(lkKey(t,pid))?.has(s);return[
 {id:"lane-clear-lock",label:`Clear ${pidLabel(t,pid)} lock on step ${s+1}`,enabled:!!has(),run:()=>{const lm=S.locks.get(lkKey(t,pid));if(!lm?.has(s))return;commit();lm.delete(s);if(!lm.size)S.locks.delete(lkKey(t,pid));edit("lock",{t,...pidArgs(pid),s,v:null});commit();renderTop();rerenderSeq()}},
 {id:"lane-slide",label:"Slide to next lock",checked:trk(t).slide.has(s),enabled:!!has()&&!!trk(t).steps[s]&&!trk(t).steps[s].off&&pidArgs(pid).page>=0,run:()=>{commit();const tr=trk(t),on=!tr.slide.has(s);on?tr.slide.add(s):tr.slide.delete(s);edit("slide",{t,s,on});commit();renderTop();rerenderSeq()}}]}
document.addEventListener("contextmenu",e=>{if(S.ws!=="seq")return;const el=e.target.closest?.("#lane .lb");if(!el)return;e.preventDefault();if(S.rec){toast("Wait until live recording stops.");return}endLaneDraw();DeskMenu.open(laneMenuItems(S.sel,S.lane,+el.dataset.s),e.clientX,e.clientY,{title:`${tLabel(S.sel)} · Step ${+el.dataset.s+1}`})});

/* ===== the note lane: the selected track's trigs by pitch, same columns as the overview ===== */
const ROWS=24;
S.rollLoT={};
/* window pixels to the page's own: another number where the page is zoomed by CSS (deskZoom.js; a browser's window under
   1280 px), 1 everywhere else. The roll is drawn and hit in the page's pixels */
const pagePx=el=>{const w=el.getBoundingClientRect().width;return w&&el.offsetWidth?el.offsetWidth/w:1};
function laneGeom(c){const t=+c.dataset.t,big=!!c.dataset.big,tr=trk(t),cr=c.getBoundingClientRect(),z=pagePx(c),arp=big&&tr.arp.MODE>0&&tr.arp.SPD>0,H=cr.height*z;const col={};
 document.querySelectorAll("#seq .ruler .rul[data-s]").forEach(b=>{const r=b.getBoundingClientRect();col[+b.dataset.s]={x0:(r.left-cr.left)*z,x1:(r.right-cr.left)*z}});const vs=steps();const lastX=vs.length&&col[vs[vs.length-1]]?col[vs[vs.length-1]].x1:0,firstX=vs.length&&col[vs[0]]?col[vs[0]].x0:0;
 let lo,rows;if(big){lo=S.rollLoT[t]??S.rollLo;rows=ROWS}else{const ns=tr.steps.slice(0,S.len).flatMap(x=>x?.n||[]);const mn=ns.length?Math.min(...ns):60,mx=ns.length?Math.max(...ns):60;rows=Math.max(6,Math.min(24,mx-mn+3));lo=Math.round((mn+mx)/2)-Math.floor(rows/2)}
 const top=big?4:2,rh=(H-top-(big?4:2))/rows;
 return{t,big,col,vs,at:e=>({x:(e.clientX-cr.left)*z,y:(e.clientY-cr.top)*z}),a:vs[0],b:vs[vs.length-1]+1,top,rh,rows,firstX,lastX,kw:Math.max(0,firstX-3),arp,H,lo,hi:lo+rows-1,y:n=>top+(lo+rows-1-n)*rh}}
function inScale(tr,n){if(!tr.tr||tr.tr.SCALE<2)return true;const sc=tr.tr.SCALE===2?MAJ:MIN;return sc.includes(((n-tr.tr.KEY)%12+12)%12)}
function velOf(t,s){return velOf2(t,s)}
function velOf2(t,s){return S.locks.get(lkKey(t,"MID.1"))?.get(s)??trk(t).v.MID[1]}
ED.lane={draw(g,W,H,c){const G=laneGeom(c),t=G.t,tr=trk(t),ink=cssv("--ink");if(!G.vs.length)return;const midi=isMidiT(t);if(G.big){const tp=ROLL_TIP(t);if(c.title!==tp){c.title=tp;c.setAttribute("aria-label",tp)}}
  if(!audible(t))g.globalAlpha=.45;
  /* the keys sit in the rows' left gutter, as a DAW's piano roll: white keys the gutter's width, black keys from
     its left edge; C and the top row are named on the key's right end. The hovered row is lit, the key held lit more */
  if(G.big){const X0=G.firstX,KW=G.kw,BW=Math.round(KW*.55),led=cssv("--led"),hov=S.rollHov?.t===t?S.rollHov.n:null,lit=rollLit(t);
   for(let n=G.lo;n<=G.hi;n++){const y=G.y(n),blk=[1,3,6,8,10].includes(n%12);if(blk){g.fillStyle=inkA(.05);g.fillRect(X0,y,G.lastX-X0,G.rh)}
   if(!inScale(tr,n)){g.fillStyle=inkA(.07);for(let x=X0;x<G.lastX;x+=6)g.fillRect(x,y,3,G.rh)}
   if(n%12===0){g.fillStyle=inkA(.3);g.fillRect(X0,y+G.rh-.5,G.lastX-X0,1)}
   if(n===hov||lit.has(n)){g.fillStyle=inkA(lit.has(n)?.16:.09);g.fillRect(X0,y,G.lastX-X0,G.rh)}
   g.fillStyle=inkA(.12);g.fillRect(0,y+.5,KW,G.rh-1);if(blk){g.fillStyle=ink;g.fillRect(0,y+.5,BW,G.rh-1)}
   if(n===hov||lit.has(n)){g.save();g.globalAlpha=lit.has(n)?.85:.45;g.fillStyle=led;g.fillRect(0,y+.5,blk?BW:KW,G.rh-1);g.restore()}
   /* the top row says its note too; a black one leaves that to the white key under it, whose name fits beside the keys */
   if(n%12===0||n===G.hi-([1,3,6,8,10].includes(G.hi%12)?1:0)){g.fillStyle=ink;g.font="10px Silkscreen, monospace";g.textAlign="right";g.fillText(noteName(n),KW-3,y+G.rh/2+3.5);g.textAlign="left"}}}
  else{g.fillStyle=ink;g.font="10px Silkscreen, monospace";const ns=tr.steps.slice(0,S.len).flatMap(x=>x?.n||[]);if(ns.length){const mn=Math.min(...ns),mx=Math.max(...ns);g.fillText(mn===mx?noteName(mn).replace("-",""):noteName(mn).replace("-","")+"-"+noteName(mx).replace("-",""),G.lastX+4,11)}const st=rowStatus(t);if(st)g.fillText(st,G.lastX+4,H-5)}
  G.vs.forEach(s=>{const x=G.col[s];if(!x)return;if(s%4===0){g.fillStyle=inkA(G.big?.1:.07);g.fillRect(x.x0,0,x.x1-x.x0,G.H)}});
  if(G.big)drawSel(g,G,t);
  if(G.big&&S.ghost)side().forEach(o=>{if(o===t||(!isMidiT(o)&&(isFx(trk(o).m)||trk(o).m==="DPRO-BBOX")))return;noteSpans(o).forEach(sp=>{const r=spanX(G,sp);if(!r||sp.n[0]<G.lo||sp.n[0]>G.hi)return;g.fillStyle=inkA(.14);g.fillRect(r[0]+2,G.y(sp.n[0])+3,r[1]-r[0]-4,G.rh-6)})});
  /* the arpeggiator's output as ghost notes at their real pitch, under the trigs: lighter and thinner, never hit-tested. PLAY RND is not predictable: outlined, hatched */
  if(G.arp){const rnd=tr.arp.PLAY===4,gh=Math.max(3,Math.round(G.rh*.5));noteSpans(t).forEach(sp=>arpTicks(t,sp).forEach(q=>{if(q.n<G.lo||q.n>G.hi||q.x<G.a||q.x>=G.b)return;const s0=Math.floor(q.x),c1=G.col[s0];if(!c1)return;const cw=c1.x1-c1.x0,xx=c1.x0+(q.x-s0)*cw+1,ww=Math.max(2,q.w*cw-2),yy=G.y(q.n)+(G.rh-gh)/2;
   if(rnd){g.strokeStyle=inkA(.45);g.lineWidth=1;g.strokeRect(xx+.5,yy+.5,ww-1,gh-1);g.fillStyle=inkA(.22);for(let k=2;k<ww-1;k+=4)g.fillRect(xx+k,yy+1,1,gh-2)}else{g.fillStyle=inkA(.3);g.fillRect(xx,yy,ww,gh)}}))}
  noteSpans(t).forEach(sp=>{const r=spanX(G,sp);if(!r)return;const[x0,x1]=r,w=x1-x0,c0=G.col[sp.s];const va=midi?.4+.6*velOf(t,sp.s)/127:1;
   sp.n.forEach((n,k)=>{if(n<G.lo||n>G.hi)return;const y=G.y(n)+(G.big?1:.5),h=G.big?G.rh-2:Math.max(3,G.rh-1);
    if(k===0){if(sp.pitchless){g.setLineDash([4,3]);g.strokeStyle=ink;g.lineWidth=1.5;g.strokeRect(x0+.5,y+.5,w-1,h-1);g.setLineDash([])}
     else if(sp.kind==="trigless"){if(G.big&&c0)rollTriglessBox(g,G,c0,n,ink);else{g.strokeStyle=ink;g.lineWidth=1.5;g.strokeRect(x0+1,y+.5,w-2,h-1)}}
     else{const am=ampSteps(t),ea=sp.s+am,cA=ea<G.b?G.col[Math.max(G.a,Math.floor(ea))]:null;let xa=x1;if(ea<sp.e&&ea>=G.a&&cA)xa=cA.x0+(ea-Math.floor(ea))*(cA.x1-cA.x0);else if(ea<G.a)xa=x0;g.globalAlpha*=va;g.fillStyle=ink;g.fillRect(x0,y,Math.max(0,x1-x0),h);g.globalAlpha=audible(t)?1:.45;if(xa<x1&&G.big&&xa-x0>=3){g.save();g.globalAlpha*=.5;g.fillStyle=cssv("--scr");g.fillRect(xa-1,y+h-3,1,3);g.restore()}if(sp.kind=="part"&&G.big&&!midi)rollEnvMarks(g,x0,c0?Math.max(c0.x1,Math.min(x1,xa)):x1,y,h,sp.st,envUsual(t))}
     if(sp.kind!=="trigless"&&c0&&!sp.clipR&&G.big&&!sp.wrap){g.fillStyle=cssv("--scr");g.fillRect(x1-4,y+3,2,h-6)}
     /* a gate past the pattern's end goes on at its start (I-010): the same bar, lighter, its end the handle */
     const wr=sp.wrap&&sp.kind!=="trigless"?spanX(G,{s:0,e:sp.wrap}):null;if(wr){g.globalAlpha*=va*.55;g.fillStyle=ink;g.fillRect(wr[0],y,wr[1]-wr[0],h);g.globalAlpha=audible(t)?1:.45;if(G.big){g.fillStyle=cssv("--scr");g.fillRect(wr[1]-4,y+3,2,h-6)}}}
    else if(midi){g.globalAlpha*=va;g.fillStyle=ink;g.fillRect(x0,y,w,h);g.globalAlpha=audible(t)?1:.45}else if(c0){const cw=c0.x1-c0.x0;g.strokeStyle=ink;g.lineWidth=G.big?1.5:1;g.strokeRect(c0.x0+.5,y+.5,cw-1,h-1);if(G.big){g.fillStyle=ink;g.beginPath();g.arc(c0.x0+cw/2,y+h/2,2.6,0,7);g.fill()}}});
   if(G.big&&c0){const vis=sp.n.filter(n=>n>=G.lo&&n<=G.hi),top=vis.length?Math.max(...vis):null;
    rollTopMarks(g,G,t,sp.s,c0.x0,c0.x1-c0.x0,top==null?7:sp.kind==="trigless"?G.y(top)+(G.rh-Math.max(5,Math.min(10,c0.x1-c0.x0-4,G.rh-4)))/2:G.y(top)+1)}
   else if(c0&&stepLocked(t,sp.s)){g.fillStyle=ink;g.fillRect(c0.x0+2,1,5,3)}
   if(G.big&&c0&&sp.n[0]>=G.lo&&sp.n[0]<=G.hi){const lab=tr.m==="DPRO-BBOX"?BBOX[sp.n[0]]:tr.m==="VO-6"?(()=>{const v=S.locks.get(lkKey(t,"SYN.4"))?.get(sp.s);return v!=null?CONS[v]:null})():null;if(lab){g.fillStyle=ink;g.font="10px Silkscreen, monospace";g.fillText(lab,c0.x0+2,Math.max(9,G.y(sp.n[0])-2))}}
   if(G.big&&midi&&c0&&S.locks.get(lkKey(t,"MID.1"))?.has(sp.s)){g.fillStyle=ink;g.font="10px Silkscreen, monospace";g.fillText("V"+velOf(t,sp.s),c0.x0+2,G.y(sp.n[0])-2)}});
  /* NOTE OFFs: one that ends a note is where its bar ends (a faint line); one that ends nothing is marked */
  G.vs.forEach(s=>{if(!tr.steps[s]?.off||!G.col[s])return;const x=G.col[s].x0,ends=MmRoll.before(tr.steps,S.len,s)!=null;g.fillStyle=ends?inkA(.25):ink;g.fillRect(x,0,ends?1:2,H);if(G.big){rollOffLamp(g,x,G.col[s].x1-x);if(!ends){g.fillStyle=ink;g.font="10px Silkscreen, monospace";g.fillText("OFF",x+3,19)}}});
  
  g.globalAlpha=1}};
/* a span's x range in the roll ([x0, x1]), or null when it is not in the steps shown; a MIDI note's end can fall inside a step (LEN ticks) */
function spanX(G,sp){const a=Math.max(sp.s,G.a),b=Math.min(sp.e,G.b);if(b<=a)return null;const bi=Math.ceil(b)-1,c0=G.col[a],c1=G.col[bi];if(!c0||!c1)return null;sp.clipR=sp.e>G.b||!!sp.wrap;return[c0.x0,c1.x0+(b-bi)*(c1.x1-c1.x0)]}
let rollDrag=null;
/* a bar's end that drags its length: 8 px, at most a third of the bar (a narrow 1/16 note keeps a body to press) */
const endZone=(x0,x1)=>Math.min(8,(x1-x0)/3);
function laneHit(c,e){const G=laneGeom(c),{x,y}=G.at(e);let s=null;for(const k of G.vs){const q=G.col[k];if(q&&x>=q.x0-1.5&&x<=q.x1+1.5){s=k;break}}if(s==null)return null;
 const n=G.lo+G.rows-1-Math.floor((y-G.top)/G.rh),t=G.t;
 for(const sp of noteSpans(t)){const rr=spanX(G,sp);if(rr)for(let k=0;k<sp.n.length;k++){if(sp.n[k]!==n)continue;const c0=G.col[sp.s];const whole=(k===0||isMidiT(t))&&sp.kind!=="trigless",x1=whole?rr[1]:(c0?c0.x1:-1),x0=whole?rr[0]:(c0?c0.x0:-1);if(x>=x0&&x<=x1)return{s:sp.s,n,k:sp.kind==="trigless"?0:k,edge:whole&&k===0&&!sp.clipR&&x>x1-endZone(x0,x1),cell:s}}
  /* the part of a gate past the pattern's end, at its start: its end sets the length */
  const wr=sp.wrap&&sp.n[0]===n?spanX(G,{s:0,e:sp.wrap}):null;if(wr&&x>=wr[0]&&x<=wr[1]&&x>wr[1]-endZone(wr[0],wr[1]))return{s:sp.s,n,k:0,edge:true,wrap:true,cell:s}}
 return{s,n,k:-1,cell:s}}
/* the row under the pointer (hover light) and a press on the keys: play that note on the track, as the home-row keys do */
S.rollHov=null;
const rollRow=(c,G,e)=>{const n=G.lo+G.rows-1-Math.floor((G.at(e).y-G.top)/G.rh);return n>=G.lo&&n<=G.hi?n:null};
const onKeys=(c,G,e)=>G.at(e).x<G.firstX-1.5;
/* I-051: the roll's keys are lit as the Perform keyboard's: while held by the mouse, the computer keyboard or a MIDI keyboard */
function rollLit(t){const l=new Set();if(rollDrag?.mode==="key"&&rollDrag.n!=null)l.add(rollDrag.n);for(const h of KB.held.values())if(h.t===t)h.ns.forEach(n=>l.add(n));KBLIT.midi.forEach(n=>l.add(n));return l}
/* a note drawn, or dragged to another pitch or step, sounds while the machine stands (it plays the notes itself while it
   runs); one at a time, until the button comes up */
let rollTone=null;
function rollSound(t,n){if(rollTone){if(rollTone.t===t&&rollTone.n===n)return;keyNote(rollTone.t,rollTone.n,0);rollTone=null}if(n==null||S.playing||S.rec||isMidiT(t))return;rollTone={t,n};keyNote(t,n,KB.vel)}
function rollKey(t,n){rollDrag.n=n;if(n!=null)keyNote(t,n,KB.vel)}
document.addEventListener("pointerout",e=>{const c=e.target.closest?.("canvas.roll");if(c&&!c.contains(e.relatedTarget)&&S.rollHov){S.rollHov=null;drawEd(c)}});
/* ===== Draw or select, and note lengths (I-007, I-010; 58-roll.js has what the machine does with a length) =====
   Draw (B, or the Draw key over the steps): a press on an empty step adds a note that lasts the draw length (the Len
   key; a NOTE OFF where it ends, or a MIDI note's LEN), a drag sideways paints. Off (select): a drag in an empty place
   boxes notes (the selection both editors share, StepSel: the steps from the first note's trig to the last one's end,
   its NOTE OFF too), a click on a note deletes it, ⌘-click selects it, a drag of the selection moves it (⌘-drag: a copy, 77-select.js),
   Both: a note's end drags its length (the draw length follows), up or down its pitch,
   alt-click deletes it (the earlier note runs on to the next trig or NOTE OFF). Prefs per viewer (localStorage); draw by default. */
S.rollLen=1;
(()=>{let v=null;try{v=JSON.parse(localStorage.getItem("mmeditor.roll")||"null")}catch(_){}if(v&&typeof v==="object"){if(v.len>=1&&v.len<=64)S.rollLen=Math.round(v.len)}})();
function rollPrefs(){try{localStorage.setItem("mmeditor.roll",JSON.stringify({len:S.rollLen}))}catch(_){}}
function rollKeysHtml(){return`<span class="rollkeys"><button class="akey" id="rolllen" title="The length a new note gets: click for the next, shift-click the one before (dragging a note's end sets it too)" aria-label="New note length">${rowIcon("note")}<b>${MmRoll.say(S.rollLen)}</b></button></span>`}
function syncRollKeys(){const l=$("#rolllen b")||$("#rolllen");if(l)l.textContent=MmRoll.say(S.rollLen);const c=$("#seq canvas.roll[data-big]");if(c){const tp=ROLL_TIP(+c.dataset.t);c.title=tp;c.setAttribute("aria-label",tp)}}
function setRollLen(L,say){L=clamp(Math.round(L),1,64);if(L!==S.rollLen){S.rollLen=L;rollPrefs();syncRollKeys()}if(say)toast(`New notes: ${MmRoll.say(L)}.`)}
/* the Len key: the next (shift: the one before) of 1/16 1/8 1/4 1/2 1 bar, from where it is */
function stepRollLen(back){const Ls=MmRoll.LENGTHS,n=back?[...Ls].reverse().find(x=>x<S.rollLen)??Ls[Ls.length-1]:Ls.find(x=>x>S.rollLen)??Ls[0];setRollLen(n,true)}
Keys.bind({id:"roll-length",scope:"seq",area:"Roll",keys:["drag a note's end"],group:"Pattern",does:"The note's length (a NOTE OFF where it ends; a MIDI note's LEN, 6 a step); new notes get it too. Up to the track's next trig, past the pattern's end onto its start"});
const midiOf=t=>isMidiT(t)?{kitLen:trk(t).v.MID[0]}:null;
/* changes ([step, value]) into the view; the steps changed */
function rollPut(t,changes){const tr=trk(t);for(const[k,v] of changes){tr.steps[k]=v;if(!v||v.off){tr.slide.delete(k);clearStepLocks(t,k)}}return changes.map(([k])=>k)}
/* which NOTE OFFs are a note's own (the machine does not say): rollOwn, by a note drawn or lengthened here, the one that ends it
   and the steps that had one before (MmRoll.remove); handOffs, the ones set by hand (alt-click, shift-click, the step menu):
   they stay when the note before them goes. By pattern, track and step; gone with the page: then the NOTE OFF that ends a
   note is its own */
const rollOwn=new Map(),handOffs=new Set(),offKey=(t,s)=>S.pat+"|"+t+"|"+s;
function handOff(t,s){trk(t).steps[s]?.off?handOffs.add(offKey(t,s)):handOffs.delete(offKey(t,s))}
/* the NOTE OFF that ends the note on s, or -1 (a MIDI note ends by its LEN, unless that is 127) */
function rollCloser(t,s){return isMidiT(t)&&midiLenOf(t,s)<MmRoll.LEN_HOLD?-1:MmRoll.closer(trk(t).steps,S.len,s)}
/* the note on s lasts L steps (MmRoll.setLen): its NOTE OFFs and, on a MIDI track, its LEN lock. The steps changed,
   whether a lock did, the length it got (at most to the next trig) and the NOTE OFF it put down (-1: none) */
function rollLen(t,s,L){const st=trk(t).steps,at=offKey(t,s),own=rollOwn.get(at)||{off:rollCloser(t,s),over:[]},was=st.map(x=>!!x?.off);
 const r=MmRoll.setLen(st,S.len,s,L,midiOf(t)),off=(r.steps.find(([,v])=>v&&v.off)||[-1])[0],touched=rollPut(t,r.steps);let lock=false;
 for(const[k,v] of r.steps)if(v)handOffs.delete(offKey(t,k));else if(k!==own.off)own.over.push(k);
 {const o=MmRoll.closer(st,S.len,s);if(o>=0&&was[o]&&o!==own.off)own.over.push(o);own.off=o;rollOwn.set(at,own)}
 if(isMidiT(t)){const key=lkKey(t,"MID.0"),m=S.locks.get(key),had=m?.get(s);if(r.len==null){if(had!=null){m.delete(s);if(!m.size)S.locks.delete(key);lock=true}}else if(had!==r.len&&setLock(t,"MID.0",s,r.len))lock=true}
 return{touched,lock,L:r.L,off}}
/* a note removed as a person means it (a click on it, Alt-click, the erase drag): its own NOTE OFF goes too, one it was drawn over is back, one set by hand stays (MmRoll.remove); the earlier note runs on to the next trig or NOTE OFF */
function rollRemove(t,s){return rollPut(t,MmRoll.remove(trk(t).steps,S.len,s,{...rollOwn.get(offKey(t,s)),keep:k=>handOffs.has(offKey(t,k)),held:!isMidiT(t)||midiLenOf(t,s)>=MmRoll.LEN_HOLD}))}
/* the note under the pointer deleted (one chord note of several: just that pitch); the steps changed */
function rollDelNote(t,h){const st=trk(t).steps[h.s];if(h.k>0||(st.n&&st.n.length>1)){st.n.splice(h.k,1);return[h.s]}return rollRemove(t,h.s)}
/* B-179: the length a new note on track t gets. With the arpeggiator on (KEY, SID, ADD) a synth track's note is drawn as
   the machine's TRIG key writes it: no NOTE OFF, held to the track's next trig. The firmware's arpeggiator runs while
   the note is held, and a NOTE OFF one step later (the 1/16 draw length) released it after one arpeggiated note: "the
   arp does not repeat a single note". Dragging the note's end still gives it a NOTE OFF. */
function drawLen(t){return !isMidiT(t)&&trk(t).arp.MODE>0?S.len:S.rollLen}
/* a new note on step s at pitch n that lasts the draw length */
function rollAdd(t,s,n){const st=trk(t).steps;rollOwn.set(offKey(t,s),{off:-1,over:st[s]?.off?[s]:[]});st[s]=note(n);const r=rollLen(t,s,drawLen(t));return{touched:new Set([s,...r.touched]),lock:r.lock,off:r.off}}
function rollDown(c,e){if(e.button!==0)return;const t=+c.dataset.t;if(t!==S.sel){select(t);return}
 {const G=laneGeom(c);if(e.button===0&&onKeys(c,G,e)){const n=rollRow(c,G,e);if(n==null)return;if(isMidiT(t)){kbTell("midi","The keys play the synth tracks: a MIDI track's notes go to the MIDI OUT only.");return}rollDrag={mode:"key",t,c};rollKey(t,n);drawEd(c);return}}
 const h=laneHit(c,e);if(!h)return;const tr=trk(t);
 if(e.metaKey||e.ctrlKey)return;	/* ⌘ selects (77-select.js), Ctrl on a Mac is the step menu's; the fill is in the step menu (K7) */
 if(h.k>=0&&e.altKey){const st=tr.steps[h.s];let touched;touched=rollDelNote(t,h);rollDrag={mode:"erase",s:h.s,c,last:h.s,touched:new Set(touched)};redraw();return}
 if(h.k<0&&e.altKey){const st=tr.steps[h.cell];if(!st||st.off){tr.steps[h.cell]=st?.off?null:{off:1};handOff(t,h.cell);editStep(t,h.cell);rerenderSeq()}return}
 if(h.k>=0&&h.edge){rollDrag={mode:"len",s:h.s,k:h.k,c,wrap:!!h.wrap,touched:new Set([h.s]),lock:false,L:null};return}
 if(h.k>=0){rollSelectDown(c,e,h);return}	/* a note: its end lengthens it (above), its body moves it, across the steps or its pitch up or down; an empty place draws */
 const st=tr.steps[h.cell];
 S.rollLoT[t]??=S.rollLo;	/* the track's first note leaves the rows where they are (autoRange) */
 if(!st||st.off){const a=rollAdd(t,h.cell,h.n);rollSound(t,h.n);rollDrag={mode:"pitch",s:h.cell,k:0,c,moved:true,paint:true,touched:a.touched,lock:a.lock,paintOff:a.off}}
 else if(e.shiftKey){if(!st.n)st.n=[h.n];else if(!st.n.includes(h.n))st.n.push(h.n);rollSound(t,h.n);rollDrag={mode:"pitch",s:h.cell,k:st.n.length-1,c,moved:true}}
 else{if(!st.n)st.n=[h.n];else st.n[0]=h.n;rollSound(t,h.n);rollDrag={mode:"pitch",s:h.cell,k:0,c,moved:true}}
 redraw()}
/* select mode: a press in an empty place starts a box; on a note it selects the note (shift:
   the selection grows to it), and what the drag does next decides: across the steps it moves the selection, up or
   down the note's pitch */
function rollSelectDown(c,e,h){const t=S.sel,tr=trk(t);
 const sp=MmRoll.span(tr.steps,S.len,h.s,isMidiT(t)?{len:midiLenOf(t,h.s)}:null),x=S.stepSel;
 if(e.shiftKey&&x&&x.n===1&&x.t===rowT(t)){setSel({t:x.t,n:1,from:Math.min(x.from,sp.from),to:Math.max(x.to,sp.to)});return}
 const inside=inSel(t,h.s);if(!inside)setSel({t:rowT(t),n:1,from:sp.from,to:sp.to});
 rollDrag={mode:"note",c,s:h.s,k:h.k,cell0:h.cell,n0:h.n,moved:false,sel:true}}
/* the length a drag of a note's end makes, in steps from its trig: the column the pointer is past the middle of; on
   the part of a gate at the pattern's start, a step there is a step past the end; past the last column shown, a
   column's width a step more */
function rollLenAt(G,d,x){let e2=null;for(const k of G.vs){const q=G.col[k];if(q&&x>(q.x0+q.x1)/2)e2=k+1}if(e2==null)e2=G.a;
 if(d.wrap)e2+=S.len;else if(x>G.lastX){const q=G.col[G.b-1],cw=q?Math.max(4,q.x1-q.x0):16;e2=G.b+Math.floor((x-G.lastX)/cw)}
 return Math.max(1,e2-d.s)}
function rollStepTip(t,s){const st=trk(t).steps[s];if(!st)return"";const head=`Step ${s+1}: `;if(st.off)return head+"NOTE OFF: ends the previous note";
 const env=[["a","AMP"],["f","FILTER"],["l","LFO"]].filter(([k])=>st[k]).map(([,n])=>n).join(", "),pitch=st.n?.map(noteName).join(" + ");
 if(stepKind(st)==="trigless")return head+`Trigless trig (hollow square): no envelopes; ${pitch?"pitch "+pitch:"keeps the previous pitch"}; locks still apply`;
 if(!st.n)return head+`Pitchless trig (dashed bar): uses the previous pitch ${noteName(lastNote(t,s))}; fires ${env}`;
 return head+`Note ${pitch}; ${isMidiT(t)?"MIDI note":"fires "+env}`}
function rollMove(c,e){const t=+c.dataset.t;if(!rollDrag){if(t!==S.sel){c.style.cursor="pointer";return}const G=laneGeom(c),n=rollRow(c,G,e),key=onKeys(c,G,e);
  if((S.rollHov?.n??null)!==n||S.rollHov?.t!==t){S.rollHov=n==null?null:{t,n};drawEd(c)}
  if(key){c.style.cursor=n==null?"default":"pointer";c.title=n==null?ROLL_TIP(t):noteName(n);return}const h=laneHit(c,e);c.style.cursor=h?.edge?"ew-resize":h?.k>=0?"move":"crosshair";c.title=h&&(h.k>=0||trk(t).steps[h.cell]?.off)?rollStepTip(t,h.k>=0?h.s:h.cell):ROLL_TIP(t);return}
 if(rollDrag.mode==="key"){const d=rollDrag,n=rollRow(d.c,laneGeom(d.c),e);if(n!==d.n){if(d.n!=null)keyNote(d.t,d.n,0);rollKey(d.t,n);S.rollHov=n==null?null:{t:d.t,n};drawEd(d.c)}return}
 c=rollDrag.c;const d=rollDrag,G=laneGeom(c),p=G.at(e);
 if(d.mode==="note"||d.mode==="move"){const h=laneHit(c,e),cell=h?h.cell:d.cell0,n=clamp(G.lo+G.rows-1-Math.floor((p.y-G.top)/G.rh),0,127);
  if(d.mode==="note"){if(cell!==d.cell0){d.mode="move";const o=trk(S.sel).steps[d.s]?.n?.[Math.max(0,d.k)];if(o!=null)rollSound(S.sel,o)}else if(n!==d.n0&&d.k>=0){Object.assign(d,{mode:"pitch"});rollMove(c,e);return}else return}
  const x=S.stepSel;if(!x)return;const ghost=StepSel.dropAt(x,{from:{t:x.t,s:d.cell0},at:{t:x.t,s:cell}},S.len,allT().length);d.ghost=ghost.from!==x.from?ghost:null;syncSel(d.ghost);return}
 if(rollPaintMove(c,e))return;const tr=trk(S.sel),st=tr.steps[d.s];if(!st)return;
 if(d.mode==="pitch"){const n=clamp(G.lo+G.rows-1-Math.floor((p.y-G.top)/G.rh),0,127);if(st.n&&st.n[d.k]!==n){st.n[d.k]=n;d.moved=true;rollSound(S.sel,n);redraw()}}
 else if(d.mode==="len"){const L=rollLenAt(G,d,p.x);if(L===d.want)return;d.want=L;const q=rollLen(S.sel,d.s,L);q.touched.forEach(k=>d.touched.add(k));d.lock=d.lock||q.lock;d.L=q.L;d.moved=true;redraw()}}
/* Paint (the Machinedrum Editor's drag across steps, MM-PORT-PLAN.md 2026-10-05): a new note dragged sideways out of its
   column paints a note at its pitch on every empty step the pointer crosses, the last one lasting the draw length
   (the NOTE OFF the drag put down moves with it); Alt-press on a note deletes it, and the drag goes on deleting every
   note it crosses (its slide and locks; the earlier note runs on to the next trig or NOTE OFF). The steps: mmPaint (52-gen.js) and
   MmRoll. Nothing is sent before the release (an intent shows the view again, which would draw the roll anew under
   the pointer): then one steps intent (editSpan), one undo step. The columns between two moves count too. */
function rollPaintMove(c,e){const d=rollDrag;if(d.mode==="pitch"&&!d.paint)return false;if(d.mode!=="pitch"&&d.mode!=="paint"&&d.mode!=="erase")return false;
 const s=laneHit(c,e)?.cell;if(s==null||s===d.last||s>=S.len)return d.mode!=="pitch";
 const t=S.sel,tr=trk(t);if(d.mode==="pitch"){const st=tr.steps[d.s];if(!st?.n)return false;Object.assign(d,{mode:"paint",n:st.n[0],last:d.s,painted:new Set([d.s])})}
 if(d.mode==="erase"){const a=Math.min(d.last,s),b=Math.max(d.last,s);for(let k=a;k<=b;k++)if(tr.steps[k]&&!tr.steps[k].off)rollRemove(t,k).forEach(x=>d.touched.add(x))}
 else{if(d.paintOff>=0&&tr.steps[d.paintOff]?.off){tr.steps[d.paintOff]=null;d.touched.add(d.paintOff)}
  for(const[k,x] of mmPaint(tr.steps,d.last,s,"paint",d.n)){tr.steps[k]=x;d.touched.add(k);d.painted.add(k)}
  const q=rollLen(t,Math.max(...d.painted),drawLen(t));q.touched.forEach(k=>d.touched.add(k));d.lock=d.lock||q.lock;d.paintOff=q.off}
 d.last=s;redraw();return true}
/* the steps a drag changed, as one steps intent over their span (one per step would not do: each intent shows the
   view again from the documents and its own writes, so the later steps' changes were gone before they were sent);
   locks: the span's locks too (a MIDI note's LEN, the locks of the steps a note left) */
function editSpan(t,touched,locks,note){const ss=[...touched];if(!ss.length)return;if(note!=null)UndoWords.next(`NOTE, TRACK ${tLabel(t).replace(/^T/,"")} STEP ${note+1}`);const a=Math.min(...ss),b=Math.max(...ss)+1;edit("steps",{from:a,to:b,rows:[rangeRow(t,a,b,locks)]})}
/* the drag's edit, when it ends: the dragged step's notes, or its length (a synth track's NOTE OFFs, a MIDI track's
   LEN lock), or the steps a paint or an erase touched, or the box's selection, or the selection moved */
function rollUp(){const d=rollDrag;rollDrag=null;rollSound(null,null);if(d?.mode==="key"){if(d.n!=null)keyNote(d.t,d.n,0);drawEd(d.c);return}const t=S.sel;
 /* a press on a note that went nowhere is a click: the note is deleted (Radek, 2026-12-30: a click adds, a click again deletes); a drag moves it, ⌘-click selects it */
 if(d?.mode==="note"||d?.mode==="len"&&!d.moved){if(trk(t).steps[d.s]){const touched=rollDelNote(t,d);S.stepSel=null;editSpan(t,new Set(touched),true,d.s);renderTop();rerenderSeq()}syncSel();return}
 if(d?.mode==="move"){syncSel();if(d.ghost)selMoveTo(d.ghost.from);return}
 if(d?.mode==="paint"||d?.mode==="erase"){editSpan(t,d.touched,true,d.mode==="paint"&&d.painted.size===1?Math.min(...d.painted):null);const n=d.mode==="paint"?d.painted.size:d.touched.size;if(n>1)toast(`${d.mode==="paint"?"Painted":"Erased"} ${n} ${d.mode==="paint"?"notes":"steps"} of ${tLabel(t)}${d.mode==="paint"?" with "+noteName(d.n):""} (one undo step).`);renderTop();rerenderSeq();return}
 if(!d?.moved)return;
 if(d.mode==="len"){editSpan(t,d.touched,d.lock,d.s);if(d.L){setRollLen(d.L);toast(`${tLabel(t)} step ${d.s+1}: ${MmRoll.say(d.L)}${d.L<d.want?" (the next trig ends it)":""}; new notes get it too.`)}rerenderSeq();return}
 if(d.touched)editSpan(t,d.touched,d.lock,d.s);else editStep(t,d.s);
 rerenderSeq()}

/* ===== A trig's marks in the roll (2026-10-12, Radek: "needs to be simple to use"; temp/review-1/foot-design): no trig
   type row, no A F L row, no foot marks. What a trig has besides its note is a small quiet mark on the note, shown only
   where it does something, and set in the step menu (77-select.js):
   - the envelopes it fires (the manual's trig tracks AMP, FILTER, LFO), only when not all three: three small ticks in
     A F L order inside the bar's start, lit for the ones it fires (the letters where the bar has room)
   - a trigless trig (no envelope: locks only): a small hollow square in its step
   - over the note's top: a lock (a dot), a slide (a small ramp, only on a step with a lock: a slide glides a locked value
     to its next lock, without a lock it does nothing), swing (a teal slant, only on a step with a trig: swing delays trigs)
   - a NOTE OFF: the machine's yellow TRIG LED as a small lamp at the top of its step (OFF where it ends no note). ===== */
const ENV3=[["a","A"],["f","F"],["l","L"]];
/* the envelope set most trigs of the track fire (a tie: all three): only a trig that differs is marked, a factory
   pattern (most trigs AMP only, say) stays calm and the odd one stands out */
function envUsual(t){const c=new Map();for(const st of trk(t).steps.slice(0,S.len)){if(!st||st.off||!st.n)continue;const k=ENV3.map(([b])=>st[b]?1:0).join("");c.set(k,(c.get(k)||0)+1)}
 let best="111",n=c.get(best)||0;for(const[k,v]of c)if(v>n){best=k;n=v}return best}
function rollEnvMarks(g,x0,x1,y,h,st,usual){const key=ENV3.map(([b])=>st[b]?1:0).join("");if(key===usual)return;const on=ENV3.filter(([k])=>st[k]),lcd=cssv("--scr");g.save();g.font="10px Silkscreen, monospace";
 const word=on.map(([,L])=>L).join(""),tw=g.measureText(word).width;
 if(x1-x0>=tw+12){g.fillStyle=lcd;g.fillText(word,x0+3,y+h/2+3)}
 else{const tk=2,gap=1,hh=Math.max(4,Math.min(8,h-6)),yy=y+(h-hh)/2;ENV3.forEach(([k],i)=>{g.globalAlpha=st[k]?1:.35;g.fillStyle=lcd;g.fillRect(x0+2+i*(tk+gap),st[k]?yy:yy+hh-2,tk,st[k]?hh:2)})}
 g.restore()}
/* the marks over a trig's note, left to right from its start: a small lock dot and a slide ramp only on a step locked
   on the parameter of the open lock lane (the lane shows the rest), a faint swing slant */
function rollTopMarks(g,G,t,s,x0,cw,yTop){const tr=trk(t),lk=S.dock==="locks"&&S.locks.get(lkKey(t,S.lane))?.has(s),sl=lk&&tr.slide.has(s),sw=tr.swing.has(s);if(!lk&&!sw)return;
 const ink=cssv("--ink"),y1=Math.max(1,yTop-1),y0=y1-4;let x=x0+1;g.save();
 if(lk){g.fillStyle=ink;g.beginPath();g.arc(x+2,y0+2,1.5,0,7);g.fill();x+=5}
 if(sl){g.fillStyle=ink;g.beginPath();g.moveTo(x,y1);g.lineTo(x+5,y0);g.lineTo(x+5,y1);g.closePath();g.fill();x+=6}
 if(sw&&x+4<=x0+cw+2){g.globalAlpha=.45;g.strokeStyle=cssv("--swg")||"#15a39a";g.lineWidth=1.5;g.beginPath();g.moveTo(x+.5,y0);g.lineTo(x+3.5,y1);g.stroke()}
 g.restore()}
/* a trigless trig: a small hollow square in its step, at its pitch (inside the rows shown) */
function rollTriglessBox(g,G,c0,n,ink){const cw=c0.x1-c0.x0,sz=Math.max(5,Math.min(10,cw-4,G.rh-4)),nn=Math.max(G.lo,Math.min(G.hi,n)),y=G.y(nn)+(G.rh-sz)/2,x=c0.x0+(cw-sz)/2;
 g.strokeStyle=ink;g.lineWidth=1.5;g.strokeRect(x+.75,y+.75,sz-1.5,sz-1.5);return{x,y,sz}}
/* the NOTE OFF lamp: the machine's yellow TRIG LED */
function rollOffLamp(g,x,cw){const sz=Math.max(4,Math.min(7,cw-4));g.save();g.fillStyle=cssv("--ledy")||"#e4c45c";g.strokeStyle=cssv("--ink");g.lineWidth=1;g.fillRect(x+2,2,sz,sz);g.strokeRect(x+2.5,2.5,sz-1,sz-1);g.restore()}
