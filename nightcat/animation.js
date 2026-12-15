
const scenes=window.nightcatFrames,$=s=>document.querySelector(s),c=$('canvas').getContext('2d'),field=$('input'),submit=$('form button'),msg=$('p');
let state='sleep',topic='',timer,token=0;
c.scale(1920/1344,1920/1344);c.imageSmoothingQuality='high';
function load(f){if(!f.img){f.img=new Image();f.img.src=f.file}return f.img.decode()}
function draw(f){
 c.clearRect(0,0,1344,756);c.save();c.translate(672,612);c.scale(1,.085);let g=c.createRadialGradient(0,0,0,0,0,192);g.addColorStop(0,'#150901eb');g.addColorStop(1,'#14080100');c.fillStyle=g;c.fillRect(-200,-200,400,400);c.restore();
 c.save();c.translate(0,613);c.scale(1,-.24);c.filter="blur(3px)";c.globalAlpha=.12;c.drawImage(f.img,452,-427,440,440);c.restore();c.drawImage(f.img,452,186,440,440)
}
function status(s){$('#label').textContent='离线试映 · '+s}


const room=$('section'),back=new Image();
back.src=getComputedStyle(room).backgroundImage.slice(4,-1).replace(/^["']|["']$/g,'');
function pan(t){
 room.style.setProperty('--pan',38.89*t+'%');
 room.style.setProperty('--anchor',50+50*t+'%')
}
function smooth(n){let x=Math.min(1,Math.max(0,n));return x*x*(3-2*x)}
function door(v){
 if(v<=0)return;
 const edge=1052+139*v;
 c.save();c.beginPath();c.rect(1014,186,224,399);c.clip();
 c.drawImage(back,1016,226,33,356,1050,222,edge-1049,364);
 let g=c.createLinearGradient(1050,0,edge,0);
 g.addColorStop(0,'#0e2129ad');g.addColorStop(.45,'#081a21e8');g.addColorStop(1,'#030e15fc');
 c.fillStyle=g;c.fillRect(1050,219,edge-1049,366);
 c.drawImage(back,1020,186,26,36,1050,186,edge-1049,36);
 c.drawImage(back,1231,186,6,32,edge,186,1238-edge,32);
 c.save();c.translate(1237,0);c.transform((1237-edge)/185,-.15*v,0,1,0,0);
 c.beginPath();c.moveTo(-185,193);c.lineTo(-173,190);c.lineTo(0,220);c.lineTo(0,595);c.lineTo(-185,595);c.closePath();c.clip();
 c.drawImage(back,1052,186,185,410,-185,186,185,410);c.restore();c.restore()
}
function poseAt(ms){
 const turn=scenes[2],steps=scenes[3],u=Math.min(1,ms/1550);
 const k=(ms-1550)/3400,t=Math.max(0,Math.min(1,k)),enter=smooth((t-.72)/.28);
 const motion=t*t*(2.3-1.3*t);
 const openness=smooth((t-.41)/.29)*(1-smooth((k-1.01)/.21));
 const n=Math.min(turn.length-1,Math.floor((u*.6+smooth(u)*.4)*(turn.length-1)));
 const f=k<0?turn[n]:steps[Math.floor(t*89)%steps.length];
 if(u<.18){draw(f);return}
 c.clearRect(0,0,1344,756);pan(smooth(t/.84));door(openness);
 c.save();c.beginPath();c.rect(0,0,1344,613-28*smooth((u-.18)/.18));c.clip();
 if(k<0){
  let x=672-24*smooth((u-.2)/.37)+44*smooth((u-.56)/.44);
  c.drawImage(f.img,x-220,186+3*u,440,440)
 }else if(k<1){
  const w=859.375-389*motion-98*enter;
  const x=692+400*motion+171*enter+Math.sin(t*89*Math.PI/12)*3;
  const y=175.25+64*motion+38*enter+Math.sin(t*89*Math.PI/6)*2.2;
  if(t>.72){c.beginPath();c.rect(0,0,1191,585);c.clip()}
  c.filter='brightness('+(1-.23*t-.4*enter)+') saturate('+(1-.23*t)+')';
  c.drawImage(f.img,x-w/2,y,w,w)
 }
 c.restore();
 c.drawImage(back,1136,572,88,25,1136,572,88,25);
}
let prepared;
function prime(){
 if(!prepared)prepared=(async()=>{
  await back.decode();
  const all=scenes[2].concat(scenes[3]);
  for(let i=0;i<all.length;i+=5)await Promise.all(all.slice(i,i+5).map(load))
 })();
 return prepared
}
async function leave(){
 const id=++token;pan(0);state='away';submit.disabled=field.readOnly=$('#test').disabled=true;
 status('前往档案室');msg.textContent='等我一下，去后面翻翻。';
 await prime();if(id!==token)return;
 let prev=0,clock=0;
 function advance(now){
  if(token!==id)return;
  if(prev)clock+=Math.min(65,now-prev);
  prev=now;
  if(clock>1450)msg.textContent='';
  poseAt(clock);
  if(clock<5750){requestAnimationFrame(advance);return}
  state='done';status('档案室 · 查找中');msg.textContent='正在翻阅「'+topic+'」的相关档案…';
  $('#test').disabled=false;$('#test').textContent='再看转身';field.value='';field.placeholder='重新开始可更换委托';
 }
 requestAnimationFrame(advance)
}
async function run(which){if(which)prime();
 const id=++token,list=scenes[which];clearTimeout(timer);state=which?'reading':'waking';status(which?'接单':'醒来');msg.textContent='';$('#test').disabled=true;
 if(which){submit.disabled=true;field.readOnly=true}
 for(let i=0;i<list.length;i++){
  if(id!==token)return;
  const f=list[i];await load(f);if(id!==token)return;draw(f);
  if(list[i+1])load(list[i+1]);
  msg.textContent=which?(f.p>=14?'记下了，交给我吧。':f.p>=9?'「'+topic+'」':''):(f.caption||'');
  await new Promise(resolve=>timer=setTimeout(resolve,f.ms))
 }
 if(id!==token)return;
 if(!which&&topic)return run(1);if(which)return leave();
 state=which?'done':'ready';status(which?'已接单':'等候委托');$('#test').disabled=false;
 if(which){field.readOnly=false;submit.disabled=false;field.value='';field.placeholder='再写一张委托…';topic=''}
}
function send(t){if(!t||topic||state==='reading')return;topic=t;field.value=t;field.readOnly=true;submit.disabled=true;if(state!=='waking')run(state==='sleep'?0:1)}
$('form').onsubmit=e=>{e.preventDefault();send(field.value.trim())};
$('#test').onclick=()=>{topic=field.value.trim()||topic||'雨夜里那封没有署名的信';leave()};
$('canvas').onclick=()=>{if(state==='sleep')run(0);else if(state==='done')$('#test').click();else field.focus()};
$('#reset').onclick=()=>{const id=++token;clearTimeout(timer);state='sleep';$('#test').textContent='转身演示';topic=field.value='';field.readOnly=submit.disabled=$('#test').disabled=false;field.placeholder='今晚想打听什么？';status('熟睡');msg.textContent='轻敲柜台，叫醒老板娘';load(scenes[0][0]).then(()=>{if(id===token)draw(scenes[0][0])})};
$('#reset').click()
