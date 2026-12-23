"""Port of ap/weather_draw.h and pc_render() from ap/ap_main.c."""

from .matrix import (
    MATRIX_COUNT, Panel, matrix_clock, matrix_digit, matrix_encode,
    matrix_pair, preview_string,
)

# tints[] from ap_main.c; index 0 means "no tint override".
TINTS = (
    (0, 2, 4), (4, 0, 0), (4, 2, 0), (0, 4, 0), (0, 0, 4), (3, 0, 4),
    (4, 4, 4),
)


def wx_placeholder(m):
    """Missing or expired data: a question mark and two dashes."""
    question = (2, 1, 0x51, 9, 6)
    m.clear()
    for x in range(5):
        for y in range(7):
            if question[x] & (1 << y):
                m.set_pixel(2 + x, y, 4, 2, 0)
    for x in range(4):
        m.set_pixel(12 + x, 3, 0, 2, 4)
        m.set_pixel(19 + x, 3, 0, 2, 4)


def wx_draw(m, w, frame, quality):
    """Port of wx_draw(): weather icon, integer temperature and status dot."""
    m.clear()
    c = w.code
    f = frame % 4
    v = -w.degrees if w.degrees < 0 else w.degrees
    if v >= 10:
        matrix_digit(m, 12, v // 10)
    matrix_digit(m, 18, v % 10)
    if w.degrees < 0:
        x = 8 if v >= 10 else 14
        for i in range(3):
            m.set_pixel(x + i, 3, 0, 2, 4)
    unit = (3, 3, 0, 0x3E, 0x41, 0x41, 0x41, 0x22)
    for x in range(8):
        for y in range(7):
            if unit[x] & (1 << y):
                m.set_pixel(24 + x, y, 0, 2, 4)
    if c <= 1:
        sun = (0x08, 0x22, 0x1C, 0x5D, 0x1C, 0x22, 0x08)
        moon = (0x1C, 0x3E, 0x7F, 0x63, 0x61, 0x30, 0x10)
        for x in range(7):
            for y in range(7):
                if w.day and (sun[x] & (1 << y)):
                    core = 2 <= x <= 4 and 2 <= y <= 4
                    if core or ((x + y + f // 2) & 1):
                        m.set_pixel(x, y, 4, 2 if core else 1, 0)
                elif not w.day and (moon[x] & (1 << y)):
                    m.set_pixel(x, y, 2, 2, 3)
        if not w.day:
            m.set_pixel(5, 1, 0, 2 if f < 2 else 1, 4 if f < 2 else 1)
    elif c == 45 or c == 48:
        for y in range(1, 6, 2):
            for x in range(6):
                m.set_pixel(x + ((y // 2 + f // 2) & 1), y, 1, 2, 2)
    else:
        cloud = (12, 14, 15, 15, 14, 12, 8)
        shift = f // 2 if c <= 3 else 0
        for x in range(7):
            for y in range(4):
                if cloud[x] & (1 << y):
                    m.set_pixel(x + shift, y + (2 if c <= 3 else 0), 2, 2, 3)
        if c == 2:
            for x in range(1, 4):
                m.set_pixel(x, 1, 4, 2, 0)
        if c >= 95:
            m.set_pixel(4, 4, 4, 2, 0)
            m.set_pixel(3, 5, 4, 2, 0)
            if f < 2:
                m.set_pixel(4, 5, 4, 2, 0)
                m.set_pixel(3, 6, 4, 2, 0)
        elif c > 3:
            snow = (71 <= c <= 77) or c == 85 or c == 86
            for i in range(3):
                y = 4 + (i * 3 + f) % 4
                if snow:
                    m.set_pixel(2 * i + 1 + (y & 1), y, 2, 2, 3)
                else:
                    m.set_pixel(2 * i + 1, y, 0, 1, 4)
    if quality == 2:
        m.set_pixel(31, 7, 4, 1, 0)


def render_clock(m, options, sec, mmdd, date_mode):
    """pc_render() for a synchronized device without setup/status dots."""
    if date_mode:
        matrix_pair(m, mmdd // 100, mmdd % 100, options["font"])
        for x in (15, 16):
            m.set_pixel(x, 3, 4, 1, 0)
    else:
        if options["h12"]:
            sec = ((sec // 3600 + 11) % 12 + 1) * 3600 + sec % 3600
        matrix_clock(m, sec, options["font"])
        if not options["blink"]:
            m.hide_colon = 0
    if options["tint"]:
        tint = TINTS[options["tint"]]
        for i in range(MATRIX_COUNT):
            if m.pixels[i][2]:
                m.pixels[i] = tint


def encoded_preview(m):
    return preview_string(matrix_encode(m))
