"""Port of ap/art.h, ap/playback.h and ap/gallery.h player logic."""

from dataclasses import dataclass

from .matrix import MATRIX_COUNT, MATRIX_WIDTH, PC_INK_COUNT, pc_frame_palette
from .protocol import (
    PC_ALTERNATE, PC_CENTRE, PC_DIAGONAL, PC_DIRECT, PC_EDGES, PC_FROM_BOTTOM,
    PC_FROM_LEFT, PC_FROM_RIGHT, PC_FROM_TOP, PC_INTRO_MAX, PC_INTRO_PRESETS,
    PC_LOOP_FRAMES, PC_SPARKLE,
)

ART_SLOTS = 3


def art_valid(art):
    """art is a 256-char string of palette indices, or None/'' for empty."""
    if not art or len(art) != MATRIX_COUNT:
        return False
    lit = 0
    for ch in art:
        c = ord(ch) - 48
        if c < 0 or c >= PC_INK_COUNT:
            return False
        lit |= c
    return lit != 0


def art_ink(art):
    return [ord(ch) - 48 for ch in art]


def reveal_step(effect, i):
    """Port of pc_reveal_step(): first visible frame of a 32x8 reveal."""
    x = i % MATRIX_WIDTH
    y = i // MATRIX_WIDTH
    if effect == PC_CENTRE:
        return (15 - x if x < 16 else x - 16) // 2
    if effect == PC_EDGES:
        return (x if x < 16 else 31 - x) // 2
    if effect == PC_FROM_LEFT:
        return x // 4
    if effect == PC_FROM_RIGHT:
        return (31 - x) // 4
    if effect == PC_FROM_TOP:
        return y
    if effect == PC_FROM_BOTTOM:
        return 7 - y
    if effect == PC_ALTERNATE:
        return (31 - x if y & 1 else x) // 4
    if effect == PC_DIAGONAL:
        return (x + 4 * y) // 8
    if effect == PC_SPARKLE:
        v = ((i ^ (i >> 4)) * 157) & 255
        v = ((v ^ (v >> 3)) * 109) & 255
        return v >> 5
    return 0


@dataclass
class View:
    ceiling: int
    animated: bool
    preset: int
    paused: int
    intro: int
    image: list  # 256 ink ints when ceiling != 0, else None


class Player:
    """pc_player: one frame store shared by still, animated and intro playback."""

    def __init__(self):
        self.frames = [[0] * MATRIX_COUNT for _ in range(PC_LOOP_FRAMES)]
        self.started_us = 0
        self.period_us = 0
        self.ceiling = 0
        self.revision = 0
        self.frame = 0
        self.preset = 0
        self.paused = 0
        self.intro = 0

    def start(self, clip, now_us):
        """pc_player_start(): clip None means back to the clock."""
        self.preset = 0
        self.paused = 0
        self.intro = 0
        self.frame = 0
        self.started_us = now_us
        self.revision += 1
        self.period_us = clip.period_us if clip else 0
        self.ceiling = clip.ceiling if clip else 0
        if clip is not None:
            self.frames = [list(frame) for frame in clip.frames]

    def load_preset(self, presets, animated, index, now_us):
        """pc_load_preset(). Returns True when the player revision changed."""
        index %= 6
        entry = presets.get(animated, index)
        self.start(None, now_us)
        count = PC_LOOP_FRAMES if animated else 1
        if len(entry.frames) != count:
            return True
        frames = [list(frame) for frame in entry.frames]
        scale = 100
        for frame in frames:
            scale, _palette = pc_frame_palette(frame, scale)
            if not scale:
                return True
        self.frames = frames
        self.period_us = 160000 if animated else 0
        self.ceiling = scale
        self.preset = index + 1
        return True

    def play_intro(self, presets, pid, effect, art, now_us):
        """pc_play_intro(): preset ID 1..6 or album slot 7..9."""
        if not pid or pid > PC_INTRO_MAX or effect < 0 or effect >= 10:
            return
        if pid <= PC_INTRO_PRESETS:
            self.load_preset(presets, True, pid - 1, now_us)
        else:
            if not art_valid(art):
                return
            self.start(None, now_us)
            first = art_ink(art)
            self.frames = [list(first) for _ in range(PC_LOOP_FRAMES)]
            scale, _palette = pc_frame_palette(first, 100)
            self.ceiling = scale
            self.period_us = 160000
        if not self.ceiling:
            return
        if effect != PC_DIRECT:
            for i in range(MATRIX_COUNT):
                step = reveal_step(effect, i)
                for t in range(step):
                    self.frames[t][i] = 0
        self.intro = pid

    def read(self, now_us):
        """Advance the intro deadline and return the current view."""
        if (self.intro and now_us >= self.started_us and
                now_us - self.started_us >=
                self.period_us * PC_LOOP_FRAMES):
            self.start(None, now_us)
        if self.paused:
            frame = self.frame
        elif self.period_us and now_us >= self.started_us:
            frame = ((now_us - self.started_us) // self.period_us) % \
                PC_LOOP_FRAMES
        else:
            frame = 0
        self.frame = frame
        image = self.frames[frame] if self.ceiling else None
        return View(ceiling=self.ceiling, animated=self.period_us != 0,
                    preset=self.preset, paused=self.paused,
                    intro=self.intro, image=image)

    def pause(self, now_us):
        """pc_player_pause(). Ignored for static images and intros."""
        if not self.period_us or self.intro:
            return
        if self.paused:
            self.started_us = now_us - self.frame * self.period_us
        self.paused ^= 1
