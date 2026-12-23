"""Read the firmware's built-in presets and version from the C headers."""

import re

from . import paths

PC_PRESETS = 6
PC_LOOP_FRAMES = 16
MATRIX_COUNT = 256

_PRESET_NAMES = (
    "怦然心动", "云上彩虹", "星际火箭", "海底漫游", "音乐频谱", "HELLO",
)
_ANIMATED_NAMES = (
    "心跳脉冲", "星际巡航", "珊瑚小鱼", "律动音柱", "夏夜烟花", "彩虹双波",
)


def preset_names(animated):
    """Names in the same order as the firmware gallery IDs."""
    return _ANIMATED_NAMES if animated else _PRESET_NAMES


def _strip_comments(text):
    return re.sub(r"/\*.*?\*/", "", text, flags=re.S)


def _int_array(text, name):
    match = re.search(name + r"\[\]\s*=\s*\{([^}]*)\}", text)
    if not match:
        raise ValueError("%s array not found in presets.h" % name)
    return [int(tok) for tok in re.findall(r"\d+", match.group(1))]


class Preset:
    """One gallery entry: 1 frame (static) or 16 frames (animated)."""

    def __init__(self, index, frames):
        self.index = index
        self.frames = frames

    @property
    def animated(self):
        return len(self.frames) > 1


class Presets:
    def __init__(self, entries):
        self.entries = entries

    def __len__(self):
        return len(self.entries)

    def get(self, animated, index):
        """Mirror pc_load_preset(): index is taken modulo PC_PRESETS."""
        index %= PC_PRESETS
        pid = index + (PC_PRESETS if animated else 0)
        if pid >= len(self.entries):
            raise IndexError(pid)
        return self.entries[pid]

    def by_intro_id(self, pid):
        entry = self.entries[pid - 1]
        return entry


def load_presets(path=None):
    text = _strip_comments((path or paths.PRESETS_H).read_text("utf-8"))
    runs = _int_array(text, "pc_runs")
    offsets = _int_array(text, "pc_offsets")
    if len(offsets) != 2 * PC_PRESETS + 1:
        raise ValueError("unexpected pc_offsets length %d" % len(offsets))
    entries = []
    for pid in range(len(offsets) - 1):
        animated = pid >= PC_PRESETS
        count = PC_LOOP_FRAMES if animated else 1
        frames = [[0] * MATRIX_COUNT for _ in range(count)]
        pos = 0
        for i in range(offsets[pid], offsets[pid + 1]):
            run = 1 + (runs[i] >> 4)
            ink = runs[i] & 15
            if ink >= 9 or pos + run > count * MATRIX_COUNT:
                raise ValueError("preset %d is malformed" % pid)
            for _ in range(run):
                frames[pos // MATRIX_COUNT][pos % MATRIX_COUNT] = ink
                pos += 1
        if pos != count * MATRIX_COUNT:
            raise ValueError("preset %d has %d pixels, wanted %d" %
                             (pid, pos, count * MATRIX_COUNT))
        entries.append(Preset(pid, frames))
    return Presets(entries)


def load_version():
    """PC_VERSION from ap/control.h, with the header's value as fallback."""
    try:
        text = paths.CONTROL_H.read_text("utf-8")
        match = re.search(r'#define\s+PC_VERSION\s+"([^"]+)"', text)
        if match:
            return match.group(1)
    except OSError:
        pass
    return "8.3.2"
