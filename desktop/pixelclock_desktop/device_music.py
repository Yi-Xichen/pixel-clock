"""Paced, single-writer /draw streaming for the BK7258 desktop backend."""
import json
import threading
import time

from .music import Music
from .proxy import DeviceError
from .protocol import PC_STILL, PC_MOTION, PC_INTRO_PRESETS

MODES = (b"clock", b"date", b"still", b"motion", b"weather")
TIMEOUT = 0.8
CHECK_PERIOD = .75


class Pacer:
    """Reduce traffic immediately under load. Ramp up slowly after recovery."""
    def __init__(self):
        self.interval = 1 / 15
        self.failures = 0

    def success(self, latency, target):
        self.failures = 0
        # Give the serial firmware listener time for controls and state reads.
        self.interval = max(1 / target, latency * 1.4 + .008, self.interval * .93)
        return max(.012, self.interval - latency)

    def failure(self):
        self.failures += 1
        self.interval = max(.25, self.interval)
        return min(4., .4 * 2 ** min(4, self.failures - 1))


def restore_commands(state, previous):
    """Return (commands, human-readable target) without waking the panel."""
    if previous and not state.get("intro"):
        mode = state["mode"]
        if mode not in (PC_STILL, PC_MOTION):
            return [b"mode=" + MODES[mode]], "原模式"
        preset = state.get("preset", 0)
        if type(preset) is int and 1 <= preset <= PC_INTRO_PRESETS:
            commands = [b"mode=" + MODES[mode]] + [b"next=0"] * (preset - 1)
            if mode == PC_MOTION and state.get("paused"):
                commands.append(b"pause=1")
            return commands, "原预设"
        # State has only a brightness-scaled RGB preview, not the source clip.
        return [b"mode=clock"], "时钟（临时图案无法从设备回读）"
    return [b"mode=clock"], "时钟"


class DeviceMusic:
    def __init__(self, proxy):
        self.proxy = proxy
        self.audio = Music()
        self.audio.config["fps"] = 12
        self.previous = False
        # Only user actions take the gate. Never wait for HTTP under audio.lock.
        self.gate = threading.RLock()
        self.thread = None
        self.cancel = threading.Event()
        self.skip_restore = False
        self._reset()

    def _reset(self):
        self.link = "idle"
        self.note = ""
        self.rate = 0
        self.latency = None
        self.confirmed = None
        self.sent = 0
        self.failures = 0
        self.cache = None
        self.transport = "idle"

    def status(self):
        with self.audio.lock:
            data = self.audio.status()
            data.update(device=self.proxy._authority(), fps=self.rate, rgb=self.confirmed,
                        latency=self.latency, sent=self.sent, failures=self.failures,
                        link=self.link, transport=self.transport, previous=self.previous)
            if self.note:
                data["message"] = self.note
            if self.link in ("connecting", "retry", "restoring"):
                data["phase"] = self.link
            return data

    def command(self, action, patch):
        with self.gate:
            if action == "stop":
                self.stop()
                return self.status()
            if not isinstance(patch, dict):
                raise ValueError("音乐设置格式无效")
            config = dict(patch)
            previous = config.pop("previous", self.previous)
            if not isinstance(previous, bool):
                raise ValueError("停止选项无效")
            if self.thread and not self.audio.status()["running"]:
                self.cancel.set()
                self.thread.join()
                self.thread = None
            with self.audio.lock:
                self.audio.command(action, config)
                self.previous = previous
                if action == "start" and self.thread is None:
                    self._reset()
                    self.link, self.note = "connecting", "正在读取时钟状态…"
                    self.cancel.clear()
                    self.skip_restore = False
                    self.thread = threading.Thread(target=self._send,
                                                   name="music-device", daemon=True)
                    self.thread.start()
                return self.status()

    def stop(self, message="", *, takeover=False):
        # Drain any in-flight POST and finish restoration before another
        # desktop command or a new device can take ownership.
        with self.gate:
            if self.thread is None:
                return
            self.skip_restore = takeover
            self.cancel.set()
            self.audio.stop(message)
            self.thread.join()
            self.thread = None

    def draw(self, body):
        if body == b"state=1":
            with self.audio.lock:
                if self.audio.session is not None:
                    if self.link == "retry":
                        raise DeviceError("时钟正在重连")
                    if self.cache:
                        return 200, self.cache
        if body in (b"state=1", b"album=1"):
            return self.proxy.draw(body)
        with self.gate:
            takeover = body.startswith((b"mode=", b"pixels=", b"loop=", b"intro="))
            self.stop("已切换到手动控制。", takeover=takeover)
            return self.proxy.draw(body)

    def _request(self, body, expected):
        status, payload = self.proxy.draw(body, timeout=TIMEOUT)
        if status != expected:
            if 400 <= status < 500:
                raise ValueError("设备拒绝请求（HTTP %d），请检查固件版本。" % status)
            raise DeviceError("HTTP %d" % status)
        return payload

    def _read_state(self):
        payload = self._request(b"state=1", 200)
        try:
            state = json.loads(payload)
        except (ValueError, UnicodeError) as exc:
            raise DeviceError("设备状态响应不完整") from exc
        if (not isinstance(state, dict) or type(state.get("mode")) is not int
                or state["mode"] not in range(len(MODES))
                or state.get("power") not in (0, 1)
                or not isinstance(state.get("version"), str)
                or not isinstance(state.get("rgb"), str) or len(state["rgb"]) != 768):
            raise ValueError("未识别到兼容的像素时钟，请检查设备地址。")
        level = state.get("level", 3)
        with self.audio.lock:
            if type(level) is int and level in range(4):
                self.audio.brightness = 25 * (level + 1)
            self.cache = json.dumps({**state, "music": True}).encode()
        return state

    def _restore(self, original):
        commands, label = restore_commands(original, self.previous)
        with self.audio.lock:
            self.link, self.note = "restoring", "正在恢复显示…"
        try:
            for body in commands:
                self._request(body, 200)
            return "已恢复" + label + "。"
        except (DeviceError, ValueError):
            return "未能确认恢复显示，请在重新连接后选择时钟模式。"

    def _send(self):
        pacer = Pacer()
        original = last = None
        udp_mode = False
        sequence = int(time.monotonic() * 1000) & 0xffffffff
        changed = False
        unconfirmed = None
        check_at = frame_at = 0
        since, count = time.monotonic(), 0
        try:
            while not self.cancel.is_set():
                with self.audio.lock:
                    if self.audio.session is None:
                        break
                try:
                    if time.monotonic() >= check_at:
                        state = self._read_state()
                        if self.cancel.is_set():
                            break
                        if original is None:
                            original = state
                            udp_mode = state.get("udp") == 1
                            self.transport = "udp" if udp_mode else "http"
                        if not state["power"]:
                            self.audio.stop("设备已熄屏，律动已停止。")
                            break
                        if changed and (state["mode"] != PC_STILL or state.get("preset", 0)):
                            # Device key or phone took over. Don't undo that choice.
                            changed = False
                            unconfirmed = None
                            self.audio.stop("设备已切换显示模式，律动已停止。")
                            break
                        check_at = time.monotonic() + CHECK_PERIOD
                    with self.audio.lock:
                        if self.audio.session is None:
                            break
                        body, preview = self.audio.frame, self.audio.rgb
                        target = self.audio.config["fps"]
                    if body is None or (body == last and time.monotonic()-frame_at < 1):
                        self.cancel.wait(.02)
                        continue
                    if self.cancel.is_set():
                        break
                    start = time.monotonic()
                    try:
                        if udp_mode:
                            self.proxy.udp_frame(body, sequence)
                            sequence = (sequence + 1) & 0xffffffff
                            now = time.monotonic()
                            delay = max(.001, 1 / target - (now - start))
                        else:
                            self._request(body, 204)
                            now = time.monotonic()
                            delay = pacer.success(now-start, target)
                    except DeviceError:
                        if not udp_mode:
                            unconfirmed = preview
                            raise
                        udp_mode = False
                        self.transport = "http"
                        self.proxy.close_udp()
                        self.note = "UDP 不可用，已切换 HTTP"
                        try:
                            self._request(body, 204)
                        except DeviceError:
                            unconfirmed = preview
                            raise
                        now = time.monotonic()
                        delay = pacer.success(now-start, target)
                    changed = True
                    unconfirmed = None
                    last, frame_at = body, now
                    count += 1
                    with self.audio.lock:
                        self.link, self.note = "live", ""
                        self.sent += 1
                        self.confirmed = preview
                        self.latency = None if udp_mode else round((now-start)*1000)
                        if now - since >= 1:
                            self.rate = round(count/(now-since), 1)
                            count, since = 0, now
                except DeviceError as exc:
                    delay = pacer.failure()
                    check_at, last = 0, None
                    since, count = time.monotonic(), 0
                    with self.audio.lock:
                        self.link, self.rate, self.latency = "retry", 0, None
                        self.failures += 1
                        self.note = "连接中断，%.1f 秒后重试 · %s" % (delay, str(exc)[:65])
                self.cancel.wait(delay)
        except Exception as exc:
            self.audio.stop("推送失败：" + str(exc)[:140], "error")
        finally:
            self.proxy.close_udp()
            restored = ""
            if unconfirmed and not changed and not self.skip_restore:
                try:
                    final = self._read_state()
                    changed = (final["mode"] == PC_STILL and not final.get("preset")
                               and final["rgb"] == unconfirmed)
                except (DeviceError, ValueError):
                    restored = "无法确认最后一帧，请重连后检查时钟。"
            if changed and not self.skip_restore:
                restored = self._restore(original)
            with self.audio.lock:
                self.link, self.rate, self.latency = "idle", 0, None
                self.transport = "idle"
                self.cache, self.note, self.confirmed = None, "", None
                self.audio.message = (self.audio.message + restored) or "已停止律动。"
