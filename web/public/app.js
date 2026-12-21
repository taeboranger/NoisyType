'use strict';
const $ = selector => document.querySelector(selector);
const menu = $('#menu');
function toggleMenu(open) {
  $('#nav').classList.toggle('open', open);
  menu.setAttribute('aria-expanded', String(open));
  menu.setAttribute('aria-label', open ? '메뉴 닫기' : '메뉴 열기');
}
menu.onclick = () => toggleMenu(!$('#nav').classList.contains('open'));
$('#nav').onclick = () => toggleMenu(false);
document.addEventListener('keydown', e => {
  if (e.key === 'Escape' && $('#nav').classList.contains('open')) {
    toggleMenu(false);
    menu.focus();
  }
});

const audio = $('audio'), play = $('#play'), seek = $('#seek'), wave = $('#wave');
const hints = {
  quick: '같은 7초를 미적용 → 필터 적용 → 좌우 비교 순으로 들어보세요.',
  off: '마이크로 녹음한 원래 타건음이에요. 재생 중 필터 적용을 누르면 같은 위치에서 이어집니다.',
  on: 'OBS에서 필터를 켜고 녹화한 소리예요. 미적용과 번갈아 들어보세요.',
  stereo: '왼쪽은 미적용, 오른쪽은 필터 적용이에요. 이어폰을 착용하고 모노 오디오를 꺼 주세요.'
};
let current = 'quick', peaks = {}, ticket = 0;
const format = seconds => Math.floor(seconds / 60) + ':' + String(Math.floor(seconds % 60)).padStart(2,'0');
function draw() {
  const width = wave.clientWidth, height = wave.clientHeight;
  const scale = Math.min(devicePixelRatio || 1, 2);
  wave.width = width * scale;
  wave.height = height * scale;
  const ctx = wave.getContext('2d');
  ctx.scale(scale,scale);
  const data = peaks[current] || [];
  const n = Math.max(1,Math.floor(width / 5)), step = width/n;
  const progress = seek.value / seek.max;
  for (let i=0;i<n;i++) {
    const a = Math.floor(i*data.length/n), b = Math.ceil((i+1)*data.length/n);
    const level = data.length ? data.slice(a,b).reduce((s,v)=>s+v,0)/(b-a) : 1;
    const h = Math.min(height, Math.max(3, level*height/84));
    ctx.fillStyle = i/n < progress ? '#6a35ed' : '#bcacf3';
    ctx.beginPath();
    ctx.roundRect(i*step+1, (height-h)/2, step-2, h, 2);
    ctx.fill();
  }
}
fetch('/peaks.json').then(r=>r.json()).then(v=>{peaks=v;draw()}).catch(draw);
new ResizeObserver(draw).observe(wave);
function view(t) {
  seek.value = t;
  seek.setAttribute('aria-valuetext', format(t));
  $('#time').textContent = format(t);
  draw();
}
function showPlaying() {
  play.classList.toggle('playing',!audio.paused);
  play.setAttribute('aria-label', audio.paused ? '재생' : '일시 정지');
}
function failed() {$('#hint').textContent = '재생할 수 없어요. 다운로드 버튼으로 MP3 파일을 받아 보세요.'}
function start() {
  const id=++ticket;
  $('#hint').textContent=hints[current];
  audio.play().catch(e=>{if(id===ticket && e.name!=='AbortError') failed()});
}
audio.onplay = audio.onpause = showPlaying;
audio.onended = () => {audio.currentTime=0;view(0)};
audio.ontimeupdate = () => {
  if (audio.readyState) view(audio.currentTime);
  if (current==='quick' && !audio.paused) {
    const t = audio.currentTime;
    $('#hint').textContent = t<7.5 ? '지금은 필터를 끈 원래 타건음이에요.' : t<15 ?
      '지금은 V6 필터를 적용한 소리예요.' : hints.stereo;
  }
};
audio.addEventListener('ended',()=>{$('#hint').textContent=hints[current]});
audio.onerror = failed;
play.onclick = () => audio.paused ? start() : audio.pause();
seek.oninput = () => {
  const t = Number(seek.value);
  audio.currentTime = t;
  view(t);
};
document.querySelectorAll('[data-track]').forEach(button => {
  button.onclick = () => {
    const mode = button.dataset.track;
    if (mode===current) return;
    const resume=!audio.paused;
    const position = mode==='quick' || current==='quick' ? 0 : Number(seek.value);
    current=mode;
    ticket++;
    document.querySelectorAll('[data-track]').forEach(b=>b.setAttribute('aria-pressed',String(b===button)));
    const url='/audio/v6-'+mode+'.mp3';
    audio.src=url;
    $('.trackfile').href=url;
    seek.max=mode==='quick'?22:100.52267;
    $('#total').textContent=format(seek.max);
    $('#hint').textContent=hints[mode];
    audio.currentTime=position;
    view(position);
    if(resume) start();
  };
});
const release = $('#release');
function showRelease() {
  if (location.hash === '#release') release.open = true;
}
document.querySelectorAll('a[href="#release"]').forEach(link => {
  link.addEventListener('click', () => { release.open = true; });
});
window.addEventListener('hashchange', showRelease);
showRelease();

const steps = [...document.querySelectorAll('.step')];
const tabs = [...document.querySelectorAll('.steps a')];
let page = 0;
let host = 'obs';
const hosts = document.querySelectorAll('[data-host]');
const guideHash = () => location.hash.slice(1).replace(/^(fs|obs)-/, '');
function selectHost(value) {
  host=value;
  hosts.forEach(b=>b.setAttribute('aria-pressed',String(b.dataset.host===host)));
  document.querySelectorAll('[data-for]').forEach(el=>{el.hidden=el.dataset.for!==host});
}
$('.hosts').hidden=false;
function guide(scroll) {
  const selected=location.hash.match(/^#(fs|obs)-/);
  selectHost(selected ? selected[1] : host);
  page=Math.max(0, steps.findIndex(el=>el.id===guideHash()));
  steps.forEach((step,i)=>{
    step.hidden=i!==page;
    if(i===page) tabs[i].setAttribute('aria-current','step');
    else tabs[i].removeAttribute('aria-current');
  });
  $('.stepNav').hidden=false;
  $('#counter').textContent=(page+1)+' / '+steps.length;
  $('#prev').disabled=page===0;
  $('#next').textContent=page===steps.length-1?'처음으로':'다음 단계';
  if(scroll) $('#guide').scrollIntoView();
}
function updateGuide() {
  const relevant=guideHash()==='guide'||steps.some(step=>step.id===guideHash());
  if(relevant) guide(true);
}
function navigate(anchor,selected=host) {
  const hash='#'+selected+'-'+anchor.slice(1);
  if(location.hash!==hash) history.pushState(null,'',hash);
  guide(true);
}
[...tabs,...document.querySelectorAll('a[href="#guide"],a[href="#install"]:not(.steps a)')].forEach(t=>t.onclick=e=>{
  if(e.ctrlKey||e.metaKey||e.shiftKey||e.altKey) return;
  e.preventDefault(); navigate(t.hash);
});
$('#prev').onclick=()=>navigate(tabs[page-1].hash);
$('#next').onclick=()=>navigate(tabs[(page+1)%tabs.length].hash);
window.addEventListener('hashchange',updateGuide);
guide(steps.some(step=>step.id===guideHash()) || guideHash()==='guide');
hosts.forEach(b=>b.onclick=()=>navigate(tabs[page].hash,b.dataset.host));
document.querySelectorAll('[data-download]').forEach(link=>{
  link.addEventListener('click',()=> {
    selectHost(link.dataset.download);
    if (steps.some(step=>step.id===guideHash()) || guideHash()==='guide')
      history.replaceState(null,'','#'+host+'-install');
    guide(false);
  });
});
document.querySelectorAll('.path button').forEach(button=>{
  const code=button.previousElementSibling;
  const label=button.querySelector('span');
  button.onclick=async ()=>{
    try {
      await navigator.clipboard.writeText(code.textContent);
      label.textContent='복사됨';
    } catch {
      const r=document.createRange();
      r.selectNodeContents(code);
      const selection=getSelection();
      selection.removeAllRanges();selection.addRange(r);
      label.textContent='직접 복사';
    }
    setTimeout(()=>{label.textContent='복사'},2200);
  };
});
