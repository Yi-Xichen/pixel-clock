"""Generate pixelclock.ico for the Windows shortcut (no third-party packages)."""

import math
import struct
import zlib
from pathlib import Path

SIZES = (16, 32, 48, 64, 256)
SS = 4  # supersampling factor


def _png(width, height, rgba):
    def chunk(tag, data):
        body = tag + data
        return (struct.pack(">I", len(data)) + body +
                struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF))

    raw = bytearray()
    for y in range(height):
        raw.append(0)
        raw.extend(rgba[y * width * 4:(y + 1) * width * 4])
    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes(raw), 9)) +
            chunk(b"IEND", b""))


def _mix(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(len(a)))


def _segment(x, y, ax, ay, bx, by):
    dx, dy = bx - ax, by - ay
    length2 = dx * dx + dy * dy
    t = 0.0 if not length2 else max(0.0, min(1.0, ((x - ax) * dx + (y - ay) * dy) / length2))
    px, py = ax + t * dx, ay + t * dy
    return math.hypot(x - px, y - py)


def sample(u, v):
    """Return RGBA for a point where u, v are in [-1, 1]."""
    # Rounded square background
    q = 0.88
    r = 0.24
    ax, ay = abs(u) - (q - r), abs(v) - (q - r)
    outside = math.hypot(max(ax, 0.0), max(ay, 0.0)) + min(max(ax, ay), 0.0) - r
    if outside > 0:
        return (0, 0, 0, 0)
    bg = _mix((22, 34, 48), (10, 17, 26), (v + 1) / 2)
    if outside > -0.04:
        bg = _mix((38, 51, 66), bg, (-outside) / 0.04)
    rho = math.hypot(u, v)
    # clock face fill
    if rho < 0.80:
        bg = _mix(bg, (16, 28, 40), 0.75)
    if 0.70 <= rho <= 0.775:
        return (101, 235, 197, 255)
    # tick marks
    for angle in range(0, 360, 90):
        rad = math.radians(angle - 90)
        tx, ty = math.cos(rad) * 0.60, math.sin(rad) * 0.60
        if math.hypot(u - tx, v - ty) < 0.075:
            return (101, 235, 197, 255)
    # hands: minute straight up, hour toward lower right
    if _segment(u, v, 0.0, 0.0, 0.0, -0.48) < 0.085:
        return (234, 241, 248, 255)
    hx, hy = math.cos(math.radians(55)) * 0.36, math.sin(math.radians(55)) * 0.36
    if _segment(u, v, 0.0, 0.0, hx, hy) < 0.095:
        return (234, 241, 248, 255)
    if rho < 0.115:
        return (255, 180, 84, 255)
    return bg + (255,)


def render(size):
    big = size * SS
    pixels = []
    for y in range(size):
        for x in range(size):
            acc = [0, 0, 0, 0]
            for sy in range(SS):
                for sx in range(SS):
                    u = ((x * SS + sx + 0.5) / big) * 2 - 1
                    v = ((y * SS + sy + 0.5) / big) * 2 - 1
                    rgba = sample(u, v)
                    a = rgba[3]
                    for k in range(3):
                        acc[k] += rgba[k] * a
                    acc[3] += a
            a = acc[3] / (SS * SS)
            if a:
                rgb = [int(round(acc[k] / acc[3])) for k in range(3)]
            else:
                rgb = [0, 0, 0]
            pixels.extend(rgb + [int(round(a))])
    return bytes(pixels)


def build_ico(path):
    images = [(size, _png(size, size, render(size))) for size in SIZES]
    header = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    entries = b""
    data = b""
    for size, png in images:
        dim = 0 if size >= 256 else size
        entries += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32,
                               len(png), offset)
        offset += len(png)
        data += png
    Path(path).write_bytes(header + entries + data)


if __name__ == "__main__":
    out = Path(__file__).resolve().parent / "pixelclock_desktop/assets/pixelclock.ico"
    build_ico(out)
    print("wrote", out, out.stat().st_size, "bytes")
