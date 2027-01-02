/* ===== Sound by function: the groups' screens (85-sound-groups.js names them, renderSound lays them out) =====
   One editor per kind of picture. A canvas knows its page (data-pg) and its group's knobs (data-k), so one
   editor serves every machine that has them; a dot drags the knobs it stands for, a dot on a rail at the foot
   is a knob the picture shows. */
const V=(pg)=>trk(sndT()).v[pg];
const synIdx=n=>MACH[trk(sndT()).m].p.indexOf(n);
const sv=n=>{const i=synIdx(n);return i<0?0:V("SYN")[i]};
const sset=(n,v)=>{const i=synIdx(n);if(i>=0)V("SYN")[i]=clamp(Math.round(v),0,maxOf(meta(sndT(),"SYN",i)))};
const gIdx=(pg,n)=>pg==="SYN"?synIdx(n):FIXED[pg].indexOf(n);
const kget=(pg,n)=>{const i=gIdx(pg,n);return i<0?0:V(pg)[i]};
const kset=(pg,n,v)=>{const i=gIdx(pg,n);if(i>=0)V(pg)[i]=clamp(Math.round(v),0,maxOf(meta(sndT(),pg,i)))};
const ck=c=>(c.dataset.k||"").split(" ").filter(Boolean);
const u7=v=>clamp(v,0,127)/127;
/* a dot on the foot rail for a knob: x is its value */
const railH=(W,H,pg,n,y=H-7)=>({x:6+u7(kget(pg,n))*(W-12),y,k:n,drag:x=>kset(pg,n,(x-6)/(W-12)*127)});
function railDraw(g,W,H,y=H-7){g.strokeStyle=inkA(.35);g.lineWidth=1;g.beginPath();g.moveTo(6,y+.5);g.lineTo(W-6,y+.5);g.stroke()}
const SFONT="10px Silkscreen, monospace";
function wfDP(k,p){return Math.sin(p*6.283)*(1-(k%5)/6)+Math.sin(p*6.283*((k%7)+2))*((k%5)/6)*.8+(k%3===2?(p<.5?.3:-.3):0)}
function hashN(i){const x=Math.sin(i*127.1)*43758.5;return x-Math.floor(x)}
/* SWAVE: the base saw with the unison pair at ±UNIW (UNIL), the extended pair at twice the width (UNIX) */
ED.uni={geo(W,H){return{cx:W/2,sp:(W/2-12)/26,base:H-14,hh:H-36}},
 draw(g,W,H,c){const G=this.geo(W,H),ink=cssv("--ink");grid(g,W,H);
  /* review 1 (2026-10-12): a fine stem per partial, 2 px as the other screens' lines (they were 6 px bars); dashed
     for the extended pair */
  const bar=(semi,h,dash)=>{const x=Math.round(G.cx+semi*G.sp)+.5;g.strokeStyle=ink;g.lineWidth=dash?1.5:2;g.setLineDash(dash?[3,3]:[]);g.beginPath();g.moveTo(x,G.base);g.lineTo(x,G.base-Math.max(1,h*G.hh));g.stroke();g.setLineDash([])};
  const uw=sv("UNIW")/127*12,ul=sv("UNIL")/127;bar(0,1);if(ul){bar(-uw,ul);bar(uw,ul)}
  if(ck(c).includes("UNIX")){const ux=Math.min(sv("UNIX"),sv("UNIL"))/127;if(ux){bar(-2*uw,ux,1);bar(2*uw,ux,1)}}
  label(g,`unison ±${Math.round(uw*10)/10} st`)},
 handles(W,H){const G=this.geo(W,H);return[{x:G.cx+sv("UNIW")/127*12*G.sp,y:G.base-sv("UNIL")/127*G.hh,k:"UNIW · UNIL",drag:(x,y)=>{sset("UNIW",(x-G.cx)/G.sp/12*127);sset("UNIL",(G.base-y)/G.hh*127)}}]}};
/* the subs: a sine one (SUB1) and two (SUB2) octaves down, a square one octave down (SUBX); the base faint */
/* the base high enough that a sub at 0 keeps its handle (5.5 px, 7 held) clear of the caption under it (0.6 e2e: "SQ" under
   a handle on the firmware's kit, SUBX 0) */
ED.sub={geo(W,H){return{x0:16,sp:(W-28)/27,base:H-21,hh:H-43}},
 bars(c){const k=ck(c);return k.map(n=>({n,semi:n==="SUB2"?-24:-12,dx:n==="SUBX"?-8:n==="SUB1"&&k.includes("SUBX")?8:0}))},
 draw(g,W,H,c){const G=this.geo(W,H),ink=cssv("--ink"),X=s=>G.x0+(s+25)*G.sp;grid(g,W,H);
  /* review 1: fine stems (2 px), the base 1 px and faint */
  const stem=(x,h,w,c)=>{x=Math.round(x)+.5;g.strokeStyle=c;g.lineWidth=w;g.beginPath();g.moveTo(x,G.base);g.lineTo(x,G.base-Math.max(1,h));g.stroke()};stem(X(0),G.hh,1.5,inkA(.35));
  for(const b of this.bars(c)){const v=sv(b.n)/127,x=X(b.semi)+b.dx;stem(x,v*G.hh,2,ink);g.fillStyle=ink;g.font=SFONT;g.fillText(b.n==="SUBX"?"SQ":b.n==="SUB2"?"-24":"-12",x-7,H-4)}
  g.font=SFONT;g.fillStyle=inkA(.6);g.fillText("BASE",X(0)-12,H-4);label(g,"subs below the base")},
 handles(W,H,c){const G=this.geo(W,H),X=s=>G.x0+(s+25)*G.sp;return this.bars(c).map(b=>({x:X(b.semi)+b.dx,y:G.base-sv(b.n)/127*G.hh,k:b.n,drag:(x,y)=>sset(b.n,(G.base-y)/G.hh*127)}))}};
/* a pulse: SID's PW is a square at either end and closes (silent) in the middle, as the engine plays it; SWAVE's PW is signed,
   0 = square, either end a spike. PWAD sweeps it (dashed) */
const sidDuty=p=>clamp(1-Math.abs(p-64)/128,.5,.985);
ED.pulse={duty(){const m=trk(sndT()).m,p=sv("PW");return m==="SID-6581"?sidDuty(p):clamp(.5-Math.abs(p-64)/64*.46,.03,.97)},
 draw(g,W,H){const ink=cssv("--ink"),d=this.duty(),ad=sv("PWAD")/127,T=22,B=H-22,yy=v=>v?T:B;grid(g,W,H);railDraw(g,W,H);
  if(ad)line(g,W,x=>{const p=(x/W*2)%1;return yy(p<clamp(d+ad*.4*(Math.floor(x/W*2)?1:.5),0.03,.97))},inkA(.5),1.5,[4,3]);
  line(g,W,x=>yy((x/W*2)%1<d),ink,2);label(g,`width ${Math.round(d*100)}%${ad?" · sweep "+sv("PWAD"):""}${sv("PWRS")?" · restarts":""}`)},
 handles(W,H){return[railH(W,H,"SYN","PW")]}};
/* SID: the waveform (TRI SAW PULS MIX NOIS) with its modulation in words */
ED.sidwave={draw(g,W,H){const w=sv("WAVE"),pw=sidDuty(sv("PW")),mix=engWaves()?.sid?.[0],top=mix&&dpTop(mix),ink=cssv("--ink");grid(g,W,H);
  line(g,W,x=>{const p=(x/W*3)%1;const v=[1-4*Math.abs(p-.5),2*p-1,p<pw?1:-1,mix?dpAt(mix,p)/top:((p*7)%1<.5?1:-1)*(p<.5?1:.4),RND[Math.floor(x/3)%8]][w]??0;return H/2+4-v*(H/2-22)},ink,2);
  label(g,EN["SID-6581.WAVE"][w]+(sv("MOD")?" · "+EN["SID-6581.MOD"][sv("MOD")]+(sv("MSRC")?" from PRCH":" from MFRQ"):""))}};
/* SWAVE-ENS / DPRO-DENS: the chord from one track, C plus PCH2-4 as the machine reads them (B-151: 40-data.js PCHTAB):
   OFF no note, a semitone on its key, an interval ratio on its nearest key, marked with a ring. Two octaves, C in the middle */
ED.chord={notes(){return["PCH2","PCH3","PCH4"].map(p=>tabAt(PCHTAB,sv(p))).filter(e=>e.r!=null).map(e=>({k:12+Math.round(e.r),ratio:pchRatio(e),t:e.t}))},
 draw(g,W,H){const ink=cssv("--ink"),N=this.notes(),kw=(W-16)/15,y0=24,wh=H-30;let wx=8;grid(g,W,H);
  const mark=(x,y,r,n,on,off)=>{const ring=n.some(o=>o.ratio)&&!n.some(o=>!o.ratio);g.beginPath();g.arc(x,y,r,0,7);if(ring){g.strokeStyle=on;g.lineWidth=1.5;g.stroke()}else{g.fillStyle=on;g.fill()}};
  for(let k=0;k<25;k++){if([1,3,6,8,10].includes(k%12))continue;g.strokeStyle=ink;g.lineWidth=1;g.strokeRect(wx+.5,y0+.5,kw-1,wh-1);const n=N.filter(o=>o.k===k);if(k===12)mark(wx+kw/2,y0+wh-10,4.5,[{}],ink);else if(n.length)mark(wx+kw/2,y0+wh-10,4.5,n,ink);wx+=kw}
  wx=8;for(let k=0;k<25;k++){if(![1,3,6,8,10].includes(k%12)){wx+=kw;continue}g.fillStyle=ink;g.fillRect(wx-kw*.3,y0,kw*.6,wh*.58);const n=N.filter(o=>o.k===k);if(n.length)mark(wx,y0+wh*.45,3.5,n,cssv("--scr"))}
  label(g,"C + "+(N.length?N.map(o=>o.t).join(" "):"no other notes"))}};
/* the ensemble's wave: saw through square to spikes (WAVE), PW mutates it; DPRO-DENS: one of the 64 waves, D01-D64 */
/* a DigiPRO wave knob as the machine names it (B-150: 40-data.js WAVD, WAVS): {i: its index, t: D01 / S01} */
const dpWave=n=>{const tab=TAB[trk(sndT()).m+"."+n];if(tab){const e=tabAt(tab,sv(n));return{i:e.r,t:e.n?e.t+" "+e.n:e.t}}const i=clamp(sv(n),0,31);return{i,t:WAVS[i]}};
/* The DigiPRO waves as the engine plays them (HOST.waves): one cycle of 128 points, [0] DPRO-WAVE's S01 to S32 and the one
   behind them, [1] D01 to D64, a user waveform (118-digipro.js) in its place once it is read. null: not known (no host, or
   an emulated machine in a build without its recordings), and the screens draw a made-up curve */
function engWaves(){const W=HOST.waves?HOST.waves():null;return W&&(W.original||S.engine==="own")?W:null}
function dpCycle(digi,i){const W=engWaves();if(!W)return null;
 const u=digi?dgWave(i):null;if(u&&u.user&&u.points.length){const top=Math.max(1,...u.points.map(Math.abs));return u.points.map(v=>v*3110/top)}/* the engine's own scaling (Monomachine::onWave) */
 return(digi?W.digipro:W.single)[i]||null}
/* between the points, round the cycle */
function dpAt(c,p){const x=(p-Math.floor(p))*c.length,i=Math.floor(x),a=c[i%c.length];return a+(c[(i+1)%c.length]-a)*(x-i)}
const dpTop=(...cs)=>Math.max(1,...cs.flatMap(c=>c.map(Math.abs)));
/* BR1, BR2: the steps a wave is left with (measured on the engine: 16-bit units) */
const dpBits=(v,br)=>{const s=Math.pow(2,br*3/32);return br?(Math.floor(v/s)+.5)*s:v};
/* a drag up or down on a DigiPRO picture steps through the waves, 7 pixels a wave (ED.x.area, 130-main.js) */
const WAVE_PX=7;
function waveDrag(n){const i0=dpWave(n).i,tab=TAB[trk(sndT()).m+"."+n],top=(tab?64:32)-1;return{k:n,drag:d=>{const i=clamp(i0+Math.round(d/WAVE_PX),0,top);if(i!==dpWave(n).i)sset(n,tab?i*2:i)}}}
/* at the foot: what a drag up or down changes, each with its two arrows; the one being dragged on a shaded half */
function waveHint(g,W,H,names,c){const on=typeof active!=="undefined"&&active&&active.c===c?active.k:null,w=W/names.length;g.font=SFONT;names.forEach((n,i)=>{const r=i>0,x=r?W-8-g.measureText(n).width-9:8;
  if(n===on){g.fillStyle=inkA(.1);g.fillRect(i*w,0,w,H)}g.fillStyle=inkA(n===on?1:.55);g.beginPath();g.moveTo(x,H-9);g.lineTo(x+5,H-9);g.lineTo(x+2.5,H-13);g.moveTo(x,H-7);g.lineTo(x+5,H-7);g.lineTo(x+2.5,H-3);g.fill();g.fillText(n,x+9,H-5)})}
ED.enswave={draw(g,W,H){const ink=cssv("--ink"),m=trk(sndT()).m;grid(g,W,H);
  if(m==="DPRO-DENS"){waveHint(g,W,H,["WAVE"]);const a=dpWave("WAVE"),c=dpCycle(true,a.i),top=c&&dpTop(c);line(g,W,x=>H/2+4-(c?dpAt(c,x/W*2)/top:wfDP(a.i,(x/W*2)%1))*(H/2-24),ink,2);label(g,"wave "+a.t);return}
  /* SWAVE-ENS as the engine makes it (fnaMmSwaveEns.h, checked against its sound): a cycle has two steps, one at its start and one at PW,
     and falls evenly between them. WAVE turns the steps from equal (a saw) to opposite (a pulse) */
  const w=sv("WAVE")/256,pw=(.01+sv("PW")*1.96/128)%1,up=.045-.154*w,dn=.045-.027*w,mean=dn*(1-pw)+up-(up+dn)/2,at=p=>up+(p>=pw?dn:0)-(up+dn)*p-mean;railDraw(g,W,H);
  let top=.001;for(let k=0;k<128;k++)top=Math.max(top,Math.abs(at(k/128)));
  const pc=Math.round(pw*100);line(g,W,x=>H/2+4-at((x/W*2)%1)/top*(H/2-24),ink,2);label(g,sv("WAVE")<16?"saw":sv("WAVE")>111?`pulse ${pc}%`:`saw + pulse ${pc}%`)},
 handles(W,H){return trk(sndT()).m==="DPRO-DENS"?[]:[railH(W,H,"SYN","WAVE")]},
 area(W){return trk(sndT()).m==="DPRO-DENS"?{y:waveDrag("WAVE")}:null}};
/* DPRO-WAVE: two cycles of WAVE (S01-S32); from the start of each cycle to WP plays the next wave instead (shaded), so that
   WP slides from one into the other. DPRO-DDRW: two waves (D01-D64) mixed (MIX), each in BR1's and BR2's steps */
ED.morph={dd:()=>trk(sndT()).m==="DPRO-DDRW",
 draw(g,W,H,c){const dd=this.dd(),a=dpWave(dd?"WAV1":"WAVE"),b=dd?dpWave("WAV2"):{i:a.i+1,t:WAVS[a.i+1]||"a 33rd"},ca=dpCycle(dd,a.i),cb=dpCycle(dd,b.i),
   wp=dd?0:sv("WP")/128,mix=sv("MIX")/127,ink=cssv("--ink"),top=ca&&cb?dpTop(ca,cb):0,A=p=>top?dpAt(ca,p)/top:wfDP(a.i,p),B=p=>top?dpAt(cb,p)/top:wfDP(b.i,p),
   bits=(v,n)=>top?dpBits(v*top,sv(n))/top:v;grid(g,W,H);
  waveHint(g,W,H,dd?["WAV1","WAV2"]:["WAVE"],c);
  if(wp){g.fillStyle=inkA(.14);for(const x of[0,W/2])g.fillRect(x,22,wp*W/2,H-22)}
  line(g,W,x=>{const p=(x/W*2)%1;return H/2+6-clamp(dd?(1-mix)*bits(A(p),"BR1")+mix*bits(B(p),"BR2"):p<wp?B(p):A(p),-1,1)*(H/2-22)},ink,2);label(g,dd?`${a.t} ↔ ${b.t} · mix ${sv("MIX")}`:`${a.t} → ${b.t}${sv("WPM")?" · sweeps":""}`)},
 handles(W,H){return this.dd()?[{x:u7(sv("MIX"))*W,y:38,k:"MIX",drag:x=>sset("MIX",x/W*127)}]:[{x:sv("WP")/128*W/2,y:38,k:"WP",drag:x=>sset("WP",x/(W/2)*128)}]},
 /* the whole picture is one handle: up or down the wave (DPRO-DDRW: of the half it starts in), sideways MIX or WP */
 whole:true,area(W,H,x){const s=(n,px)=>{const v=sv(n);return{k:n,drag:d=>sset(n,v+d/px*128)}};return this.dd()?{x:s("MIX",W),y:waveDrag(x<W/2?"WAV1":"WAV2")}:{x:s("WP",W/2),y:waveDrag("WAVE")}}};
/* DPRO-BBOX: the drum that plays, or the one picked (Drums, 94-drums.js), from STRT on, as long as PTCH makes it (an octave every 32; the
   whole width is the drum from its start at PTCH 64). Without the engine's drums (engWaves) a made-up hit */
ED.drum={note:()=>Drums.note(),
 draw(g,W,H){const ink=cssv("--ink"),n=this.note(),k=((n%24)+24)%24,d=engWaves()?.drums?.[k],s0=sv("STRT")/256,f=Math.pow(2,(sv("PTCH")-64)/32+(Math.floor(n/24)-2)/2);grid(g,W,H);railDraw(g,W,H);g.fillStyle=ink;
  if(d){const top=dpTop(d),N=d.length/2,mid=H/2+4,h=H/2-26;for(let x=0;x<W;x++){const a=Math.floor((s0+x/W*f)*N),b=Math.max(a+1,Math.floor((s0+(x+1)/W*f)*N));if(a>=N)break;let hi=-top,lo=top;for(let i=a;i<b&&i<N;i++){hi=Math.max(hi,d[i*2]);lo=Math.min(lo,d[i*2+1])}
    g.fillRect(x,mid-hi/top*h,1,Math.max(1.5,(hi-lo)/top*h))}}
  else for(let x=0;x<W;x++){const p=x/W+s0,v=Math.exp(-p*6)*Math.sin(p*90*f+Math.sin(p*400)*2);g.fillRect(x,H/2-v*(H/2-24),1,1+Math.abs(v)*2)}
  label(g,BBOX[48+k]+" · "+noteName(n))},
 handles(W,H){return[railH(W,H,"SYN","STRT")]},
 area(W){const s=sv("STRT"),k=(Drums.note()%24+24)%24;let at=k;return{x:{k:"STRT",drag:d=>sset("STRT",s+d/(W-12)*127)},
  y:{k:"DRUM",quiet:true,drag:d=>{const n=clamp(k+Math.round(d/WAVE_PX),0,23);if(n!==at){at=n;Drums.pick(48+n)}}}}}};
/* retrigs: how many (RTRG, 127 = on and on), how far apart (RTIM) */
ED.rtrg={geo(W){const n=sv("RTRG"),dt=(6+u7(sv("RTIM"))*(W*.3));return{n:n>=127?99:n,dt}},
 draw(g,W,H){const G=this.geo(W),ink=cssv("--ink");grid(g,W,H);railDraw(g,W,H);for(let k=0;k<=G.n;k++){const x=10+k*G.dt;if(x>W-4)break;const h=(H-38)*Math.pow(.86,k);g.fillStyle=ink;g.fillRect(x,H-14-h,3,h)}
  label(g,G.n?(sv("RTRG")>=127?"retrigs on and on":G.n+" retrig"+(G.n>1?"s":"")):"one hit")},
 handles(W,H){const G=this.geo(W);return[{x:10+G.dt,y:H-14-(H-38)*.86,k:"RTIM",drag:x=>sset("RTIM",(x-16)/(W*.3)*127)},railH(W,H,"SYN","RTRG")]}};
/* FM+: one block: the carrier moved by its modulator; dot = the modulator's frequency (sideways) and level (up). The
   frequency is the machine's (B-149: 40-data.js FMFRQ, FMDYN1, FMDYN2): the label writes it as the LCD does, the
   modulator turns at that ratio to the carrier */
ED.fm={ks(c){const k=ck(c);return{f:k.find(n=>/FRQ$/.test(n)),a:k.find(n=>/(ENV|VOL)$/.test(n)&&!/VEN$/.test(n)),fb:k.find(n=>/FB$/.test(n))}},
 frq(n){const tab=TAB[trk(sndT()).m+"."+n],e=tab?tabAt(tab,sv(n)):null;return e?{r:e.r,t:e.t}:{r:1,t:"1"}},
 draw(g,W,H,c){const K=this.ks(c),ink=cssv("--ink"),F=this.frq(K.f),r=F.r,I=(K.a?u7(sv(K.a)):.5)*4,fb=K.fb?u7(sv(K.fb)):0;grid(g,W,H);
  line(g,W,x=>{const p=x/W*2;return H/2+4-Math.sin(p*6.283*r)*(K.a?u7(sv(K.a)):.5)*(H/2-26)*.5},inkA(.4),1.2,[2,3]);
  line(g,W,x=>{const p=x/W*2,mod=Math.sin(p*6.283*r+fb*Math.sin(p*6.283*r));return H/2+4-Math.sin(p*6.283+I*mod)*(H/2-24)},ink,2);label(g,`${K.f} ${F.t}${fb?" · feedback":""}`)},
 handles(W,H,c){const K=this.ks(c);return K.f?[{x:u7(sv(K.f))*W,y:K.a?H-8-u7(sv(K.a))*(H-28):H/2,k:K.a?K.f+" · "+K.a:K.f,drag:(x,y)=>{sset(K.f,x/W*127);if(K.a)sset(K.a,(H-8-y)/(H-28)*127)}}]:[]}};
/* VO-6: the vowel map (VOC1 across, VOC2 up) with the tutorial's points */
ED.vowel={draw(g,W,H){const P=[["O",35,5],["A",127,60],["I",40,110],["E",80,100],["U",10,30]];grid(g,W,H);g.font="10px Silkscreen, monospace";
  P.forEach(([l,a,b])=>{g.fillStyle=inkA(.5);g.fillText(l,10+a/127*(W-20)-3,H-10-b/127*(H-34)+4)});label(g,(sv("V-SW")?"":"no vowel · ")+CONS[sv("CONS")]+" + vowel")},
 handles(W,H){return[{x:10+sv("VOC1")/127*(W-20),y:H-10-sv("VOC2")/127*(H-34),k:"VOC1 · VOC2",drag:(x,y)=>{sset("VOC1",(x-10)/(W-20)*127);sset("VOC2",(H-10-y)/(H-34)*127)}}]}};
/* GND-NOIS: white (RED 0) through pink to red */
ED.noise={draw(g,W,H){const ink=cssv("--ink"),red=u7(sv("RED"));grid(g,W,H);let y=0;for(let x=0;x<W;x+=2){const n=hashN(x)*2-1;y=y*red*.95+n*(1-red*.8);g.fillStyle=ink;g.fillRect(x,H/2,2,-clamp(y,-1,1)*(H/2-22))}
  label(g,red<.25?"white":red<.7?"pink":"red")}};
/* REC-PLAY: where a note starts (the line; RAND: anywhere in the grey behind it), what LOOP repeats (the bar below; fnaMmRec.h) */
ED.rec={draw(g,W,H){const ink=cssv("--ink"),n=sv("REC"),s=u7(sv("STRT"))*.9,far=Math.min(.9,s+u7(sv("RAND"))*.8),l=u7(sv("LOOP")),X=p=>6+p*(W-12);grid(g,W,H);railDraw(g,W,H);
  g.fillStyle=inkA(.14);g.fillRect(X(s),18,X(far)-X(s),H-34);
  const sh=HOST.waves?.()?.rec?.[n];if(sh)for(let x=0;x<W-12;x+=2){const p=x/(W-12),h=parseInt(sh.substr(Math.floor(p*64)*2,2),16)/255*(H-44)+1;g.fillStyle=p<s?inkA(.3):ink;g.fillRect(6+x,H/2+2-h/2,1.4,h)}
  g.fillStyle=ink;g.fillRect(X(s)-1,18,2,H-34);if(l){const r=1-s;g.fillRect(X(s+r*.3),H-14,(W-12)*r*(.05+.45*l),3)}
  label(g,EN["REC-PLAY.REC"][n]+(l?" · loops":" · once"))},
 handles(W,H){return[railH(W,H,"SYN","STRT")]}};
/* FX-THRU: the input through the machine into the track's effects */
ED.fxin={draw(g,W,H){const ink=cssv("--ink"),m=trk(sndT()).m,bw=Math.min(90,W*.4);grid(g,W,H);g.strokeStyle=ink;g.lineWidth=2;g.strokeRect(W/2-bw/2,H/2-14,bw,28);g.font=SFONT;g.fillStyle=ink;g.fillText(m.slice(3),W/2-bw/2+6,H/2+3);
  g.beginPath();g.moveTo(6,H/2);g.lineTo(W/2-bw/2-2,H/2);g.moveTo(W/2+bw/2,H/2);g.lineTo(W-6,H/2);g.stroke();g.fillText(inputLabel(sndT()),6,H/2-8);label(g,"needs a trig to open")}};
/* FX-REVERB: the tail (DEC long, DAMP darker), cut at GATE (127: no gate) */
ED.verb={draw(g,W,H){const ink=cssv("--ink"),dec=.08+u7(sv("DEC"))*.9,damp=u7(sv("DAMP")),gate=sv("GATE"),gx=gate>=127?W:12+u7(gate)*(W-24);grid(g,W,H);railDraw(g,W,H);
  g.fillStyle=ink;g.fillRect(8,20,3,H-40);for(let x=14;x<gx;x+=2){const p=(x-14)/W,a=Math.exp(-p/dec*(1+damp));const h=(H-40)*a*(.5+.5*hashN(x)*(1-damp*.6));g.fillRect(x,H/2-h/2,1.5,h)}
  if(gate<127){g.fillStyle=inkA(.5);g.fillRect(gx,16,1,H-30)}label(g,gate>=127?"no gate":"gated")},
 handles(W,H){return[{x:14+Math.min(W-20,(.08+u7(sv("DEC"))*.9)*W*.7),y:H/2,k:"DEC",drag:x=>sset("DEC",((x-14)/W/.7-.08)/.9*127)},railH(W,H,"SYN","GATE")]}};
/* a band: everything below HP and above LP is cut (FX-REVERB's filter, the delay's DBAS + DWID) */
function bandDraw(g,W,H,lo,hi,txt){const ink=cssv("--ink"),T=22,B=H-12;grid(g,W,H);line(g,W,x=>{const u=x/W;let d=0;if(u<lo)d=Math.pow((lo-u)*6,2);if(u>hi)d=Math.pow((u-hi)*6,2);return clamp(T+d*(B-T),T,B)},ink,2.2);label(g,txt)}
ED.hplp={draw(g,W,H){bandDraw(g,W,H,u7(sv("HP")),u7(sv("LP")),"the reverb's band")},
 handles(W,H){return[{x:u7(sv("HP"))*W,y:24,k:"HP",drag:x=>sset("HP",x/W*127)},{x:u7(sv("LP"))*W,y:24,k:"LP",drag:x=>sset("LP",x/W*127)}]}};
/* FX-DYNAMIX: in to out (dashed = unchanged): THRS where it starts, RAT how much (127 a limiter), GAIN after */
ED.comp={pt(W,H){const t=u7(sv("THRS")),r=1/(1+u7(sv("RAT"))*12),gn=u7(sv("GAIN"))*.4;return{t,r,gn,X:u=>8+u*(W-16),Y:v=>H-10-clamp(v,0,1)*(H-34)}},
 draw(g,W,H){const P=this.pt(W,H),ink=cssv("--ink");grid(g,W,H);g.setLineDash([4,3]);g.strokeStyle=inkA(.5);g.beginPath();g.moveTo(P.X(0),P.Y(0));g.lineTo(P.X(1),P.Y(1));g.stroke();g.setLineDash([]);
  g.strokeStyle=ink;g.lineWidth=2;g.beginPath();for(let k=0;k<=40;k++){const u=k/40,o=(u<P.t?u:P.t+(u-P.t)*P.r)+P.gn;k?g.lineTo(P.X(u),P.Y(o)):g.moveTo(P.X(u),P.Y(o))}g.stroke();label(g,sv("RAT")>=127?"limiter":"1 : "+(1+Math.round(u7(sv("RAT"))*254)))},
 handles(W,H){const P=this.pt(W,H);return[{x:P.X(P.t),y:P.Y(P.t+P.gn),k:"THRS · GAIN",drag:(x,y)=>{sset("THRS",(x-8)/(W-16)*127);sset("GAIN",((H-10-y)/(H-34)-P.t)/.4*127)}}]}};
/* chorus, phaser, flanger: the sweep over time, around DEL / CNTR by DEP at SPD; FB in words */
ED.sweep={ks(){return trk(sndT()).m==="FX-PHASER"?"CNTR":"DEL"},
 geo(W,H){const c=u7(sv(this.ks())),d=u7(sv("DEP"))*.5,s=.5+u7(sv("SPD"))*6,Y=v=>H-10-clamp(v,0,1)*(H-34);return{c,d,s,Y}},
 draw(g,W,H){const G=this.geo(W,H),ink=cssv("--ink");grid(g,W,H);railDraw(g,W,H);line(g,W,x=>G.Y(G.c+G.d*Math.sin(x/W*6.283*G.s)),ink,2);label(g,(sv("FB")?"feedback "+sv("FB"):"no feedback"))},
 handles(W,H){const G=this.geo(W,H),k=this.ks(),xp=W/(4*G.s);return[{x:4,y:G.Y(G.c),k,drag:(x,y)=>sset(k,(H-10-y)/(H-34)*127)},{x:xp,y:G.Y(G.c+G.d),k:"DEP",drag:(x,y)=>sset("DEP",((H-10-y)/(H-34)-G.c)/.5*127)},railH(W,H,"SYN","SPD")]}};
/* FX-RINGMOD: the carrier, sine to triangle (WAVE); EXT in words */
ED.carrier={draw(g,W,H){const ink=cssv("--ink"),w=u7(sv("WAVE"));grid(g,W,H);railDraw(g,W,H);line(g,W,x=>{const p=(x/W*3)%1,s=Math.sin(p*6.283),t=1-4*Math.abs(((p+.25)%1)-.5);return H/2-((1-w)*s+w*t)*(H/2-24)},ink,2);label(g,w<.5?"sine":"triangle")},
 handles(W,H){return[railH(W,H,"SYN","WAVE")]}};
/* AMP DIST: in to out (dashed = clean), as the engine's chain has it (fnaMmChainFloat.h): below 64 only quieter, above it a hard
   clip, harder and harder. The input is a sine as loud as GND-SIN */
ED.dist={k(){return(kget("AMP","DIST")-64)/63},
 curve(v){if(v<64){const q=Math.exp(.0388485*(4*v-256));return u=>u*q}const d=v/64-1,j=Math.floor(d*256),x2=j*j/1079.9,s=j<33?1/(1+x2):Math.max(1/Math.sqrt(2+2*x2),.35355),G=(.016211+.98378*d*d)/.016211;return u=>clamp(.28*G*u,-1,1)*s/.28},
 draw(g,W,H){const v=kget("AMP","DIST"),f=this.curve(v),ink=cssv("--ink"),X=u=>8+(u+1)/2*(W-16),Y=y=>H/2+6-y/1.3*(H/2-22);grid(g,W,H);
  g.setLineDash([4,3]);g.strokeStyle=inkA(.5);g.beginPath();g.moveTo(X(-1),Y(-1));g.lineTo(X(1),Y(1));g.stroke();g.setLineDash([]);
  g.strokeStyle=ink;g.lineWidth=2;g.beginPath();for(let i=0;i<=80;i++){const u=i/40-1;i?g.lineTo(X(u),Y(f(u))):g.moveTo(X(u),Y(f(u)))}g.stroke();label(g,v===64?"clean":v>64?"clips":"quieter")},
 handles(W,H){return[{x:8+.8*(W-16),y:H/2+6-.46*(H/2-22)-this.k()*(H/2-22)*.35,k:"DIST",drag:(x,y)=>kset("AMP","DIST",64+((H/2+6-.46*(H/2-22))-y)/((H/2-22)*.35)*63)}]}};
/* AMP VOL PAN: the track in the stereo field */
ED.pan={draw(g,W,H){const ink=cssv("--ink");grid(g,W,H);g.font=SFONT;g.fillStyle=ink;g.fillText("L",6,H-6);g.fillText("R",W-12,H-6);g.fillStyle=inkA(.5);g.fillRect(W/2,20,1,H-30);
  const p=kget("AMP","PAN")-64;label(g,p?(p<0?"left "+(-p):"right "+p):"centre")},
 handles(W,H){return[{x:10+u7(kget("AMP","PAN"))*(W-20),y:H-10-u7(kget("AMP","VOL"))*(H-34),k:"PAN · VOL",drag:(x,y)=>{kset("AMP","PAN",(x-10)/(W-20)*127);kset("AMP","VOL",(H-10-y)/(H-34)*127)}}]}};
/* FILTER ATK DEC BOFS WOFS: the filter's own envelope is the screen, as the amp's: ATK its peak, DEC its fall. How far it
   moves the filter is beside it: BOFS (the base) and WOFS (the width), each a slider of its own, +63 at the top, 0 on the
   middle line (64 = no sweep, B-148), -64 at the foot, so a drag up or down covers the full range (I-043). */
ED.fenv={geo(W,H){const rw=clamp(Math.round(W*.32),72,92),sx=W-rw,P=8;
  return{rw,sx,x0:P,iw:Math.max(20,sx-2*P),y0:H-10,ih:Math.max(10,H-36),yt:24,yb:H-20,xb:sx+Math.round(rw*.28),xw:sx+Math.round(rw*.74)}},
 Y(G,v){return G.yb-v/127*(G.yb-G.yt)},
 V(G,y){return clamp(Math.round((G.yb-y)/(G.yb-G.yt)*127),0,127)},
 shape(G,f){const a=f[4]/127*G.iw*.4,d=Math.max(4,f[5]/127*G.iw*.6);return{a,d,at:x=>x<a?x/Math.max(1,a):Math.exp(-3*(x-a)/d)}},
 draw(g,W,H){const f=V("FLT"),G=this.geo(W,H),ink=cssv("--ink"),S0=this.shape(G,f),still=f[6]===64&&f[7]===64;
  grid(g,G.sx,H);g.fillStyle=inkA(.35);g.fillRect(G.sx,0,1,H);
  g.save();g.translate(G.x0,G.y0);line(g,G.iw,x=>-S0.at(x)*G.ih,still?inkA(.45):ink,2);g.restore();
  [["BOFS",f[6],G.xb],["WOFS",f[7],G.xw]].forEach(([n,v,x])=>{const z=this.Y(G,64),y=this.Y(G,v);
   g.fillStyle=inkA(.3);g.fillRect(x-1,G.yt,2,G.yb-G.yt);g.fillRect(x-7,Math.round(z),14,1);
   g.fillStyle=ink;g.fillRect(x-1.5,Math.min(y,z),3,Math.abs(y-z));g.font=SFONT;g.fillText(n,x-11,H-5)});
  label(g,still?"depth 0":"attack · decay",8,15)},
 handles(W,H){const f=V("FLT"),G=this.geo(W,H),S0=this.shape(G,f);
  return[{x:G.xb,y:this.Y(G,f[6]),k:"BOFS",drag:(x,y)=>kset("FLT","BOFS",this.V(G,y))},{x:G.xw,y:this.Y(G,f[7]),k:"WOFS",drag:(x,y)=>kset("FLT","WOFS",this.V(G,y))},
   {x:G.x0+S0.a,y:G.y0-G.ih,k:"ATK",drag:x=>kset("FLT","ATK",(x-G.x0)/(G.iw*.4)*127)},
   {x:G.x0+S0.a+S0.d*.35,y:G.y0-Math.exp(-1.05)*G.ih,k:"DEC",drag:x=>kset("FLT","DEC",(x-G.x0-S0.a)/.35/(G.iw*.6)*127)}]}};
/* EFFECTS EQF EQG: one band, boosted (up) or cut (down) */
ED.eq={draw(g,W,H){const e=V("EFX"),mid=H/2+4;grid(g,W,H);line(g,W,x=>mid-(e[1]-64)/64*(mid-22)*Math.exp(-Math.pow((x/W-e[0]/127)*8,2)),cssv("--ink"),2);label(g,e[1]===64?"flat":e[1]>64?"boost":"cut")},
 handles(W,H){const e=V("EFX"),mid=H/2+4;return[{x:e[0]/127*W,y:mid-(e[1]-64)/64*(mid-22),k:"EQF · EQG",drag:(x,y)=>{e[0]=clamp(Math.round(x/W*127));e[1]=clamp(Math.round(64+(mid-y)/(mid-22)*64))}}]}};
/* EFFECTS SRR: the held steps of a lower sample rate */
ED.srr={draw(g,W,H){const r=V("EFX")[2],st=1+r/6,ink=cssv("--ink");grid(g,W,H);railDraw(g,W,H);line(g,W,x=>H/2+2-Math.sin(x/W*6.283*1.5)*(H/2-24),inkA(.35),1,[3,3]);line(g,W,x=>H/2+2-Math.sin(Math.floor(x/st)*st/W*6.283*1.5)*(H/2-24),ink,2);label(g,r?"held "+Math.round(st)+" px":"full rate")},
 handles(W,H){return[railH(W,H,"EFX","SRR")]}};
/* EFFECTS DTIM DSND DFB: the repeats over one bar (DTIM in 256ths), DSND below 0 keeps stereo, above ping-pongs */
ED.delay={draw(g,W,H){const e=V("EFX"),ink=cssv("--ink"),dt=Math.max(1,e[3])/256,fb=e[5]/64,snd=(e[4]-64)/64,base=H-10,hh=H-36;grid(g,W,H);let a=Math.abs(snd),x=dt,k=0;g.fillStyle=ink;
  while(x<=1&&k<40&&a>.02){const h=Math.min(1.2,a)*hh;g.fillStyle=snd>0&&k%2?inkA(.55):ink;g.fillRect(Math.round(x*W),base-h,4,h);a*=fb;x+=dt;k++}
  label(g,(snd>0?"ping-pong":snd<0?"stereo kept":"no send")+(fb>1?" · grows!":""))},
 handles(W,H){const e=V("EFX");return[{x:Math.max(1,e[3])/256*W+2,y:H-10-Math.min(1.2,Math.abs((e[4]-64)/64))*(H-36),k:"DTIM · DSND",drag:(x,y)=>{e[3]=clamp(Math.round(x/W*256));const m=clamp((H-10-y)/(H-36),0,1);e[4]=clamp(Math.round(64+Math.sign(e[4]-64||-1)*m*63))}}]}};
/* EFFECTS DBAS DWID: the delay's own band */
ED.dflt={draw(g,W,H){const e=V("EFX");bandDraw(g,W,H,e[6]/127,Math.min(1,(e[6]+e[7])/127),"repeats")},
 handles(W,H){const e=V("EFX");return[{x:e[6]/127*W,y:24,k:"DBAS",drag:x=>e[6]=clamp(Math.round(x/W*127))},{x:Math.min(1,(e[6]+e[7])/127)*W,y:24,k:"DWID",drag:x=>e[7]=clamp(Math.round(x/W*127-e[6]))}]}};
/* AMPLIFICATION ATK HOLD DEC REL (B-049): one note against steps after the trig at this tempo, as the firmware plays
   it (ampTimes, the catalogue's measured times): ATK up, HOLD flat, DEC's exponential fall (DEC 127 holds), and from
   a NOTE OFF REL's fall, dashed (REL 127 never fades). The NOTE OFF sits where HOLD ends (after a while when DEC is
   127): a NOTE OFF starts REL from where the level is. */
ED.amp={geo(W,H,c){const e=ampTimes(V("AMP"))||{at:0,ho:0,de:Infinity,re:Infinity},inf=e.de===Infinity,rinf=e.re===Infinity;
  const off=e.at+e.ho+(inf?Math.max(2,(e.at+e.ho)*.4):0),gate=inf?off:e.at+e.ho+2*e.de,rel=off+(rinf?3:2*e.re);
  const need=clamp(Math.ceil(Math.max(gate,rel)*1.08/4)*4,4,64),span=active&&active.c===c&&c&&c._span?Math.max(c._span,need):need;if(c)c._span=span;
  const T=28,B=H-10;return{e,inf,rinf,off,span,T,B,X:s=>Math.min(W,s/span*W),S:x=>x/W*span,Y:v=>B-v*(B-T)}},
 draw(g,W,H,c){const G=this.geo(W,H,c),e=G.e,ink=cssv("--ink");grid(g,W,H);
  g.strokeStyle=ink;g.lineWidth=2.2;g.beginPath();g.moveTo(0,G.Y(0));g.lineTo(G.X(e.at),G.Y(1));g.lineTo(G.X(e.at+e.ho),G.Y(1));
  if(G.inf)g.lineTo(G.X(G.off),G.Y(1));else{const d0=e.at+e.ho;for(let k=1;k<=32;k++){const u=k/32*2*e.de;g.lineTo(G.X(d0+u),G.Y(ampFall(u,e.de)))}g.lineTo(W,G.Y(0))}g.stroke();
  g.setLineDash([4,3]);g.lineWidth=1.5;g.beginPath();g.moveTo(G.X(G.off),G.Y(1));const rs=G.rinf?G.span-G.off:2*e.re;for(let k=1;k<=32;k++){const u=k/32*rs;g.lineTo(G.X(G.off+u),G.Y(ampFall(u,e.re)))}g.stroke();g.setLineDash([]);
  const xo=G.X(G.off);g.fillStyle=inkA(.5);g.fillRect(xo,G.T,1,G.B-G.T);g.font="10px Silkscreen, monospace";g.fillStyle=ink;g.fillText("NOTE OFF",Math.min(xo+3,W-44),H-2);
  label(g,!AENV()?"AHDR":(G.inf?"DEC 127 holds to the note off":"AHDR")+(G.rinf?" · REL 127 never fades":" · dashed = release")+" · "+G.span+" steps")},
 handles(W,H,c){const G=this.geo(W,H,c),e=G.e,a=V("AMP");if(!AENV())return[];const set=(i,v)=>{if(v!=null)a[i]=v};
  return[{x:Math.max(5,G.X(e.at)),y:G.Y(1),k:"ATK",drag:x=>set(0,ampValue("attack",G.S(x)))},{x:G.X(e.at+e.ho),y:G.Y(1)+8,k:"HOLD",drag:x=>set(1,ampValue("hold",G.S(x)-e.at))},
   {x:G.inf?Math.min(W-5,G.X(G.off)):G.X(e.at+e.ho+e.de),y:G.Y(G.inf?1:.1),k:"DEC",drag:x=>set(2,x>=W-3?127:Math.min(126,ampValue("fall",G.S(x)-e.at-e.ho)))},
   {x:G.rinf?W-5:G.X(G.off+e.re),y:G.Y(G.rinf?1:.1),k:"REL",drag:x=>set(3,x>=W-3?127:Math.min(126,ampValue("fall",G.S(x)-G.off)))}]}};
/* the dashed curve: the envelope at its peak, BASE and WDTH moved by the signed BOFS and WOFS (B-148: 64 = no sweep) */
ED.flt={resp(u,env){const f=V("FLT"),b=clamp((f[0]+(env?f[6]-64:0))/127,0,1),w=Math.max(0,(f[1]+(env?f[7]-64:0))/127),lp=Math.min(1,b+w);let d=0;if(u<b)d-=Math.pow((b-u)*7,2);if(u>lp)d-=Math.pow((u-lp)*7,2);d+=f[2]/127*1.6*Math.exp(-Math.pow((u-b)*26,2))+f[3]/127*1.6*Math.exp(-Math.pow((u-lp)*26,2));return d},
 draw(g,W,H){grid(g,W,H);const f=V("FLT"),A=!isMidiT(sndT())?trk(sndT()).assign:null;if(f[6]!==64||f[7]!==64)line(g,W,x=>clamp(H/2+8-this.resp(x/W,1)*(H/4),6,H-6),inkA(.55),1.5,[5,4]);line(g,W,x=>clamp(H/2+8-this.resp(x/W)*(H/4),6,H-6),cssv("--ink"),2.2);
  const fixed=!A||A.hpf&&A.lpf?"":!A.hpf&&!A.lpf?" · fixed: no key tracking":!A.hpf?" · HPF fixed":" · LPF fixed";label(g,"base + width"+(fixed||(f[6]!==64||f[7]!==64?" · dashed = env peak":"")))},
 handles(W,H){const f=V("FLT"),b=f[0]/127,lp=Math.min(1,b+f[1]/127),yy=u=>clamp(H/2+8-this.resp(u)*(H/4),6,H-6);
  return[{x:Math.max(6,b*W),y:yy(b),k:"BASE · HPQ",drag:(x,y)=>{f[0]=clamp(Math.round(x/W*127));f[2]=clamp(Math.round((H/2+8-y)/(H/2)*127))}},{x:Math.min(W-6,lp*W),y:yy(lp),k:"WDTH · LPQ",drag:(x,y)=>{f[1]=clamp(Math.round((x/W-f[0]/127)*127));f[3]=clamp(Math.round((H/2+8-y)/(H/2)*127))}}]}};
function lfoCycle(v){const m=Math.pow(2,v[4]);return v[5]?2048/(v[5]*m):Infinity}
/* I-042: the LFO as the track's locks change it. step(s) says whether pattern step s plays (locks only apply on a step
   that plays), trig(s) whether it trigs the LFO, lock(i,s) the step's lock on the LFO's parameter i (2 TRIG, 3 WAVE, 4 MULT,
   5 SPD, 6 INTL, 7 DPTH) or undefined. A lock holds for its own step: the phase runs on at that step's speed, the shape,
   interval and depth are that step's. M samples across N steps; each is the output times its depth (-1 to 1). */
function lfoTrace(v,N,M,len,step,trig,lock){const at=(i,s)=>{const x=step(s)?lock(i,s):undefined;return x==null?v[i]:x},out=new Array(M);let free=0,since=null,held=0;
 for(let k=0;k<M;k++){const p=k/M*N,s=Math.floor(p),ps=s%len,first=k===0||Math.floor((k-1)/M*N)!==s;
  if(first&&trig(ps)){since=0;held=free}
  const mode=at(2,ps),spd=at(5,ps),cyc=spd?2048/(spd*Math.pow(2,at(4,ps))):Infinity,rate=cyc===Infinity?0:1/cyc,dep=.15+.85*at(7,ps)/127;let ph;
  if(since==null||mode===0)ph=free;else if(mode===1)ph=since;else if(mode===2)ph=held;else ph=Math.min((mode===3?1:.5)-.0001,since);
  let o=lshape(at(3,ps),((ph%1)+1)%1),il=at(6,ps);if(il){il=Math.max(1,(128-il)/8);if(Math.floor(p/il)%2)o=0}
  out[k]=o*dep;const d=rate*N/M;free+=d;if(since!=null)since+=d}
 return out}
/* the locks of this track on LFO l: the parameter indices (2-7) that have any, and the steps (0..len-1) with one */
function lfoLocks(t,l,len){const idx=[],steps=new Set(),tr=trk(t);for(let i=2;i<8;i++){const m=S.locks.get(lkKey(t,l+"."+i));if(!m)continue;let any=false;for(const s of m.keys()){const q=tr.steps[s];if(s<len&&q&&!q.off){any=true;steps.add(s)}}if(any)idx.push(i)}return{idx,steps}}
ED.lfo={draw(g,W,H,c){const l=c.dataset.l,v=V(l),t=sndT(),tr=trk(ownerT(t)),ink=cssv("--ink"),N=Math.max(32,Math.min(64,S.len)),cyc=lfoCycle(v),LK=lfoLocks(t,l,S.len);grid(g,W,H);
  const act=s=>{const q=tr.steps[s];return!!q&&!q.off},tg=s=>act(s)&&!!tr.steps[s].l;
  const o=lfoTrace(v,N,Math.max(2,Math.floor(W)+1),S.len,act,tg,(i,s)=>S.locks.get(lkKey(t,l+"."+i))?.get(s)),sw=W/N;
  g.fillStyle=inkA(.1);LK.steps.forEach(s=>{for(let r=s;r<N;r+=S.len)g.fillRect(Math.round(r*sw),0,Math.max(1,Math.round(sw)),H-2)});
  line(g,W,x=>H/2+4-o[Math.min(o.length-1,Math.round(x))]*(H/2-16),ink,2);
  for(let s=0;s<N;s++)if(tg(s%S.len)){const x=Math.round(s*sw);g.fillStyle=ink;const lk=LK.steps.has(s%S.len);g.fillRect(x,H-(lk?13:7),2,lk?12:6)}
  label(g,`${LTRIG[v[2]]} · ${cyc===Infinity?"stopped":"cycle "+(cyc>=1?Math.round(cyc*10)/10+" steps":Math.round(cyc*16)/16+" step")}${LK.idx.length?" · locks "+LK.idx.map(i=>FIXED[l][i]).join(" "):""}`)}};
function inputLabel(t){const tr=trk(t);if(!isFx(tr.m))return"—";if(tr.inp==null)return"none";if(tr.inp==="NEIBOR")return t===0?"NEIBOR (none)":tLabel(beforeT(t))+" "+S.tracks[beforeT(t)].m;return tr.inp}
/* each screen's help: its tooltip */
const SND_TIP={uni:"The base saw (middle) and the unison pair either side: UNIW how far (sideways), UNIL how loud (up); dashed, the extended pair at twice the width (UNIX, never above UNIL). Drag the dot.",
 sub:"The subs below the base (faint): SUB1 a sine one octave down, SUB2 two, SUBX a square one octave down. Drag a bar's top.",
 pulse:"Two cycles of the pulse: PW its width (SWAVE: 0 = square, either end a spike), dashed the PWAD sweep. The dot on the rail is PW.",
 sidwave:"The SID's waveform at PW; the modulation (RING, SYNC) and where its second frequency comes from in the title.",
 chord:"The notes one trig plays: C, and PCH2-4 up or down from it: OFF, -12 to +12 semitones, or an interval (2/3 to 3/2, a ring on the nearest key). Lock PCH2-4 per step to change chord.",
 enswave:"The ensemble's wave: WAVE from a saw (0) to a pulse (127, the rail), PW how wide the pulse is. DPRO-DENS: two cycles of its DigiPRO wave.",
 morph:"Two cycles of the wave as it sounds: drag up or down to choose it.",
 drum:"The drum: drag up or down to choose one, or click its name above. The dot is STRT, where it starts.",
 rtrg:"The retrigs: RTIM the time between (drag the second hit), RTRG how many (the rail; 127 = on and on).",
 fm:"The carrier after its modulator (dotted): the dot is the modulator's frequency (sideways) and level (up). Feedback roughens it.",
 vowel:"The vowel map: VOC1 across, VOC2 up, with the vowels of the manual's tutorial. Drag the dot.",
 rec:"The recording: a note starts at the line (STRT, the rail), or anywhere in the grey behind it (RAND). The bar is what LOOP repeats; at 0 it plays once.",
 noise:"The noise: RED from white (0) through pink (64) to red (127).",
 fxin:"The input (INP AB, CD, EF or NEIBOR, the track before) through this machine into the track's own effects. An FX machine needs a trig to open.",
 verb:"The gated reverb: DEC how long (the dot), DAMP darker and shorter, GATE cuts the tail (the rail; 127 = no gate).",
 hplp:"The reverb's band: HP cuts the lows, LP the highs. Drag the edges.",
 comp:"The compressor, in to out (dashed = unchanged): THRS where it starts (sideways), GAIN after it (up), RAT how much (127 = a limiter).",
 sweep:"The sweep over time: around DEL (CNTR on the phaser) by DEP, SPD on the rail. Drag the dots.",
 carrier:"The ring modulator's carrier, sine to triangle (WAVE, the rail).",
 amp:"The level after a trig, in steps at this tempo, as the Monomachine plays it: ATK rises (64 ≈ 0.14 s), HOLD keeps it for HOLD/8 steps (no NOTE OFF needed), DEC falls (64 ≈ 0.55 s to -20 dB; 127 holds to the NOTE OFF), REL falls after the NOTE OFF (dashed; 127 never fades). ATK, DEC and REL are times: each 8 more about doubles them. Drag the dots.",
 dist:"Distortion, in to out (dashed = clean). Drag the dot up or down.",
 pan:"The track in the stereo field: PAN sideways, VOL up. Drag the dot.",
 flt:"The 24 dB gap filter: BASE is the high-pass, WDTH the gap to the low-pass, the dots up for HPQ and LPQ. Dashed: where the envelope takes it. Both follow the note unless KEY (Perform › Assign › KEY) switches one off: the label then says which is fixed.",
 fenv:"The filter's own envelope: drag its peak for ATK, its fall for DEC. The sliders are how far it moves the filter: BOFS the base, WOFS the width, from -64 at the foot to +63 at the top, 0 on the middle line.",
 eq:"One EQ band: EQF moves it, EQG boosts (up) or cuts (down). Drag the dot.",
 srr:"Sample-rate reduction: more SRR, longer held steps (the rail).",
 delay:"The repeats over one bar: DTIM apart (in 256ths: 64 = a beat), DSND how loud (below 0 keeps stereo, above ping-pongs), DFB how much each keeps.",
 dflt:"The repeats' band: DBAS the low edge, DWID up to the high edge. Drag the edges.",
 lfo:"The LFO across the pattern (two bars at least), as the trig mode makes it and as this track's locks on TRIG, WAVE, MULT, SPD, INTL and DPTH change it: a lock holds for its own step (shaded; the tick is taller). The ticks are this track's LFO trigs. Drag its name (LFO 1, 2 or 3) onto any value to route it there."};
/* where one kind of picture stands for different knobs, each machine has its own words */
const SND_TIP_OF={"DPRO-WAVE morph":"The wave: drag up or down to choose it, sideways for WP. Up to WP (shaded) each cycle plays the next wave.",
 "DPRO-DDRW morph":"Two waves, mixed: drag up or down on the left half for WAV1, on the right half for WAV2. Sideways: MIX.",
 "DPRO-DENS enswave":"The wave: drag up or down to choose it.",
 "SWAVE-ENS enswave":"The ensemble's wave: WAVE from a saw (0) to a pulse (127, the rail), PW how wide the pulse is.",
 "SID-6581 pulse":"The pulse: PW is its width, a square at 0 and 127, closed at 64. Dashed: how far PWAD sweeps it.",
 "SWAVE-PULS pulse":"The pulse: PW is its width, a square at 0, a spike at either end. Dashed: how far PWAD sweeps it."};
const sndTip=ed=>SND_TIP_OF[trk(sndT()).m+" "+ed]||SND_TIP[ed];
const attrS=s=>String(s).replace(/&/g,"&amp;").replace(/"/g,"&quot;").replace(/</g,"&lt;");
const sndPlot=(ed,pg,knobs,extra="")=>`<div class="plot" data-tips="over" title="${attrS(sndTip(ed)||"Drag the dots.")}"><canvas class="ed" data-ed="${ed}" data-pg="${pg}" data-k="${knobs.join(" ")}" ${extra} aria-label="${attrS(sndTip(ed)||"")}"></canvas></div>`;
/* a group's title: a MUTATE scope chip (its knobs join what R moves), or plain */
function sgTitle(x){if(x.titleHtml)return x.titleHtml;if(x.mut===false)return x.title;const id=x.pg+":"+x.key;
 return`<button class="mutg" data-mutsg="${id}" aria-pressed="${S.mut.scope.has(id)}" title="Add ${attrS(x.title)} to what Mutate moves">${x.title}</button>`}
const MM_PG_TIP={MIX:"the track, for both its sounds",TEX:"the track, for both its sounds",SYN:"the machine's SYNTHESIS page",AMP:"the AMPLIFICATION page",FLT:"the FILTER page",EFX:"the EFFECTS page",LF1:"LFO 1's page",LF2:"LFO 2's page",LF3:"LFO 3's page",MID:"the MIDI track's page"};
/* a group: its title on the rule (the page's word on the first group of that page in its row), its screen
   or what its knobs do, its boxes; each part is a cell of the row's grid */
function sgHtml(x,cols,tag,note){const t=sndT();
 const body=x.body||`<div class="ctl" style="grid-template-columns:repeat(${cols},minmax(0,1fr))">${x.idx.map((i,k)=>pc(x.pg,i,{t,label:x.labels?.[k]||x.knobs[k]})).join("")}</div>`;
 return`<section class="sg" data-sg="${x.pg}:${x.key}"><header title="Its knobs are on ${MM_PG_TIP[x.pg]||x.pg}"><h3>${sgTitle(x)}</h3>${tag==="off"?"<span>off</span>":""}${x.pg==="FLT"&&x.key==="filter"&&!isMidiT(t)?keyTrackKey(t):""}${x.ed==="drum"?Drums.keyHtml():""}</header>${x.plot||(note?`<p class="sgnote" title="${attrS(note)}">${note}</p>`:"")}${body}</section>`}
/* 0.6 wave 9 (B-064): the filter's key tracking, shown where the filter is; the switches stay in Perform › Assign › KEY
   (KIT › ASSIGN › KEY on the machine), where this key leads */
function keyTrackKey(t){const A=trk(t).assign;return`<button class="keytrk" data-keytrk="${t}" title="The filter follows the note unless switched off: HPF ${A.hpf?"on":"off"}, LPF ${A.lpf?"on":"off"}. Click: Perform › Assign › KEY, where they are switched (KIT › ASSIGN › KEY on the machine)" aria-label="Key tracking: HPF ${A.hpf?"on":"off"}, LPF ${A.lpf?"on":"off"}. Opens Perform, Assign, KEY">KEY <i class="led ${A.hpf?"on":""}"></i>HPF <i class="led ${A.lpf?"on":""}"></i>LPF ›</button>`}
function keyTrackGo(t){S.ws="perform";S.sel=ownerT(t);S.asTab="KEY";render();requestAnimationFrame(()=>{const k=$(".keyrow");if(k){k.classList.add("flash");setTimeout(()=>k.classList.remove("flash"),1200)}})}
/* One row (shared/deskSoundLayout.js soundRow, as the Machinedrum Editor's): a group with a screen is a column of its
   own, the ones without pair up; a lone one says what its knobs do. The page's word on the first group of a page in
   the row (a group's own tag wins: an LFO that is off says so). */
const SND_ROW={page:x=>x.pg,count:x=>x.idx.length,narrow:[12,1.8,2.4],min:"0",lone:x=>x.note,
 group:(x,cols,first,note)=>sgHtml(x,cols,first?(x.tag??MM_PG_WORD[x.pg]??""):"",note)};
const sgRow=(list,cls)=>soundRow(list,cls,SND_ROW);
/* an LFO group: its title (drag it to route the LFO), its screen, then PAGE › DEST and TRIG, the eleven shapes, the four boxes */
function lfoGroup(t,k){const l="LF"+k,v=trk(t).v[l],dn=LPAGES[v[0]]?destNames(t,v[0]):["—"];
 return{key:"lfo",title:"LFO "+k,pg:l,idx:[4,5,6,7],knobs:[4,5,6,7].map(i=>FIXED[l][i]),n:4,w:4,tag:v[7]?"":"off",
  titleHtml:`<span class="lfohead"><button class="mutg lfohandle" data-cord="${l}" data-mutsg="${l}:lfo" aria-pressed="${S.mut.scope.has(l+":lfo")}" title="Drag onto any value to route LFO ${k} there. Click: add LFO ${k} to what Mutate moves (its PAGE and DEST stay)">LFO ${k}</button></span>`,
  plot:`<div class="plot" title="${attrS(SND_TIP.lfo)}"><canvas class="ed" data-ed="lfo" data-l="${l}" aria-label="LFO ${k} across the pattern with this track's locks, ticks = LFO trigs"></canvas></div>`,
  body:`<div class="lfobody"><div class="sgline lforoute"><select id="lp${k}" data-lpid="${l}.0" data-t="${t}" aria-label="LFO ${k} page">${LPAGES.map((p,i)=>opt(i,p==="MID"?"MIDI":p,v[0])).join("")}</select><span class="arrow">›</span><select id="ld${k}" data-lpid="${l}.1" data-t="${t}" aria-label="LFO ${k} destination">${dn.map((d,i)=>opt(i,d,v[1])).join("")}</select>
   <span class="seg" data-lpid="${l}.2" data-t="${t}" data-set="ltrig" data-l="${l}" title="TRIG: FREE runs on, TRIG restarts it on a trig, HOLD keeps the value a trig takes, ONE and HALF play one cycle or half of one">${LTRIG.map((n,i)=>`<button data-v="${i}" aria-pressed="${v[2]===i}">${n}</button>`).join("")}</span></div>
   <div class="shapes w11" data-lpid="${l}.3" data-t="${t}">${LWAVE.map((n,i)=>`<button data-lwave="${l}" data-w="${i}" aria-pressed="${v[3]===i}" title="${n}" aria-label="${n}">${shapeIcon(i)}</button>`).join("")}</div>
   <div class="ctl" style="grid-template-columns:repeat(4,minmax(0,1fr))">${[4,5,6,7].map(i=>pc(l,i,{t,label:FIXED[l][i]})).join("")}</div></div>`}}
/* ---- two sounds per track, blended (our own engine) ---- */
/* A | B: which of the track's two sounds the page shows. Opening a sound B that is off switches it on. */
function abSwitch(){const b=trk(secondT(ownerT(sndT()))).v.MIX[0],B=isSecondT(sndT());
 return`<span class="absw" role="group" aria-label="The track's two sounds"><button class="akey" data-absnd="a" aria-pressed="${!B}" title="Sound A: the track's own sound">A</button><button class="akey" data-absnd="b" aria-pressed="${B}" title="${b?"Sound B: plays the same notes, mixed in by BLEND (at the foot of the page)":"Add a second sound: it plays the same notes, mixed in by BLEND (at the foot of the page)"}"><i class="led ${b?"on":""}"></i>B</button></span>${B?`<button class="akey aboff" data-aboff="1" title="Switch sound B off. Its settings stay">B off</button>`:""}`}
/* the strip at the foot, for both sounds (with our engine's presets it stands under the tracks: Presets.railHtml): BLEND and what goes over them, from the engine's own effects */
const TEX_TIP={"MIX.1":"BLEND: how much of A and B you hear. A: only A, B: only B","MIX.2":"MOVE: how far BLEND wanders by itself","MIX.3":"SPD: how long one wander takes",
 "TEX.0":"NOISE: how much of it lies under the sound. It follows the sound's level and stops with it","TEX.1":"KIND: what makes the noise: tape, vinyl, dust, rain, shore, air, fire, digital, cassette, room, radio, cloth, leaves, paper, steam, sparks or hum. #1 to #111: made ones, each its own mix of crackle, hiss and hum","TEX.2":"BREATHE: slow swells of level, tone and pitch, never twice the same","TEX.3":"RATE: how long one breath takes",
 "TEX.4":"VARY: every note starts a little differently: later, softer, darker, with a slower attack","TEX.5":"WEAR: old tape: wow, flutter, dropouts and lost highs","MIX.7":"VOICES: how many notes the track plays at once. They ring into each other and spread to both sides, wider with WIDE. A kit has 16 extra voices for all its tracks, the first tracks get theirs first","MIX.4":"DRIVE: warm distortion","MIX.5":"WIDE: a slow chorus, wide in the sides","MIX.6":"SPACE: how much goes to the plate reverb"};
function textureGroups(b){const G=(title,...ids)=>{const[pg]=ids[0].split(".");
  return{key:sgKey(title),title,pg,idx:ids.map(id=>+id.split(".")[1]),knobs:ids,mut:false,body:`<div class="ctl" style="grid-template-columns:repeat(${ids.length},minmax(0,1fr))${title==="Noise"?" 28px":""}">${ids.map(id=>{const[g,i]=id.split(".");return pc(g,+i,{t:b,label:FIXED[g][i],extra:`title="${attrS(TEX_TIP[id])}"`})}).join("")}${title==="Noise"?`<button class="akey noisedice" data-newnoise title="A new noise: its own mix of crackle, tape hiss and hum, another one each time" aria-label="A new noise">${rowIcon("dice")}</button>`:""}</div>`}};
 return[G("Voices","MIX.7"),G("Blend A · B","MIX.1","MIX.2","MIX.3"),G("Noise","TEX.0","TEX.1"),G("Breathe","TEX.2","TEX.3"),G("Start · tape","TEX.4","TEX.5"),G("Drive · wide · space","MIX.4","MIX.5","MIX.6")]}
function secondOn(b,on){trk(b).v.MIX[0]=on?1:0;edit("param",{t:b,page:SECPG.MIX,i:0,v:on?1:0})}
document.addEventListener("click",e=>{const k=e.target.closest("[data-absnd],[data-aboff]");if(!k||!more()||isMidiT(S.sel))return;const b=secondT(S.sel);
 if("aboff"in k.dataset){const on=!trk(b).v.MIX[0];S.sndB=on;S.sndAB=false;secondOn(b,on);render();$("[data-aboff]")?.focus();return}
 S.sndAB=e.shiftKey&&(S.sndAB||S.sndB!==(k.dataset.absnd==="b"));S.sndB=k.dataset.absnd==="b";if((S.sndB||S.sndAB)&&!trk(b).v.MIX[0]){secondOn(b,true);toast(`${tLabel(S.sel)} has a second sound now: BLEND mixes the two.`)}
 render();$(`[data-absnd="${k.dataset.absnd}"]`)?.focus()});
function machButton(m,word=famKey(m)){return`<button class="machbtn" id="machbtn" aria-haspopup="dialog" aria-expanded="false" aria-label="Change machine"><span class="lcdtxt">${m}</span><span class="mfam">${word}</span><svg viewBox="0 0 10 6" aria-hidden="true"><path d="M1 1l4 4 4-4" fill="none" stroke="currentColor" stroke-width="1.5"/></svg></button>`}
/* the track's pattern settings live in the Sequence dock: one key each to go there */
function sndDockKeys(t){const midi=isMidiT(t);return`<span class="snddock" title="Stored in the pattern (arpeggiator, transpose) or the kit (${midi?"the MIDI page":"trig setup"}): edit them in the Pattern workspace's dock">${[["arp","Arp","arp"],["trn","Trans","trn"],[midi?"midipage":"trig",midi?"MIDI":"Trig",midi?"midi":"trig"]].map(([d,n,k])=>`<button class="akey" data-snddock="${d}" title="${DOCKN[k]}">${rowIcon(DOCK_ICON[k])}${n}</button>`).join("")}</span>`}
/* 0.6: Revert track. The selected track goes back as the kit's slot stores it (the core's revertTrack: a synth track's machine,
   pages, level, routing, assign rows, mask bits and forward; a MIDI track's MIDI page): one undo step. On while the track
   differs from the slot (the page's own units, as the library keeps the slot: S.kits[k].data). The library's Reload does the whole kit. */
function revertFacts(t){const st=S.kits[S.kit]?.data,J=JSON.stringify;
 if(!st)return{can:false,why:`${kitName(S.kit)} is not read from its slot yet.`};
 const a=trk(t),b=isMidiT(t)?st.midi?.[t-6]:isSecondT(t)?st.second?.[t]:st.tracks?.[t],B=!isMidiT(t)&&!isSecondT(t)&&st.second?.[secondT(t)];
 if(!b)return{can:false,why:"This track is not in the stored kit."};
 const keys=!isMidiT(t)?["m","v","lev","out","inp","trigpos","port","leg","assign"]:["v"];
 return keys.some(k=>J(a[k])!==J(b[k]))||B&&["m","v","lev"].some(k=>J(trk(secondT(t))[k])!==J(B[k]))
  ?{can:true,why:`Put ${tLabel(t)} back as ${kitName(S.kit)} stores it: ${!isMidiT(t)?"its machine, pages, level, routing, assign rows and forward":"its MIDI page"}. One undo step. The kit library's Reload does the whole kit.`}
  :{can:false,why:`${tLabel(t)} is as ${kitName(S.kit)} stores it.`}}
function revertTip(f,t){return"Clear: back to the kit's saved sound (one undo)"+(f.can?"":`. ${tLabel(t)} is as saved.`)}
function revertKey(t){const f=revertFacts(t);return clearKey(f.can,attrS(revertTip(f,t)),`Clear ${tLabel(t)} to the kit's saved sound`)}
function syncRevert(){const b=$("#revert");if(!b)return;const f=revertFacts(sndT());b.disabled=!f.can;b.title=revertTip(f,sndT())}
document.addEventListener("click",e=>{const b=e.target.closest("#revert");if(!b||b.disabled)return;edit("revertTrack",{t:sndT()})});
function renderSound(){const t=sndT(),tr=trk(t);let rows,head;
 if(isMidiT(t)){const int=S.tracks[t-6],G=(title,idx,labels,plain)=>({key:sgKey(title),title,pg:"MID",idx,knobs:idx.map(i=>FIXED.MID[i]),labels,mut:false,note:plain});
  const cc=[4,5,6,7].map(i=>"CC "+(tr.cc[i-4]===128?"AFT":tr.cc[i-4]));
  rows=[[[G("Note",[0,1]),G("Bend · program",[2,3]),G("Controllers",[4,5,6,7],cc),{key:"ccnum",title:"CC numbers",pg:"cc",idx:[0,1,2,3],knobs:["CL1","CL2","CL3","CL4"],mut:false,tag:"global"},
   {key:"lfos",title:"LFOs",pg:"MID",idx:[],knobs:[],n:0,w:4,mut:false,tag:"",body:`<p class="sgabout">MIDI track ${t-5} shares its three LFOs with synth track ${t-5} (${int.m}): an LFO set to PAGE MIDI moves this page. <button class="cream" data-goto="${t-6}">Open T${t-5} LFOs</button></p>`}],"midirow"]];
  head=`<span class="lcdchip" title="The MIDI track's page is stored in the kit; PCHG only sends when it is locked on a step">M${t-5} · CH ${String(tr.ch).padStart(2,"0")}</span>`}
 else{const g=mmSoundGroups(tr.m);
  [...g.SYN,...g.AMP,...g.FLT,...g.EFX].forEach(x=>{x.plot=x.ed?sndPlot(x.ed,x.pg,x.knobs):""});
  const syn=g.SYN.length?g.SYN:[{key:"syn",title:"Synthesis",pg:"SYN",idx:[],knobs:[],n:0,w:3,mut:false,body:`<p class="sgabout">${MACH[tr.m].about}</p>`}];
  rows=[[[...syn,...g.AMP],"srcrow"],[[...g.FLT,...g.EFX],"tonerow"],[[1,2,3].map(k=>lfoGroup(t,k)),"lforow"]];
  if(more()&&!Presets.there())rows.push([textureGroups(secondT(t<24?t:ownerT(t))),"texrow"]);
  head=(more()?abSwitch():"")+machButton(tr.m)+SoundPick.key()}
 /* our own engine: one bar with both sounds (92-presets.js); else the machine and MUTATE stand in it */
 const own=Presets.there()&&!isMidiT(t),bar=own?Presets.barHtml():`<div class="sndhead">${head}${mutBarHtml()}${isSecondT(t)?"":sndDockKeys(t)}${SecKeys.html()}</div>`;
 $("#main").innerHTML=`<div class="snd mutating">${bar}${rows.map(([list,cls])=>sgRow(list,cls)).join("")}</div>`;secLabels();altLabels();
 syncControls();Presets.fitRail();redraw()}

/* machine picker (MD Editor pattern) */
S.keepFx=true;
function machList(f){return Object.keys(MACH).filter(m=>famKey(m)===f&&!(MACH[m].own&&!more()))}
function openPicker(){const tr=trk(sndT());S.pickFam=famKey(tr.m);drawPicker();
 const pop=$("#machpop"),b=$("#machbtn").getBoundingClientRect();pop.hidden=false;pop.style.top=(b.bottom+scrollY+6)+"px";pop.style.left=Math.max(16,Math.min(b.left+scrollX,innerWidth-pop.offsetWidth-16))+"px";$("#machbtn").setAttribute("aria-expanded","true");pop.querySelector(".mk[aria-pressed=true],.mk:not(:disabled)")?.focus()}
function closePicker(){const pop=$("#machpop");if(pop.hidden)return;pop.hidden=true;$("#machbtn")?.setAttribute("aria-expanded","false")}
function prevText(m){const k=MACH[m];return`<b>${m}</b> ${k.about} · ${k.p.filter(Boolean).join(" ")||"no parameters"}`}
function drawPicker(){const tr=trk(sndT()),list=machList(S.pickFam);
 $("#machpop").innerHTML=`<div class="mp-fams">${FAMS.map(([f,n])=>`<button class="mf" data-fam="${f}" aria-pressed="${f===S.pickFam}"><i class="led"></i><b>${f}</b><span>${n.split(" · ")[1]}</span></button>`).join("")}</div>
  <div class="mp-right"><div class="mp-head"><span class="cap">${FAMS.find(x=>x[0]===S.pickFam)[1]}</span><span class="note">${list.length} machine${list.length>1?"s":""}</span></div>
  <div class="mp-grid">${list.map(m=>{const old=MACH[m].mk2&&S.plate==="mk1",own=MACH[m].own&&sndT()<12,off=old||own||isFx(m)&&isSecondT(sndT());return`<button class="mk" data-mach="${m}" aria-pressed="${m===tr.m}" ${off?`disabled title="${old?"MKII only":own?"Not in a Monomachine: it plays on T7 to T16 and as a sound B, with our engine":"An effect works on the tracks around it: use it as sound A"}"`:""}><b>${m.replace(/^[A-Z]+\+?-?/,"")||m}</b><span>${old?"MKII only":own?"T7-T16 and sound B":machName(m)}</span></button>`}).join("")}</div>
  <div class="mp-foot"><div class="mp-prev" id="mpprev">${prevText(tr.m)}</div><button class="mp-keep" id="mpkeep" aria-pressed="${S.keepFx}"><i class="led ${S.keepFx?"on":""}"></i>Keep track effects + LFOs</button></div></div>`}
/* MACHINE: the machine intent (its start values are the core's; keep: the effects and LFOs stay); the SYN locks of the
   track go with the old machine (clearLane each) */
function setMachine(v){const t=sndT(),tr=trk(t);const old=tr.m,synLocks=trackLockPids(t).filter(p=>p.startsWith("SYN."));tr.m=v;tr.name=machName(v);tr.v.SYN=synDefaults(v);if(!S.keepFx){tr.v.AMP=[...DEFV.AMP];tr.v.FLT=[...DEFV.FLT];tr.v.EFX=[...DEFV.EFX];tr.v.LF1=[...DEFV.LFO];tr.v.LF2=[...DEFV.LFO];tr.v.LF3=[...DEFV.LFO]}
 for(const k of [...S.locks.keys()]){const[x,p]=k.split("|");if(+x===t&&p.startsWith("SYN."))S.locks.delete(k)}
 if(isFx(v)&&!isFx(old)){tr.inp=t===0?"INP AB":"NEIBOR";tr.v.AMP[2]=FX_AMP_DEF;tr.v.AMP[3]=FX_AMP_DEF;toast(`${v} needs audio in: input ${tr.inp}.`)}
 if(!S.lane.startsWith("SYN.")||pname(t,S.lane))0;else S.lane="FLT.1";
 edit("machine",{t,model:MACH[v].id,keepFx:!!S.keepFx});synLocks.forEach(pid=>edit("clearLane",{t,...pidArgs(pid)}));closePicker();render()}
document.addEventListener("click",e=>{
 if(e.target.closest("#machbtn")){$("#machpop").hidden?openPicker():closePicker();return}
 const pop=$("#machpop");if(pop.hidden)return;const f=e.target.closest(".mf");if(f){S.pickFam=f.dataset.fam;drawPicker();return}
 const m=e.target.closest(".mk");if(m&&!m.disabled){setMachine(m.dataset.mach);return}
 if(e.target.closest("#mpkeep")){S.keepFx=!S.keepFx;drawPicker();return}
 if(!e.target.closest("#machpop"))closePicker()},true);
document.addEventListener("mouseover",e=>{const m=e.target.closest("#machpop .mk");if(m)$("#mpprev").innerHTML=prevText(m.dataset.mach)});
document.addEventListener("keydown",e=>{if(e.key==="Escape"&&!$("#machpop").hidden){closePicker();$("#machbtn")?.focus()}});

/* Finished sounds (deskSounds.js): the key beside the machine's */
if(typeof Bridge!=="undefined")SoundPick.connect({send:(m,o)=>Bridge.send(m,o),gesture:()=>Bridge.gesture(),list:()=>HOST.sounds?HOST.sounds():[],toast:x=>toast(x),vel:()=>100,
 track:()=>({t:sndT(),k:S.kit,machine:trk(sndT()).m,label:tLabel(sndT()),values:HOST.soundValues?.(sndT())}),own:[13],refused:()=>!engReady()?"The machine is not ready.":isMidiT(S.sel)?"A MIDI track has no sound.":"",
 recording:()=>!!S.rec,heard:t=>S.playing&&audible(t)&&trk(t).steps.some(Boolean)});

Keys.bind({ id: "sounds-window", scope: "sound", area: "Sounds window", keys: ["arrow keys"], group: "Sound", does: "In the Sounds window: the next sound, on the track and heard; Enter keeps it, Esc puts the old one back. Type in the field to find a name" });

/* The value moved last is the target of the first free LFO, so raising that LFO's DPTH is the next and only step.
   Free: nothing uses it. Its DPTH is 0 and no lock, ASSIGN row or MIDI mapping moves its DPTH, and its target was not
   picked by hand (lfoPick). A value that an LFO moves already asks for no other one. Only on the Kit page, where the
   change is seen; it belongs to the undo step of the move. A screen's handle that moves two values offers the first. */
const lfoPicked=new Set(),lfoKey=(t,l)=>S.kit+"|"+t+"|"+l;
function lfoPick(l){lfoPicked.add(lfoKey(sndT(),l))}
function lfoFree(t,l){const tr=trk(t),pg=LPAGES.indexOf(l),r=pidRef(l+".7");
 return!tr.v[l][7]&&!lfoPicked.has(lfoKey(t,l))&&!S.locks.get(lkKey(t,l+".7"))?.size
  &&!Object.values(tr.assign.tabs).some(rows=>rows.some(a=>a.pg===pg&&a.d===7&&a.add!==64))
  &&!LD().mappings.some(m=>m.t===t&&m.pg===r.pg&&m.i===r.i)}
function lfoFollow(t,pg,i){if(S.ws!=="sound"||t!==sndT()||isMidiT(t)||!["SYN","AMP","FLT","EFX"].includes(pg)||modBy(t,pg,i).length)return;
 const k=[1,2,3].find(k=>lfoFree(t,"LF"+k));if(!k)return;const v=trk(t).v["LF"+k],p=LPAGES.indexOf(pg);if(v[0]===p&&v[1]===i)return;
 editTrack(t,()=>{v[0]=p;v[1]=i});lfoShow(t,k)}
function lfoFollowDrag(was){const t=sndT();if(!active||active.lfo||!was[t])return;
 for(const pg of["SYN","AMP","FLT","EFX"]){const i=trk(t).v[pg].findIndex((x,n)=>x!==was[t][pg][n]);if(i>=0){active.lfo=true;lfoFollow(t,pg,i);return}}}
/* the two lists of LFO k in place (a render would end the drag), lit for a moment */
function lfoShow(t,k){const v=trk(t).v["LF"+k],row=$("#lp"+k)?.parentElement;if(!row)return;
 const fill=(sel,names,at)=>{sel.innerHTML=names.map((n,i)=>`<option value="${i}"${i===at?" selected":""}>${n}</option>`).join("");
  if(sel.nextElementSibling?.classList.contains("kselbtn"))sel.nextElementSibling.remove();delete sel.dataset.k};
 fill($("#lp"+k),LPAGES.map(p=>p==="MID"?"MIDI":p),v[0]);fill($("#ld"+k),destNames(t,v[0]),v[1]);enhanceSelects(row);
 row.querySelectorAll(".kselbtn").forEach(b=>b.classList.add("took"))}
/* visual LFO routing: drag the LFO's name onto a value; a press that does not move is the name's click (Mutate) */
let cord=null;
function cordStart(e,h){const r=h.getBoundingClientRect();cord={l:h.dataset.cord,x0:r.left+r.width/2,y0:r.top+r.height/2,x:e.clientX,y:e.clientY,on:false};h.setPointerCapture(e.pointerId);e.preventDefault()}
function cordOn(){cord.on=true;document.body.classList.add("cording");$$("#main .pc[data-g]").forEach(p=>{const g=p.dataset.g;if(PAGES.includes(g)&&g!==cord.l)p.classList.add("droptarget")})}
function cordMove(e){if(!cord)return;if(!cord.on){if(Math.hypot(e.clientX-cord.x,e.clientY-cord.y)<5)return;cordOn()}const ink=cssv("--led");$("#cordsvg").innerHTML=`<path d="M${cord.x0} ${cord.y0} C${cord.x0} ${cord.y0-60},${e.clientX} ${e.clientY-60},${e.clientX} ${e.clientY}" fill="none" stroke="${ink}" stroke-width="3" stroke-linecap="round"/><circle cx="${e.clientX}" cy="${e.clientY}" r="5" fill="${ink}"/>`;
 $$(".pc.dropok").forEach(p=>p.classList.remove("dropok"));const el=document.elementFromPoint(e.clientX,e.clientY)?.closest(".pc.droptarget");if(el)el.classList.add("dropok")}
function cordEnd(e){if(!cord)return;if(!cord.on){cord=null;return}document.body.classList.remove("cording");
 /* the captured pointer's click goes to the name: not a click of its own after a drag */msClickEaten=true;setTimeout(()=>{msClickEaten=false},0);
 const el=document.elementFromPoint(e.clientX,e.clientY)?.closest(".pc.droptarget");$("#cordsvg").innerHTML="";$$(".droptarget,.dropok").forEach(p=>p.classList.remove("droptarget","dropok"));
 if(el){editTrack(sndT(),()=>{const v=V(cord.l);v[0]=LPAGES.indexOf(el.dataset.g);v[1]=+el.dataset.n;if(!v[7])v[7]=32});toast(`LFO ${cord.l[2]} → ${el.dataset.g} ${pname(sndT(),el.dataset.g+"."+el.dataset.n)} (PAGE and DEST set).`);cord=null;render();return}cord=null}
