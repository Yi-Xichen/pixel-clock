import unittest

from pixelclock_desktop.lyrics import LyricTimeline, decode_lrc, parse_lrc


class LyricParserTests(unittest.TestCase):
    def test_multiple_timestamps_and_offset(self):
        text = "[offset:-250]\n[ti:Demo]\n[00:01.50][00:03:00]hello\n[00:02.25]world\n"
        lines = parse_lrc(text)
        self.assertEqual([(round(line.time, 2), line.text) for line in lines],
                         [(1.25, "hello"), (2.0, "world"), (2.75, "hello")])

    def test_gb18030_and_explicit_offset(self):
        raw = "[00:00.10]你好\n".encode("gb18030")
        lines = parse_lrc(raw, offset=.2)
        self.assertAlmostEqual(lines[0].time, .3)
        self.assertEqual(lines[0].text, "你好")
        self.assertEqual(decode_lrc(raw).strip(), "[00:00.10]你好")

    def test_invalid_and_duplicate_lines(self):
        lines = parse_lrc("[bad]skip\n[00:01]same\n[00:01.0]same\n[00:xx]bad\n")
        self.assertEqual(lines, parse_lrc("[00:01]same\n"))
        self.assertEqual(len(lines), 1)

    def test_timeline_neighbors(self):
        timeline = LyricTimeline.from_lrc("[00:01]one\n[00:03]two\n[00:05]three\n")
        before = timeline.at(.5)
        self.assertIsNone(before.current)
        self.assertEqual(before.next.text, "one")
        middle = timeline.at(3.2)
        self.assertEqual(middle.current.text, "two")
        self.assertEqual(middle.previous.text, "one")
        self.assertEqual(middle.next.text, "three")
        after = timeline.at(8)
        self.assertEqual(after.current.text, "three")
        self.assertIsNone(after.next)


if __name__ == "__main__":
    unittest.main()
