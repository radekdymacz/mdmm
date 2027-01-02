/* ===== DPRO-BBOX: which of its 24 drums =====
   The note picks the drum (C-3 = BD1, 24 of them; an octave or two away they play slower or faster), here and in a Monomachine, and
   nothing of it is stored but the notes. The page keeps, per track and only while it is open:
     heard    the drum the pattern played last (stepShown: the step's first note, with the track's and the pattern's transpose;
              an arpeggio's own notes and a scale's corrections are not followed)
     picked   the drum the person chose last: by name, by a drag on the picture, with a key or a MIDI keyboard
   note()     what the picture shows: while the pattern plays the one heard, else the one picked, else the pattern's first
   forNew()   the note of a new step: the one picked, else the note before it as on every machine */
const Drums=(()=>{const heard=new Map(),picked=new Map();let pop=null,midi=new Set();
 const is=t=>!isMidiT(t)&&trk(t)?.m==="DPRO-BBOX",drum=n=>((n%24)+24)%24,name=n=>BBOX[48+drum(n)];
 function first(t){for(const s of trk(t).steps||[])if(s&&!s.off&&s.n&&s.n.length)return s.n[0]}
 function note(t=ownerT(sndT())){return(S.playing?heard.get(t):null)??picked.get(t)??heard.get(t)??first(t)??48}
 function show(){if(S.ws!=="sound"||!is(sndT())){close();return}const n=note();$$('canvas[data-ed="drum"]').forEach(drawEd);
  const k=$("[data-drumkey] b");if(k)k.textContent=name(n);pop?.querySelectorAll("[data-drum]").forEach(b=>b.setAttribute("aria-pressed",+b.dataset.drum===drum(n)))}
 function step(){const t=ownerT(sndT());if(S.ws!=="sound"||!is(sndT())||isMidiT(S.sel))return;const st=trk(t).steps[S.step];if(!st||st.off||!st.a||!audible(t))return;
  const tr=trk(t).tr,by=tr?tr.TRACK-64+(tr.SCALE===1?0:S.patTrn-64):0,n=(st.n?st.n[0]:lastNote(t,S.step))+by,was=heard.get(t);heard.set(t,n);if(was!==n)show()}
 function played(t,n){t=ownerT(t);if(!is(t)&&!(isMidiT(t)||!trk(secondT(t))?false:is(secondT(t))))return;picked.set(t,n);heard.set(t,n);show()}
 /* a MIDI keyboard's notes: the newest one of the selected track */
 function held(notes){const now=new Set(notes||[]);for(const n of now)if(!midi.has(n)&&!isMidiT(S.sel))played(S.sel,n);midi=now}
 let off=null;
 function pick(n,quiet){const t=ownerT(sndT());if(quiet||S.rec){picked.set(t,n);heard.set(t,n);show();if(quiet)return}off?.();keyNote(t,n,KB.vel);const id=setTimeout(()=>off?.(),350);off=()=>{clearTimeout(id);off=null;keyNote(t,n,0)}}
 const forNew=(t,s)=>is(t)&&picked.has(t)?picked.get(t):lastNote(t,s);
 const keyHtml=()=>`<button class="keytrk drumkey" data-drumkey aria-haspopup="dialog" aria-expanded="false" title="The drum: click to choose one of the 24 by name"><b>${name(note())}</b><svg viewBox="0 0 10 6" aria-hidden="true"><path d="M1 1l4 4 4-4" fill="none" stroke="currentColor" stroke-width="1.5"/></svg></button>`;
 function close(focus){if(!pop)return;pop.remove();pop=null;const k=$("[data-drumkey]");k?.setAttribute("aria-expanded","false");if(focus)k?.focus()}
 function open(){close();const k=$("[data-drumkey]");if(!k)return;const r=k.getBoundingClientRect(),now=drum(note());pop=document.createElement("div");pop.className="drumpop";pop.setAttribute("role","dialog");pop.setAttribute("aria-label","Drums of DPRO-BBOX");
  pop.innerHTML=Object.entries(BBOX).map(([n,w])=>`<button data-drum="${n-48}" aria-pressed="${n-48===now}" aria-label="${w}, key ${noteName(+n)}"><b>${w}</b><small>${noteName(+n)}</small></button>`).join("");document.body.appendChild(pop);
  /* beside the picture, so that it stays in sight */
  const sg=$('canvas[data-ed="drum"]').getBoundingClientRect();pop.style.left=Math.max(8,Math.min(sg.right+6,innerWidth-pop.offsetWidth-8))+"px";pop.style.top=Math.min(r.bottom+6,innerHeight-pop.offsetHeight-8)+"px";k.setAttribute("aria-expanded","true");pop.querySelector("[aria-pressed=true]")?.focus({preventScroll:true})}
 document.addEventListener("pointerdown",e=>{if(pop&&!pop.contains(e.target)&&!e.target.closest?.("[data-drumkey]"))close()},true);
 document.addEventListener("click",e=>{const d=e.target.closest?.("[data-drum]");if(d){pick(48+ +d.dataset.drum);return}if(e.target.closest?.("[data-drumkey]"))pop?close(true):open()});
 document.addEventListener("keydown",e=>{if(!pop)return;if(e.key==="Escape"){e.stopPropagation();e.preventDefault();close(true);return}
  const d={ArrowLeft:-1,ArrowRight:1,ArrowUp:-6,ArrowDown:6}[e.key],b=document.activeElement?.closest?.("[data-drum]");if(!d||!b)return;e.preventDefault();e.stopPropagation();pop.querySelector(`[data-drum="${clamp(+b.dataset.drum+d,0,23)}"]`)?.focus()},true);
 /* the step menu's Drum: the selected steps' notes of the DPRO-BBOX tracks become that drum */
 function menu(x){const ts=selT(x).filter(is);if(!ts.length)return[];const on=ts.flatMap(t=>trk(t).steps.slice(x.from,x.to)).filter(s=>s&&!s.off&&s.n);
  return[{id:"step-drum",label:"Drum",items:Object.entries(BBOX).map(([n,w])=>({id:"step-drum-"+n,label:w,key:noteName(+n),checked:on.length>0&&on.every(s=>s.n[0]===+n),enabled:on.length>0,
   run:()=>{for(const t of ts)picked.set(t,+n);selSteps(x,(t,tr)=>{if(is(t))for(let s=x.from;s<x.to;s++){const st=tr.steps[s];if(st&&!st.off&&st.n)st.n=[+n,...st.n.slice(1).filter(c=>c!==+n)]}})}}))}]}
 return{is,name,note,step,show,played,held,pick,forNew,keyHtml,menu,close}})();
