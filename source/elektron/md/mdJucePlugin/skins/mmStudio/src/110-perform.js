
/* ===== Perform: keyboard modes, multi trig, multi map, multi env, assign, mutes ===== */
const PMODES=[["normal","Auto track","Keys play the track in focus (AUTO TRACK channel 9)."],["multi","Multi trig","One source plays all tracks as one big mono synth (channel 7)."],["map","Multi map","Key ranges start patterns, with offset, length and transpose (channel 8)."],["poly","Poly","Six voices of the track in focus with six voices. Other tracks go quiet."]];
/* 0.6 wave 9 (B-064), measured (PROBES-manual-gaps.md P10): POLY plays the machine's track in focus, the one selected
   here (HOST.keyMode presses its TRACK key); the MULTI ENV per MULTI TRIG mode */
/* our own engine: tracks that are free in the pattern play the chord, the others play on (elektronData/mmVoices.h) */
function polyN(){return S.polyVoices||6}
function polyHint(t){if(more())return`CHORDS: ${tLabel(t)} plays ${polyN()>1?`up to ${polyN()} notes at once, on tracks that are free in this pattern`:"one note at a time: every other track is in use"}. The other tracks play on. The sequencer plays ${tLabel(t)}'s chord notes. Select another track to play chords on it.`;
 return`POLY: ${tLabel(t)} plays six voices${t<6?` (TRACK ${t+1} on the machine)`:""}; the other tracks are silent, notes on their channels too. The sequencer plays ${tLabel(t)}'s chord notes. Select another track to move POLY there (its first chord can sound as one note).`}
const MENV_SAY=["shapes the notes of the MULTI TRIG channel, which play all tracks. After such a note, with REL under 127, every track stays silent until the next one or STOP.",
 "no effect in this mode. The envelope works in ALL TRK, SEQ START and SEQ TRNSP (Multi trig under Keyboard).",
 "shapes the pattern a MULTI TRIG note starts. After that note, with REL under 127, every track stays silent until the next one or STOP.",
 "shapes the pattern a MULTI TRIG note starts and transposes. After that note, with REL under 127, every track stays silent until the next one or STOP."];
function menvHint(){const m=S.multi.mode,play=S.mode!=="multi"&&m!==1;
 return`<b>${MTM[m]}:</b> ${MENV_SAY[m]}${play?` <span class="menvto">The keys play ${{normal:"AUTO TRACK",map:"MULTI MAP",poly:"POLY"}[S.mode]} now: choose <b>Multi trig</b> under Keyboard to hear it.</span>`:""}`}
const MTM=["ALL TRK","SPLIT KEY","SEQ START","SEQ TRNSP"],TIMS=["DIRECT","1/16","2/16","4/16","8/16","16/16","32/16"];
const isBlack=n=>[1,3,6,8,10].includes(n%12);
/* the on-screen keyboard: four octaves from C, inside the hardware's range C-0 to B-8 (MIDI 12 to 119, B-185). The stops
   run from C-0 to C-3, so the last stop ends on B-8 and every stop has the same key width (B-177). */
const KB_LO=12,KB_HI=119,KBOCT=[0,5],KB_WHITE_COUNT=28;
function kbRange(){const lo=12*(S.kbOct+1);return[lo,Math.min(lo+47,KB_HI)]}
function zoneOf(n){if(S.mode!=="multi"||S.multi.mode!==1)return null;return n>=S.multi.splitKey?"up":"lo"}
function mapRow(n){let lo=0;for(let i=0;i<S.mmap.length;i++){const r=S.mmap[i];if(n>=lo&&n<=r.hi)return i;lo=r.hi+1}return -1}
function renderKb(){const[lo,hi]=kbRange(),whites=[];for(let n=lo;n<=hi;n++)if(!isBlack(n))whites.push(n);const ww=100/KB_WHITE_COUNT;let h="",wi=0;
 for(let n=lo;n<=hi;n++){if(isBlack(n)){h+=`<div class="b${kbLit(n)}" data-key="${n}" style="left:${wi*ww-ww*.3}%;width:${ww*.6}%" aria-label="${noteName(n)}" title="${noteName(n)}"></div>`;continue}
  h+=`<div class="w${kbLit(n)}" data-key="${n}" style="left:${wi*ww}%;width:${ww}%" aria-label="${noteName(n)}" title="${noteName(n)}">${n%12===0?`<small>${noteName(n)}</small>`:""}</div>`;wi++}
 if(S.mode==="multi"&&S.multi.mode===1){const sk=S.multi.splitKey;let idx=whites.findIndex(w=>w>=sk);if(idx<0)idx=whites.length;const x=idx*ww;
  h+=`<div class="zone" style="left:0;width:${x}%;background:var(--ledg)"></div><div class="zone" style="left:${x}%;width:${whites.length*ww-x}%;background:var(--led)"></div><div class="splitm" id="splitm" style="left:${x}%" title="Drag the split point"><span>SPLIT ${noteName(sk)} · T${S.multi.splitTrack}-${synthT().length} above</span></div>`}
 return h}
function mapBands(){const[lo,hi]=kbRange(),whites=[];for(let n=lo;n<=hi;n++)if(!isBlack(n))whites.push(n);const ww=100/KB_WHITE_COUNT,xOf=n=>{let i=whites.findIndex(w=>w>=n);if(i<0)i=whites.length;return i*ww};let from=0;
 return S.mmap.map((r,i)=>{const a=Math.max(from,lo),b=Math.min(r.hi,hi);from=r.hi+1;if(b<lo||a>hi)return"";const x0=xOf(a),x1=xOf(b+1);return`<div class="band ${i===S.mmapSel?"sel":""}" data-band="${i}" style="left:${x0}%;width:${Math.max(2,x1-x0)}%">${r.pat<0?"CUR":patName(r.pat)}${r.trn!==0&&r.trn!==64?"":""}</div>`}).join("")}
/* The multi envelope as an ADSR (review 1, 2026-10-12: the old one drew REL 127 as a flat line with its dot left at the
   foot). Each stage has its own slot across the screen: ATK rises from 0 to the top, DEC falls to SUS, SUS holds, REL
   falls to 0; REL 127 is ∞ (the level holds until the next note), drawn as the sustain running on to the edge, dashed
   past its slot, with ∞. Every dot is on the curve. */
const MENV_G=W=>({a:W*.22,d:W*.22,hold:W*.16,r:W*.3});
function menvGeo(W,H){const e=S.menv,T=30,B=H-12,y=v=>B-v*(B-T),M=MENV_G(W),x0=4,ax=x0+e.ATK/127*M.a,dx=ax+e.DEC/127*M.d,s=e.SUS/127,hx=dx+M.hold,inf=e.REL>=127,rx=inf?hx+M.r:hx+e.REL/126*M.r;
 return{e,T,B,y,M,x0,ax,dx,s,hx,rx,inf}}
ED.menv={draw(g,W,H){const G=menvGeo(W,H),ink=cssv("--ink");grid(g,W,H);
  g.strokeStyle=ink;g.lineWidth=2;g.lineJoin="round";g.beginPath();g.moveTo(G.x0,G.y(0));g.lineTo(G.ax,G.y(1));g.lineTo(G.dx,G.y(G.s));g.lineTo(G.hx,G.y(G.s));
  if(G.inf){g.lineTo(G.rx,G.y(G.s));g.stroke();g.setLineDash([4,3]);g.beginPath();g.moveTo(G.rx,G.y(G.s));g.lineTo(W,G.y(G.s));g.stroke();g.setLineDash([]);
   g.fillStyle=ink;g.font="13px Silkscreen, monospace";g.fillText("∞",Math.min(W-14,G.rx+6),G.y(G.s)+(G.s>.85?16:-6))}
  else{g.lineTo(G.rx,G.y(0));g.stroke()}
  g.strokeStyle=inkA(.35);g.lineWidth=1;g.setLineDash([2,3]);g.beginPath();g.moveTo(G.hx+.5,G.T);g.lineTo(G.hx+.5,G.B);g.stroke();g.setLineDash([]);
  label(g,"All tracks"+(G.inf?" · REL ∞":""))},
 handles(W,H){const G=menvGeo(W,H),e=G.e;return[{x:Math.max(G.x0+2,G.ax),y:G.y(1),k:"ATK",drag:x=>e.ATK=clamp(Math.round((x-G.x0)/G.M.a*127))},
  {x:G.dx,y:G.y(G.s),k:"DEC · SUS",drag:(x,yy)=>{e.DEC=clamp(Math.round((x-G.ax)/G.M.d*127));e.SUS=clamp(Math.round((G.B-yy)/(G.B-G.T)*127))}},
  {x:G.rx,y:G.inf?G.y(G.s):G.y(0),k:G.inf?"REL ∞":"REL",drag:x=>{const v=(x-G.hx)/G.M.r*126;e.REL=v>=126.5?127:clamp(Math.round(v),0,126)}}]}};
const ASG_SAY={"JOY RL":"Tabletop: pitch bend. MIRR off = right only.","JOY U":"Tabletop: mod wheel (CC 1).","JOY D":"Tabletop: breath controller (CC 2).",VEL:"Velocity from the keys. The sequencer always plays velocity 100.",KEY:"Follows the last key: low for C-1, near max for C-8."};
function asgT(){return sideT(S.sel,false)}
function gridKeys(){const on=gridOn(),ch=GRID.chord&&S.mode==="poly";
 return`<span class="keyrow gridkeys"><button class="lkey" data-kbgrid="on" aria-pressed="${on}" title="Scale grid: every pad is a note of the scale, a row up is a fourth higher. The letter keys play the same scale: A to L from the key note, W to P an octave higher."><i class="led"></i>${rowIcon("pads")}Scale</button>${on?`<select id="kgroot" aria-label="Key">${Scales.names(GRID.root,GRID.scale).map((n,i)=>opt(i,n,GRID.root)).join("")}</select><select id="kgscale" aria-label="Scale">${Object.keys(Scales.ALL).map(n=>opt(n,n,GRID.scale)).join("")}</select><button class="lkey" data-kbgrid="chord" aria-pressed="${ch}" title="Chord: a pad plays three notes of the scale. ${more()?`They sound on tracks that are free in this pattern (${polyN()} now); the other tracks play on.`:"This is POLY: the other tracks are silent."}"><i class="led"></i>Chord</button>`:""}</span>`}
function renderPerform(){const pm=PMODES.find(p=>p[0]===S.mode),t=asgT(),tr=S.tracks[t],A=tr.assign,rows=A.tabs[S.asTab];
 const mtCtl=S.mode==="multi"?`<span class="seg" data-set="mtmode">${MTM.map((m,i)=>`<button data-v="${i}" aria-pressed="${S.multi.mode===i}">${m}</button>`).join("")}</span>
   ${S.multi.mode===1?`<span class="stepper"><span class="ilab">Upper from</span><button data-strk="-1">−</button><b class="mono">T${S.multi.splitTrack}</b><button data-strk="1">+</button></span>`:""}
   ${S.multi.mode>=2?`<span class="stepper"><span class="ilab">Timing</span><button data-tim="-1">−</button><b class="mono">${TIMS[S.multi.timing]}</b><button data-tim="1">+</button></span>`:""}`:"";
 const asRow=(r,k)=>`<div class="asrow"><b>${k+1}</b><span class="lgw"${lgAttr(`${tLabel(t)} ASSIGN ${ASN[S.asTab]} ${k+1} PAGE`)}><select id="asp${k}" aria-label="Assign ${k+1} page">${[...PAGES,"PTCH"].map(p=>opt(LPAGES.indexOf(p),p,r.pg)).join("")}</select></span><span class="lgw"${lgAttr(`${tLabel(t)} ASSIGN ${ASN[S.asTab]} ${k+1} DEST`)}><select id="asd${k}" aria-label="Assign ${k+1} destination">${destNames(t,r.pg).map((d,i)=>opt(i,d,r.d)).join("")}</select></span>${pc("asg",k,{t,label:"ADD"})}</div>`;
 const joy=S.asTab.startsWith("JOY");
 const selTrack=`<span class="seg trksel${more()?" sixteen":""}" data-set="astrk">${synthT().map(k=>{const p=S.mode==="poly";return`<button data-v="${k}" aria-pressed="${k===t}"${p?` class="${k===t?"polyt":more()?"":"polyoff"}" title="${k===t?`${tLabel(k)} plays POLY: ${polyN()} voices`:`${more()?"Plays on":"Silent in POLY"}. Click: ${tLabel(k)} plays POLY instead`}"`:""}><b>${tLabel(k)}</b><small>${shortM(S.tracks[k].m)}</small>${p&&k===t?`<em class="x6">×${polyN()}</em>`:""}</button>`}).join("")}</span>`;
 /* the stick's directions as arrows; the words are the tooltips (ASG_SAY) */
 const TABF={"JOY RL":["leftright","Stick left and right"],"JOY U":["up","Stick up"],"JOY D":["down","Stick down"]};
 const tabsH=`<span class="seg" data-set="astab">${Object.keys(A.tabs).map(k=>`<button data-v="${k}" aria-pressed="${S.asTab===k}" aria-label="${TABF[k]?.[1]??k}" title="${TABF[k]?.[1]??k}: ${ASG_SAY[k]} ADD −64…+63.">${TABF[k]?rowIcon(TABF[k][0]):k}</button>`).join("")}</span>`;
 const mirH=S.asTab==="JOY RL"?`<button class="lkey" data-mirr="1"${lgAttr(`${tLabel(t)} ASSIGN MIRROR`)} aria-pressed="${A.mirr}" aria-label="Mirror" title="Mirror: left is the opposite of right (MIRR)"><i class="led"></i>${rowIcon("mirror")}</button>`:"";
 const extrasH=`${joy?jxRowH(mirH):""}
    ${S.asTab==="KEY"?`<span class="keyrow"><button class="lkey" data-ktrk="hpf"${lgAttr(`${tLabel(t)} ASSIGN HPF`)} aria-pressed="${A.hpf}"><i class="led"></i>HPF tracks keys</button><button class="lkey" data-ktrk="lpf"${lgAttr(`${tLabel(t)} ASSIGN LPF`)} aria-pressed="${A.lpf}"><i class="led"></i>LPF tracks keys</button></span>`:""}`;
 const padH=`${joy?`<div class="joy" id="joy" title="${S.jx.edit?"Drag a rectangle: the region RANDOM moves in.":S.jx.hold?"Held: drag to move it, HOLD again lets it go.":"Drag the stick. It springs back (unless HOLD or RANDOM is on)."}"><span class="cross"></span><span class="cross2"></span><small class="jl">L</small><small class="jr">R</small><small class="ju">U</small><small class="jd">D</small>${jxRegH()}<span class="knobj" id="knobj" style="left:${50+S.joy.x*42}%;top:${50-S.joy.y*42}%"></span></div>`
     :`<div class="joy padinfo"><b>${S.asTab}</b><span>${ASG_SAY[S.asTab]}</span></div>`}`;
 const rowsH=`<div class="asrows">${rows.map(asRow).join("")}</div>`;
 const menvH=`<section class="card menvcard"><header><h3>Multi envelope</h3>${helpDot(menvHint().replace(/<[^>]+>/g,"")+" On top of every track's own envelope. For no effect: ATK 0, DEC, SUS and REL at 127.","menvsay")}<span title="Both DATA PAGE keys on the machine. Its effect depends on the kit's MULTI TRIG mode">all tracks · ${MTM[S.multi.mode]}${S.multi.mode===1?" · no effect":S.mode!=="multi"?" · not on keys":""}</span></header><div class="menvplot"><canvas class="ed" data-ed="menv" aria-label="Multi envelope. Drag the dots."></canvas></div>
    <div class="ctl" style="grid-template-columns:repeat(5,minmax(0,1fr))">${["ATK","DEC","SUS","REL","PORT"].map(n=>pc("menv",n,{})).join("")}</div>
    </section>`;
 const mutesH=`<section class="card mutecard"><header><h3>Mutes</h3><span title="FUNCTION + BANK GROUP on the machine. Mutes work on notes: a sound already playing rings out.">global</span></header>
    <div class="muterow"><div class="mutelab">Synth</div><div class="mutes12${more()?" sixteen":""}">${S.tracks.map((x,i)=>`<button class="${x.mute?"":"on"}" data-gmute="${i}" aria-pressed="${!x.mute}" title="${tLabel(i)} ${x.m}"><i class="led"></i>${tLabel(i)}</button>`).join("")}</div>
    <div class="mutelab">MIDI</div><div class="mutes12">${S.midi.map((x,i)=>`<button class="${x.mute?"":"on"}" data-gmute="${i+6}" aria-pressed="${!x.mute}" title="M${i+1} CH${x.ch}"><i class="led"></i>M${i+1}</button>`).join("")}</div></div>
</section>`;
 const scope=(w,tip)=>`<span class="scope" title="${tip}">${w}</span>`;
 const kbSay=(S.mode==="poly"?polyHint(t):pm[2])+(S.mode==="multi"?" "+{0:"Notes go to all tracks; each keeps its own arpeggiator.",1:`Keys from ${noteName(S.multi.splitKey)} play T${S.multi.splitTrack}-T${synthT().length}, keys below play T1-T${S.multi.splitTrack-1}. The multi envelope is not used here.`,2:"Each note restarts the pattern, transposed from C-4.",3:"The first note starts the pattern; later notes only transpose it, so the loop never breaks."}[S.multi.mode]:"");
 /* the page by what the hands do: the stick (big, at the left) with its track and assign rows beside it; then what belongs
    to all tracks, the mutes over a small multi envelope; the keyboard's own keys in one bar on top of the keyboard */
 const upper=`<div class="perf3">
   <section class="card trkcard"><div class="padcol">${padH}</div><div class="asgcol"><header><h3>${joy?"Joystick · assign":"Assign"}</h3>${scope(`${tLabel(t)} · ${shortM(tr.m)}`,"These settings belong to the selected track")}${SecKeys.some("copy", "clear", "paste")}</header>${selTrack}${tabsH}${rowsH}${extrasH}</div></section>
   <div class="perfside">${mutesH}${menvH}</div></div>`;
 const kbBar=`<div class="kbcard kbtitle${S.mode==="map"?" mapsum":""}"><h3>Keyboard</h3>${helpDot(kbSay,"kbhint")}<span class="keyrow">${PMODES.map(([k,n])=>`<button class="lkey" data-pmode="${k}" aria-pressed="${S.mode===k}"><i class="led"></i>${n}</button>`).join("")}</span>${mtCtl}${S.mode==="map"?`<button data-mapopen="1" id="mapopen" title="GLOBAL › CONTROL › MULTIMAP EDIT, stored in the global slot: ${S.mmap.length} ranges, shown as bands above the keys. The table opens in its own window.">Edit Multi map…</button>`:""}
   ${S.mode==="normal"||S.mode==="poly"?gridKeys():""}
   <button class="lkey kbfollow" data-kbfollow="1" aria-pressed="${S.kbFollow}" aria-label="Follow" title="Follow: the keyboard moves to the octave of a note you play outside it: from a MIDI keyboard or the computer keys, never from a click on the keys, and not while another key is held."><i class="led"></i>${rowIcon("follow")}</button><span class="stepper"><span class="ilab">Octave</span><button data-kboct="-1" aria-label="Octave down"${S.kbOct<=KBOCT[0]?" disabled":""}>−</button><b class="mono">${noteName(kbRange()[0])}</b><button data-kboct="1" aria-label="Octave up"${S.kbOct>=KBOCT[1]?" disabled":""}>+</button></span></div>`;
 $("#main").innerHTML=`<div class="perf ${S.mode==="map"?"map":""}">
  ${upper}
  <div class="kbsec">${kbBar}
  <div class="kbwrap">${S.mode==="map"?`<div class="mapbands">${mapBands()}</div>`:""}${gridOn()?gridHtml():`<div class="kb" id="kb">${renderKb()}</div>`}
   <div class="trklamps${more()?" sixteen":""}" id="trklamps">${S.tracks.map((x,i)=>{const p=S.mode==="poly";return`<span${p?` class="${i===t?"polyt":more()?"":"polyoff"}" title="${i===t?polyN()+" voices in POLY":more()?"Plays on":"Silent in POLY"}"`:""}><i class="led" data-lamp="${i}"></i>${tLabel(i)}${more()?"":" "+shortM(x.m)}${p&&i===t?`<em class="x6">×${polyN()}</em>`:""}</span>`}).join("")}<span class="hint" id="kbinfo" style="margin-left:auto"></span></div></div>
  </div></div>`;
 /* the cards keep their hints in view (tipify went with the Sound page's groups) */
 drawMapDlg();syncControls();redraw()}

/* 0.9.1 (tester request): the Multi map table is a dialog of its own, like GLOBAL (#mappop, the modal layer's panel), so the
   Perform page does not scroll. Its value boxes are the page's: #main's handlers serve it too (130-main.js onMain). */
let MAPOPEN=false;
function mapTableH(){return`<table class="mmap">`+`<thead><tr><th>Range</th><th>Pattern</th><th>Offset</th><th>Length</th><th>Transpose</th><th>Timing</th><th></th></tr></thead><tbody>${(()=>{let lo=0;return S.mmap.map((r,i)=>{const a=lo;lo=r.hi+1;return`<tr class="${i===S.mmapSel?"sel":""}" data-mrow="${i}"><td class="mono">${noteName(a)} – <span class="stepper"><button data-mhi="-1" data-i="${i}" ${i===S.mmap.length-1?"disabled":""}>−</button><b class="mono">${i===S.mmap.length-1?"G-9":noteName(r.hi)}</b><button data-mhi="1" data-i="${i}" ${i===S.mmap.length-1?"disabled":""}>+</button></span></td>
    <td><select id="mpat${i}" data-mpat="${i}" aria-label="Pattern">${opt(-1,"CUR",r.pat)}${Array.from({length:128},(_,p)=>opt(p,patName(p),r.pat)).join("")}</select></td><td style="width:90px">${pc("mmap","ofs",{extra:`data-i="${i}"`,label:"OFS"})}</td><td style="width:90px">${pc("mmap","len",{extra:`data-i="${i}"`,label:"LEN"})}</td><td style="width:90px">${pc("mmap","trn",{extra:`data-i="${i}"`,label:"TRN"})}</td><td style="width:90px">${pc("mmap","tim",{extra:`data-i="${i}"`,label:"TIM"})}</td>
    <td><button class="iconkey" data-mdel="${i}" aria-label="Delete range" title="Delete range (FUNCTION + UP)" ${S.mmap.length<2?"disabled":""}>×</button></td></tr>`}).join("")})()}</tbody></table>
   <div class="btnrow"><button data-madd="1">Split selected range</button><span class="hint">A range's lower key is the key after the one above. LEN needs an offset first. Timing waits for a bar line.</span></div>`}
function drawMapDlg(){const pop=$("#mappop");if(!pop)return;
 if(MAPOPEN&&(S.ws!=="perform"||S.mode!=="map"))MAPOPEN=false;
 if(!MAPOPEN){if(!pop.hidden)pop.hidden=true;pop.innerHTML="";return}
 const a=document.activeElement,fk=a&&pop.contains(a)?(a.id?"#"+a.id:a.dataset.g?`[data-g="${a.dataset.g}"][data-n="${a.dataset.n}"][data-i="${a.dataset.i}"]`:""):"";
 pop.innerHTML=`<div class="libhead"><span class="cap">Multi map</span><span class="note">GLOBAL › CONTROL › MULTIMAP EDIT · stored in the global slot</span><button class="libx" data-mapclose="1" aria-label="Close" title="Close (Esc)">${rowIcon("close")}</button></div><section class="maprow">${mapTableH()}</section>`;
 enhanceSelects(pop);syncControls();pop.hidden=false;
 if(fk){const el=pop.querySelector(fk);if(el&&document.activeElement!==el)el.focus({preventScroll:true})}}
function openMap(){if(S.mode!=="map")return;MAPOPEN=true;drawMapDlg()}
function closeMap(){MAPOPEN=false;const pop=$("#mappop");if(pop){pop.hidden=true;pop.innerHTML=""}}
document.addEventListener("click",e=>{if(e.target.closest?.("[data-mapopen]")){openMap();return}if(e.target.closest?.("[data-mapclose]"))closeMap()});
let kbDown=null,lampT={};
/* The scale grid in the keyboard's place (shared/deskScales.js), in AUTO TRACK and POLY, where the keys play one track.
   Every pointer holds its own pad. Chord is POLY: a track alone plays one note at a time. The letter keys follow it. */
const GRID={on:false,root:0,scale:"Minor",chord:false,held:new Map()},GRID_COLS=12;
const gridOn=()=>GRID.on&&(S.mode==="normal"||S.mode==="poly");
const gridNotes=(base,d)=>Scales.notes({...GRID,chord:GRID.chord&&S.mode==="poly"},base,d).slice(0,S.mode==="poly"?polyN():1);
function gridHtml(){const rows=innerHeight<820?3:4;
 return`<div class="kbgrid" id="kbgrid" role="group" aria-label="Scale grid" style="grid-template-columns:repeat(${GRID_COLS},minmax(0,1fr));grid-template-rows:repeat(${rows},minmax(0,1fr))">${Scales.cells(GRID,kbRange()[0],GRID_COLS,rows).filter(c=>c.n<=127).map(c=>`<button type="button" class="${c.kind+kbLit(c.n)}" data-d="${c.d}" data-key="${c.n}" aria-label="${gridName(c.n)}">${gridName(c.n)}</button>`).join("")}</div>`}
const gridName=n=>Scales.names(GRID.root,GRID.scale)[n%12]+(n%12===GRID.root?Math.floor(n/12)-1:"");
function gridPlay(id,d){const h=GRID.held.get(id);if(h&&h.d===d)return;gridStop(id);const t=asgT(),ns=gridNotes(kbRange()[0],d);if(!ns.length)return;
 GRID.held.set(id,{d,t,ns});ns.forEach(n=>keyNote(t,n,100));paintKb();const el=$("#kbinfo");if(el)el.textContent=`${tLabel(t)} ${ns.map(gridName).join(" ")}`}
function gridStop(id){const h=GRID.held.get(id);if(!h)return;GRID.held.delete(id);const on=new Set([...GRID.held.values()].flatMap(x=>x.t===h.t?x.ns:[]));h.ns.forEach(n=>{if(!on.has(n))keyNote(h.t,n,0)});paintKb()}
const gridStopAll=()=>[...GRID.held.keys()].forEach(gridStop);
document.addEventListener("pointerdown",e=>{const b=e.target.closest?.("#kbgrid [data-d]");if(!b||e.button>0||e.ctrlKey)return;e.preventDefault();gridPlay(e.pointerId,+b.dataset.d);b.hasPointerCapture?.(e.pointerId)&&b.releasePointerCapture(e.pointerId)});
document.addEventListener("pointermove",e=>{if(!GRID.held.has(e.pointerId))return;if(e.pointerType==="mouse"&&!e.buttons){gridStop(e.pointerId);return}
 const b=document.elementFromPoint(e.clientX,e.clientY)?.closest("#kbgrid [data-d]");if(b)gridPlay(e.pointerId,+b.dataset.d)});
for(const ev of ["pointerup","pointercancel"])document.addEventListener(ev,e=>gridStop(e.pointerId));
addEventListener("blur",gridStopAll);
/* the grid's own keys: on, the chord (POLY and back) */
document.addEventListener("click",e=>{const b=e.target.closest?.("[data-kbgrid]");if(!b)return;[...KB.held.keys()].forEach(homeUp);gridStopAll();
 if(b.dataset.kbgrid==="on"){GRID.on=!GRID.on;if(!GRID.on&&GRID.chord&&S.mode==="poly")gridChord(false);perfPrefs();render();return}
 gridChord(!(GRID.chord&&S.mode==="poly"))});
function gridChord(on){GRID.chord=on;if((S.mode==="poly")!==on)document.querySelector(`[data-pmode="${on?"poly":"normal"}"]`)?.click();else render()}
function gridPick(id,v){gridStopAll();if(id==="kgroot")GRID.root=+v;else GRID.scale=v;perfPrefs();render()}
function flashTracks(ts){ts.forEach(i=>{const l=$(`[data-lamp="${i}"]`);if(!l)return;l.classList.add("on");clearTimeout(lampT[i]);lampT[i]=setTimeout(()=>l.classList.remove("on"),160)})}
/* B-062, I-002: the keys lit, one state the keyboard is drawn from (so a render during a hold keeps it): dn the key the
   mouse holds and those the computer keyboard holds (KB.held), mi those a MIDI keyboard holds (the plug-in's midiHeld) */
const KBLIT={mouse:null,midi:new Set()};
function kbLit(n){return(KBLIT.mouse===n||[...KB.held.values()].some(h=>h.n===n||h.ns?.includes(n))||[...GRID.held.values()].some(h=>h.ns.includes(n))?" dn":"")+(KBLIT.midi.has(n)?" mi":"")}
function paintKb(){$$("canvas.roll[data-big]").forEach(drawEd);$$(".kb [data-key],.kbgrid [data-key]").forEach(k=>{const c=kbLit(+k.dataset.key);k.classList.toggle("dn",c.includes("dn"));k.classList.toggle("mi",c.includes("mi"))})}
/* I-062: the keyboard follows the octave of a played note. Rules: only a note outside the four octaves shown moves it
   (the new range has the note's octave second, so the neighbours stay in view; a manual + / - works as before), only
   when no other key is held (mouse, computer keys, MIDI), so the keys under the fingers never jump, and a click on
   the keys never moves it. kbFollowOct is the pure rule. */
function kbFollowOct(n,cur){const lo=12*(cur+1);if(n>=lo&&n<=Math.min(lo+47,KB_HI))return cur;return clamp(Math.floor(n/12)-2,KBOCT[0],KBOCT[1])}
const kbAnyHeld=()=>KBLIT.mouse!=null||GRID.held.size>0||KB.held.size>0||KBLIT.midi.size>0;
function kbFollow(n){if(!S.kbFollow)return false;const o=kbFollowOct(n,S.kbOct);if(o===S.kbOct)return false;S.kbOct=o;if(S.ws==="perform")render();return true}
function setMidiHeld(notes){Drums.held(notes);const was=kbAnyHeld();KBLIT.midi=new Set(notes||[]);if(!was&&KBLIT.midi.size)kbFollow(Math.min(...KBLIT.midi));paintKb()}
/* a key shown held by the mouse (null: none) and the keyboard's info line (null: unchanged) */
function setKeyDown(n,info){KBLIT.mouse=n;paintKb();const el=$("#kbinfo");if(el&&info!=null)el.textContent=info}
function playKey(n){if(S.mode==="normal")Drums.played(asgT(),n);if(HOST.playKey)return HOST.playKey(n);setKeyDown(n,null);let ts=[],msg="";
 if(S.mode==="normal"||S.mode==="poly"){const t=asgT();ts=[t];msg=`${S.mode==="poly"?"POLY ":""}${tLabel(t)} ${noteName(n)}`}
 else if(S.mode==="multi"){const m=S.multi.mode;if(m===0){ts=synthT();msg=`All tracks ${noteName(n)}`}else if(m===1){const up=n>=S.multi.splitKey,a=S.multi.splitTrack-1;ts=synthT().filter(i=>up===(i>=a));msg=`${up?"Upper":"Lower"} zone ${noteName(n)}`}
  else{S.mtTrn=n-60;msg=`${m===2?"Restart":"Transpose"} pattern ${S.mtTrn>=0?"+":""}${S.mtTrn}${S.multi.timing?" at the next "+TIMS[S.multi.timing]:""}`;if(!S.playing)togglePlay();else if(m===2){S.step=-1}ts=synthT()}}
 else{const i=mapRow(n);if(i>=0){const r=S.mmap[i];S.mmapSel=i;msg=`${noteName(n)} › ${r.pat<0?"current":patName(r.pat)} from step ${r.ofs+1}${r.len?", "+r.len+" steps":""}${r.trn!==64&&r.trn?"":""}`;$$(".band").forEach(b=>b.classList.toggle("sel",+b.dataset.band===i))}}
 flashTracks(ts);setKeyDown(n,msg)}

/* ===== I-061: the joystick's HOLD and RANDOM, and the prefs of Perform (per viewer, localStorage) =====
   The stick has one way to the machine: joySet -> HOST.joy -> the adapter's MIDI (pitch bend, CC 1, CC 2, coalesced per
   message kind like a hand drag). HOLD keeps the stick where the hand left it. RANDOM glides it to a random point of a
   region of the field, then to the next, at the chosen speed. A timer of 33 ms runs only while one of them is on. The
   hand wins while it drags; on release HOLD keeps the new place and RANDOM goes on from it. STOP, a machine stop and
   PANIC end RANDOM (the stick returns to the middle unless HOLD is on); PANIC also ends HOLD. A different track in the
   assign card ends both: the track they were on gets the middle first. */
const JX_TICK=33;
let jxTimer=null,jxTarget=null,jxTrack=null;
(()=>{let v=null;try{v=JSON.parse(localStorage.getItem("mmeditor.perform")||"null")}catch(_){}
 if(v&&typeof v==="object"){Object.assign(GRID,Scales.valid(v.grid));if(typeof v.follow==="boolean")S.kbFollow=v.follow;if(v.speed>=1&&v.speed<=10)S.jx.speed=Math.round(v.speed);if(v.reg)S.jx.reg=jxNormReg(v.reg)}})();
function perfPrefs(){try{localStorage.setItem("mmeditor.perform",JSON.stringify({grid:{on:GRID.on,root:GRID.root,scale:GRID.scale},follow:S.kbFollow,speed:S.jx.speed,reg:S.jx.reg}))}catch(_){}}
/* a region: ordered corners, inside the field, at least 0.1 wide and high (a point is a stick that never moves: HOLD does that) */
function jxNormReg(r){const c=v=>clamp(+v||0,-1,1);let x0=c(r.x0),x1=c(r.x1),y0=c(r.y0),y1=c(r.y1);if(x0>x1)[x0,x1]=[x1,x0];if(y0>y1)[y0,y1]=[y1,y0];
 if(x1-x0<.1){const m=clamp((x0+x1)/2,-.95,.95);x0=m-.05;x1=m+.05}if(y1-y0<.1){const m=clamp((y0+y1)/2,-.95,.95);y0=m-.05;y1=m+.05}return{x0,y0,x1,y1}}
/* speed 1-10: field units a second (the field is 2 wide): 0.15 at 1, 3.1 at 10 */
const jxUnits=s=>.15*Math.pow(1.4,clamp(s,1,10)-1);
function jxPick(reg,rnd){return{x:reg.x0+(rnd?rnd():Math.random())*(reg.x1-reg.x0),y:reg.y0+(rnd?rnd():Math.random())*(reg.y1-reg.y0)}}
/* one step of dt seconds from p towards tgt: the new place, and whether it arrived. Pure. */
function jxStep(p,tgt,speed,dt){const dx=tgt.x-p.x,dy=tgt.y-p.y,d=Math.hypot(dx,dy),st=jxUnits(speed)*dt;if(d<=st)return{x:tgt.x,y:tgt.y,hit:true};return{x:p.x+dx/d*st,y:p.y+dy/d*st,hit:false}}
const jxOn=()=>S.jx.hold||S.jx.rand;
function jxRegH(){const r=S.jx.reg;if(!S.jx.edit&&!S.jx.rand)return"";const L=v=>50+v*42;return`<span class="jreg${S.jx.edit?" edit":""}" style="left:${L(r.x0)}%;top:${L(-r.y1)}%;width:${(r.x1-r.x0)*42}%;height:${(r.y1-r.y0)*42}%"></span>`}
function jxRowH(mir=""){const j=S.jx;return`<div class="jxrow"><span class="keyrow"><button class="lkey" data-jx="hold" aria-pressed="${j.hold}" aria-label="Hold" title="Hold: the stick stays where it is until you press this again. Drag it to move it."><i class="led"></i>${rowIcon("hold")}</button><button class="lkey" data-jx="rand" aria-pressed="${j.rand}" aria-label="Random" title="Random: the stick moves by itself inside the region. STOP and PANIC end it."><i class="led"></i>${rowIcon("dice")}</button><button class="lkey" data-jx="reg" aria-pressed="${j.edit}" aria-label="Region" title="Region: drag a rectangle on the pad. Random moves in it."><i class="led"></i>${rowIcon("region")}</button>${mir}</span>
 <span class="stepper"><span class="ilab">Speed</span><button data-jx="spd" data-d="-1"${j.speed<=1?" disabled":""} aria-label="Slower">−</button><b class="mono">${j.speed}</b><button data-jx="spd" data-d="1"${j.speed>=10?" disabled":""} aria-label="Faster">+</button></span>${j.edit?`<button data-jx="full" title="The whole field">Full field</button>`:""}</div>`}
function jxClick(k,d){const j=S.jx;
 if(k==="hold"){if(j.hold)jxRelease();else{j.rand=false;j.hold=true;jxTimerOn()}}
 else if(k==="rand"){if(j.rand)jxStopRandom();else{j.hold=false;j.rand=true;j.edit=false;jxTarget=null;jxTimerOn()}}
 else if(k==="reg"){j.edit=!j.edit}
 else if(k==="spd"){j.speed=clamp(j.speed+d,1,10);perfPrefs()}
 else if(k==="full"){j.reg={x0:-1,y0:-1,x1:1,y1:1};perfPrefs()}
 render()}
function jxTimerOn(){jxTrack=asgT();if(!jxTimer)jxTimer=setInterval(jxTick,JX_TICK)}
function jxTimerOff(){clearInterval(jxTimer);jxTimer=null;jxTarget=null;jxTrack=null}
/* the stick back to the middle, on track t (the one it was on) */
function jxCentre(t){if(S.joy.x===0&&S.joy.y===0)return;joySet(0,0,t)}
function jxTick(){if(!jxOn()){jxTimerOff();return}
 if(asgT()!==jxTrack){const t=jxTrack;S.jx.hold=S.jx.rand=false;jxTimerOff();jxCentre(t);if(S.ws==="perform")render();return}
 if(!S.jx.rand||joyDrag)return;
 if(!jxTarget)jxTarget=jxPick(S.jx.reg);
 const n=jxStep(S.joy,jxTarget,S.jx.speed,JX_TICK/1000);if(n.hit)jxTarget=jxPick(S.jx.reg);joySet(n.x,n.y)}
/* STOP, a machine stop: RANDOM ends and the stick returns to the middle (HOLD keeps it) */
function jxStopRandom(){if(!S.jx.rand)return;S.jx.rand=false;if(!S.jx.hold){const t=jxTrack;jxTimerOff();jxCentre(t==null?asgT():t)}else jxTimerOff(),jxTimerOn();if(S.ws==="perform")render()}
/* HOLD off, RANDOM off, the stick to the middle (PANIC, HOLD pressed again) */
function jxRelease(){const had=jxOn(),t=jxTrack;S.jx.hold=S.jx.rand=false;jxTimerOff();if(had)jxCentre(t==null?asgT():t);if(S.ws==="perform")render()}
/* the hand lets go of the stick: it springs back, unless HOLD or RANDOM keeps it */
function jxHandUp(){if(jxOn())return;jxCentre(asgT())}
/* REGION: a rectangle dragged on the pad, in field units (the inverse of the knob's 50% ± 42% place) */
let jxRegA=null;
function jxPadAt(e){const r=$("#joy").getBoundingClientRect(),f=v=>clamp((v*100-50)/42,-1,1);return{x:f((e.clientX-r.left)/r.width),y:-f((e.clientY-r.top)/r.height)}}
function jxRegStart(e){jxRegA=jxPadAt(e);jxRegMove(e)}
function jxRegMove(e){if(!jxRegA)return;const b=jxPadAt(e);S.jx.reg=jxNormReg({x0:jxRegA.x,y0:jxRegA.y,x1:b.x,y1:b.y});const el=$("#joy .jreg"),r=S.jx.reg,L=v=>50+v*42;if(el){el.style.left=L(r.x0)+"%";el.style.top=L(-r.y1)+"%";el.style.width=(r.x1-r.x0)*42+"%";el.style.height=(r.y1-r.y0)*42+"%"}}
function jxRegEnd(){jxRegA=null;perfPrefs()}
