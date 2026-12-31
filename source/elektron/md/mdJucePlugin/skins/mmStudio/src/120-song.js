
/* ===== Song (from the MD Editor, with the MM's per-row transpose, 6 + 6 mutes, 200 rows) ===== */
const T64=()=>allT().map(()=>64);	/* by track number */
S.song=[{type:"end"}];
S.songSel=0;S.bank=0;
/* the row's rarer settings (per-track transpose, part, mutes) behind MORE, as the Machinedrum Editor's Song (2026-10) */
S.songMore=false;
/* the row's tracks as its settings show them: T1-T6 (T7-T12, T13-T16), M1-M6 */
const ROW_GROUPS=()=>[["INT",[0,1,2,3,4,5]],...(more()?[["",[12,13,14,15,16,17]],["",[18,19,20,21]]]:[]),["MIDI",midiT()]];
function patLen(p){return p===S.pat?S.len:S.patInfo[p].len}
const hasPat=p=>p===S.pat?curHas():S.patInfo[p].has;
const rowLen=r=>r.len??(patLen(r.pat)-(r.ofs||0));
/* a loop of ×n goes back n times on this machine */
const songSum=()=>songLength(S.song,S.bpm,rowLen,r=>stepLong(r.pat===S.pat?S.mult:S.patData[r.pat]?.mult),n=>n);
function songSteps(){return songSum().steps}
function songTime(){return minutes(songSum().seconds)}
function loopOf(i){return S.song.findIndex((r,k)=>r.type==="loop"&&k>i&&r.to<=i)}
const hasTtr=r=>r.ttr&&r.ttr.some(v=>v!==64);
/* ===== One palette and one switch, PATTERN · CHAIN · SONG (0.6, as the Machinedrum Editor's Song; MM-P8 for the
   chain): what the machine plays and what a pad click does. PATTERN: the pad goes to that pattern (queued, ⇧: now;
   the machine is in pattern mode). CHAIN: the pad is numbered into the machine's own chain (hold BANK, press the TRIG
   keys; manual 1-46: one bank, each pattern once, loops), sent at once. SONG: the pad is added after the selected row
   (the machine is in song mode). A key sets the machine's mode too (seqMode); a mode the machine reports moves the
   switch (songModeSync). The machine's chain comes from the host (MMView.show: machine.desk.chain, song mode); on its
   own the example engine plays it at the pattern ends (chainWrap). */
S.songPick=null;S.songModeSeen=undefined;S.chainDraft=[];S.chainTimer=0;S.chainSent=false;S.chainWas=false;S.chainOwnEnd=false;S.chainPending=null;S.chainWaitFrom=0;S.modeSentAt=-1e9;S.modeWanted=false;
const SONG_PICKS=[["pattern","Pattern"],["chain","Chain"],["song","Song"]];
/* B-162: the machine's chain ended without the page (a pattern pick, the LCD): the pads start over and the CHAIN key goes back to PATTERN.
   Not while the page's own chain or Clear is on its way (chainPending: until the machine shows it, 4 s at most), and not for the page's own Clear (chainOwnEnd) */
function chainSync(){const c=S.plays.chain,act=!!(c&&c.active),p=S.chainPending;
 /* a send waits for the machine to show it (8 s at most: a slow host) */
 if(p&&(act&&p.patterns?JSON.stringify(c.patterns)===JSON.stringify(p.patterns):!p.patterns&&!act))S.chainPending=null;else if(p&&performance.now()>p.until)S.chainPending=null;
 if(act&&!S.chainWas){S.chainOwnEnd=false;if(S.songPick==="pattern"&&!p)S.songPick="chain"/* PATTERN ends a chain: one that is there now was made elsewhere */}
 if(S.chainWas&&!act&&!S.chainTimer&&!S.chainPending){S.chainDraft=[];S.chainSent=false;if(!S.chainOwnEnd&&S.songPick==="chain")S.songPick="pattern";S.chainOwnEnd=false}
 /* a chain the machine plays that the pads do not show: the pads show it */
 else if(act&&!S.chainTimer&&!S.chainPending){/* only a chain of the bank the page shows (renderSong filters the draft to it; a refill would render every tick) */
  const mine=c.patterns.every(p=>p>>4===S.bank)?c.patterns:[];if(JSON.stringify(S.chainDraft)!==JSON.stringify(mine))S.chainDraft=mine.slice()}
 S.chainWas=act||(S.chainWas&&!c)}
/* the machine's chain changes between renders (the LCD, a pick): watched on its own clock, a render only when the page has to change */
setInterval(()=>{if(S.ws!=="song"){chainSync();return}const k=S.songPick+S.chainDraft.join();songModeSync();if(k!==S.songPick+S.chainDraft.join())render()},300);
function songModeSync(){chainSync();const sm=!!S.plays.songMode,ch=!!S.plays.chain?.active;
 if(!SONG_PICKS.some(([k])=>k===S.songPick))S.songPick=sm?"song":ch?"chain":"pattern";
 if(S.songModeSeen!==sm){S.songModeSeen=sm;/* B-162: a report of the mode before the one just asked for is not the person's choice */
  if(performance.now()-S.modeSentAt<2000&&sm!==S.modeWanted){}else if(sm)S.songPick="song";else if(S.songPick==="song")S.songPick=ch?"chain":"pattern"}
 else if(performance.now()-S.modeSentAt>2000&&(S.songPick==="song")!==sm)S.songPick=sm?"song":ch?"chain":"pattern"}
function songPickSet(v){/* B-162: a chain still waiting for its 150 ms is not sent into the other mode */if(v!=="chain"&&S.chainTimer){/* a pending Back/Clear that ends the chain still goes out (page and machine agree); an unsent chain is dropped */
 const wasClear=canChain()&&S.chainDraft.length<2&&(S.plays.chain?.active||S.chainSent);clearTimeout(S.chainTimer);S.chainTimer=0;S.chainWaitFrom=0;
 if(wasClear){S.chainOwnEnd=true;S.chainPending={until:performance.now()+8000};clearChain();S.chainSent=false}S.chainDraft=[]}S.songPick=v;S.modeSentAt=performance.now();S.modeWanted=v==="song";seqMode(v==="song");if(v==="pattern")chainEnd();render()}/* B-072: every key sends the mode (a key pressed before the machine's answer to the one before was in S.plays sent nothing) */
/* PATTERN, and a pick of the pattern that already plays: the machine's chain ends (its own gesture for it is that pattern's key) */
function chainEnd(){if(!canChain()||!(S.plays.chain?.active||S.chainSent))return;if(S.songPick==="chain")S.songPick="pattern";S.chainDraft=[];S.chainOwnEnd=true;S.chainPending={until:performance.now()+8000};clearChain();S.chainSent=false}
S.plays={chain:null,songMode:false,song:0};
const nn2=i=>String(i+1).padStart(2,"0");
/* what the machine plays: in song mode the song (the Monomachine keeps a chain there but plays the song,
   measured); else its chain while one is active; else the current pattern. A long chain is shortened in the
   label (first two, last). */
function playsOf(){const c=S.plays.chain;
 if(S.plays.songMode)return{kind:"song",label:"SONG "+nn2(S.plays.song??0)};
 if(c&&c.active&&c.patterns.length){const p=c.patterns.map(patName),short=p.length>4?[p[0],p[1],"…",p[p.length-1]]:p;return{kind:"chain",label:"CHAIN "+short.join("»"),patterns:c.patterns.slice()}}
 return{kind:"pattern",label:"PATTERN "+patName(S.pat)}}
const canChain=()=>!NA.chains;
/* the example engine's chain (no host): the next entry at each pattern end */
function chainWrap(){const c=S.plays.chain;if(!c||!c.active||!c.patterns.length)return null;const p=c.patterns[c.next%c.patterns.length];c.next=(c.next+1)%c.patterns.length;return p}
function sendChain(d){if(HOST.chain)return HOST.chain(d);S.plays.chain={active:true,next:0,patterns:d.slice()};if(!S.playing){applyPattern(chainWrap())}toast(S.playing?"Chained: plays on from the pattern end.":"Chained: PLAY starts at "+patName(d[0])+", then loops.")}
function clearChain(){if(HOST.chainClear)return HOST.chainClear();S.plays.chain=null;render()}
/* every pad (and BACK) chains at once: the pads go out as the machine's chain 150 ms after the last click
   (the latest wins; the host also holds a chain back while the keys of the one before are on their way).
   Fewer than two pads: the chain the machine plays ends. */
function chainSoon(){clearTimeout(S.chainTimer);S.chainTimer=setTimeout(chainFire,150)}
/* in SONG mode the chain gesture is not the machine's: right after SONG, then CHAIN the machine may not have left it yet; wait for it (2 s) */
function chainFire(){S.chainTimer=0;if(!canChain()||S.songPick!=="chain")return;
 if(S.plays.songMode){S.chainWaitFrom||=performance.now();if(performance.now()-S.chainWaitFrom<2000){S.chainTimer=setTimeout(chainFire,150);return}
  S.chainWaitFrom=0;toast("The machine is still in SONG mode: the chain was not sent. Click a pad again.");return}
 S.chainWaitFrom=0;const d=S.chainDraft.slice(),c=S.plays.chain;
 if(d.length>=2){if(!(c&&c.active&&c.patterns.length===d.length&&c.patterns.every((p,i)=>p===d[i]))){S.chainPending={patterns:d,until:performance.now()+8000};sendChain(d);S.chainSent=true}}
 else if((c&&c.active)||S.chainSent){S.chainOwnEnd=!!(c&&c.active);S.chainPending={until:performance.now()+8000};clearChain();S.chainSent=false}}
function chainFooter(){const c=S.plays.chain,bn="ABCDEFGH"[S.bank],d=S.chainDraft;
 const known=!!c||!window.MMHost,active=!!(c&&c.active&&c.patterns.length),list=active?c.patterns:[],at=list.indexOf(S.pat),next=active?list[(at+1)%list.length]:null;
 /* what plays is the line above the pads (playsText); here: the pads' own state and the gestures */
 const state=!canChain()?NA.chains:!known?"The chain is not readable on this engine.":S.plays.songMode&&active?"Song mode: the machine plays the song; PATTERN or a new chain switches it to pattern mode.":active?`The machine plays the chain${at>=0&&S.playing?`: now ${patName(S.pat)}, next ${patName(next)}`:""}.`:"";
 return chainRows(d,bn,active,state)}
const CHAIN_HELP = "Each pad chains at once: the machine plays them in order and loops. One bank, each pattern once. Picking a pattern ends the chain; editing its patterns does not.";
function chainRows(d,bn,active,state){
 return`<div class="chainfoot">${state?`<div class="irow"><span class="ilab"></span><span class="note">${state}</span></div>`:""}
  <div class="irow"><span class="ilab"></span><span class="chainacts"><button data-chain="undo"${d.length?"":" disabled"} title="Takes the last pad out and chains the rest at once">Back</button><button class="danger" data-chain="clear"${active||d.length?"":" disabled"} title="BANK + the TRIG key of the pattern that plays: the machine's way to end a chain. The pads start over">Clear</button></span>
  ${d.length === 1 ? `<span class="note">One more pad and the machine plays the chain.</span>` : ""}</div></div>`}
function seqMode(song){if(HOST.seqMode)return HOST.seqMode(song);S.plays.songMode=song;render()}
/* ===== Song playhead (0.3.5): the song row the machine plays (the host's telemetry songRow, RAM), shown without a
   render: the arrangement cell, the time bar up to it, the What plays line and the LCD's pattern slot ===== */
S.songRow=-1;let songRowShown=-2;
const songRowNow=()=>S.plays.songMode&&S.playing&&S.songRow>=0?S.songRow:-1;
const nn3=n=>String(n+1).padStart(3,"0");
const songRows=()=>S.song.filter(r=>r.type!=="end").length;
/* the What plays line: PATTERN B07 / SONG 01 · row 017 of 65 · B01 / CHAIN A03»A05 */
function playsText(){const plays=playsOf();if(plays.kind!=="song")return plays.label;
 const row=songRowNow(),r=row>=0?S.song[row]:null;
 return`SONG ${nn2(S.plays.song??0)} · `+(row>=0?`row ${nn3(row)} of ${songRows()}${r&&!r.type?" · "+patName(r.pat):""}`:`${songRows()} rows · ${S.playing?"…":"stopped"}`)}
/* the LCD's pattern slot reads SONG 01 · 017 in song mode */
function songLcd(){const p=$("#pat"),f=p?.closest(".patf"),lab=f?.querySelector("small");if(!p)return;const song=!!S.plays.songMode,row=songRowNow();
 if(lab)lab.textContent=song?"Song":"Pattern";if(song)p.textContent=nn2(S.plays.song??0)+(row>=0?"·"+nn3(row):"");f?.classList.toggle("songlcd",song)}
/* the arrangement's header and frame: the mode and the transport apart (PLAYING only while the song really plays) */
/* MM-271: the song's bars and beats played, as the EDIT SONG header counts them (telemetry songSteps: bar steps / 16 + 1,
   beat steps % 16 / 4 + 1) */
S.songSteps=-1;
const songPlayed=()=>S.plays.songMode&&S.playing&&S.songSteps>=0?String((S.songSteps>>4)+1).padStart(3,"0")+":"+String(((S.songSteps&15)>>2)+1).padStart(2,"0"):"";
function arrState(){return S.plays.songMode?(S.playing?"Playing"+(songPlayed()?" · "+songPlayed():""):"Stopped"):"Not playing"}
function markSongRow(force){const st=document.getElementById("arrstate");if(st&&st.textContent!==arrState())st.textContent=arrState();
 document.querySelector(".songui")?.classList.toggle("songplaying",!!S.plays.songMode&&S.playing);
 const row=songRowNow();soloRow(row);if(row===songRowShown&&!force)return;songRowShown=row;songLcd();
 const pl=document.getElementById("songPlays");if(pl)pl.textContent=playsText();if(S.ws!=="song")return;
 $$(".scell.ph").forEach(c=>c.classList.remove("ph"));if(row>=0)document.querySelector(`.scell[data-i="${row}"]`)?.classList.add("ph");
 $$(".durbar .db").forEach(d=>{const i=+d.dataset.i;d.classList.toggle("past",row>=0&&i<row);d.classList.toggle("now",i===row)})}
function chainPad(p){const n=S.chainDraft.indexOf(p),d=S.chainDraft;if(n>=0)d.splice(n,1);else if(d.length<16)d.push(p);chainSoon();render()}
function chainAct(a){if(a==="undo"){S.chainDraft.pop();chainSoon();render();return}
 clearTimeout(S.chainTimer);S.chainTimer=0;S.chainWaitFrom=0;S.chainDraft=[];if(S.plays.chain?.active||S.chainSent){S.chainOwnEnd=!!S.plays.chain?.active;S.chainPending={until:performance.now()+8000};clearChain();S.chainSent=false}render()}
function renderSong(){songModeSync();S.songSel=Math.max(0,Math.min(S.songSel,S.song.length-1));const sel=S.song[S.songSel]||S.song[0],pick=S.songPick,chain=pick==="chain",plays=playsOf();
 /* a chain is one bank's: another bank starts the draft over */
 S.chainDraft=S.chainDraft.filter(p=>p>>4===S.bank);
 const pad=p=>{const info=`${patName(p)}<small>${hasPat(p)?patLen(p):""}</small>`;
  if(pick==="pattern")return`<button class="padd ${hasPat(p)?"has":""}${p===S.pat?" cur":""}${p===S.queued&&p!==S.pat?" q":""}" data-patgo="${p}" draggable="true" title="${patName(p)}: click queues it (⇧-click: now). Playing, the machine switches at the pattern end.">${info}</button>`;
  if(!chain)return`<button class="padd ${hasPat(p)?"has":""} ${!sel.type&&sel.pat===p?"cur":""}" data-addpat="${p}" draggable="true" title="Drag into the arrangement. Click adds after the selected row.">${info}</button>`;
  const n=S.chainDraft.indexOf(p);
  return`<button class="padd ${hasPat(p)?"has":""}${n>=0?" in":""}" data-chainpad="${p}" draggable="true" title="${patName(p)}${n>=0?": number "+(n+1)+" in the chain. Click takes it out, and the machine plays the rest.":". Click adds it: the machine plays the chain at once."}">${info}${n>=0?`<em>${n+1}</em>`:""}</button>`};
 const hint={pattern:"A pad click goes to that pattern (queued; ⇧-click now). The machine plays patterns.",song:`A pad click adds a row after row ${String(S.songSel+1).padStart(3,"0")} (or drag it onto the grid). The machine plays the song.`}[pick]||"";
 const tip={chain:"The machine plays its own chain (live, one bank, loops). Clear it in CHAIN, or pick a pattern.",song:"SONG mode: the machine plays the song.",pattern:"PATTERN mode: the machine plays this pattern and stays on it."}[plays.kind];
 const palette=`<div class="chainrow playsline"><span class="lcdchip playschip ${plays.kind}" id="songPlays" title="${tip}">${playsText()}</span></div>
  <div class="banks">${[..."ABCDEFGH"].map((b,k)=>`<button class="bank ${k===S.bank?"on":""}" data-bank="${k}"><i class="led"></i>${b}</button>`).join("")}</div>
  <div class="pgridp">${Array.from({length:16},(_,k)=>pad(S.bank*16+k)).join("")}</div>
  ${chain ? chainFooter() : ""}`;
 const head=`<header class="phead"><h3>Patterns</h3>${helpDot(chain ? CHAIN_HELP : hint)}</header><div class="pmodekeys" data-set="songpick" role="group" aria-label="What the machine plays, and what a pad click does">${SONG_PICKS.map(([v,t])=>`<button class="pkey" data-v="${v}" aria-pressed="${pick===v}"><i class="led"></i><span>${t}</span></button>`).join("")}</div>`;
 let insp="";
 if(!sel.type){const L=patLen(sel.pat),o=sel.ofs||0,ln=rowLen(sel),tt=sel.ttr||T64(),trn=(sel.trn??64)-64;
  insp=`<div class="irow"><span class="ilab">Row</span><span class="lcdchip">${String(S.songSel+1).padStart(3,"0")} · ${patName(sel.pat)}</span><span class="stepper"><button data-step="pat" data-d="-1" aria-label="Previous pattern">‹</button><button data-step="pat" data-d="1" aria-label="Next pattern">›</button></span></div>
   <div class="irow"><span class="ilab">Repeat</span><span class="stepper"><button data-step="rep" data-d="-1">−</button><b class="mono">${sel.rep}</b><button data-step="rep" data-d="1">+</button></span></div>
   <div class="irow"><span class="ilab">Tempo</span><button class="ptog ${sel.bpm?"":"on"}" data-bpmkeep="1" title="Keep: the row uses the tempo before it"><i class="led"></i>Keep</button>${sel.bpm?`<span class="stepper"><button data-step="bpm" data-d="-1">−</button><input class="mono stepnum" id="rowbpm" inputmode="numeric" maxlength="3" value="${sel.bpm}" aria-label="Tempo of the row, 30 to 300 BPM"><button data-step="bpm" data-d="1">+</button></span>` : ""}</div>
   <div class="irow"><span class="ilab" title="The whole pattern, all tracks. FIX tracks ignore it">Transpose</span><span class="stepper"><button data-step="trn" data-d="-1">−</button><b class="mono">${trn>0?"+":""}${trn}</b><button data-step="trn" data-d="1">+</button></span></div>
   <div class="irow"><span class="ilab"></span><button class="ptog morebtn ${S.songMore?"on":""}" data-rowmore="1" aria-expanded="${S.songMore}" title="Transpose single tracks, play part of the pattern, or mute tracks for this row"><i class="led"></i>More<small>${[hasTtr(sel)?"tracks transposed":"",sel.ofs||sel.len?`part ${o+1}–${o+ln}`:"",(sel.mutes||[]).length?`${sel.mutes.length} muted`:""].filter(Boolean).map(x=>" · "+x).join("")||" · per track, part, mutes"}</small></button></div>
   ${S.songMore?`<div class="irow"><span class="ilab">Per track</span><div class="ttrs">${ROW_GROUPS().map(([lab,ts])=>`<div class="ttr"><span class="ilab">${lab}</span>${ts.map(k=>{const v=(tt[k]??64)-64,n=tLabel(k);return`<span class="tt ${v?"on":""}" title="${n}"><button data-ttr="${k}" data-d="-1" aria-label="${n} down">−</button><b>${v?(v>0?"+":"")+v:n}</b><button data-ttr="${k}" data-d="1" aria-label="${n} up">+</button></span>`}).join("")}</div>`).join("")}</div></div>
   <div class="irow"><span class="ilab">Part</span><div class="partbar" style="grid-template-columns:repeat(${L},1fr)">${Array.from({length:L},(_,k)=>`<i class="${k>=o&&k<o+ln?"on":""} ${k%16===0&&k?"pg":""}"></i>`).join("")}</div></div>
   <div class="irow"><span class="ilab"></span><span class="stepper"><span class="ilab">Offset</span><button data-step="ofs" data-d="-1">−</button><b class="mono">${o+1}</b><button data-step="ofs" data-d="1">+</button></span>
    <span class="stepper"><span class="ilab">Length</span><button data-step="len" data-d="-1">−</button><b class="mono">${ln}</b><button data-step="len" data-d="1">+</button></span><button class="ptog ${sel.ofs||sel.len?"":"on"}" data-fullpat="1"><i class="led"></i>Whole pattern</button></div>
   <div class="irow"><span class="ilab">Mutes</span><div style="display:grid;gap:3px;flex:1">${ROW_GROUPS().map(([,ts])=>`<div class="mkeys m12">${ts.map(k=>`<button class="mkey ${(sel.mutes||[]).includes(k)?"off":""}" data-rowmute="${k}" title="${isMidiT(k)?"MIDI "+(k-5):tLabel(k)+" "+S.tracks[k].m}">${tLabel(k)}</button>`).join("")}</div>`).join("")}</div></div>`:""}`}
 else if(sel.type==="end")insp=`<div class="irow"><span class="ilab">Row</span><span class="lcdchip" title="The song stops here. Add patterns before it from the pads.">${String(S.songSel + 1).padStart(3, "0")} · END</span></div>`;
 else insp=`<div class="irow"><span class="ilab">Command${helpDot(sel.type==="loop"?"Loops nest. Loops also stretch a part past the 64-step pattern limit.":sel.type==="jump"?"Jumps the song pointer forward.":"Pauses until you pick a row to go on from.")}</span><span class="seg" data-set="loopkind">${["loop","jump","halt"].map(k=>`<button data-v="${k}" aria-pressed="${sel.type===k}">${k.toUpperCase()}</button>`).join("")}</span></div>
   ${sel.type!=="halt"?`<div class="irow"><span class="ilab">${sel.type==="loop"?"Back to":"Jump to"}</span><span class="stepper"><button data-step="to" data-d="-1">−</button><b class="mono">${String(sel.to+1).padStart(3,"0")}</b><button data-step="to" data-d="1">+</button></span></div>`:""}
   ${sel.type==="loop"?`<div class="irow"><span class="ilab">Times</span><span class="stepper"><button data-step="count" data-d="-1">−</button><b class="mono">${sel.count===Infinity?"∞":sel.count}</b><button data-step="count" data-d="1">+</button></span><button class="ptog ${sel.count===Infinity?"on":""}" data-inf="1"><i class="led"></i>Forever</button></div>`:""}`;
 const lines=Math.ceil(200/16);
 $("#main").innerHTML=`<div class="songui lay2 withlib ${S.plays.songMode?"songmode":"patmode"}${S.plays.songMode&&S.playing?" songplaying":""}">${SongSlots.html()}<div class="songleft"><section class="card whatplays ${S.plays.songMode?"song":"pattern"} ${chain?"chainmode":""}">${head}${palette}</section>
   ${!chain?`<section class="card"><header><h3 title="The row selected in the arrangement">Selected</h3><span class="rowacts">${iconKey("playfrom", "Play from here", "SONG mode, the row from its first step (Enter)", 'data-rowact="from"')}${iconKey("left", "Move left", "", 'data-rowact="up"')}${iconKey("right", "Move right", "", 'data-rowact="down"')}${SecKeys.some("copy", "paste")}${iconKey("dup", "Duplicate", "the same row again, after this one", 'data-rowact="dup"')}${iconKey("loop", "Add loop", "a loop row after this one", 'data-rowact="loop"')}${iconKey("clear", "Delete row", "(Delete)", 'data-rowact="del"', "danger")}</span></header><div class="insp">${insp}</div></section>`:""}</div>
  <section class="card arrcard"><header><h3>Arrangement</h3>${SongLoop.key(S.song)}<span class="arrstate" id="arrstate">${arrState()}</span><span class="note">${S.song.length} of 200 rows</span>${helpDot("Drag patterns onto the grid. Drag a row to move it. Right-click a row for its actions. Delete removes it. The marks: B tempo, M mutes, ± transpose, T transpose per track, ~ a part of the pattern.")}</header>
   <div class="durbar" title="Song shape by time (length × repeats); in SONG mode it fills up to the row that plays">${S.song.map((r,i)=>r.type?`<i class="db dbm" data-i="${i}"></i>`:`<i class="db ${i===S.songSel?"sel":""}" data-row="${i}" data-i="${i}" style="flex:${rowLen(r)*r.rep} 1 0"></i>`).join("")}</div>
   <div class="slotgrid" id="tl">${Array.from({length:lines},(_,line)=>`<span class="sglab">${String(line*16+1).padStart(3,"0")}</span>${Array.from({length:16},(_,c)=>{const i=line*16+c,r=S.song[i];if(i>=200)return`<span></span>`;
     if(!r)return`<div class="scell empty" data-i="${i}"></div>`;
     const cls=`scell ${i===S.songSel?"sel":""} ${r.type?"cmd "+r.type:""} ${!r.type&&loopOf(i)>=0?"inloop":""}`;
     const txt=r.type==="end"?"END":r.type==="loop"?`↺${String(r.to+1).padStart(3,"0")}`:r.type==="jump"?`→${String(r.to+1).padStart(3,"0")}`:r.type==="halt"?"HALT":patName(r.pat);
     const mk=SongMarks.marks(r,"mm");
     const sub=r.type==="loop"?(r.count===Infinity?"∞":"×"+r.count):!r.type?`${r.rep>1?"×"+r.rep:""}${mk.any?(r.rep>1?" ":"")+SongMarks.html(r,"mm"):""}${r.ofs||r.len?"~":""}`:"";
     return`<button class="${cls}" data-row="${i}" data-i="${i}" draggable="${r.type==="end"?"false":"true"}" title="Row ${String(i+1).padStart(3,"0")}${r.type?"":" · "+patName(r.pat)+" ×"+r.rep+" · "+rowLen(r)+" steps"+(mk.any?"\n"+mk.title+" · click the marks: Row > More":"")}"><b>${txt}</b><small>${sub}</small></button>`}).join("")}`).join("")}</div></section></div>`;
 markSongRow(true);SongSlots.afterRender();SongMarks.fit(document.getElementById("tl"))}
SongMarks.watch(()=>document.getElementById("tl"));
/* The song slots (deskSongSlots.js, shared with the Machinedrum Editor): the host. The 24 songs are the machine's
   documents (S.songs: the host's view, MmView.songsOf; on its own the example's). Load is LOAD SONG, Save SAVE SONG
   (the song the machine holds, into its slot), the rest the library's slot ops (songCopy, songPaste, songCopyTo,
   songClear, songRename: HOST.library, the core asks before one loses something). A slot write is a dump through
   SYSEX RECV (hardware: SEND n). On its own the example engine keeps the names and row counts. */
const songNote=()=>`<div class="slnote note">${songRows()} rows · ${Math.round(songSteps()/16)} bars · ${songTime()}${S.songs?.edited&&S.plays.songMode&&S.playing?" · edits heard from the next start":""}</div>`;
function demoSong(op,a){const g=S.songs,put=(s,from,name)=>{g.names[s]=name??g.names[from];g.rows[s]=g.rows[from];g.loaded[s]=true};
 if(op==="songCopy")S.songClip=a.s;else if(op==="songPaste")put(a.s,S.songClip);else if(op==="songCopyTo")put(a.to,a.from,a.name);
 else if(op==="songClear"){g.names[a.s]="";g.rows[a.s]=0}else if(op==="songRename")g.names[a.s]=a.name;render()}
function songLib(op,a){if(HOST.library){if(op==="songCopy")S.songClip=a.s;return HOST.library(op,a)}demoSong(op,a)}
S.songClip=null;
SongSlots.init({
 model:()=>{const g=S.songs||{names:[],rows:[],loaded:[]};return{count:24,nameMax:14,cur:g.current??0,edited:!!g.edited,playing:!!S.playing,clip:S.songClip,note:songNote(),
  slots:Array.from({length:24},(_,i)=>g.loaded&&g.loaded[i]===false?{loaded:false}:{loaded:true,name:g.names[i]||"",rows:g.rows?.[i]||0})}},
 load:s=>{if(HOST.loadSong)return HOST.loadSong(s);S.songs.current=s;S.songs.slot=s;S.songSlot=s;render();toast("LOAD SONG: the machine plays song "+nn2(s)+" in song mode (only while stopped).")},
 save:()=>{if(HOST.saveSong)return HOST.saveSong();toast("SAVE SONG: the machine stores its song in slot "+nn2(S.songs.current)+".")},
 saveTo:(s,name)=>songLib("songCopyTo",{from:S.songs.current,to:s,name}),
 copy:s=>songLib("songCopy",{s}),paste:s=>songLib("songPaste",{s}),clear:s=>songLib("songClear",{s}),
 rename:(s,name)=>songLib("songRename",{s,name}),copyTo:(from,to)=>songLib("songCopyTo",{from,to}),
 redraw:()=>render()});
document.addEventListener("click",e=>{if(S.ws!=="song")return;
 const pk=e.target.closest?.('[data-set="songpick"] button[data-v]');if(pk){songPickSet(pk.dataset.v);return}
 const pg=e.target.closest?.("[data-patgo]");if(pg){goPattern(+pg.dataset.patgo,e.shiftKey)}});
/* a row as the song's intent: rowSet of the selected row (the page's row; the host makes the song's) */
function editRow(i=S.songSel){edit("rowSet",{i,row:S.song[i]})}
/* its tempo (undefined: keep), with the song's first row in the same step where it needs one (FirstTempo) */
/* a playing song's row brings its own mutes: they become the user's (soloRow), and the solo goes on as soon as the machine says them (soloHold).
   Our own engine keeps the solo beside the mutes and needs neither (S.soloByEngine) */
let soloRowAt=-1,soloLater=0;
function soloRow(row){if(row===soloRowAt)return;soloRowAt=row;const ts=allTr(),r=row>=0&&HOST.mutes&&!S.soloByEngine&&ts.some(x=>x.solo)?S.song[row]:null;if(!r||r.type)return;
 const has=new Set(r.mutes||[]);ts.forEach((x,t)=>{x.mute=has.has(t)});HOST.mutes(soloFacts());render()}
function soloHold(){clearTimeout(soloLater);soloLater=setTimeout(()=>{if(HOST.mutes&&songRowNow()>=0&&allTr().some(x=>x.solo))HOST.mutes(soloFacts())},0)}
function rowTempo(i,bpm){const f=FirstTempo.edit(S.song,S.songSlot,i,bpm,S.bpm);if(f){S.song[f[0]].bpm=f[1];editRow(f[0])}S.song[i].bpm=bpm;editRow(i)}
/* the page's rows after a move or a removal: loop and jump targets follow their rows (map: old place -> new), a HALT
   row's target is its own place (as the core's song rows, deskCore/deskEdits.h) */
function songRetarget(map){S.song.forEach((r,j)=>{if(r.type==="loop"||r.type==="jump")r.to=map(r.to);else if(r.type==="halt")r.to=j})}
function songMove(from,to){const round=SongLoop.on(S.song);const order=S.song.map((_,j)=>j),[m]=order.splice(from,1);order.splice(to,0,m);const map=[],was=S.song.slice();order.forEach((j,n)=>{map[j]=n;S.song[n]=was[j]});songRetarget(j=>map[j]??j);S.songSel=to;edit("rowMove",{from,to});
 /* a loop's target goes with its row, but a song that goes round still starts at row 1 */
 if(round&&!SongLoop.on(S.song)){const l=S.song.length-2;if(S.song[l]?.type==="loop"&&S.song[l].count===Infinity){S.song[l].to=0;editRow(l)}}}
/* the song goes round, or stops at its end */
function songLoop(){const l=SongLoop.row(S.song);
 if(l>=0){S.song.splice(l,1);songRetarget(j=>j<=l?j:j-1);S.songSel=Math.min(S.songSel,S.song.length-1);edit("rowDelete",{i:l})}
 else{if(S.song.length>=200){toast("A song holds 200 rows.");return}const at=S.song.length-1;S.song.splice(at,0,{type:"loop",to:0,count:Infinity});S.songSel=Math.min(S.songSel,Math.max(0,at-1));edit("rowInsert",{i:at,row:S.song[at]})}render()}
function songAction(a){const i=S.songSel,r=S.song[i];
 if(a==="from"){playFromRow(i);return}
 if(a==="del"){if(r.type==="end")return;S.song.splice(i,1);songRetarget(j=>j<=i?j:j-1);S.songSel=Math.min(i,S.song.length-1);edit("rowDelete",{i})}
 if(a==="dup"&&!r.type){if(S.song.length>=200){toast("A song holds 200 rows.");return}S.song.splice(i+1,0,JSON.parse(JSON.stringify(r)));songRetarget(j=>j<=i?j:j+1);S.songSel=i+1;edit("rowInsert",{i:i+1,row:S.song[i+1]})}
 if(a==="up"&&i>0&&r.type!=="end")songMove(i,i-1);
 if(a==="down"&&i<S.song.length-2&&r.type!=="end")songMove(i,i+1);
 if(a==="loop"){const at=r.type==="end"?i:i+1;S.song.splice(at,0,{type:"loop",to:Math.max(0,i-1),count:2});songRetarget(j=>j<at?j:j+1);S.songSel=at;edit("rowInsert",{i:at,row:S.song[at]})}
 render()}
function songStep(k,d){const r=S.song[S.songSel];
 if(k==="pat")r.pat=(r.pat+d+128)%128;if(k==="rep")r.rep=Math.max(1,Math.min(64,r.rep+d));if(k==="bpm"){rowTempo(S.songSel,Math.max(30,Math.min(300,Math.round((r.bpm||S.bpm)+d))));render();return}
 if(k==="trn")r.trn=clamp((r.trn??64)+d,0,127)/* B-167: -64 to +63 as the pattern transpose, not the mockup's +-36 */;
 if(k==="ofs"){const L=patLen(r.pat);r.ofs=Math.max(0,Math.min(L-1,(r.ofs||0)+d));if(r.len&&r.ofs+r.len>L)r.len=L-r.ofs}
 if(k==="len"){const L=patLen(r.pat);r.len=Math.max(1,Math.min(L-(r.ofs||0),rowLen(r)+d))}
 if(k==="to")r.to=Math.max(0,Math.min(r.type==="jump"?S.song.length-1:S.songSel-(r.type==="loop"?1:0),r.to+d));
 if(k==="count")r.count=r.count===Infinity?(d<0?63:Infinity):Math.max(1,Math.min(63,r.count+d));
 editRow();render()}
let drag2=null;
const padOf=b=>+(b.dataset.addpat??b.dataset.patgo??b.dataset.chainpad);
function dropTarget(el){const c=el?.closest?.(".scell");if(!c)return null;const i=+c.dataset.i,endI=S.song.length-1;return i<endI?{i,mode:"onto"}:{i:endI,mode:"append"}}
function showTarget(t){$$(".scell.over,.scell.appendto").forEach(x=>x.classList.remove("over","appendto"));if(!t)return;const c=document.querySelector(`.scell[data-i="${t.mode==="append"?S.song.length:t.i}"]`);c&&c.classList.add(t.mode==="append"?"appendto":"over")}
document.addEventListener("dragstart",e=>{const b=e.target.closest?.(".scell:not(.empty)"),pk=e.target.closest?.(".padd");
 if(b){drag2={kind:"row",v:+b.dataset.row};b.classList.add("dragging")}else if(pk){drag2={kind:"pat",v:padOf(pk)};pk.classList.add("dragging")}else if(Shelf.dragging?.kind==="pat"){drag2={kind:"pat",v:Shelf.dragging.i};return}else return;
 e.dataTransfer.effectAllowed=drag2.kind==="row"?"move":"copy";try{e.dataTransfer.setData("text/plain",String(drag2.v))}catch(_){}});
document.addEventListener("dragover",e=>{if(!drag2)return;const t=dropTarget(e.target);if(!t)return;e.preventDefault();showTarget(t)});
document.addEventListener("drop",e=>{if(!drag2)return;const t=dropTarget(e.target);if(!t)return;e.preventDefault();
 if(drag2.kind==="pat"){if(S.song.length>=200)toast("A song holds 200 rows.");else if(t.mode==="onto"&&!S.song[t.i].type){S.song[t.i].pat=drag2.v;S.songSel=t.i;editRow(t.i)}
  else{const at=t.mode==="onto"?t.i:SongLoop.end(S.song);S.song.splice(at,0,{pat:drag2.v,rep:1});songRetarget(j=>j<at?j:j+1);S.songSel=at;edit("rowInsert",{i:at,row:S.song[at]})}}
 else{const from=drag2.v;let to=t.mode==="onto"?t.i:S.song.length-1;if(t.mode==="onto"&&from<to)to--;if(t.mode==="append")to=SongLoop.end(S.song)-1;if(from!==to&&to>=0)songMove(from,to)}
 drag2=null;render()});
document.addEventListener("dragend",()=>{drag2=null;showTarget(null);$$(".dragging").forEach(x=>x.classList.remove("dragging"))});
document.addEventListener("change",e=>{if(e.target.id!=="rowbpm")return;const v=Math.round(+e.target.value),r=S.song[S.songSel];if(v&&v!==r.bpm)rowTempo(S.songSel,Math.max(30,Math.min(300,v)));render()});
/* a right-click on a row: its actions (songRowMenu, shared/deskGenBar.js); on the time bar above too; on a pattern's pad the shelf's menu (deskShelf.js) */
document.addEventListener("contextmenu", e => {
	const pd = e.target.closest?.(".songui .pgridp .padd"); if (pd && S.ws === "song") {
		e.preventDefault(); const p = +(pd.dataset.addpat ?? pd.dataset.patgo ?? pd.dataset.chainpad);
		Shelf.slotMenu(e, pd, "pat", p, "addpat" in pd.dataset ? [{ id: "song-add", label: "Add to the song", run: () => document.querySelector(`[data-addpat="${p}"]`)?.click() }] : []); return;
	}
	const c = S.ws === "song" && e.target.closest?.("#tl .scell[data-row],.durbar .db[data-row]"); if (!c) return;
	const i = +c.dataset.row, r = S.song[i]; if (!r) return;
	S.songSel = i; render();
	songRowMenu(e, { end: r.type === "end", cmd: !!r.type, first: i === 0, last: i >= S.song.length - 2 }, `Row ${String(i + 1).padStart(3, "0")}`, songAction);
});
