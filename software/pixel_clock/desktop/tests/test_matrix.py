import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from pixelclock_desktop import matrix as M
from pixelclock_desktop import render as R


def wire_cost(w):
    return w[0] + w[1] + w[2]


class MatrixTests(unittest.TestCase):
    def test_mapping(self):
        for layout in range(4):
            seen = set()
            self.assertEqual(M.matrix_index(layout, 0, 0), 0)
            for y in range(8):
                for x in range(32):
                    pos = M.matrix_index(layout, x, y)
                    self.assertTrue(0 <= pos < 256)
                    seen.add(pos)
            self.assertEqual(len(seen), 256)
            self.assertEqual(M.matrix_index(layout, 32, 0), 256)
            self.assertEqual(M.matrix_index(layout, 0, 8), 256)
        self.assertEqual(M.matrix_index(M.COLUMN_SNAKE, 1, 7), 8)
        self.assertEqual(M.matrix_index(M.ROW_SNAKE, 31, 1), 32)
        self.assertEqual(M.matrix_index(M.COLUMN_STRAIGHT, 1, 0), 8)
        self.assertEqual(M.matrix_index(M.ROW_STRAIGHT, 0, 1), 32)

    def test_encode_limits(self):
        p = M.Panel(M.COLUMN_SNAKE, 100)
        p.set_pixel(32, 0, 255, 255, 255)
        p.set_pixel(0, 8, 255, 255, 255)
        p.set_led(256, 255, 255, 255)
        self.assertEqual(sum(wire_cost(w) for w in M.matrix_encode(p)), 0)
        p.set_pixel(1, 7, 255, 4, 2)
        out = M.matrix_encode(p)
        self.assertEqual(sum(wire_cost(w) for w in out), 14)
        self.assertEqual(out[8], (8, 4, 2))
        p.brightness = 50
        out = M.matrix_encode(p)
        self.assertEqual(sum(wire_cost(w) for w in out), 7)
        self.assertEqual(out[8], (4, 2, 1))
        for i in range(256):
            p.set_led(i, 255, 255, 255)
        p.brightness = 200
        out = M.matrix_encode(p)
        self.assertEqual(sum(wire_cost(w) for w in out), M.MATRIX_BUDGET)
        p.brightness = 0
        self.assertEqual(sum(wire_cost(w) for w in M.matrix_encode(p)), 0)

    def test_clock_budget_and_colon(self):
        p = M.Panel(M.COLUMN_SNAKE, 100)
        for font in range(2):
            for minute in range(1440):
                M.matrix_clock(p, minute * 60, font)
                out = M.matrix_encode(p)
                total = sum(wire_cost(w) for w in out)
                self.assertTrue(0 < total <= M.MATRIX_BUDGET)
                self.assertNotEqual(
                    out[M.matrix_index(p.layout, 15, 2)], (0, 0, 0))
                M.matrix_clock(p, minute * 60 + 1, font)
                out = M.matrix_encode(p)
                self.assertEqual(
                    out[M.matrix_index(p.layout, 15, 2)], (0, 0, 0))

    def test_wide_digits_are_doubled_columns(self):
        p = M.Panel(M.COLUMN_SNAKE, 100)
        for digit in range(10):
            p.clear()
            M.matrix_wide_digit(p, 0, digit)
            lit = 0
            for y in range(8):
                for x in range(0, 32, 2):
                    a = p.pixels[M.matrix_index(p.layout, x, y)]
                    b = p.pixels[M.matrix_index(p.layout, x + 1, y)]
                    self.assertEqual(a[2], b[2])
                    if a[2]:
                        self.assertTrue(1 <= y <= 5)
                        lit += 1
            self.assertGreaterEqual(lit, 7)


class CanvasTests(unittest.TestCase):
    EXPECTED = ((0, 0, 0), (1, 0, 0), (2, 1, 0), (1, 1, 0), (0, 1, 0),
                (0, 1, 1), (0, 0, 1), (1, 0, 1), (1, 1, 1))

    def test_solid_colors(self):
        p = M.Panel(M.COLUMN_SNAKE, 100)
        for ink, expected in enumerate(self.EXPECTED):
            out = M.pc_encode_drawing(p, [ink] * 256)
            for w in out:
                self.assertEqual(w, expected)
        p.brightness = 0
        out = M.pc_encode_drawing(p, [8] * 256)
        self.assertTrue(all(w == (0, 0, 0) for w in out))
        p.brightness = 100
        self.assertTrue(all(w == (0, 0, 0)
                            for w in M.pc_encode_drawing(p, [9] + [1] * 255)))

    def test_mixed_colors(self):
        p = M.Panel(M.COLUMN_SNAKE, 100)
        for size in range(1, 257):
            drawing = [0] * 256
            for i in range(size):
                drawing[i] = 1 + i % 8
            out = M.pc_encode_drawing(p, drawing)
            seen = {}
            total = 0
            minimum = 0
            for i in range(256):
                ink = drawing[i]
                index = M.matrix_index(p.layout, i % 32, i // 32)
                code = out[index]
                if not ink:
                    self.assertEqual(code, (0, 0, 0))
                    continue
                self.assertNotEqual(code, (0, 0, 0))
                if ink in seen:
                    self.assertEqual(code, seen[ink])
                seen[ink] = code
                low = M.PC_INKS[ink][1]
                minimum += sum(low)
                total += sum(code)
            self.assertLessEqual(total, M.PC_CANVAS_MAX_SUM)
            self.assertTrue(total <= M.MATRIX_BUDGET or total == minimum)

    def test_four_corners(self):
        drawing = [0] * 256
        drawing[0] = 1
        drawing[31] = 4
        drawing[224] = 6
        drawing[255] = 8
        p = M.Panel(M.COLUMN_SNAKE, 100)
        out = M.pc_encode_drawing(p, drawing)
        self.assertEqual(out[0], (8, 0, 0))
        self.assertEqual(out[255], (0, 8, 0))
        self.assertEqual(out[7], (0, 0, 8))
        self.assertEqual(out[248], (6, 6, 6))
        for i in range(256):
            if i not in (0, 7, 248, 255):
                self.assertEqual(out[i], (0, 0, 0))

    def test_preview_format(self):
        p = M.Panel(M.COLUMN_SNAKE, 100)
        out = M.pc_encode_drawing(p, [1] * 256)
        s = M.preview_string(out)
        self.assertEqual(len(s), 768)
        self.assertEqual(s[:3], "100")
        self.assertEqual(M.preview_string([(0, 0, 0)] * 256), "0" * 768)


class WeatherRenderTests(unittest.TestCase):
    def test_weather_draw_budget(self):
        from pixelclock_desktop.weather import Sample, valid_code
        p = M.Panel(M.COLUMN_SNAKE, 25)
        for code in range(100):
            if not valid_code(code):
                continue
            for day in (0, 1):
                for temp in (-99, -10, -1, 0, 9, 10, 88, 99):
                    for brightness in (25, 50, 75, 100):
                        for f in range(4):
                            p.brightness = brightness
                            p.hide_colon = 1
                            R.wx_draw(p, Sample(1, temp, code, day), f, 1 + f % 2)
                            self.assertEqual(p.hide_colon, 0)
                            out = M.matrix_encode(p)
                            total = 0
                            icon = 0
                            for j, w in enumerate(out):
                                self.assertTrue(all(0 <= c <= 8 for c in w))
                                total += wire_cost(w)
                                if j < 64 and w != (0, 0, 0):
                                    icon += 1
                            self.assertTrue(icon > 0)
                            self.assertLessEqual(total, M.MATRIX_BUDGET)
                            self.assertEqual(
                                out[M.matrix_index(p.layout, 31, 7)] != (0, 0, 0),
                                bool(f % 2))
                            if temp < 0:
                                x = 8 if temp <= -10 else 14
                                self.assertNotEqual(
                                    out[M.matrix_index(p.layout, x, 3)], (0, 0, 0))

    def test_placeholder(self):
        p = M.Panel(M.COLUMN_SNAKE, 100)
        R.wx_placeholder(p)
        out = M.matrix_encode(p)
        self.assertTrue(any(w != (0, 0, 0) for w in out))


if __name__ == "__main__":
    unittest.main()
