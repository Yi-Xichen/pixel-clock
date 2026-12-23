"""Port of ap/weather.h (parsing, cache rules, cycle) plus a host fetcher."""

import socket
import ssl
import urllib.error
import urllib.request
from dataclasses import dataclass

from .protocol import City

WX_HOST = "api.open-meteo.com"
WX_ENV = "pc_weather_v1"
WX_HEADER = "time,temperature_2m (°C),weather_code (wmo code),is_day ()"

# enum pc_status from clock_app.h
PC_JOINING = 0
PC_WAIT_NTP = 1
PC_SYNCED = 2
PC_SETUP = 3
PC_OFFLINE = 4

UINT32_MAX = 0xFFFFFFFF


@dataclass
class Sample:
    stamp: int = 0
    degrees: int = 0
    code: int = 0
    day: int = 0


@dataclass
class WeatherState:
    city: City = None
    data: Sample = None
    failed: int = 0
    result: int = 0
    verify_flags: int = 0
    alert: int = 0


VALID_CODES = frozenset(
    list(range(0, 4)) +
    [45, 48, 51, 53, 55, 56, 57, 61, 63, 65, 66, 67, 71, 73, 75, 77,
     80, 81, 82, 85, 86, 95, 96, 99]
)


def valid_code(c):
    return c in VALID_CODES


def _number(s, pos, digits, sign):
    negative = False
    if sign and pos < len(s) and s[pos] == "-":
        negative = True
        pos += 1
    if pos >= len(s) or not ("0" <= s[pos] <= "9"):
        return None
    start = pos
    n = 0
    while pos < len(s) and "0" <= s[pos] <= "9":
        if pos - start >= digits:
            return None
        n = n * 10 + (ord(s[pos]) - 48)
        pos += 1
    return (-n if negative else n), pos


def parse_response(s, utc):
    """Mirror wx_parse_response(): full HTTP response -> Sample or None."""
    if not (s.startswith("HTTP/1.1 200 ") or s.startswith("HTTP/1.0 200 ")):
        return None
    p = s.find("\r\n\r\n")
    if p < 0:
        return None
    q = s.find("\ntime,temperature_2m (", p + 4)
    if q < 0:
        return None
    p = q + 1
    if not s.startswith(WX_HEADER, p):
        return None
    end = p + len(WX_HEADER)
    if end < len(s) and s[end] == "\r":
        end += 1
    if end >= len(s) or s[end] != "\n":
        return None
    p = end + 1
    res = _number(s, p, 10, 0)
    if res is None:
        return None
    stamp, p = res
    if p >= len(s) or s[p] != ",":
        return None
    p += 1
    if stamp < 1 or stamp > UINT32_MAX or stamp > utc + 300 or stamp + 7200 < utc:
        return None
    neg = p < len(s) and s[p] == "-"
    res = _number(s, p, 2, 1)
    if res is None:
        return None
    deg, p = res
    if p < len(s) and s[p] == ".":
        p += 1
        if p >= len(s) or not ("0" <= s[p] <= "9"):
            return None
        if s[p] >= "5":
            deg += -1 if neg else 1
        while p < len(s) and "0" <= s[p] <= "9":
            p += 1
    if deg < -99 or deg > 99:
        return None
    if p >= len(s) or s[p] != ",":
        return None
    p += 1
    res = _number(s, p, 2, 0)
    if res is None:
        return None
    code, p = res
    if not valid_code(code):
        return None
    if p >= len(s) or s[p] != ",":
        return None
    p += 1
    if p >= len(s) or s[p] not in "01":
        return None
    day = ord(s[p]) - 48
    p += 1
    if p < len(s) and s[p] == "\r":
        p += 1
    if p + 1 != len(s) or s[p] != "\n":
        return None
    return Sample(stamp=stamp, degrees=deg, code=code, day=day)


def utc_from_sample(sample_ms, rtc_us):
    """Port of wx_utc(): UNIX seconds from the RTC sample, or 0."""
    if not sample_ms:
        return 0
    seconds = (rtc_us // 1000 + sample_ms - 1) // 1000
    offset = 2208988800 + 8 * 3600
    if seconds > offset and seconds - offset <= UINT32_MAX:
        return seconds - offset
    return 0


def quality(w, utc, net_status=PC_SYNCED):
    """Port of wx_quality(): 0 unavailable, 1 current, 2 cached."""
    t = w.data.stamp if w and w.data else 0
    if not utc or not t or (t > utc and t - utc > 300) or \
            (utc > t and utc - t > 7200):
        return 0
    cached = (w.failed or net_status not in (PC_SYNCED, PC_WAIT_NTP) or
              (utc > t and utc - t > 1800))
    return 2 if cached else 1


def phase(start_us, now_us, eligible):
    """Port of wx_phase(): 30 s clock then 20 weather steps of 250 ms.

    Returns (new_start_us, phase_number). Phase 0 means clock.
    """
    if not eligible:
        return 0, 0
    if not start_us or now_us < start_us:
        start_us = now_us
    tick = (now_us - start_us) % 35000000
    if tick < 30000000:
        return start_us, 0
    return start_us, 1 + (tick - 30000000) // 250000


def coordinate(value):
    """Mirror coordinate(): 1/10000 degree integer to decimal string."""
    v = -value if value < 0 else value
    sign = "-" if value < 0 else ""
    return "%s%d.%04d" % (sign, v // 10000, v % 10000)


def build_url(city):
    return ("https://%s/v1/forecast?latitude=%s&longitude=%s"
            "&current=temperature_2m,weather_code,is_day"
            "&timeformat=unixtime&format=csv" %
            (WX_HOST, coordinate(city.lat), coordinate(city.lon)))


def parse_http_response(text, utc):
    """Parse a body obtained by urllib through the firmware's full-response parser."""
    return parse_response("HTTP/1.1 200 OK\r\n\r\n" + text, utc)


def _result_for(exc):
    if isinstance(exc, ssl.SSLCertVerificationError):
        return -9984
    if isinstance(exc, (socket.timeout, TimeoutError)):
        return -26624
    if isinstance(exc, urllib.error.URLError):
        reason = exc.reason
        if isinstance(reason, ssl.SSLCertVerificationError):
            return -9984
        if isinstance(reason, (socket.timeout, TimeoutError)):
            return -26624
        if isinstance(reason, socket.gaierror):
            return -82
        return -68
    if isinstance(exc, socket.gaierror):
        return -82
    return -68


def fetch(city, utc, version="8.3.2", timeout=6):
    """Host-side equivalent of weather.c fetch().

    Returns (Sample or None, result_rc, verify_flags, alert).
    Only used by the simulator; never touches the real clock.
    """
    request = urllib.request.Request(build_url(city), headers={
        "User-Agent": "PixelClock/" + version,
        "Accept-Encoding": "identity",
        "Connection": "close",
    })
    try:
        with urllib.request.urlopen(request, timeout=timeout) as response:
            raw = response.read(2047)
            status = getattr(response, "status", 200)
        if status != 200:
            return None, 0, 0, 0
        text = raw.decode("utf-8")
        sample = parse_response("HTTP/1.1 200 OK\r\n\r\n" + text, utc)
        return (sample, 0, 0, 0) if sample else (None, 0, 0, 0)
    except Exception as exc:  # network failures are expected when offline
        return None, _result_for(exc), 0, 0
