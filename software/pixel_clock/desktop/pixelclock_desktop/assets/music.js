const musicView = (() => {
  const el = id => document.getElementById(id);
  const source = el('musicSource'), toggle = el('musicToggle');
  const gain = el('musicGain'), rate = el('musicRate');
  const ctx = el('musicPreview').getContext('2d');
  const styles = el('musicStyles'), colors = el('musicPalettes');
  let visible = false, running = false, loaded = false, pending = false;
  let timer, debounce, revision = 0, warning = '', deviceHint = '', lastRGB;
  const phases = {playing:'律动中', starting:'连接中', silent:'等待声音', idle:'待机', error:'连接失败'};
  const selected = group => group.querySelector('[aria-pressed=true]');
  function select(group, value) {
    for(const b of group.children) b.setAttribute('aria-pressed',String(b.dataset.value===value));
  }
  function labels() {
    el('gainOut').textContent = gain.value+'%';
    el('rateOut').textContent = rate.value+' FPS';
    el('musicLabel').textContent = selected(styles).textContent;
  }
  function config() {
    return {source:source.value, style:selected(styles).dataset.value,
            palette:selected(colors).dataset.value, fps:+rate.value, sensitivity:+gain.value};
  }
  function hydrate(c) {
    if(!Array.from(source.options).some(o=>o.value===c.source))
      source.add(new Option('上次使用的设备',c.source));
    source.value=c.source;
    select(styles,c.style);
    select(colors,c.palette);
    gain.value=c.sensitivity; rate.value=c.fps;
    labels();
  }
  function paint(rgb) {
    if(lastRGB===rgb)return;
    lastRGB=rgb;
    ctx.clearRect(0,0,1280,320);
    for(let i=0;i<256;i++){
      const values=Array.from(rgb.slice(i*3,i*3+3),v=>parseInt(v,16));
      const peak=Math.max(...values);
      const color=peak?'rgb('+values.map(v=>Math.round(Math.sqrt(v/peak)*(150+Math.min(peak,4)*26))).join(',')+')':'#233041';
      ctx.fillStyle=color;
      ctx.shadowColor=color; ctx.shadowBlur=peak?12:0;
      ctx.beginPath();ctx.arc(i%32*40+20,Math.floor(i/32)*40+20,14,0,Math.PI*2);ctx.fill();
    }
  }
  function hint(){
    const tip=el('musicTip');
    tip.classList.toggle('warn',!!warning);
    tip.textContent=warning || (source.value==='demo'?'节拍演示使用合成信号，不播放声音，也不采集系统音频。':
      deviceHint || '仅在本机分析播放声音，不录音、不保存。操作画板或切换到真实时钟会停止律动。');
  }
  function render(s){
    if(!loaded && s.config){hydrate(s.config);loaded=true;}
    running=s.running;
    el('musicControls').hidden=!s.available;
    el('musicTag').hidden=!running;
    toggle.disabled=pending || !s.available;
    toggle.textContent=running?'■　停止律动':'▶　开始律动';
    toggle.classList.toggle('running',running);
    el('musicPhase').textContent=s.available?phases[s.phase]:'真实时钟';
    el('musicPhase').dataset.phase=s.phase||'idle';
    el('musicName').textContent=s.name||'';
    el('musicFps').textContent=(running && s.fps?s.fps.toFixed(1):'—')+' FPS';
    el('musicMessage').textContent=s.message || (running?'模拟器实时预览':'选择声音来源后开始律动');
    paint(s.rgb||'0'.repeat(768));
    hint();
  }
  async function api(action,data){
    const response=await fetch('/api/music/'+action, data?{
      method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(data)
    }:{cache:'no-store'});
    const result=await response.json();
    if(!response.ok)throw Error(result.error||result.message||'请求失败');
    return result;
  }
  async function refresh(){
    const btn=el('musicRefresh');
    if(btn.disabled)return;
    btn.disabled=true;
    try{
      const r=await api('devices'), old=source.value;
      source.options.length=2;
      for(const d of r.devices)source.add(new Option(d.name+(d.default?'（默认）':''),d.id));
      if(!Array.from(source.options).some(o=>o.value===old))source.add(new Option('设备不可用，请重新选择',old));
      source.value=old;
      deviceHint=r.error || (!r.devices.length?'未找到播放设备，请检查连接或选择节拍演示。':'');
    }catch(e){deviceHint=e.message;}
    finally{btn.disabled=false;hint();}
  }
  function schedule(delay){
    clearTimeout(timer);
    if(visible && !document.hidden)timer=setTimeout(poll,delay);
  }
  async function poll(){
    const id=revision;
    if(pending || !visible)return;
    try{
      const state=await api('status');
      if(id===revision)render(state);
    }catch(e){warning=e.message;hint();}
    finally{schedule(running?32:600);}
  }
  // Serialize updates. Keep only the latest slider settings during a request.
  let dirty=false;
  async function send(action){
    clearTimeout(debounce);
    if(pending){dirty=true;return;}
    pending=true;toggle.disabled=true;revision++;warning='';
    try{
      const s=await api(action,action==='stop'?{}:config());
      render(s);
    }catch(e){warning=e.message;hint();}
    finally{
      pending=false;toggle.disabled=false;
      if(dirty){dirty=false;send('settings');}
      else schedule(0);
    }
  }
  function change(){
    labels();warning='';hint();
    clearTimeout(debounce);
    debounce=setTimeout(()=>send('settings'),80);
  }
  for(const group of [styles,colors]){
    for(const b of group.children)b.onclick=()=>{select(group,b.dataset.value);change();};
  }
  gain.oninput=rate.oninput=change;
  source.onchange=change;
  el('musicRefresh').onclick=refresh;
  toggle.onclick=()=>send(running?'stop':'start');
  document.addEventListener('visibilitychange',()=>schedule(0));
  return {show(on){
    visible=on;
    if(on){refresh();schedule(0);}
    else clearTimeout(timer);
  }};
})();
