"""Simulated BK7258 pixel clock: device state, commands and 32x8 rendering.

The behaviour follows ap_main.c (options, plan, album, boot, intro), canvas.c
(HTTP state/album state machine), playback.h and weather.c, without hardware.
"""

import json
import os
import tempfile
import threading
import time
from pathlib import Path

from . import weather as wx
from .matrix import (
    MATRIX_COUNT, PC_LAYOUT, Panel, pc_encode_drawing, preview_string,
)
from .music import Music
from .playback import ART_SLOTS, Player, art_valid
from .presets import load_presets, load_version
from .protocol import (
    PC_BLINK, PC_BOOT, PC_CLOCK, PC_DATE, PC_ERASE, PC_FONT, PC_H12,
    PC_INTRO, PC_INTRO_MAX, PC_INTRO_PRESETS, PC_LEVEL, PC_MODE, PC_MOTION,
    PC_NEXT, PC_NONE, PC_PAUSE, PC_POWER, PC_SCHEDULE, PC_STILL, PC_STORE,
    PC_TINT, PC_WEATHER, PC_WEATHER_MODE, album_json, default_plan, parse_city,
    parse_clip, parse_command, valid_plan,
)
from .render import render_clock, wx_draw, wx_placeholder

BRIGHTNESS_PER_LEVEL = (25, 50, 75, 100)
DEFAULT_OPTIONS = {"font": 0, "tint": 0, "level": 3, "h12": 0, "blink": 1}
SAVE_DELAY_US = 2000000


class Simulator:
    def __init__(self, presets=None, version=None, clock=time.time,
                 boot_intro=True, fetcher=None, persist_path=None):
        self._lock = threading.RLock()
        self.music = Music(self)
        self.clock = clock
        self.boot_us = self.now_us()
        self.presets = presets or load_presets()
        self.version = version or load_version()
        self.fetcher = fetcher or wx.fetch
        self.persist_path = Path(persist_path) if persist_path else None

        self.options = dict(DEFAULT_OPTIONS)
        self.saved_options = dict(DEFAULT_OPTIONS)
        self.save_due = 0
        self.save_failed = 0
        self.page_mode = PC_CLOCK
        self.asleep = 0
        self.album = [None] * ART_SLOTS
        self.boot_id = 2          # default boot animation: 星际巡航
        self.boot_effect = 0      # 直接显示
        self.daily = default_plan()
        self.plan_phase = 0
        self.player = Player()
        self.weather = wx.WeatherState()
        self._weather_generation = 0
        self._weather_seen = 0
        self._weather_due_us = 0
        self._weather_retry = 60
        self._weather_start_us = 0
        self._pending_boot = 1 if boot_intro else 0
        self.ip = "127.0.0.1"
        self.rssi = 0
        self._load()

    # ---------------------------------------------------------------- clock
    def now_us(self):
        return int(self.clock() * 1000000)

    def _local(self, now_us):
        """Return (Beijing seconds of day, MMDD, UNIX seconds)."""
        utc = int(now_us // 1000000)
        shifted = utc + 8 * 3600
        tod = shifted % 86400
        tm = time.gmtime(shifted)
        return tod, tm.tm_mon * 100 + tm.tm_mday, utc

    def _brightness(self):
        return BRIGHTNESS_PER_LEVEL[self.options["level"]]

    # ------------------------------------------------------------ persistence
    def _load(self):
        if not self.persist_path or not self.persist_path.exists():
            return
        try:
            data = json.loads(self.persist_path.read_text("utf-8"))
        except (OSError, ValueError):
            return
        ui = data.get("pc_ui_v2")
        if isinstance(ui, dict) and self._valid_style(ui):
            for key in ("font", "tint", "level", "h12", "blink"):
                self.options[key] = int(ui[key])
        self.saved_options = dict(self.options)
        for i, key in enumerate(("pc_art1_v1", "pc_art2_v1", "pc_art3_v1")):
            art = data.get(key)
            if isinstance(art, str) and art_valid(art):
                self.album[i] = art
        boot = data.get("pc_boot_v2")
        if (isinstance(boot, list) and len(boot) == 2 and
                0 <= boot[0] <= PC_INTRO_MAX and 0 <= boot[1] < 10):
            self.boot_id = boot[0] if self._has_intro(boot[0]) else 0
            self.boot_effect = boot[1]
        plan = data.get("pc_sleep_v1")
        if isinstance(plan, list) and len(plan) == 6:
            p = wx_schedule(plan)
            if valid_plan(p):
                self.daily = p
        city = data.get("pc_weather_v1")
        if isinstance(city, dict):
            c = parse_city("1,%d,%d,%s" % (city.get("lat", 0),
                                           city.get("lon", 0),
                                           city.get("name", "")))
            if c is not None:
                c = type(c)(lat=c.lat, lon=c.lon,
                            enabled=int(city.get("enabled", 1)),
                            name=c.name)
                self.weather.city = c
                self._weather_generation += 1

    def _persist(self):
        if not self.persist_path:
            return
        data = {
            "pc_ui_v2": dict(self.saved_options),
            "pc_boot_v2": [self.boot_id, self.boot_effect],
            "pc_sleep_v1": [self.daily.version, self.daily.enabled,
                            self.daily.off_h, self.daily.off_m,
                            self.daily.wake_h, self.daily.wake_m],
        }
        for i, key in enumerate(("pc_art1_v1", "pc_art2_v1", "pc_art3_v1")):
            if self.album[i]:
                data[key] = self.album[i]
        if self.weather.city is not None:
            c = self.weather.city
            data["pc_weather_v1"] = {"lat": c.lat, "lon": c.lon,
                                     "enabled": c.enabled, "name": c.name}
        try:
            self.persist_path.parent.mkdir(parents=True, exist_ok=True)
            fd, tmp = tempfile.mkstemp(dir=str(self.persist_path.parent))
            with os.fdopen(fd, "w", encoding="utf-8") as stream:
                json.dump(data, stream, ensure_ascii=False)
            os.replace(tmp, self.persist_path)
        except OSError:
            pass

    @staticmethod
    def _valid_style(v):
        return (v.get("font") in (0, 1) and v.get("tint") in range(7) and
                v.get("level") in range(4) and v.get("h12") in (0, 1) and
                v.get("blink") in (0, 1))

    # ------------------------------------------------------------ device logic
    def _has_intro(self, pid):
        return pid <= PC_INTRO_PRESETS or (
            pid <= PC_INTRO_MAX and art_valid(self.album[pid - PC_INTRO_PRESETS - 1]))

    def _schedule_save(self, now_us):
        self.save_failed = 0
        changed = self.options != self.saved_options
        self.save_due = now_us + SAVE_DELAY_US if changed else 0

    def _save_options(self, now_us):
        if not self.save_due or now_us < self.save_due:
            return
        self.save_due = 0
        self.saved_options = dict(self.options)
        self.save_failed = 0
        self._persist()

    def _save_art(self, slot, pixels):
        if slot < 0 or slot >= ART_SLOTS:
            return
        if pixels is None and self.boot_id == PC_INTRO_PRESETS + 1 + slot:
            return
        new = None
        if pixels is not None:
            if not art_valid(pixels):
                return
            new = pixels
        old = self.album[slot]
        if new == old:
            return
        self.album[slot] = new
        self._persist()

    def _set_boot(self, pid, effect):
        if (pid == self.boot_id and effect == self.boot_effect) or \
                not self._has_intro(pid) or effect < 0 or effect >= 10:
            return
        self.boot_id = pid
        self.boot_effect = effect
        self._persist()

    def _show_intro(self, pid, effect, now_us):
        if not pid or self.asleep or not self._has_intro(pid) or \
                effect < 0 or effect >= 10:
            return
        art = self.album[pid - PC_INTRO_PRESETS - 1] \
            if pid > PC_INTRO_PRESETS else None
        self._player_call(self.player.play_intro, self.presets, pid, effect,
                          art, now_us)

    def _player_call(self, func, *args):
        """Run a player mutation and reset page_mode when the revision moved."""
        before = self.player.revision
        result = func(*args)
        if self.player.revision != before:
            self.page_mode = PC_CLOCK
        return result

    def _store_plan(self, plan):
        if not valid_plan(plan) or plan == self.daily:
            return
        if not plan.enabled and self.plan_phase == 2:
            self.asleep = 0
        self.daily = plan
        self.plan_phase = 0
        self._persist()

    def _wx_save(self, wire):
        city = parse_city(wire)
        if city is None:
            return False
        if city == self.weather.city:
            return True
        self.weather = wx.WeatherState(city=city)
        self._weather_generation += 1
        self._persist()
        return True

    def _run_plan(self, tod):
        if not self.daily.enabled:
            self.plan_phase = 0
            return
        m = tod // 60
        off = self.daily.off_minute()
        wake = self.daily.wake_minute()
        if off < wake:
            dark = off <= m < wake
        else:
            dark = m >= off or m < wake
        target = 2 if dark else 1
        if self.plan_phase == target:
            return
        self.plan_phase = target
        self.asleep = 1 if dark else 0

    def _apply(self, cmd, now_us, tod):
        """Apply one parsed command. Returns True when state.should be echoed."""
        if cmd.field == PC_FONT:
            self.options["font"] = cmd.value
        elif cmd.field == PC_TINT:
            self.options["tint"] = cmd.value
        elif cmd.field == PC_H12:
            self.options["h12"] = cmd.value
        elif cmd.field == PC_BLINK:
            self.options["blink"] = cmd.value
        elif cmd.field == PC_LEVEL:
            self.options["level"] = cmd.value
        elif cmd.field == PC_WEATHER:
            return self._wx_save(cmd.text)
        elif cmd.field == PC_STORE:
            self._save_art(cmd.value, cmd.text)
            return True
        elif cmd.field == PC_ERASE:
            self._save_art(cmd.value, None)
            return True
        elif cmd.field == PC_BOOT:
            self._set_boot(cmd.value, cmd.effect)
            return True
        elif cmd.field == PC_INTRO:
            self._show_intro(cmd.value, cmd.effect, now_us)
            return True
        elif cmd.field == PC_SCHEDULE:
            self._store_plan(cmd.plan)
            self._run_plan(tod)
            return True
        elif cmd.field == PC_POWER:
            self.asleep = 0 if cmd.value else 1
            if self.asleep and self.player.intro:
                self._player_call(self.player.start, None, now_us)
            return True
        elif cmd.field == PC_MODE:
            if cmd.value in (PC_CLOCK, PC_DATE, PC_WEATHER_MODE):
                self._player_call(self.player.start, None, now_us)
                self.page_mode = cmd.value
            else:
                self._player_call(self.player.load_preset, self.presets,
                                  cmd.value == PC_MOTION, 0, now_us)
            return True
        elif cmd.field == PC_NEXT:
            view = self._read_view(now_us)
            if view.ceiling:
                self._player_call(self.player.load_preset, self.presets,
                                  view.animated, view.preset, now_us)
            return True
        elif cmd.field == PC_PAUSE:
            view = self._read_view(now_us)
            if view.animated and view.paused != cmd.value:
                self.player.pause(now_us)
            return True
        else:
            return False
        self._schedule_save(now_us)
        return True

    def _read_view(self, now_us):
        before = self.player.revision
        view = self.player.read(now_us)
        if self.player.revision != before:
            self.page_mode = PC_CLOCK
        return view

    def _tick(self, now_us, tod):
        """Display-loop duties: schedule, boot intro, sleep and intro cancel."""
        self._run_plan(tod)
        if self._pending_boot:
            if now_us < self.boot_us + 500000:
                pass
            elif self.asleep:
                self._pending_boot = 0
            elif now_us - self.boot_us >= 15000000:
                self._pending_boot = 0
            else:
                self._pending_boot = 0
                self._show_intro(self.boot_id, self.boot_effect, now_us)
        if self.asleep and self.player.intro:
            self._player_call(self.player.start, None, now_us)
        self._save_options(now_us)

    # ------------------------------------------------------------- rendering
    def _compute(self, now_us, tick=True):
        """Run the display pipeline once; returns (view, context dict)."""
        tod, mmdd, utc = self._local(now_us)
        if tick:
            self._tick(now_us, tod)
        view = self._read_view(now_us)
        show_image = bool(view.ceiling)
        level = self._brightness()
        if show_image:
            level = (level * view.ceiling + 99) // 100
        if self.asleep:
            level = 0
        w = self.weather
        quality = wx.quality(w, utc, wx.PC_SYNCED)
        manual = level > 0 and self.page_mode == PC_WEATHER_MODE and \
            not show_image
        eligible = (level > 0 and quality > 0 and w.city is not None and
                    w.city.enabled and not show_image and
                    self.page_mode == PC_CLOCK)
        self._weather_start_us, ph = wx.phase(
            self._weather_start_us, now_us, eligible)
        weather_frame = 21 if manual else ph

        m = Panel(PC_LAYOUT, level)
        if self.music.rgb is not None and not self.asleep:
            # No player or album mutations: removing this overlay restores the
            # current clock, custom image, weather or paused animation.
            rgb = self.music.rgb
            weather_frame = 0
        elif manual and not quality:
            wx_placeholder(m)
            rgb = preview_string(_encode_panel(m))
        elif weather_frame:
            sample = w.data if w.data is not None else wx.Sample()
            wx_draw(m, sample, 0 if manual else ph - 1, quality)
            rgb = preview_string(_encode_panel(m))
        elif show_image:
            rgb = preview_string(pc_encode_drawing(m, view.image))
        else:
            render_clock(m, self.options, tod, mmdd,
                         self.page_mode == PC_DATE)
            rgb = preview_string(_encode_panel(m))
        return view, {
            "tod": tod, "mmdd": mmdd, "utc": utc, "level": level,
            "quality": quality, "manual": manual,
            "weather_frame": weather_frame, "rgb": rgb,
        }

    def _state(self, now_us):
        view, ctx = self._compute(now_us)
        w = self.weather
        city = w.city
        data = w.data
        mode = (PC_MOTION if view.animated else PC_STILL) \
            if view.ceiling else self.page_mode
        filled = 0
        for i in range(ART_SLOTS):
            if art_valid(self.album[i]):
                filled |= 1 << i
        save = 2 if self.save_failed else (1 if self.save_due else 0)
        state = {
            "version": self.version,
            "ip": self.ip,
            "rssi": self.rssi,
            "uptime": int((now_us - self.boot_us) // 1000000),
            "time": ctx["tod"],
            "date": ctx["mmdd"],
            "synced": 1,
            "font": self.options["font"],
            "tint": self.options["tint"],
            "level": self.options["level"],
            "h12": self.options["h12"],
            "blink": self.options["blink"],
            "power": 0 if self.asleep else 1,
            "mode": mode,
            "boot": self.boot_id,
            "effect": self.boot_effect,
            "intro": view.intro,
            "filled": filled,
            "timer": self.daily.enabled,
            "off": self.daily.off_minute(),
            "wake": self.daily.wake_minute(),
            "weather": 1 if ctx["weather_frame"] else 0,
            "wxOn": city.enabled if city else 0,
            "wxName": city.name if city else "",
            "lat": city.lat if city else 0,
            "lon": city.lon if city else 0,
            "quality": ctx["quality"],
            "temp": data.degrees if data else 0,
            "code": data.code if data else 0,
            "day": data.day if data else 0,
            "stamp": data.stamp if data else 0,
            "wxFail": w.failed,
            "wxRc": w.result,
            "wxVerify": w.verify_flags,
            "wxAlert": w.alert,
            "preset": view.preset,
            "paused": view.paused,
            "save": save,
            "rgb": ctx["rgb"],
        }
        if self.music.rgb is not None and not self.asleep:
            state["music"] = True
        return state

    # -------------------------------------------------------------- HTTP API
    def handle_draw(self, body):
        """Handle one POST /draw body. Returns (status, text_body).

        Status 204 has an empty body; 400 means the request was not a valid
        command or clip, exactly like canvas.c handle().
        """
        try:
            body = body.decode("ascii")
        except UnicodeDecodeError:
            return 400, ""
        now_us = self.now_us()
        tod, _mmdd, _utc = self._local(now_us)
        with self._lock:
            cmd = parse_command(body)
            if cmd.field == PC_NONE:
                if body == "album=1":
                    self._tick(now_us, tod)
                    return 200, album_json(self.album)
                if body == "state=1":
                    return 200, json.dumps(self._state(now_us),
                                           ensure_ascii=False,
                                           separators=(",", ":"))
                clip = parse_clip(body)
                if clip is None:
                    return 400, ""
                self.music.stop("画板已接管显示，律动已停止。")
                self._pending_boot = 0
                self._player_call(self.player.start, clip, now_us)
                self._tick(now_us, tod)
                return 204, ""
            self.music.stop("已切换到手动控制，律动已停止。")
            self._pending_boot = 0
            if cmd.field in (PC_STORE, PC_ERASE):
                self._apply(cmd, now_us, tod)
                self._tick(now_us, tod)
                return 200, album_json(self.album)
            ok = self._apply(cmd, now_us, tod)
            if not ok:
                return 400, ""
            self._tick(now_us, tod)
            return 200, json.dumps(self._state(now_us), ensure_ascii=False,
                                   separators=(",", ":"))

    def panel_frame(self):
        """Small JSON document for the auxiliary 32x8 panel window."""
        now_us = self.now_us()
        with self._lock:
            view, ctx = self._compute(now_us)
            whitelist = self.weather
            city = whitelist.city
            if view.ceiling:
                mode = PC_MOTION if view.animated else PC_STILL
            else:
                mode = self.page_mode
            labels = ("时钟", "日期", "静态图", "动画", "天气")
            label = labels[mode] if 0 <= mode < len(labels) else "时钟"
            if view.intro:
                label = "开机动画"
            if self.asleep:
                label = "已熄屏"
            elif self.music.rgb is not None:
                label = "点阵歌词" if self.music.phase == "lyrics" else "音乐律动"
            elif ctx["weather_frame"]:
                label = "天气"
            return {
                "rgb": ctx["rgb"],
                "mode": mode,
                "label": label,
                "power": 0 if self.asleep else 1,
                "intro": view.intro,
                "paused": view.paused,
                "preset": view.preset,
                "connected": True,
                "city": city.name if city else "",
                "version": self.version,
            }

    # ---------------------------------------------------------------- weather
    def weather_tick(self):
        """One iteration of the weather worker; call from a background thread."""
        with self._lock:
            now_us = self.now_us()
            tod, _mmdd, utc = self._local(now_us)
            self._tick(now_us, tod)
            view, ctx = self._compute(now_us, tick=False)
            manual = ctx["manual"]
            if self._weather_seen != self._weather_generation:
                self._weather_due_us = 0
                self._weather_retry = 60
                self._weather_seen = self._weather_generation
            city = self.weather.city
            if city is None or now_us < self._weather_due_us or \
                    (not city.enabled and not manual):
                return
            generation = self._weather_generation
            version = self.version
        sample, rc, flags, alert = self.fetcher(city, utc, version)
        ok = sample is not None
        with self._lock:
            if self._weather_seen == generation:
                if ok:
                    self.weather.data = sample
                self.weather.failed = 0 if ok else 1
                self.weather.result = rc
                self.weather.verify_flags = flags
                self.weather.alert = alert
            now_us = self.now_us()
            due = self._weather_due_us
            self._weather_due_us = now_us + (900 if ok else self._weather_retry) \
                * 1000000
            self._weather_retry = 60 if ok else min(self._weather_retry * 2, 900)


def wx_schedule(values):
    from .protocol import Schedule
    return Schedule(*[int(v) for v in values])


def _encode_panel(m):
    from .matrix import matrix_encode
    return matrix_encode(m)
