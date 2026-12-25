import unittest
import time
from unittest.mock import patch

from pixelclock_desktop.lyrics_matrix import columns, render
from pixelclock_desktop import Simulator


class LyricsMatrixTests(unittest.TestCase):
    def test_empty_text_is_blank(self):
        self.assertEqual(render(""), [0] * 256)

    def test_ascii_text_has_5x7_glyph_columns(self):
        self.assertEqual(len(columns("A")), 5)
        frame = render("A")
        self.assertEqual(len(frame), 256)
        self.assertEqual(frame[:32], [0]*14 + [8]*3 + [0]*15)
        self.assertEqual(frame, render("a", 9))
        self.assertEqual(frame[-32:], [0]*32)
        self.assertGreater(sum(value > 0 for value in frame), 10)

    def test_long_text_scroll_changes_frame(self):
        first = render("THE PIXEL CLOCK", 0)
        second = render("THE PIXEL CLOCK", 1)
        self.assertNotEqual(first, second)
        self.assertEqual(render("THE PIXEL CLOCK", 2, 2), render("THE PIXEL CLOCK", 20))

    def test_pinyin_and_romanized_input(self):
        with patch.dict("sys.modules", {"pypinyin": type("Pinyin", (), {
            "lazy_pinyin": staticmethod(lambda text: ["ni", "hao"])})()}):
            self.assertEqual(columns("你好，Clock"), columns("ni hao ,Clock"))
        self.assertEqual(columns("Tōkyō"), columns("TOKYO"))

    def test_simulator_updates_lyrics_without_audio_and_restores_display(self):
        from pixelclock_desktop.matrix import Panel, pc_encode_drawing, preview_string
        sim = Simulator(boot_intro=False)
        sim.handle_draw(b"pixels="+b"2"*256)
        original = sim.panel_frame()["rgb"]
        cue = dict(text="Pixel clock test", elapsed=0, duration=5, rate=0)
        self.addCleanup(sim.music.stop)
        with patch("pixelclock_desktop.audio.blocks", side_effect=AssertionError):
            sim.music.command("start", {"lyric":cue})
            session = sim.music.session
            for elapsed in (0, 3, 1):
                sim.music.command("settings", {"lyric":dict(cue, elapsed=elapsed)})
                expected = preview_string(pc_encode_drawing(Panel(), render(cue["text"], elapsed, 5)))
                deadline = time.monotonic() + 1
                while sim.panel_frame()["rgb"] != expected and time.monotonic() < deadline:
                    time.sleep(.01)
                self.assertEqual(sim.panel_frame()["rgb"], expected)
                self.assertIs(sim.music.session, session)
        sim.music.stop()
        self.assertEqual(sim.panel_frame()["rgb"], original)
