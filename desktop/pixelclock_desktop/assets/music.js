const musicView = (() => {
  const el = id => document.getElementById(id);
  const source = el('musicSource'), toggle = el('musicToggle');
  const gain = el('musicGain'), rate = el('musicRate');
  const ctx = el('musicPreview').getContext('2d');
  const styles = el('musicStyles'), colors = el('musicPalettes');
  const restore = el('musicRestore');
  const localFiles = el('localFiles'), audioFile = el('musicAudioFile');
  const smtcFiles = el('smtcFiles'), smtcLyricFile = el('smtcLyricFile');
  const lyricFile = el('musicLyricFile'), audio = el('musicAudio');
  const lyricsCard = el('lyricsCard'), lyricsOffset = el('lyricsOffset');
  const lyricsMatrix = el('lyricsMatrix');
  const linesBySource = {local: [], smtc: []};
  let cue = null, lastCue = null, sentAt = 0, smtcReceived = 0, track = '';
  let smtcRevision = 0;
  const lyricSource = () => source.value==='local' || source.value==='smtc';
  const matrixMode = () => lyricSource() && lyricsMatrix.checked;
  let visible = false, running = false, target = null, pending = false;
  let timer, smtcTimer, debounce, revision = 0, warning = '', deviceHint = '', lastRGB;
  let audioURL = '', audioName = '', smtcState = null;
  const phases = {connecting:'连接时钟',retry:'重新连接',restoring:'恢复中',playing:'律动中', starting:'连接中', silent:'等待声音', idle:'待机', error:'连接失败'};
  const selected = group => group.querySelector('[aria-pressed=true]');
  function select(group, value) {
    for(const b of group.children) b.setAttribute('aria-pressed',String(b.dataset.value===value));
  }
  function labels() {
    el('gainOut').textContent = gain.value+'%';
    el('rateOut').textContent = rate.value+' FPS';
    el('musicLabel').textContent = matrixMode()?'点阵歌词':selected(styles).textContent;
    el('lyricsOffsetOut').textContent = lyricsOffset.value+' ms';
  }
  function sourceForCapture() {
    return source.value==='local' || source.value==='smtc' ? 'default' : source.value;
  }
  function config() {
    return {...(target?{previous:restore.value==='previous'}:{}), source:sourceForCapture(),
            style:selected(styles).dataset.value, palette:selected(colors).dataset.value,
            fps:+rate.value, sensitivity:+gain.value, lyric:matrixMode()?cue:null};
  }
  function hydrate(c) {
    if(!Array.from(source.options).some(o=>o.value===c.source))
      source.add(new Option('上次使用的设备',c.source));
    if(source.value!=='local' && source.value!=='smtc')source.value=c.source;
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
    else if(source.value==='local')tip.textContent='本地音频在软件窗口播放，系统声音回环用于律动。请选择音频和 LRC 文件。';
    else if(source.value==='smtc')tip.textContent=smtcState?.error || (smtcState?.session?'已连接 Windows 媒体会话，歌词按播放器进度同步。':'未找到正在播放的外部播放器。');
    else tip.textContent=deviceHint || '仅在本机分析播放声音，不录音、不保存。操作画板、控制中心或切换设备会停止律动。';
  }
  function renderLyrics() {
    if(!lyricSource())return;
    const external = source.value==='smtc';
    const lyricLines = linesBySource[source.value];
    const valid = !external || (smtcState?.session && Number.isFinite(smtcState.position)
      && (smtcState.duration>0 || smtcState.position>0));
    const rate = external ? (smtcState?.status==='playing' ? smtcState.rate??1 : 0)
                          : (audio.paused || audio.ended ? 0 : audio.playbackRate);
    let seconds = external ? (smtcState?.position??0)+(performance.now()-smtcReceived)*rate/1000 : audio.currentTime;
    if(external && smtcState?.duration>0)seconds=Math.min(seconds,smtcState.duration);
    const position = valid ? seconds+Number(lyricsOffset.value)/1000 : -Infinity;
    let index=-1, low=0, high=lyricLines.length;
    while(low<high){const mid=(low+high)>>1;if(lyricLines[mid].time<=position){index=mid;low=mid+1;}else high=mid;}
    el('lyricsPrev').textContent=index>0?lyricLines[index-1].text:'';
    el('lyricsCurrent').textContent=index>=0?lyricLines[index].text:(!valid?'等待播放器进度':lyricLines.length?'等待歌词…':'请选择 LRC 歌词文件');
    el('lyricsNext').textContent=index+1<lyricLines.length?lyricLines[index+1].text:'';
    const line=lyricLines[index], end=lyricLines[index+1]?.time ?? (external?smtcState?.duration:audio.duration);
    cue = {text:(line?.text??'').slice(0,1024), elapsed:line?position-line.time:0,
           duration:line && Number.isFinite(end)?Math.max(0,end-line.time):0, rate:line?rate:0};
  }
  function parseLyrics(text, forSource) {
    let documentOffset=0, lines=[];
    for(const raw of text.split(/\r?\n/)){
      const meta=raw.match(/^\[offset:([+-]?\d+)\]/i);
      if(meta){documentOffset=Number(meta[1])/1000;continue;}
      const tags=[...raw.matchAll(/\[(\d+):(\d{1,2})(?:[.:](\d{1,3}))?\]/g)];
      if(!tags.length)continue;
      const lyric=raw.replace(/\[(\d+):(\d{1,2})(?:[.:](\d{1,3}))?\]/g,'').trim();
      if(!lyric)continue;
      for(const tag of tags){
        const fraction=tag[3]?Number(tag[3])/(10**tag[3].length):0;
        lines.push({time:Number(tag[1])*60+Number(tag[2])+fraction,text:lyric});
      }
    }
    lines.sort((a,b)=>a.time-b.time);
    const seen=new Set();
    for(const line of lines)line.time=Math.max(0,line.time+documentOffset);
    linesBySource[forSource]=lines.filter(line=>{const key=line.time.toFixed(6)+'|'+line.text;if(seen.has(key))return false;seen.add(key);return true;});
    renderLyrics();
  }
  async function readLyric(file) {
    const raw=await file.arrayBuffer();
    for(const encoding of ['utf-8','utf-16le','gb18030']){
      try{
        const text=new TextDecoder(encoding,{fatal:true}).decode(raw);
        if(text.includes('[')||encoding==='utf-8')return text;
      }catch{}
    }
    return new TextDecoder().decode(raw);
  }
  function showLocal() {
    const on=source.value==='local';
    localFiles.hidden=!on;
    smtcFiles.hidden=source.value!=='smtc';
    lyricsCard.hidden=!on && source.value!=='smtc';
    for(const control of [audio, el('lyricsPlay'), el('lyricsStop')])control.hidden=!on;
    if(on || source.value==='smtc')renderLyrics();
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
    showLocal();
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
    toggle.textContent=(running?'■　停止':'▶　开始')+(matrixMode()?'点阵歌词':'律动');
    toggle.classList.toggle('running',running);
    el('musicPhase').textContent=s.phase==='lyrics'?'点阵歌词':s.available?phases[s.phase]:'真实时钟';
    el('musicPhase').dataset.phase=s.phase||'idle';
    el('musicName').textContent=source.value==='local'?(audioName||'本地音频'):
      (source.value==='smtc'?[smtcState?.title,smtcState?.artist].filter(Boolean).join(' · '):(s.name||''));
    el('musicFps').textContent=(running && s.fps?s.fps.toFixed(1):'—')+' FPS';
    el('musicMessage').textContent=s.message || (running?(target?'最近确认接收的画面 · 本地预览':'模拟器实时预览'):'选择声音来源后开始律动');
    paint(s.rgb||'0'.repeat(768));
    hint();
    renderLyrics();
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
      source.options.length=4;
      for(const d of r.devices)source.add(new Option(d.name+(d.default?'（默认）':''),d.id));
      if(!Array.from(source.options).some(o=>o.value===old))source.add(new Option('设备不可用，请重新选择',old));
      source.value=old;
      deviceHint=r.error || (!r.devices.length?'未找到播放设备，请检查连接或选择节拍演示。':'');
    }catch(e){deviceHint=e.message;}
    finally{btn.disabled=false;hint();}
  }
  async function pollSmtc(){
    if((!visible && !(running && matrixMode())) || source.value!=='smtc')return;
    const version=++smtcRevision;
    let snapshot;
    try{snapshot=await api('smtc');}
    catch(e){snapshot={available:false,session:false,error:e.message};}
    if(version!==smtcRevision || source.value!=='smtc')return;
    smtcState=snapshot;smtcReceived=performance.now();
    if(source.value==='smtc'){
      const currentTrack=smtcState.session?JSON.stringify([smtcState.app,smtcState.title,smtcState.artist]):'';
      if(track && currentTrack && currentTrack!==track){
        linesBySource.smtc=[];smtcLyricFile.value='';el('lyricsHint').textContent='已切歌，请选择对应的 LRC。';
      }
      if(currentTrack)track=currentTrack;
      renderLyrics();hint();
      el('musicName').textContent=[smtcState?.title,smtcState?.artist].filter(Boolean).join(' · ')||'外部播放器';
    }
    clearTimeout(smtcTimer); smtcTimer=setTimeout(pollSmtc,1000);
  }
  function schedule(delay){
    clearTimeout(timer);
    if((visible && !document.hidden) || (running && matrixMode()))timer=setTimeout(poll,delay);
  }
  async function poll(){
    const id=revision;
    if(pending || (!visible && !(running && matrixMode())))return;
    try{
      const state=await api('status');
      if(id===revision){
        render(state);
        if(running && matrixMode() && cue){
          const age=(performance.now()-sentAt)/1000;
          if(!lastCue || age>3 || cue.text!==lastCue.text || cue.duration!==lastCue.duration
            || cue.rate!==lastCue.rate || Math.abs(cue.elapsed-lastCue.elapsed-age*lastCue.rate)>.12)
            await send('settings');
        }
      }
    }catch(e){warning=e.message;hint();}
    finally{schedule(!visible || document.hidden?250:running?(target?65:32):600);}
  }
  let queuedAction=null;
  async function send(action){
    clearTimeout(debounce);
    if(pending){if(action!=='settings' || !queuedAction)queuedAction=action;return;}
    pending=true;toggle.disabled=true;revision++;warning='';
    try{
      renderLyrics();
      const payload=action==='stop'?{}:config();
      const stamp=performance.now();
      const s=await api(action,payload);
      lastCue=payload.lyric;sentAt=stamp;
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
    smtcRevision++;clearTimeout(smtcTimer);smtcState=null;
    showLocal();change();if(source.value==='smtc')pollSmtc();
  };
  restore.onchange=()=>send('settings');
  lyricsOffset.oninput=()=>{labels();renderLyrics();};
  lyricsMatrix.onchange=()=>{renderLyrics();change();};
  audioFile.onchange=()=>{
    const file=audioFile.files[0];
    if(!file)return;
    if(audioURL)URL.revokeObjectURL(audioURL);
    audioURL=URL.createObjectURL(file);
    audio.src=audioURL; audioName=file.name;
    el('musicName').textContent=audioName; warning=''; hint();
  };
  lyricFile.onchange=async()=>{
    const file=lyricFile.files[0];
    if(!file)return;
    try{parseLyrics(await readLyric(file),'local');el('lyricsHint').textContent='已加载 '+file.name+' · '+linesBySource.local.length+' 句';}
    catch(e){warning='歌词读取失败：'+e.message;hint();}
  };
  smtcLyricFile.onchange=async()=>{
    const file=smtcLyricFile.files[0];
    if(!file)return;
    try{parseLyrics(await readLyric(file),'smtc');el('lyricsHint').textContent='已加载外部播放器歌词 '+file.name+' · '+linesBySource.smtc.length+' 句';}
    catch(e){warning='歌词读取失败：'+e.message;hint();}
  };
  audio.ontimeupdate=renderLyrics;
  audio.onended=()=>{if(source.value==='local' && running)send('stop');};
  el('lyricsPlay').onclick=()=>{
    if(!audio.src){warning='请先选择本地音频文件。';hint();return;}
    audio.play().catch(e=>{warning='音频播放失败：'+e.message;hint();});
    if(!running)send('start');
  };
  el('lyricsStop').onclick=()=>{audio.pause();audio.currentTime=0;renderLyrics();if(running)send('stop');};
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
    if(on){toggle.disabled=true;refresh();schedule(0);if(source.value==='smtc')pollSmtc();}
    else if(running && matrixMode()){schedule(0);}
    else {smtcRevision++;clearTimeout(timer);clearTimeout(smtcTimer);clearTimeout(debounce);target=null;}
  }};
})();
