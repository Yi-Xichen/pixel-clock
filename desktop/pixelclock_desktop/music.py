"""Local audio analysis with a single replaceable frame for the active output."""
from contextlib import closing
import threading
import time

from . import audio
from .lyrics_matrix import render as render_lyrics
from .matrix import Panel, pc_encode_drawing, preview_string

DEFAULTS = dict(source="default", style="bars", palette="classic",
                sensitivity=100, fps=25)


def options(current, patch, fps_range=(10, 30)):
    if not isinstance(patch, dict) or patch.keys() - (DEFAULTS.keys() | {"lyric"}):
        raise ValueError("未知音乐设置")
    config = {**current, **patch}
    source = config["source"]
    if (not isinstance(source, str) or not 1 <= len(source) <= 512
            or config["style"] not in ("bars", "mirror", "pulse")
            or config["palette"] not in ("classic", "aurora")
            or type(config["fps"]) is not int or not fps_range[0] <= config["fps"] <= fps_range[1]
            or type(config["sensitivity"]) is not int
            or not 25 <= config["sensitivity"] <= 200):
        raise ValueError("音乐设置超出范围")
    cue = config.get("lyric")
    if cue is not None:
        if (not isinstance(cue, dict) or set(cue) != {"text", "elapsed", "duration", "rate"}
                or not isinstance(cue["text"], str) or len(cue["text"]) > 1024):
            raise ValueError("无效的点阵歌词")
        for field in ("elapsed", "duration", "rate"):
            value = cue[field]
            if type(value) not in (int, float) or not 0 <= value <= 1e9:
                raise ValueError("无效的歌词时间")
    return config


class Music:
    def __init__(self, simulator=None):
        self.sim = simulator
        self.lock = simulator._lock if simulator is not None else threading.RLock()
        self.frame = None
        self.brightness = 100
        self.config = DEFAULTS.copy()
        self.session = None
        self.rgb = None
        self.message = ""
        self.name = ""
        self.fps = 0
        self.phase = "idle"

    def status(self):
        with self.lock:
            return dict(available=True, running=self.session is not None,
                        phase=self.phase, message=self.message, name=self.name,
                        fps=self.fps, rgb=self.rgb, config=self.config)

    def stop(self, message="", phase="idle"):
        with self.lock:
            if self.session is not None:
                self.session.set()
                self.frame = None
                self.session = None
                self.rgb = None
                self.message = message
                self.phase = phase
                self.fps = 0
                self.name = ""

    def command(self, action, patch):
        with self.lock:
            if action == "stop":
                self.stop("已停止，恢复原显示。")
            elif action in ("start", "settings"):
                config = options(self.config, patch, (10, 30) if self.sim is not None else (5, 15))
                lyric_mode = config.get("lyric") is not None
                restart = self.session is not None and (
                    lyric_mode != (self.config.get("lyric") is not None)
                    or config["source"] != self.config["source"])
                if "lyric" in patch:
                    self.lyric_stamp = time.monotonic()
                self.config = config
                if restart or (action == "start" and self.session is None):
                    self.stop()
                    if self.sim is not None:
                        stamp = self.sim.now_us()
                        self.sim._tick(stamp, self.sim._local(stamp)[0])
                    if self.sim is not None and self.sim.asleep:
                        raise ValueError("模拟器已熄屏，请先在控制中心唤醒。")
                    self.phase, self.message = "starting", "正在连接声音源…"
                    self.session = threading.Event()
                    self.last_block = time.monotonic()
                    workers = (self._run_lyrics,) if lyric_mode else (self._run, self._watch)
                    for target in workers:
                        threading.Thread(target=target, args=(self.session,),
                                         name="music-" + target.__name__, daemon=True).start()
            else:
                raise ValueError("未知音乐操作")
            return self.status()

    def _run_lyrics(self, stop):
        try:
            while not stop.is_set():
                with self.lock:
                    if self.session is not stop:
                        return
                    cue = self.config["lyric"]
                    stamp = self.lyric_stamp
                    fps = self.config["fps"]
                age = time.monotonic() - stamp
                elapsed = cue["elapsed"] + age * cue["rate"]
                pixels = render_lyrics(cue["text"], elapsed, cue["duration"])
                with self.lock:
                    if self.session is not stop:
                        return
                    if stamp != self.lyric_stamp:
                        continue
                    if age > 10:
                        self.stop("歌词同步已断开。")
                        return
                    if self.sim is not None:
                        now = self.sim.now_us()
                        self.sim._tick(now, self.sim._local(now)[0])
                        if self.sim.asleep:
                            self.stop("模拟器已熄屏。")
                            return
                    brightness = self.sim._brightness() if self.sim else self.brightness
                    self.rgb = preview_string(pc_encode_drawing(Panel(brightness=brightness), pixels))
                    self.frame = b"pixels=" + bytes(48 + ink for ink in pixels)
                    self.phase, self.name, self.message = "lyrics", "点阵歌词", ""
                stop.wait(1 / fps)
        except Exception as exc:
            with self.lock:
                if self.session is stop:
                    self.stop("点阵歌词显示失败：" + str(exc)[:180], "error")

    def _watch(self, stop):
        # A disconnected endpoint may stop delivering samples inside record().
        while not stop.wait(0.5):
            with self.lock:
                if stop is not self.session:
                    return
                if time.monotonic() - self.last_block > 6:
                    self.stop("音频设备没有响应，请检查播放设备并重试。", "error")
                    return

    def _run(self, stop):
        try:
            from .visualize import Analyzer
            with self.lock:
                if stop is not self.session:
                    return
                source = self.config["source"]
                if source == "smtc":
                    source = "default"
            last_key = None
            with closing(audio.blocks(source, stop)) as stream:
                for key, name, block in stream:
                    if stop.is_set():
                        return
                    now = time.monotonic()
                    if key != last_key:
                        analyzer = Analyzer()
                        last_key = key
                        count, since, deadline, last = -1, now, now, now
                    analyzer.feed(block)
                    with self.lock:
                        if stop is not self.session:
                            return
                        self.last_block = now
                        cfg = self.config
                        brightness = self.sim._brightness() if self.sim is not None else self.brightness
                    if now < deadline:
                        continue
                    dt = min(0.25, now - last)
                    last = now
                    deadline = max(deadline + 1/cfg["fps"], now + 0.001)
                    active = analyzer.analyze(dt, cfg["sensitivity"])
                    pixels = analyzer.pixels(cfg["style"], cfg["palette"])
                    rgb = preview_string(pc_encode_drawing(Panel(brightness=brightness), pixels))
                    with self.lock:
                        if stop is not self.session:
                            return
                        if self.sim is None:
                            self.frame = b"pixels=" + bytes(48 + ink for ink in pixels)
                        else:
                            stamp = self.sim.now_us()
                            self.sim._tick(stamp, self.sim._local(stamp)[0])
                        if self.sim is not None and self.sim.asleep:
                            self.stop("模拟器已熄屏，律动已停止。")
                            return
                        self.rgb, self.name = rgb, name
                        self.phase = "playing" if active else "silent"
                        self.message = "" if active else "未检测到声音，请播放音乐，检查静音状态和输出设备。"
                        count += 1
                        if now - since >= 1:
                            self.fps = round(count/(now-since), 1)
                            count, since = 0, now
            reason = "声音源已断开，请重新选择。"
        except ImportError:
            reason = "缺少 numpy，请重新运行启动脚本。"
        except Exception as exc:
            reason = "采集失败：" + str(exc)[:180]
        with self.lock:
            if self.session is stop:
                self.stop(reason, "error")
