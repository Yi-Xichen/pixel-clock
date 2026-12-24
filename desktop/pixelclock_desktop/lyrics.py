"""LRC lyric parsing and time-based lookup for the desktop player."""
from bisect import bisect_right
from dataclasses import dataclass
import re
from typing import Iterable


_TIME_TAG = re.compile(r"\[(\d+):(\d{1,2})(?:[.:](\d{1,3}))?\]")
_META_TAG = re.compile(r"\[([A-Za-z]+):([^\]]*)\]")


@dataclass(frozen=True)
class LyricLine:
    """One displayed lyric line at an absolute playback time."""

    time: float
    text: str


@dataclass(frozen=True)
class LyricPoint:
    """A timeline lookup result with neighboring lines."""

    index: int
    current: LyricLine | None
    previous: LyricLine | None
    next: LyricLine | None


def decode_lrc(data):
    """Decode UTF-8, UTF-16, GB18030 or GBK lyric bytes."""
    if isinstance(data, str):
        return data
    if not isinstance(data, (bytes, bytearray, memoryview)):
        raise TypeError("歌词内容必须是文本或字节")
    raw = bytes(data)
    for encoding in ("utf-8-sig", "utf-16", "gb18030", "gbk"):
        try:
            return raw.decode(encoding)
        except UnicodeDecodeError:
            continue
    return raw.decode("utf-8", errors="replace")


def _fraction(value):
    if not value:
        return 0.0
    return int(value) / (10 ** len(value))


def _timestamp(minutes, seconds, fraction):
    return int(minutes) * 60 + int(seconds) + _fraction(fraction)


def parse_lrc(data, *, offset=0.0):
    """Parse LRC text and return sorted LyricLine objects.

    Multiple timestamps on one line create multiple entries. An offset tag is
    measured in milliseconds and is added to the supplied offset.
    """
    text = decode_lrc(data)
    entries = []
    document_offset = 0.0
    order = 0
    for raw in text.splitlines():
        tags = list(_TIME_TAG.finditer(raw))
        if not tags:
            meta = _META_TAG.fullmatch(raw.strip())
            if meta and meta.group(1).lower() == "offset":
                try:
                    document_offset = float(meta.group(2).strip()) / 1000
                except ValueError:
                    pass
            continue
        lyric = _TIME_TAG.sub("", raw).strip()
        for tag in tags:
            entries.append((_timestamp(tag.group(1), tag.group(2), tag.group(3)),
                            lyric, order))
            order += 1
    shift = float(offset) + document_offset
    lines = [LyricLine(max(0.0, time + shift), lyric)
             for time, lyric, _ in entries if lyric]
    lines.sort(key=lambda item: item.time)
    result = []
    seen = set()
    for line in lines:
        key = (round(line.time, 6), line.text)
        if key in seen:
            continue
        seen.add(key)
        result.append(line)
    return result


class LyricTimeline:
    """Find the active lyric and neighboring lines for an audio position."""

    def __init__(self, lines: Iterable[LyricLine] = ()):
        self.lines = tuple(lines)
        self.times = tuple(line.time for line in self.lines)

    @classmethod
    def from_lrc(cls, data, *, offset=0.0):
        return cls(parse_lrc(data, offset=offset))

    def at(self, seconds):
        position = max(0.0, float(seconds))
        index = bisect_right(self.times, position) - 1
        current = self.lines[index] if index >= 0 else None
        previous = self.lines[index - 1] if index > 0 else None
        following = self.lines[index + 1] if index + 1 < len(self.lines) else None
        return LyricPoint(index, current, previous, following)

    def to_dicts(self):
        return [{"time": line.time, "text": line.text} for line in self.lines]
