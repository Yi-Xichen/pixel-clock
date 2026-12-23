"""Wire protocol of /draw, ported from control.h, canvas.h and playback.h.

The desktop software speaks the same form-encoded protocol as the firmware
so the original canvas.html can be used without modification.
"""

import json
from dataclasses import dataclass, field
from typing import Optional

from .matrix import MATRIX_COUNT, PC_INK_COUNT, pc_frame_palette

# enum pc_field (ap/control.h)
PC_NONE = 0
PC_FONT = 1
PC_TINT = 2
PC_LEVEL = 3
PC_H12 = 4
PC_BLINK = 5
PC_POWER = 6
PC_MODE = 7
PC_PAUSE = 8
PC_NEXT = 9
PC_SCHEDULE = 10
PC_STORE = 11
PC_ERASE = 12
PC_BOOT = 13
PC_INTRO = 14
PC_WEATHER = 15

# enum pc_mode
PC_CLOCK = 0
PC_DATE = 1
PC_STILL = 2
PC_MOTION = 3
PC_WEATHER_MODE = 4

PC_ART_SLOTS = 3
PC_INTRO_PRESETS = 6
PC_INTRO_MAX = PC_INTRO_PRESETS + PC_ART_SLOTS
PC_LOOP_FRAMES = 16
PC_MAX_FORM = 6 + PC_LOOP_FRAMES * MATRIX_COUNT  # 4102

# enum pc_effect
PC_DIRECT = 0
PC_CENTRE = 1
PC_EDGES = 2
PC_FROM_LEFT = 3
PC_FROM_RIGHT = 4
PC_FROM_TOP = 5
PC_FROM_BOTTOM = 6
PC_ALTERNATE = 7
PC_DIAGONAL = 8
PC_SPARKLE = 9
PC_EFFECT_COUNT = 10

EFFECT_NAMES = (
    "直接显示", "中心展开", "两侧合拢", "从左向右", "从右向左",
    "从上向下", "从下向上", "交错拉开", "斜向扫入", "星点浮现",
)

PERIODS_US = (250000, 160000, 125000)


@dataclass(frozen=True)
class Schedule:
    version: int
    enabled: int
    off_h: int
    off_m: int
    wake_h: int
    wake_m: int

    def off_minute(self):
        return self.off_h * 60 + self.off_m

    def wake_minute(self):
        return self.wake_h * 60 + self.wake_m


def default_plan():
    return Schedule(1, 0, 23, 0, 7, 0)


def valid_plan(p):
    return (p.version == 1 and 0 <= p.enabled <= 1 and
            0 <= p.off_h < 24 and 0 <= p.wake_h < 24 and
            0 <= p.off_m < 60 and 0 <= p.wake_m < 60 and
            p.off_minute() != p.wake_minute())


@dataclass(frozen=True)
class City:
    lat: int
    lon: int
    enabled: int
    name: str  # lowercase UTF-8 hex, 2..96 chars
    version: int = 1


@dataclass
class Command:
    field: int = PC_NONE
    value: int = 0
    effect: int = 0
    plan: Optional[Schedule] = None
    text: str = ""  # raw city wire for PC_WEATHER, pixels for PC_STORE


@dataclass
class Clip:
    frames: list  # list of 256-int lists
    period_us: int
    ceiling: int
    pixels: str = ""


def default_effect(pid):
    return PC_CENTRE if pid > PC_INTRO_PRESETS else PC_DIRECT


def _parse_number(p, pos, max_digits, sign):
    negative = False
    if sign and pos < len(p) and p[pos] == "-":
        negative = True
        pos += 1
    start = pos
    n = 0
    while pos < len(p) and "0" <= p[pos] <= "9":
        if pos - start >= max_digits:
            return None
        n = n * 10 + (ord(p[pos]) - 48)
        pos += 1
    if pos == start:
        return None
    return (-n if negative else n), pos


def valid_city(c):
    if c.version != 1 or c.enabled not in (0, 1):
        return False
    if c.lat < -900000 or c.lat > 900000:
        return False
    if c.lon < -1800000 or c.lon > 1800000:
        return False
    name = c.name
    if len(name) < 2 or len(name) > 96 or len(name) % 2:
        return False
    return all("0" <= ch <= "9" or "a" <= ch <= "f" for ch in name)


def parse_city(wire):
    """Mirror wx_parse_city(); return City or None."""
    if len(wire) < 2 or wire[0] not in "01" or wire[1] != ",":
        return None
    enabled = ord(wire[0]) - 48
    pos = 2
    lat_res = _parse_number(wire, pos, 7, True)
    if lat_res is None:
        return None
    lat, pos = lat_res
    if pos >= len(wire) or wire[pos] != ",":
        return None
    pos += 1
    lon_res = _parse_number(wire, pos, 7, True)
    if lon_res is None:
        return None
    lon, pos = lon_res
    if pos >= len(wire) or wire[pos] != ",":
        return None
    name = wire[pos + 1:]
    if len(name) > 96:
        return None
    city = City(lon=lon, lat=lat, enabled=enabled, name=name)
    return city if valid_city(city) else None


def valid_pixels(pixels):
    """True if pixels is a non-blank 256-char palette-index drawing."""
    if len(pixels) != MATRIX_COUNT:
        return False
    lit = 0
    for ch in pixels:
        c = ord(ch) - 48
        if c < 0 or c >= PC_INK_COUNT:
            return False
        lit |= c
    return lit != 0


def parse_command(body):
    """Mirror pc_parse_command(); returns Command with field PC_NONE if invalid."""
    if body.startswith("weather="):
        wire = body[8:]
        if parse_city(wire) is None:
            return Command()
        return Command(PC_WEATHER, text=wire)

    if body.startswith("boot=") or body.startswith("intro="):
        is_boot = body[0] == "b"
        field_id = PC_BOOT if is_boot else PC_INTRO
        v = body[5:] if is_boot else body[6:]
        if not v or not ("0" <= v[0] <= "9"):
            return Command()
        pid = ord(v[0]) - 48
        if pid > PC_INTRO_MAX:
            return Command()
        effect = default_effect(pid)
        if len(v) > 1:
            if not v[1:].startswith("&effect=") or len(v) != 10:
                return Command()
            if not ("0" <= v[9] <= "9") or ord(v[9]) - 48 >= PC_EFFECT_COUNT:
                return Command()
            effect = ord(v[9]) - 48
        return Command(field_id, value=pid, effect=effect)

    if body.startswith("store=") or body.startswith("erase="):
        if len(body) < 7 or not ("1" <= body[6] <= "3"):
            return Command()
        slot = ord(body[6]) - 49
        if body[0] == "e":
            if len(body) != 7:
                return Command()
            return Command(PC_ERASE, value=slot)
        pixels = body[7:]
        if len(pixels) != MATRIX_COUNT or not valid_pixels(pixels):
            return Command()
        return Command(PC_STORE, value=slot, text=pixels)

    if body.startswith("schedule="):
        p = body[9:]
        if len(p) != 9 or not all("0" <= ch <= "9" for ch in p):
            return Command()
        plan = Schedule(1, ord(p[0]) - 48,
                        int(p[1:3]), int(p[3:5]), int(p[5:7]), int(p[7:9]))
        if not valid_plan(plan):
            return Command()
        return Command(PC_SCHEDULE, plan=plan)

    for value, name in enumerate(("clock", "date", "still", "motion",
                                  "weather")):
        if body == "mode=" + name:
            return Command(PC_MODE, value=value)

    fields = (("font=", PC_FONT, 1), ("tint=", PC_TINT, 6),
              ("level=", PC_LEVEL, 3), ("h12=", PC_H12, 1),
              ("blink=", PC_BLINK, 1), ("power=", PC_POWER, 1),
              ("pause=", PC_PAUSE, 1), ("next=", PC_NEXT, 0))
    for prefix, field_id, maximum in fields:
        if body.startswith(prefix) and len(body) == len(prefix) + 1:
            ch = body[len(prefix)]
            if "0" <= ch <= str(maximum):
                return Command(field_id, value=ord(ch) - 48)
    return Command()


def _decode_drawing(pixels):
    if len(pixels) != MATRIX_COUNT:
        return None
    ink = []
    for ch in pixels:
        c = ord(ch) - 48
        if c < 0 or c >= PC_INK_COUNT:
            return None
        ink.append(c)
    return ink


def parse_clip(body, n=None):
    """Mirror pc_parse_clip(); return Clip or None."""
    n = len(body) if n is None else n
    if n == 7 + MATRIX_COUNT and body.startswith("pixels="):
        ink = _decode_drawing(body[7:])
        if ink is None:
            return None
        return Clip(frames=[ink], period_us=0, ceiling=100, pixels=body[7:])
    if (n != PC_MAX_FORM or not body.startswith("loop=") or
            len(body) < 6 or body[5] not in "123"):
        return None
    pixels = body[6:]
    scale = 100
    frames = []
    for i in range(PC_LOOP_FRAMES):
        ink = _decode_drawing(pixels[i * MATRIX_COUNT:(i + 1) * MATRIX_COUNT])
        if ink is None:
            return None
        scale, _palette = pc_frame_palette(ink, scale)
        if not scale:
            return None
        frames.append(ink)
    return Clip(frames=frames, period_us=PERIODS_US[ord(body[5]) - 49],
                ceiling=scale, pixels=pixels)


def album_json(album):
    """Mirror pc_album_json(): JSON array of three 256-char or empty strings."""
    return json.dumps([slot if slot else "" for slot in album],
                      separators=(",", ":"))
