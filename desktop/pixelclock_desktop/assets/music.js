const musicView = (() => {
  const el = id => document.getElementById(id);
  const source = el('musicSource'), toggle = el('musicToggle');
  const gain = el('musicGain'), rate = el('musicRate');
  const ctx = el('musicPreview').getContext('2d');
  const styles = el('musicStyles'), colors = el('musicPalettes');
  const restore = el('musicRestore');
  const localFiles = el('localFiles'), audioFile = el('musicAudioFile');
  const audio = el('musicAudio');
  let visible = false, running = false, target = null, pending = false;
  let timer, debounce, revision = 0, warning = '', deviceHint = '', lastRGB;

  const phases = {connecting:'连接时钟',retry:'重新连接',restoring:'恢复中',playing:'律动中', starting:'连接中', silent:'等待声音', idle:'待机', error:'连接失败'};
  const selected = group => group.querySelector('[aria-pressed=true]');
  function select(group, value) {
    for(const b of group.children) b.setAttribute('aria-pressed',String(b.dataset.value===value));
  }
  function labels() {
    el('gainOut').textContent = gain.value+'%';
    el('rateOut').textContent = rate.value+' FPS';
    el('musicLabel').textContent = selected(styles).textContent;
  }

  function sourceForCapture() {
    return source.value==='local' ? 'default' : source.value;
  }
  function config() {
    return {...(target?{previous:restore.value==='previous'}:{}), source:sourceForCapture(),
            style:selected(styles).dataset.value, palette:selected(colors).dataset.value,
            fps:+rate.value, sensitivity:+gain.value};
  }
  function hydrate(c) {
    if(!Array.from(source.options).some(o=>o.value===c.source))
      source.add(new Option('上次使用的设备',c.source));
    if(source.value!=='local')source.value=c.source;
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
    if(warning){tip.textContent=warning;return;}
    if(source.value==='demo')tip.textContent='节拍演示使用合成信号，不播放声音，也不采集系统音频。';
    else if(source.value==='local')tip.textContent='选择音频文件后，点击「开始律动」即可播放并跟随系统默认输出律动。';
    else tip.textContent=deviceHint || '仅在本机分析播放声音，不录音、不保存。操作画板、控制中心或切换设备会停止律动。';
  }
  function render(s){
    const device=s.device||'';
    if(s.config && target!==device){
      target=device;
      rate.min=target?5:10;
      rate.max=target?15:30;
      restore.value=s.previous?'previous':'clock';
      el('restoreRow').hidden=!target;
      el('musicTarget').textContent=target?'真实时钟 · '+target+' · 自动调速，最高 15 FPS':'模拟器 · 32 × 8 点阵实时预览';
      hydrate(s.config);
    }
    localFiles.hidden=source.value!=='local';
    el('musicStats').textContent=target ? [
      s.transport==='udp'?'UDP 实时帧':(s.transport==='http'?'HTTP 推帧':''),
      s.latency==null?'':s.latency+' ms',
      '已发送 '+s.sent+' 帧',
      s.failures?'失败 '+s.failures+' 次':''
    ].filter(Boolean).join(' · ') : '';
    running=s.running;
    el('musicControls').hidden=!s.available;
    el('musicTag').hidden=!running;
    toggle.disabled=pending || !s.available;
    toggle.textContent=running?'■　停止律动':'▶　开始律动';
    toggle.classList.toggle('running',running);
    el('musicPhase').textContent=s.available?phases[s.phase]:'真实时钟';
    el('musicPhase').dataset.phase=s.phase||'idle';

    el('musicFps').textContent=(running && s.fps?s.fps.toFixed(1):'—')+' FPS';
    el('musicMessage').textContent=s.message || (running?(target?'最近确认接收的画面 · 本地预览':'模拟器实时预览'):'选择声音来源后开始律动');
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
      source.options.length=3;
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
    finally{schedule(running?(target?65:32):600);}
  }
  let queuedAction=null;
  async function send(action){
    clearTimeout(debounce);
    if(pending){if(action!=='settings' || !queuedAction)queuedAction=action;return;}
    pending=true;toggle.disabled=true;revision++;warning='';
    try{
      const s=await api(action,action==='stop'?{}:config());
      render(s);
    }catch(e){warning=e.message;hint();}
    finally{
      pending=false;toggle.disabled=false;
      if(queuedAction){const next=queuedAction;queuedAction=null;send(next);}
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
  source.onchange=()=>{
    if(source.value!=='local')audio.pause();
    localFiles.hidden=source.value!=='local';
    change();

  };
  restore.onchange=()=>send('settings');
  audioFile.onchange=()=>{
    const file=audioFile.files[0];
    if(!file)return;
    if(audioURL)URL.revokeObjectURL(audioURL);
    audioURL=URL.createObjectURL(file);
    audio.src=audioURL; audioName=file.name;
    el('musicName').textContent=audioName; warning=''; hint();
  };
  audio.onended=()=>{if(source.value==='local' && running)send('stop');};
  el('musicStopAudio').onclick=()=>{
    audio.pause();audio.currentTime=0;
    if(running)send('stop');
  };
  el('musicRefresh').onclick=refresh;
  toggle.onclick=()=>{
    if(running){audio.pause();send('stop');}
    else{
      if(source.value==='local'){
        if(!audio.src){warning='请先选择本地音频文件。';hint();return;}
        audio.play().catch(e=>{warning='音频播放失败：'+e.message;hint();});
      }
      send('start');
    }
  };
  document.addEventListener('visibilitychange',()=>schedule(0));
  return {show(on){
    visible=on;
    revision++;
    if(on){toggle.disabled=true;refresh();schedule(0);}
    else {clearTimeout(timer);clearTimeout(debounce);target=null;}
  }};
})();
