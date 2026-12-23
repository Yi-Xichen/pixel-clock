"""Port of ap/matrix.h and ap/canvas.h: layout, colours, limits, glyphs.

All colour codes are (r, g, b) tuples of 0..8, the same values the firmware
puts in its GRB wire words and in the canvas preview string.
"""

MATRIX_WIDTH = 32
MATRIX_HEIGHT = 8
MATRIX_COUNT = MATRIX_WIDTH * MATRIX_HEIGHT
MATRIX_MAX_LEVEL = 8
MATRIX_BUDGET = 384
PC_CANVAS_MAX_SUM = 3 * MATRIX_COUNT

COLUMN_SNAKE = 0
ROW_SNAKE = 1
COLUMN_STRAIGHT = 2
ROW_STRAIGHT = 3

FONT_CLASSIC = 0
FONT_WIDE = 1
FONT_COUNT = 2

PC_LAYOUT = COLUMN_SNAKE


def matrix_index(layout, x, y):
    if x < 0 or y < 0 or x >= MATRIX_WIDTH or y >= MATRIX_HEIGHT:
        return MATRIX_COUNT
    if layout == COLUMN_SNAKE:
        return x * MATRIX_HEIGHT + (MATRIX_HEIGHT - 1 - y if (x & 1) else y)
    if layout == ROW_SNAKE:
        return y * MATRIX_WIDTH + (MATRIX_WIDTH - 1 - x if (y & 1) else x)
    if layout == COLUMN_STRAIGHT:
        return x * MATRIX_HEIGHT + y
    if layout == ROW_STRAIGHT:
        return y * MATRIX_WIDTH + x
    return MATRIX_COUNT


def matrix_limit(v):
    return MATRIX_MAX_LEVEL if v > MATRIX_MAX_LEVEL else v


class Panel:
    """matrix_t from the firmware."""

    def __init__(self, layout=PC_LAYOUT, brightness=100):
        self.layout = layout
        self.brightness = brightness
        self.hide_colon = 0
        self.pixels = [(0, 0, 0)] * MATRIX_COUNT

    def clear(self):
        self.hide_colon = 0
        self.pixels = [(0, 0, 0)] * MATRIX_COUNT

    def set_led(self, i, r, g, b):
        if i < MATRIX_COUNT:
            self.pixels[i] = (
                matrix_limit(r), matrix_limit(g), matrix_limit(b))

    def set_pixel(self, x, y, r, g, b):
        self.set_led(matrix_index(self.layout, x, y), r, g, b)


def matrix_component(v, percent):
    if not v or not percent:
        return 0
    level = (matrix_limit(v) * percent + 50) // 100
    return level if level else 1


def matrix_colour(p, percent):
    r = matrix_component(p[0], percent)
    g = matrix_component(p[1], percent)
    b = matrix_component(p[2], percent)
    if g == 1 and r == 1 and p[0] >= 2 * p[1]:
        r = 2
    if g == 1 and b == 1 and p[2] >= 2 * p[1]:
        b = 2
    return (r, g, b)


def matrix_cost(w):
    return w[0] + w[1] + w[2]


def matrix_encode(m):
    """Return the 256 physical RGB codes, including budget and colon rules."""
    percent = m.brightness if m.brightness <= 100 else 100
    out = [(0, 0, 0)] * MATRIX_COUNT
    while True:
        total = 0
        for i in range(MATRIX_COUNT):
            out[i] = matrix_colour(m.pixels[i], percent)
            total += matrix_cost(out[i])
        if total <= MATRIX_BUDGET or percent <= 1:
            break
        percent = ((percent - 1) // 25) * 25 if percent > 25 else 1
    if total > MATRIX_BUDGET:
        credit = 0
        for i in range(MATRIX_COUNT):
            cost = matrix_cost(out[i])
            credit += cost * MATRIX_BUDGET
            if credit >= cost * total:
                credit -= cost * total
            else:
                out[i] = (0, 0, 0)
    if m.hide_colon:
        for x in (15, 16):
            for y in (2, 4):
                i = matrix_index(m.layout, x, y)
                if i < MATRIX_COUNT:
                    out[i] = (0, 0, 0)
    return out


DIGIT_GLYPHS = (
    (0x3E, 0x41, 0x41, 0x41, 0x3E), (0x00, 0x42, 0x7F, 0x40, 0x00),
    (0x62, 0x51, 0x49, 0x49, 0x46), (0x22, 0x41, 0x49, 0x49, 0x36),
    (0x18, 0x14, 0x12, 0x7F, 0x10), (0x2F, 0x49, 0x49, 0x49, 0x31),
    (0x3E, 0x49, 0x49, 0x49, 0x32), (0x01, 0x61, 0x11, 0x09, 0x07),
    (0x36, 0x49, 0x49, 0x49, 0x36), (0x26, 0x49, 0x49, 0x49, 0x3E),
)

WIDE_DIGIT_ROWS = (
    (7, 5, 5, 5, 7), (2, 6, 2, 2, 7), (7, 1, 7, 4, 7), (7, 1, 7, 1, 7),
    (5, 5, 7, 1, 1), (7, 4, 7, 1, 7), (7, 4, 7, 5, 7), (7, 1, 2, 2, 2),
    (7, 5, 7, 5, 7), (7, 5, 7, 1, 7),
)


def matrix_digit(m, x, n):
    if n >= 10 or x > MATRIX_WIDTH - 5:
        return
    for c in range(5):
        for y in range(7):
            if DIGIT_GLYPHS[n][c] & (1 << y):
                m.set_pixel(x + c, y, 0, 2, 4)


def matrix_wide_digit(m, x, n):
    if n >= 10 or x > MATRIX_WIDTH - 6:
        return
    for y in range(5):
        for c in range(3):
            if WIDE_DIGIT_ROWS[n][y] & (4 >> c):
                m.set_pixel(x + 2 * c, 1 + y, 0, 2, 4)
                m.set_pixel(x + 2 * c + 1, 1 + y, 0, 2, 4)


def matrix_pair(m, left, right, font):
    m.clear()
    if font == FONT_WIDE:
        matrix_wide_digit(m, 1, left // 10)
        matrix_wide_digit(m, 8, left % 10)
        matrix_wide_digit(m, 18, right // 10)
        matrix_wide_digit(m, 25, right % 10)
    else:
        matrix_digit(m, 2, left // 10)
        matrix_digit(m, 8, left % 10)
        matrix_digit(m, 19, right // 10)
        matrix_digit(m, 25, right % 10)


def matrix_clock(m, seconds, font):
    matrix_pair(m, (seconds // 3600) % 24, (seconds // 60) % 60, font)
    for x in (15, 16):
        m.set_pixel(x, 2, 4, 1, 0)
        m.set_pixel(x, 4, 4, 1, 0)
    m.hide_colon = seconds & 1


# ap/canvas.h web palette: ink -> (full, minimum) RGB codes.
PC_INKS = (
    ((0, 0, 0), (0, 0, 0)),    # erase
    ((8, 0, 0), (1, 0, 0)),    # red
    ((8, 3, 0), (2, 1, 0)),    # orange
    ((6, 6, 0), (1, 1, 0)),    # yellow
    ((0, 8, 0), (0, 1, 0)),    # green
    ((0, 6, 6), (0, 1, 1)),    # cyan
    ((0, 0, 8), (0, 0, 1)),    # blue
    ((6, 0, 8), (1, 0, 1)),    # purple
    ((6, 6, 6), (1, 1, 1)),    # white
)
PC_INK_COUNT = len(PC_INKS)
PC_INK_NAMES = ("erase", "red", "orange", "yellow", "green", "cyan", "blue",
                "purple", "white")


def pc_ink_level(full, minimum, percent):
    if not percent:
        return 0
    level = matrix_limit(full) * percent // 100
    return minimum if level < minimum else level


def pc_frame_palette(drawing, percent):
    """Return (scale, palette). scale is the accepted percent, or 0 on error.

    Mirrors pc_frame_palette() in ap/canvas.h byte for byte, including the
    descending search for the largest scale inside MATRIX_BUDGET.
    """
    counts = [0] * PC_INK_COUNT
    for ink in drawing:
        if ink >= PC_INK_COUNT:
            return 0, None
        counts[ink] += 1
    if percent > 100:
        percent = 100
    while True:
        total = 0
        palette = []
        for i in range(PC_INK_COUNT):
            full, minimum = PC_INKS[i]
            r = pc_ink_level(full[0], minimum[0], percent)
            g = pc_ink_level(full[1], minimum[1], percent)
            b = pc_ink_level(full[2], minimum[2], percent)
            palette.append((r, g, b))
            total += counts[i] * (r + g + b)
        if total <= MATRIX_BUDGET or percent <= 1:
            if total > PC_CANVAS_MAX_SUM:
                return 0, None
            return percent, palette
        percent -= 1


def pc_encode_drawing(panel, drawing):
    scale, palette = pc_frame_palette(drawing, panel.brightness)
    if not scale:
        return [(0, 0, 0)] * MATRIX_COUNT
    if panel.layout not in (COLUMN_SNAKE, ROW_SNAKE, COLUMN_STRAIGHT,
                            ROW_STRAIGHT):
        return [(0, 0, 0)] * MATRIX_COUNT
    out = [(0, 0, 0)] * MATRIX_COUNT
    for y in range(MATRIX_HEIGHT):
        for x in range(MATRIX_WIDTH):
            ink = drawing[y * MATRIX_WIDTH + x]
            index = matrix_index(panel.layout, x, y)
            if index >= MATRIX_COUNT:
                return [(0, 0, 0)] * MATRIX_COUNT
            out[index] = palette[ink]
    return out


def preview_string(frame):
    """Row-major RGB hex digits exactly as pc_preview() emits them."""
    digits = "0123456789abcdef"
    parts = []
    for y in range(MATRIX_HEIGHT):
        for x in range(MATRIX_WIDTH):
            r, g, b = frame[matrix_index(PC_LAYOUT, x, y)]
            parts.append(digits[r & 15])
            parts.append(digits[g & 15])
            parts.append(digits[b & 15])
    return "".join(parts)
