"use strict";
/* The AUDIO / MIDI panel (P6): the standalone's audio and MIDI devices in the editor's own design,
   opened from the engine menu (AUDIO/MIDI…), the menu bar (Audio › Audio/MIDI Settings…) or with ",".
   One file for both editors and both mockups (skins/shared/); its self-test is deskAudioSelfTest.js.
   It only renders a gm-audio/devices document: audioDoc() gives it, audioSend(command) changes one
   thing, audioMeter(on) asks for the input level (audioLevel(v) brings it). The host is the page's:
   a simulated device list in the mockups, the plug-in's AudioDeviceManager in the editors.
   0.8 (WP4): the document may also carry midiLoop (an input that is also the output, B-154), inputNote (why the
   input is on NONE, B-155) and setupError; audioStats(m) takes the MIDI monitor's midiStats message (once a second)
   for the MONITOR row. Each says nothing when it has nothing to say. */
var AP={open:false,level:0,stats:null,prev:null};
const AMTIP={
 output:"Where the sound goes. The engine keeps running while the device changes",
 test:"A short test tone on the active outputs",
 input:"The device the external inputs come from. NONE: no input",
 mute:"The input starts muted so a microphone and speakers cannot feed back. LIVE passes the input to the machine",
 chans:"The outputs the editor plays on. At least one stays on",
 rate:"The device's sample rate. The machine's own rate is fixed; mdmm converts between the two",
 buffer:"Smaller: less latency, more CPU. Larger: safer on a busy computer",
 midiIn:"MIDI inputs that play and control the machine",
 midiPlays:"SELECTED TRACK: a MIDI keyboard plays the track you have selected, with chords (VOICES), velocity and the sustain pedal. BY CHANNEL: each track listens on its own MIDI channel, and controllers move its values, as on the machine",
 midiOut:"Where the machine's own MIDI goes: its notes, CCs, program changes, clock and transport (never its SysEx)",
 bt:"Pair a Bluetooth MIDI device (the system's dialog)",
 monitor:"What the editor has taken in from MIDI and sent out since it started, counted live (hover a number for the types)" };
const amN=n=>(+n||0).toLocaleString("en-US");
function amMonitor(){const s=AP.stats;if(!s)return`<span class="note">No MIDI counted yet</span>`;
 const d=s.directions||{},i=d.inHost||{total:0,types:{}},o=d.outHost||{total:0,types:{}},p=AP.prev&&AP.prev.directions,dt=Math.max(1,(s.at-AP.prev?.at)/1000||1);
 const rate=(c,k)=>p&&p[k]?Math.max(0,Math.round((c.total-p[k].total)/dt)):null,r=(c,k)=>{const v=rate(c,k);return v==null?"":` <i>${v}/s</i>`};
 const ty=c=>["note","cc","pc","clock","transport","sysex"].filter(k=>c.types&&c.types[k]).map(k=>amN(c.types[k])+" "+k).join(", ")||"nothing yet";
 const drop=s.dropped?(s.dropped.scheduled||0)+(s.dropped.external||0)+(s.dropped.allocation||0):0;
 const l=s.last;return`<span class="ammon" title="Into the editor from a MIDI port or the host: ${amEsc(ty(i))}"><b>IN</b> <span class="mono">${amN(i.total)}</span>${r(i,"inHost")}</span><span class="ammon" title="Out of the editor to the MIDI output: ${amEsc(ty(o))}"><b>OUT</b> <span class="mono">${amN(o.total)}</span>${r(o,"outHost")}</span>${drop?`<span class="ammon amerr" title="MIDI events the editor had to drop">DROPPED <span class="mono">${amN(drop)}</span></span>`:""}${l?`<span class="ammon" title="The last key: its note, how hard, and the port it came from"><b>KEY</b> <span class="mono">${amNote(l.note)}</span> <i>${l.vel} · ${amEsc(l.port)}</i></span>`:""}`}
const amNote=n=>"C C♯ D D♯ E F F♯ G G♯ A A♯ B".split(" ")[n%12]+(Math.floor(n/12)-1);
function audioStats(m){AP.prev=AP.stats;AP.stats=Object.assign({},m,{at:Date.now()});const e=document.getElementById("ammon");if(AP.open&&e)e.innerHTML=amMonitor()}
const amEsc=t=>String(t??"").replace(/[&<>"]/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;"})[c]);
/* the delay in whole milliseconds, rounded up (a hair over a whole number is that number) */
const amMs=v=>v?Math.ceil(v-1e-6)+" ms":"--";
function drawAudio(){const pop=$("#audiopop");if(!pop)return;if(!AP.open){pop.hidden=true;return}const D=audioDoc();
 const head=note=>`<div class="libhead"><span class="cap">Audio / MIDI</span>${note}<button class="libx" data-am="close" aria-label="Close" title="Close (Esc)">${rowIcon("close")}</button></div>`;
 if(!D){pop.innerHTML=head(`<span class="note">Reading the devices…</span>`);pop.hidden=false;placeAudio();return}
 if(!D.standalone){pop.innerHTML=head(`<span class="note">In a plug-in the host owns audio and MIDI: set them up in the host.</span>`);pop.hidden=false;placeAudio();return}
 const sel=(id,cur,list,tip,none)=>`<select id="am-${id}" data-am="${id}" title="${tip}">${none?`<option value=""${cur?"":" selected"}>${none}</option>`:""}${list.map(o=>{const v=typeof o==="object"?o.id:String(o),l=typeof o==="object"?o.name:String(o);return`<option value="${amEsc(v)}"${v===String(cur)?" selected":""}>${amEsc(l)}</option>`}).join("")}${cur&&!list.some(o=>(typeof o==="object"?o.id:String(o))===String(cur))?`<option value="${amEsc(cur)}" selected>${amEsc(cur)} (gone)</option>`:""}</select>`;
 const rate=D.sampleRate||{value:0,list:[]},buf=D.bufferSize||{value:0,list:[]};
 const chip=`${rate.value?Math.round(rate.value/100)/10+" kHz":"--"} · ${buf.value||"--"} · ${amMs(D.latencyMs)}`;
 const outs=D.outputChannels||[],pairs=[];for(let i=0;i<outs.length;i++)pairs.push(i);
 pop.innerHTML=head(`<span class="lcdchip" title="Sample rate · buffer · output latency">${chip}</span><span class="note">${D.running?"The engine is running.":"No audio device is running."}${D.error?` <b class="amerr">${amEsc(D.error)}</b>`:""}</span>`)+`
 <div class="amgrid">
  <section class="card"><header><h3>Output</h3><span>${amEsc(D.driver?.id||"")}</span></header>
   ${(D.driver?.list||[]).length>1?`<div class="grow2"><span class="ilab">Driver</span>${sel("driver",D.driver.id,D.driver.list,"The system's audio driver")}</div>`:""}
   <div class="grow2"><span class="ilab">Device</span>${sel("output",D.output?.id,D.output?.list||[],AMTIP.output)}<button class="amkey" data-am="test" title="${AMTIP.test}">TEST</button></div>
   <div class="grow2 amtop"><span class="ilab">Channels</span><span class="amchans" title="${AMTIP.chans}">${outs.map((c,i)=>`<button class="amled" data-am="chan" data-i="${i}" aria-pressed="${!!c.on}" title="${amEsc(c.name)}"><i class="led${c.on?" on":""}"></i>${i+1}</button>`).join("")||`<span class="note">none</span>`}</span></div></section>
  <section class="card"><header><h3>Input</h3><span>external inputs</span></header>
   <div class="grow2"><span class="ilab">Device</span>${sel("input",D.input?.id,D.input?.list||[],AMTIP.input,"NONE")}</div>
   <div class="grow2"><span class="ilab">Level</span><span class="ammeter" title="The input level before the mute"><i id="amlevel" style="width:${Math.round(Math.min(1,Math.sqrt(Math.max(0,AP.level)))*100)}%"></i></span></div>
   <div class="grow2"><span class="ilab">Input</span><span class="seg" title="${AMTIP.mute}"><button data-am="mute" data-v="1" aria-pressed="${!!D.input?.muted}">MUTED</button><button data-am="mute" data-v="0" aria-pressed="${!D.input?.muted}">LIVE</button></span></div>
   <div class="amnote">${D.input?.muted?"Input muted (prevents feedback)":"Input live: keep speakers away from the microphone"}</div>${D.inputNote?`<div class="amnote amwarn" role="alert" id="aminputnote">${amEsc(D.inputNote)}</div>`:""}</section>
  <section class="card"><header><h3>Clock</h3><span>rate and buffer</span></header>
   <div class="grow2"><span class="ilab">Sample rate</span>${sel("rate",rate.value,rate.list.map(r=>({id:String(r),name:(r/1000)+" kHz"})),AMTIP.rate)}</div>
   <div class="grow2"><span class="ilab">Buffer</span>${sel("buffer",buf.value,buf.list.map(b=>({id:String(b),name:b+" samples"+(rate.value?" · "+(Math.round(b/rate.value*10000)/10)+" ms":"")})),AMTIP.buffer)}</div>
   <div class="grow2"><span class="ilab">Latency</span><b class="mono">${amMs(D.latencyMs)}</b></div></section>
  <section class="card amwide"><header><h3>MIDI</h3><span>inputs, output, Bluetooth</span></header>
   <div class="grow2 amtop"><span class="ilab">Inputs</span><span class="amins" title="${AMTIP.midiIn}">${(D.midiInputs||[]).map(m=>`<button class="amled" data-am="midiIn" data-id="${amEsc(m.id)}" aria-pressed="${!!m.on}"><i class="led${m.on?" on":""}"></i>${amEsc(m.name)}</button>`).join("")||`<span class="note">No MIDI inputs.</span>`}</span></div>
   <div class="grow2"><span class="ilab">Output</span>${sel("midiOut",D.midiOutput?.id||"",D.midiOutput?.list||[],AMTIP.midiOut,"NONE")}${D.bluetooth?`<button class="amkey" data-am="bt" title="${AMTIP.bt}">BLUETOOTH MIDI…</button>`:""}</div>${D.midiPlays?`<div class="grow2"><span class="ilab">Keyboard</span><span class="seg" title="${AMTIP.midiPlays}"><button data-am="midiPlays" data-v="track" aria-pressed="${D.midiPlays==="track"}">SELECTED TRACK</button><button data-am="midiPlays" data-v="channel" aria-pressed="${D.midiPlays==="channel"}">BY CHANNEL</button></span></div>`:""}${D.midiLoop?`<div class="amnote amwarn" role="alert" id="amloop">${amEsc(D.midiLoop)}</div>`:""}<div class="grow2"><span class="ilab">Monitor</span><span class="ammons" id="ammon" title="${AMTIP.monitor}">${amMonitor()}</span></div>${typeof openGlobal==="function"?`<div class="grow2"><span class="ilab"></span><button class="amlink" data-am="global" title="GLOBAL: the machine's own settings, kept in its memory">The machine's MIDI channel and sync are in GLOBAL</button></div>`:""}</section>
 </div>
 <div class="libfoot"><span>Also in the engine menu · Esc closes · a change applies at once and is kept</span><span class="fw">${amEsc(D.output?.id||"no output")}</span></div>`;
 if(typeof enhanceSelects==="function")enhanceSelects(pop);pop.hidden=false;placeAudio()}
function placeAudio(){const pop=$("#audiopop"),r=$(".lcdpanel").getBoundingClientRect(),top=Math.max(16,r.bottom+8);pop.style.top=(top+scrollY)+"px";pop.style.maxHeight=Math.max(240,innerHeight-top-12)+"px";pop.style.left=Math.max(16,(document.documentElement.clientWidth-pop.offsetWidth)/2+scrollX)+"px"}
function openAudio(){if(typeof closeGlobal==="function"&&typeof GP!=="undefined"&&GP.open)closeGlobal();if(typeof closeLib==="function")closeLib(false);AP.open=true;audioMeter(true);drawAudio()}
function closeAudio(){if(!AP.open)return;AP.open=false;audioMeter(false);drawAudio()}
function audioLevel(v){AP.level=v;const l=document.getElementById("amlevel");if(l)l.style.width=Math.round(Math.min(1,Math.sqrt(Math.max(0,v)))*100)+"%"}
function audioClick(a){const f=a.dataset.am;
 if(f==="close"){closeAudio();return}
 if(f==="global"){closeAudio();openGlobal();return}
 if(f==="test"){audioSend({do:"test"});return}
 if(f==="bt"){audioSend({do:"bluetooth"});return}
 if(f==="mute"){audioSend({set:"mute",on:a.dataset.v==="1"});return}
 if(f==="chan"){audioSend({set:"outputChannel",index:+a.dataset.i,on:a.getAttribute("aria-pressed")!=="true"});return}
 if(f==="midiPlays"){audioSend({set:"midiPlays",plays:a.dataset.v});return}
 if(f==="midiIn"){audioSend({set:"midiInput",device:a.dataset.id,on:a.getAttribute("aria-pressed")!=="true"});return}}
document.addEventListener("change",e=>{const s=e.target.closest?.("#audiopop select[data-am]");if(!s)return;const f=s.dataset.am,v=s.value;
 const cmd={driver:{set:"driver",device:v},output:{set:"output",device:v},input:{set:"input",device:v},rate:{set:"sampleRate",value:+v},buffer:{set:"bufferSize",value:+v},midiOut:{set:"midiOutput",device:v}}[f];if(cmd)audioSend(cmd)});
document.addEventListener("click",e=>{if(!AP.open)return;const pop=$("#audiopop");if(pop.contains(e.target)){const a=e.target.closest("[data-am]");if(a&&a.tagName==="BUTTON")audioClick(a);return}/* review 1 (B-094): every modal locks: no close on a click outside */},true);
document.addEventListener("keydown",e=>{if(e.target.closest?.("input,select,textarea")||e.metaKey||e.ctrlKey||e.altKey)return;
 if(AP.open&&e.key==="Escape"){e.preventDefault();e.stopImmediatePropagation();closeAudio();return}
 if(e.key===","&&(!$("#dlg")||$("#dlg").hidden)){e.preventDefault();e.stopImmediatePropagation();AP.open?closeAudio():openAudio()}},true);
addEventListener("resize",()=>{if(AP.open)placeAudio()});
