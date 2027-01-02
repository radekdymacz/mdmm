/* ===== Presets: the instruments of our own engine, by group (catalogue.sounds of the kinds below, native/mdNative/nativePresets.cpp) =====
   One bar over the Kit page's parameters: the machine of the sound that is open, sound A, BLEND, sound B, and at the far right the tools of
   the open one. A name opens the list: for that side alone, or finished sounds for A and B together (with BLEND, texture and voices),
   where NEW makes one nobody has heard (soundMake) and SAVE keeps what is on the track. A choice plays nothing. One turn of trying is one undo step. */
const Presets=(()=>{
 const GROUPS=[["pads","Pads"],["brass","Brass"],["plucks","Plucks"],["keys","Keys"],["organs","Organs"],["leads","Leads"],["bass","Bass"]];
 const FIRST="SLOW DUSTY PALE WARM BROKEN DISTANT FADED HOLLOW GOLDEN SILENT CROOKED TENDER RUSTY FROZEN SLEEPY LOST PAPER VELVET WILD GENTLE BURNT SUNKEN LONELY SILVER HEAVY SOFT STRANGE BLUE LATE OPEN".split(" ");
 const LAST="RIVER WINDOW GARDEN ENGINE LETTER STATION MIRROR FOREST CANDLE HARVEST SIGNAL OCEAN CORNER WINTER MACHINE ORCHARD FEVER SHADOW TEMPLE SUMMER CARAVAN METRO VALLEY LANTERN BALLROOM ISLAND ATLAS MEMORY COMET KITCHEN".split(" ");
 const STORE="mmeditor.sounds";
 let kept={user:[],fav:[]},tab="pads",on=null,g=0,turn="";
 /* one turn of trying is one undo step: the whole sound, A or B, on one track of one kit */
 const gesture=(t,who)=>{const x=S.kit+":"+t+who;if(x!==turn||!g){turn=x;g=Bridge.gesture()}return g};
 const clean=v=>({user:(v.user||[]).filter(x=>x&&typeof x.name==="string"&&/^[0-9a-f]{256}$/.test(x.data)).map(({name,group,data})=>({name,group,data})),fav:(v.fav||[]).filter(x=>typeof x==="string")});
 try{const v=JSON.parse(localStorage.getItem(STORE)||"null");if(v&&Array.isArray(v.user)&&Array.isArray(v.fav))kept=clean(v)}catch(_){}
 /* in the apps and plug-ins a file keeps them, for every project (HOST.keepSounds): what the file had and is not here any more is thrown out of it */
 let filed=null,asked=0;
 const toFile=()=>{const f=filed||{user:[],fav:[]};if(HOST.keepSounds?.({...kept,gone:f.user.filter(x=>!kept.user.some(y=>y.data===x.data)).map(x=>x.data),goneFav:f.fav.filter(n=>!kept.fav.includes(n))}))asked++};
 function take(m){asked=Math.max(0,asked-1);const all=clean(m),first=!filed,mine=kept;filed=all;if(asked)return;
  /* the first time: what an earlier version kept in the page goes into the file */
  const more=first&&(mine.user.some(x=>!all.user.some(y=>y.data===x.data))||mine.fav.some(n=>!all.fav.includes(n)));if(more){kept={user:[...mine.user,...all.user.filter(x=>!mine.user.some(y=>y.data===x.data))],fav:[...new Set([...mine.fav,...all.fav])]};toFile();return}
  if(JSON.stringify(all)===JSON.stringify(mine))return;kept={user:all.user.map(x=>({...x})),fav:[...all.fav]};if(pop)draw();else if(!$("#prname"))render()}
 const keep=()=>{if(filed)toFile();try{localStorage.setItem(STORE,JSON.stringify(kept))}catch(_){toast("This browser keeps nothing: the sound is lost when the page closes.")}};
 const hex=v=>v.map(b=>(b&127).toString(16).padStart(2,"0")).join("");
 const there=()=>more()&&!!HOST.soundValues&&(HOST.sounds?.()||[]).some(s=>s.kind==="pads");
 /* what the track holds, as soundSet takes it; behind A's machine it is what the catalogue calls values */
 /* a kit where nothing was ever set there has no such tracks yet: then it is what the page shows, a sine */
 const PAGES7=["SYN","AMP","FLT","EFX","LF1","LF2","LF3"],values=t=>HOST.soundValues(t)||(HOST.soundValues(0)&&trk(t)?PAGES7.flatMap(p=>trk(t).v[p]):null);
 function data(t){const b=secondT(t),A=values(t),B=values(b),x=trk(b);if(!A||!B||!x)return"";
  return hex([MACH[trk(t).m].id,...A,MACH[x.m].id,...B,...x.v.MIX.map(v=>v||0),...x.v.TEX])}
 /* the list of a tab: {name, group, n} of the catalogue or {name, group, data} of the person */
 const every=()=>(HOST.sounds?.()||[]).map((s,n)=>({name:s.name,group:s.kind,n,sub:s.from})).filter(s=>isGroup(s.group));
 function list(of=tab){const all=every(),own=kept.user.map((u,i)=>({name:u.name,group:u.group,data:u.data,i}));
  return of==="user"?own:of==="fav"?[...all,...own].filter(s=>kept.fav.includes(s.name)):all.filter(s=>s.group===of)}
 /* the one on this track: the last that was put there, while the track is still as it was put */
 function now(t){const d=data(t),s=HOST.sounds?.()||[];if(on&&on.t===t&&on.k===S.kit&&(!on.data||on.data===d||on.wait))return on;
  const n=s.findIndex(x=>isGroup(x.kind)&&x.machine===trk(t).m&&x.values===d.slice(2));if(n>=0)return{t,k:S.kit,name:s[n].name,group:s[n].kind,n,data:d};
  const u=kept.user.findIndex(x=>x.data===d);return u>=0?{t,k:S.kit,name:kept.user[u].name,group:kept.user[u].group,u:true,data:d}:null}
 /* the one it was before a value was changed */
 const mine=t=>on.wait||on.data.slice(0,2)===hex([MACH[trk(t).m].id])||on.data.slice(114,116)===hex([MACH[trk(secondT(t)).m].id]);/* after an Undo there is another sound */
 const base=t=>now(t)||(on&&on.t===t&&on.k===S.kit&&mine(t)?on:null);
 const ic=d=>`<svg class="rowicon" viewBox="0 0 16 16" aria-hidden="true"><path d="${d}" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"/></svg>`;
 const HEART="M8 13.5C3 10 1.8 7.6 1.8 5.6 1.8 3.8 3.1 2.6 4.8 2.6 6.2 2.6 7.3 3.4 8 4.6 8.7 3.4 9.8 2.6 11.2 2.6c1.7 0 3 1.2 3 3 0 2-1.2 4.4-6.2 7.9z";
 /* the groups' faces, 24 x 24 as the kinds' (deskSounds.js) */
 const FACE={pads:"M2 9c3-4 5-4 7 0s4 4 7 0 4-4 6 0M2 16c3-4 5-4 7 0s4 4 7 0 4-4 6 0",brass:"M2 11h7l9-5v12l-9-5H2zM21 9v6",plucks:"M3 20V4c2 10 7 14 18 15",keys:"M3 5h18v14H3zM9 5v8M15 5v8M9 13v6M15 13v6",organs:"M3 20h18M5 20V10M9 20V6M13 20V3M17 20V8",
  leads:"M2 14h5l3-9 4 14 3-8h5",bass:"M2 12c4-12 7-12 10 0s6 12 10 0",user:"M12 4a4 4 0 1 0 0 8 4 4 0 0 0 0-8zM4 20c1-5 4-6 8-6s7 1 8 6",fav:"M12 20C5 15 3 11.5 3 8.6 3 6 4.9 4.2 7.2 4.2c2 0 3.7 1.2 4.8 3 1.1-1.8 2.8-3 4.8-3C19.1 4.2 21 6 21 8.6c0 2.9-2 6.4-9 11.4z"};
 const isGroup=k=>GROUPS.some(x=>x[0]===k),kinds=()=>SoundPick.kinds.filter(([k])=>(HOST.sounds?.()||[]).some(s=>s.kind===k));
 /* ---- one side: sound A or B by itself. Its sounds are the A and the B of every finished sound and of yours, and the ones of one machine
    (the engine's own kinds). They change that side only: the other one, BLEND, the texture and the voices stay as they are. ---- */
 const AT={a:[0,114],b:[114,228]},MIX_ON=228,sideT=(t,side)=>side==="b"?secondT(t):t,sideNow=()=>isSecondT(sndT())?"b":"a";
 let parts=[],partsOf="",exact=new Map();
 function sides(){const all=HOST.sounds?.()||[],key=all.length+"|"+kept.user.map(u=>u.name+u.data).join();if(key===partsOf)return parts;partsOf=key;parts=[];exact=new Map();
  const add=(name,group,part,sub,u)=>{if(exact.has(part))return;const m=Object.keys(MACH).find(m=>MACH[m].id===parseInt(part.slice(0,2),16));if(!m)return;const s={name,group,part,m,sub,u};exact.set(part,s);parts.push(s)};
  /* some are far louder or softer by themselves than in their finished sound: the list has them with a VOL of their own, both ways have the name */
  const vol=(part,v)=>v?part.slice(0,28)+hex([v])+part.slice(30):part,named=(part,own)=>{const s=exact.get(own);if(s&&!exact.has(part))exact.set(part,s)};
  const both=(name,group,d,u,[va,vb]=[])=>{const m=x=>Object.keys(MACH).find(m=>MACH[m].id===parseInt(x,16))||"";const a=d.slice(...AT.a),b=d.slice(...AT.b);add(name,group,vol(a,va),m(d.slice(0,2)),u);named(a,vol(a,va));if(d.slice(MIX_ON,MIX_ON+2)!=="00"){add(name+" 2",group,vol(b,vb),m(d.slice(114,116)),u);named(b,vol(b,vb))}};
  const id=m=>hex([MACH[m]?.id||0]);
  all.forEach(s=>{if(isGroup(s.kind))both(s.name,s.kind,id(s.machine)+s.values,false,s.alone)});all.forEach(s=>{if(!isGroup(s.kind)&&s.values?.length===112)add(s.name,s.kind,id(s.machine)+s.values,s.machine)});
  kept.user.forEach(u=>both(u.name,"user",u.data,true));return parts}
 /* what a side cannot play: an effect works on the tracks around it (A only), our own machines are not in a Monomachine's six tracks */
 const plays=(t,side)=>s=>!(isFx(s.m)&&side==="b")&&!(MACH[s.m].own&&side==="a"&&t<12);
 const sideList=(of,t,side)=>sides().filter(s=>s.group===of&&plays(t,side)(s));
 /* the name a side had last, for as long as its machine stays: its values can be turned meanwhile */
 const last={};let sent=null;
 function whole(t){const d=data(t);return sent&&sent.t===t&&sent.k===S.kit&&sent.wait?sent.data:d}
 function sideOn(t,side){sides();const d=whole(t),key=S.kit+":"+t+side,s=exact.get(d.slice(...AT[side]));if(s){last[key]=s;return{s,same:true}}
  const l=last[key];return l&&l.m===trk(sideT(t,side)).m?{s:l,same:false}:{s:null,same:false}}
 /* the bar: every place and width is fixed, only words and lights change */
 function barHtml(){const t=ownerT(sndT()),b=secondT(t),bOn=!!trk(b).v.MIX[0],at=sideNow(),A=at.toUpperCase();
  const box=side=>{const {s,same}=sideOn(t,side),x=trk(sideT(t,side)),U=side.toUpperCase(),off=side==="b"&&!bOn,what=s?s.name:machName(x.m);
   const key=`<button class="akey sdkey" data-absnd="${side}" aria-pressed="${S.sndAB||at===side}" title="Sound ${U} alone: its machine at the left, its controls below. With Shift: together with the other one" aria-label="Sound ${U}">${U}</button>`,
    prev=`<button class="akey aicon" data-sdstep="-1" data-side="${side}" title="${U}: the sound before" aria-label="Sound ${U}: the one before">${ic("M10 3 5 8l5 5")}</button>`,next=`<button class="akey aicon" data-sdstep="1" data-side="${side}" title="${U}: the next sound" aria-label="Sound ${U}: the next one">${ic("M6 3l5 5-5 5")}</button>`,
    name=`<div class="prlcd lcdtxt"><button class="prname" data-sdname="${side}" aria-haspopup="dialog" aria-expanded="${!!pop&&from===side}" title="${s&&!same?"Changed since it was chosen. ":""}Choose a sound for ${U}, or one for A and B together"><span>${attrS(what)}</span>${s&&!same?`<i aria-label="changed">*</i>`:""}<svg viewBox="0 0 10 6" aria-hidden="true"><path d="M1 1l4 4 4-4" fill="none" stroke="currentColor" stroke-width="1.5"/></svg></button></div>`,
    power=side==="b"?`<button class="akey aicon sdpow" data-aboff aria-pressed="${bOn}" title="${bOn?"Sound B is on. Click: off, its settings stay":"Sound B is off. Click: on"}" aria-label="Sound B on"><i class="led ${bOn?"on":""}"></i></button>`:"";
   return`<div class="sdbox ${side}${off?" off":""}" role="group" aria-label="Sound ${U}">${side==="a"?key+prev+name+next:prev+name+next+power+key}</div>`};
  return`<div class="sides"><div class="sdmach">${machButton(trk(sndT()).m,"Sound "+A)}</div>${box("a")}<div class="sdblend${bOn?"":" off"}"><span>A</span>${pc("MIX",1,{t:b,label:"Blend",cls:"hz blendbar",extra:`title="${attrS(TEX_TIP["MIX.1"])}"`})}<span>B</span></div>${box("b")}<div class="sdtools" role="group" aria-label="Sound ${A}'s tools"><button class="akey aicon" data-sdboth aria-pressed="${!!S.sndAB}" title="${S.sndAB?"A and B are both selected: the dice rolls both. Click: one alone":"Select A and B together: the dice rolls both"}" aria-label="Select A and B together">${ic("M6.5 9.5l3-3M7 4.5l1.2-1.2a3.1 3.1 0 0 1 4.4 4.4L11.5 9M9 11.5l-1.2 1.2a3.1 3.1 0 0 1-4.4-4.4L4.5 7")}</button><button class="akey aicon" data-sddice title="${S.sndAB?"Any sound for A and any for B, by chance":`Any sound for ${A}, by chance`}" aria-label="Any sound for ${S.sndAB?"A and B":A}">${rowIcon("dice")}</button>${moreHtml()}</div></div>`}
 /* under the tracks: what goes over both sounds, in plain words, two boxes a line; the dice in the corner rolls all of it but the voices */
 const OVER=[["MIX.7","Voices"],["MIX.4","Drive"],["MIX.5","Chorus"],["MIX.6","Reverb"],["TEX.0","Noise"],["TEX.1","Type"],["TEX.2","Breathe"],["TEX.3","Every"],["TEX.4","Vary"],["TEX.5","Tape"],["MIX.2","Drift"],["MIX.3","Every"]],
  OVER_TIP={"MIX.5":"Chorus: slow and wide in the sides","MIX.6":"Reverb: how much goes to the plate reverb","TEX.1":TEX_TIP["TEX.1"].replace("KIND","TYPE"),"TEX.3":"Every: how long one breath takes","TEX.5":TEX_TIP["TEX.5"].replace("WEAR: old tape","Tape: an old one"),"MIX.2":"Drift: how far BLEND wanders between A and B by itself","MIX.3":"Every: how long one wander of BLEND takes"};
 /* the same words for Undo; BLEND is the bar's */
 const word=(g,i)=>g==="MIX"&&i===1?"Blend":OVER.find(([id])=>id===g+"."+i)?.[1];
 /* off in the settings (EXTRA EFFECTS) while this kit or pattern has some of it: said in the same place, and the way back */
 function offHtml(){const used=ExtraFx.used(S.caps);return used?`<section class="railfx railoff" aria-label="Extra effects are off"><header><h3>Extra effects off</h3></header><p>In use here: ${attrS(used)}. Not heard now, but kept.</p><button class="akey" data-extras title="${ExtraFx.about}">Turn on</button></section>`:""}
 function railHtml(){if(S.ws!=="sound")return"";if(!more())return offHtml();if(!there()||isMidiT(S.sel))return"";const b=secondT(ownerT(S.sel));
  return`<section class="railfx" data-tips="beside" aria-label="For both sounds of the track"><header><h3>A + B</h3><button class="akey aicon" data-overdice title="Roll all of these but VOICES: another noise, drive, chorus, reverb, breathing, tape and drift each time" aria-label="Roll all of these but the voices">${rowIcon("dice")}</button></header>${OVER.map(([id,w])=>{const[g,i]=id.split(".");return pc(g,+i,{t:b,label:w,extra:`title="${attrS(OVER_TIP[id]||TEX_TIP[id])}"`})}).join("")}</section>`}
 /* from, to: where a roll stays musical */
 const ROLL={"MIX.4":[0,60],"MIX.5":[20,110],"MIX.6":[20,100],"TEX.0":[8,64],"TEX.1":[0,127],"TEX.2":[10,80],"TEX.3":[20,75],"TEX.4":[10,80],"TEX.5":[5,60],"MIX.2":[0,60],"MIX.3":[10,64]};
 function rollOver(){const b=secondT(ownerT(S.sel)),x=trk(b),g=Bridge.gesture();for(const[id,[lo,hi]]of Object.entries(ROLL)){const[pg,i]=id.split("."),v=lo+Math.floor(Math.random()*(hi-lo+1));if(x.v[pg][+i]===v)continue;x.v[pg][+i]=v;edit("param",{t:b,page:SECPG[pg],i:+i,v,g})}render();$("[data-overdice]")?.focus()}
 /* sixteen tracks and this block share the height: the rows give way */
 function fitRail(){const r=$("#rail"),x=r?.querySelector(".railfx"),rows=r?[...r.querySelectorAll(".th")]:[];if(!x||rows.length<12)return;r.style.removeProperty("--row16");
  const over=x.getBoundingClientRect().bottom-Math.min(innerHeight,$("#main").getBoundingClientRect().bottom),h=rows[0].getBoundingClientRect().height;if(over>0)r.style.setProperty("--row16",Math.max(16,h-over/rows.length)+"px")}
 function openSide(side){S.sndB=side==="b";if(S.sndB&&!trk(secondT(S.sel)).v.MIX[0])secondOn(secondT(S.sel),true)}
 const chooseSide=(side,s)=>chooseSides({[side]:s});
 /* put: {a, b}, one of them or both, in one step */
 function chooseSides(put){const t=ownerT(sndT());if(!engReady()){toast("The machine is not ready.");return}let d=whole(t);if(d.length!==256){toast("The sound is not read yet.");return}
  const which=Object.keys(put);for(const side of which){d=d.slice(0,AT[side][0])+put[side].part+d.slice(AT[side][1]);last[S.kit+":"+t+side]=put[side]}if(put.b)d=d.slice(0,MIX_ON)+"01"+d.slice(MIX_ON+2);if(which.length===1)S.sndB=!!put.b;
  const g=gesture(t,which.join(""));const w=sent={t,k:S.kit,data:d,wait:true};
  Bridge.send({op:"soundSet",data:d,k:S.kit,t,g},{onResult:r=>{if(r&&!r.ok){if(sent===w)sent=null;toast(r.errors?.[0]||"The machine did not take it.");render();return}setTimeout(()=>{if(sent===w){sent=null;render()}},60)}});render()}
 function sideStep(side,d){const t=ownerT(sndT()),{s}=sideOn(t,side),x=s||{},l=sideList(x.group||"pads",t,side);if(!l.length)return;const i=l.findIndex(y=>y.part===x.part);chooseSide(side,l[i<0?(d>0?0:l.length-1):(i+d+l.length)%l.length])}
 /* the rest of the line, one step behind: copy, clear, paste, and MUTATE */
 let moreOn=false;
 const moreHtml=()=>`<span class="sndmore"><button class="akey aicon" data-sndmore aria-haspopup="dialog" aria-expanded="${moreOn}" title="More: copy, clear, paste, MUTATE, and the track's arpeggiator, transpose and trig" aria-label="More">${ic("M3 8h.01M8 8h.01M13 8h.01")}</button><div class="sndmorepop" role="dialog" aria-label="More" ${moreOn?"":"hidden"}><div class="smrow"><b>${tLabel(sndT())}</b>${SecKeys.html()}</div><div class="smrow"><b>Track</b>${sndDockKeys(ownerT(sndT()))}</div>${mutBarHtml()}</div></span>`;
 function showMore(on){moreOn=on;const k=$("[data-sndmore]"),p=$(".sndmorepop");if(k){k.setAttribute("aria-expanded",on);p.hidden=!on}}
 /* the browser: every finished sound in one place. A click puts it on the track and plays it; Undo takes it back */
 let pop=null,from="a",mode="a",both=false,words="",at="";/* from: the name it hangs from; mode: that side, or "" for A and B together */
 const anchor=()=>$(`[data-sdname="${from}"]`);
 const group0=()=>{const t=ownerT(sndT()),x=mode?sideOn(t,mode).s:base(t);return mode?x?.group||"pads":tab==="user"||tab==="fav"?tab:x?.group||tab};
 function open(side=sideNow()){if(!there())return;if(pop){const was=from;close();if(was===side)return}from=side;mode=both?"":side;closePicker();showMore(false);words="";at=group0();
  pop=document.createElement("div");pop.className="machpop sndpop prpop";pop.id="prpop";pop.setAttribute("role","dialog");pop.setAttribute("aria-label","Sounds");
  pop.innerHTML=`<div class="mp-fams"></div><div class="mp-right"><div class="mp-head"><span class="prmode" role="group" aria-label="What the sound is for"></span><input id="prfind" type="search" placeholder="Find a name" aria-label="Find a sound by name" autocomplete="off" spellcheck="false"><span class="note"></span></div><div class="mp-grid sndgrid" role="listbox" aria-label="Sounds"></div></div><div class="mp-foot"></div>`;
  document.body.appendChild(pop);draw();place();anchor()?.setAttribute("aria-expanded","true");(pop.querySelector('.mk[aria-selected="true"]')||pop.querySelector(".mk"))?.focus({preventScroll:true})}
 function close(){if(!pop)return;pop.remove();pop=null;anchor()?.setAttribute("aria-expanded","false")}
 function place(){const a=anchor();if(!pop||!a)return;const r=a.getBoundingClientRect();pop.style.top=r.bottom+scrollY+6+"px";pop.style.left=Math.max(16,Math.min(r.left+scrollX,innerWidth-pop.offsetWidth-16))+"px";pop.style.setProperty("--room",Math.max(200,innerHeight-r.bottom-150)+"px")}
 const shown=()=>{const w=words.toLowerCase().split(/\s+/).filter(Boolean),t=ownerT(sndT());if(mode)return w.length?sides().filter(s=>plays(t,mode)(s)&&w.every(x=>(s.name+" "+s.sub+" "+s.group).toLowerCase().includes(x))):sideList(at,t,mode);
  return w.length?[...every(),...list("user")].filter(s=>w.every(x=>(s.name+" "+(s.sub||"")+" "+s.group).toLowerCase().includes(x))):list(at)};
 function draw(){if(!pop)return;const t=ownerT(sndT()),sd=mode?sideOn(t,mode):null,x=mode?sd.same?sd.s:null:now(t),l=shown(),u=!mode&&x&&kept.user.some(k=>k.name===x.name),grid=pop.querySelector(".sndgrid"),top=grid.scrollTop,was=document.activeElement?.dataset?.pr;
  pop.querySelector(".prmode").innerHTML=[[from,"Sound "+from.toUpperCase()],["","A + B"]].map(([m,n])=>`<button class="akey" data-prmode="${m}" aria-pressed="${mode===m}" title="${m?"One sound, for this side alone":"A finished sound for both sides, with BLEND, noise and space"}">${n}</button>`).join("");
  const fam=(k,n)=>`<button class="mf" data-prtab="${k}" aria-pressed="${!words.trim()&&k===at}">${SoundPick.face(FACE[k]||k)}<span>${n}</span></button>`;
  pop.querySelector(".mp-fams").innerHTML=GROUPS.map(g=>fam(...g)).join("")+`<i class="prline"></i>`+fam("user","Yours")+(mode?"":fam("fav","Favourites"))+(mode&&kinds().length?`<i class="prline"></i>`+kinds().map(g=>fam(...g)).join(""):"");
  pop.querySelector(".note").textContent=l.length===1?"1 sound":l.length+" sounds";
  grid.innerHTML=l.map((s,i)=>{const on=!!x&&x.name===s.name;return`<button class="mk" role="option" data-pr="${i}" aria-selected="${on}" aria-pressed="${on}" title="${attrS(s.name)}"><b>${attrS(s.name)}</b><span>${attrS(s.sub||(s.data?"yours":""))}</span></button>`}).join("")||`<p class="sndnone">${words?"No sound has this name.":at==="user"?"Save keeps what is on the track here.":"The heart beside a sound's name puts it here."}</p>`;
  grid.scrollTop=top;if(was!=null)grid.querySelector(`[data-pr="${was}"]`)?.focus({preventScroll:true});
  if(mode){const y=sd.s;pop.querySelector(".mp-foot").innerHTML=`<div class="mp-prev"><b>${tLabel(t)} ${mode.toUpperCase()}</b> ${attrS(y?y.name+(sd.same?"":" · changed"):machName(trk(sideT(t,mode)).m))}</div>`;return}
  pop.querySelector(".mp-foot").innerHTML=`<div class="mp-prev">${u?`<input id="prname" value="${attrS(x.name)}" maxlength="24" title="Click to rename it" aria-label="The sound's name" spellcheck="false" autocomplete="off">`:`<b>${tLabel(ownerT(sndT()))}</b> ${attrS(x?.name||(base(ownerT(sndT()))?.name||"Not a finished sound")+" · changed")}`}</div><div class="sndend"><button class="prfav" data-prfav aria-pressed="${!!x&&kept.fav.includes(x.name)}" ${x?"":"disabled"} title="Favourite" aria-label="Favourite">${ic(HEART)}</button><button data-prnew title="A new sound nobody has heard: another one each time">New</button>${u?`<button data-prdel title="Take it out of Yours; it stays on the track">Remove</button>`:`<button data-prsave title="Keep what is on the track under Yours">Save</button>`}</div>`}
 /* a value moved: the names say whether the sounds are still as they were chosen */
 let late=0;const mark=()=>{if(late||!$(".sides"))return;late=setTimeout(()=>{late=0;const m=$("#main");if(!$(".sides")||!there())return;const x=document.createElement("div");x.innerHTML=barHtml();
  const now=[...m.querySelectorAll(".sides .prname")];x.querySelectorAll(".sides .prname").forEach((n,i)=>{const o=now[i];if(!o||o.outerHTML===n.outerHTML)return;const f=document.activeElement===o;o.replaceWith(n);if(f)n.focus({preventScroll:true})})},120)};
 /* the page drew again */
 function follow(){if(pop&&(S.ws!=="sound"||isMidiT(S.sel)||!anchor()))close();else if(pop){draw();place()}}
 /* m: the command; x: what to call it */
 function put(t,m,x){if(!engReady()){toast("The machine is not ready.");return}const g=gesture(t,"");const w=on={t,k:S.kit,...x,data:"",wait:true};
  Bridge.send({...m,k:S.kit,t,g},{onResult:r=>{if(on!==w)return;if(r&&!r.ok){on=null;toast(r.errors?.[0]||"The machine did not take it.");render();return}
   setTimeout(()=>{if(on!==w)return;w.data=data(t);w.wait=false;render()},60)}});render()}
 function choose(t,s){put(t,s.data?{op:"soundSet",data:s.data}:{op:"soundPut",n:s.n},{name:s.name,group:s.group,n:s.n,u:!!s.data,sub:s.sub})}
 const pick=a=>a[Math.floor(Math.random()*a.length)];
 function fresh(){const t=ownerT(sndT()),x=base(t),group=GROUPS.some(y=>y[0]===tab)?tab:x?.group||"pads";put(t,{op:"soundMake",group,seed:Math.floor(Math.random()*2147483647)},{name:pick(FIRST)+" "+pick(LAST),group,fresh:true})}
 function save(){const t=ownerT(sndT()),x=base(t),d=data(t);if(d.length!==256){toast("The sound is not read yet.");return}
  let name=x?.name||pick(FIRST)+" "+pick(LAST),k=2;const taken=n=>list("user").some(s=>s.name===n)||(HOST.sounds?.()||[]).some(s=>s.name===n);const was=name;while(taken(name))name=was.replace(/ V\d+$/,"")+" V"+k++;/* not "NAME 2": that is what the list calls a sound's B */
  const group=x?.group||(GROUPS.some(y=>y[0]===tab)?tab:"pads");kept.user.push({name,group,data:d});keep();on={t,k:S.kit,name,group,u:true,data:d};tab=at="user";both=true;mode="";render();if(pop)draw();else open();const e=$("#prname");e?.focus();e?.select();toast(`Saved under Yours: ${name}.`)}
 function rename(v){const x=now(ownerT(sndT())),u=x&&kept.user.find(s=>s.name===x.name);v=v.trim().toUpperCase();if(!u||!v||v===u.name){render();return}
  if(list("user").some(s=>s.name===v)||(HOST.sounds?.()||[]).some(s=>s.name===v)){toast("There is a sound with this name.");render();return}
  kept.fav=kept.fav.map(n=>n===u.name?v:n);u.name=v;if(on)on.name=v;keep();render()}
 document.addEventListener("click",e=>{
  if(e.target.closest?.("[data-extras]")){if(HOST.extras)HOST.extras(true);return}
  if(e.target.closest?.("[data-overdice]")){rollOver();return}
  if(e.target.closest?.("[data-soundpick]")&&there()){open();return}
  if(moreOn&&!e.target.closest?.(".sndmore")&&document.contains(e.target))showMore(false);
  if(pop&&!e.target.closest?.("#prpop,.sides")&&document.contains(e.target))close();
  const k=e.target.closest?.(".sides button,#prpop button,[data-sndmore]");if(!k||k.disabled)return;const d=k.dataset;
  if(d.sdname){openSide(d.sdname);render();open(d.sdname)}
  else if("prmode"in d){both=!d.prmode;mode=d.prmode;at=group0();words=$("#prfind").value="";draw();pop.querySelector(`[data-prmode="${d.prmode}"]`)?.focus()}
  else if("sddice"in d){const t=ownerT(sndT()),put={};for(const side of S.sndAB?["a","b"]:[sideNow()]){const l=sides().filter(plays(t,side)).filter(s=>side==="b"||s.m!=="GND-NOIS");if(l.length)put[side]=pick(l)}
   if(Object.keys(put).length){turn="";chooseSides(put)}/* every roll is a step of its own: Undo goes back to the one before */$("[data-sddice]")?.focus()}
  else if("sdboth"in d){S.sndAB=!S.sndAB;if(S.sndAB&&!trk(secondT(S.sel)).v.MIX[0])secondOn(secondT(S.sel),true);render();$("[data-sdboth]")?.focus()}
  else if(d.sdstep){sideStep(d.side,+d.sdstep);$(`[data-sdstep="${d.sdstep}"][data-side="${d.side}"]`)?.focus()}
  else if("sndmore"in d)showMore(!moreOn);
  else if(d.prtab){at=d.prtab;if(!mode)tab=at;words=$("#prfind").value="";pop.querySelector(".sndgrid").scrollTop=0;draw()}
  else if(d.pr){const s=shown()[+d.pr];if(s&&mode)chooseSide(mode,s);else if(s){tab=at==="user"||at==="fav"?at:s.group;choose(ownerT(sndT()),s)}}
  else if("prnew"in d){fresh();$("[data-prnew]")?.focus()}
  else if("prsave"in d)save();
  else if("prfav"in d){const x=now(ownerT(sndT()));if(!x)return;if(x.fresh){toast("Save it first: it is a new sound.");return}kept.fav=kept.fav.includes(x.name)?kept.fav.filter(n=>n!==x.name):[...kept.fav,x.name];keep();render()}
  else if("prdel"in d){const x=now(ownerT(sndT()));kept.user=kept.user.filter(s=>s.name!==x.name);kept.fav=kept.fav.filter(n=>n!==x.name);on=null;keep();render();toast(`${x.name} is out of Yours. It is still on the track: Save keeps it again.`)}});
 document.addEventListener("change",e=>{if(e.target.id==="prname")rename(e.target.value)});
 document.addEventListener("input",e=>{if(pop&&e.target.id==="prfind"){words=e.target.value;draw()}});
 addEventListener("keydown",e=>{if(e.key==="Escape"&&(pop||moreOn)&&e.target.id!=="prname"){const to=pop?anchor():$("[data-sndmore]");close();showMore(false);to?.focus();e.preventDefault();e.stopImmediatePropagation();return}
  const by={ArrowDown:3,ArrowUp:-3,ArrowRight:1,ArrowLeft:-1}[e.key];if(!pop||!by||e.metaKey||e.ctrlKey||e.altKey||!e.target.closest?.("#prpop")||e.target.id==="prname"||(e.target.id==="prfind"&&Math.abs(by)===1))return;
  const all=[...pop.querySelectorAll(".mk")],i=all.indexOf(document.activeElement),b=all[i<0?0:Math.max(0,Math.min(all.length-1,i+by))];e.preventDefault();e.stopImmediatePropagation();if(b&&b!==all[i]){b.focus();b.click()}},true);
 addEventListener("resize",()=>{place();fitRail()});
 document.addEventListener("keydown",e=>{if(e.target.id==="prname"&&(e.key==="Enter"||e.key==="Escape")){if(e.key==="Escape")e.target.value=e.target.defaultValue;e.target.blur();e.preventDefault()}});
 return{barHtml,railHtml,word,fitRail,mark,there,open,close,follow,get shown(){return!!pop},fresh,save,now,list,take,get kept(){return kept},get tab(){return tab}}})();

/* the dice beside the noise's kind: a mix of crackle, hiss and hum nobody chose (17 to 127, native/engine/fnaMixWorn.h) */
document.addEventListener("click",e=>{const k=e.target.closest?.("[data-newnoise]");if(!k||!more())return;const b=secondT(ownerT(sndT())),x=trk(b).v.TEX,g=Bridge.gesture(),kind=NOISE_NAMED+Math.floor(Math.random()*(128-NOISE_NAMED));
 x[1]=kind;edit("param",{t:b,page:SECPG.TEX,i:1,v:kind,g});if(x[0]<24){x[0]=56;edit("param",{t:b,page:SECPG.TEX,i:0,v:56,g})}render();$("[data-newnoise]")?.focus()});
