import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from pixelclock_desktop import protocol as P


class CommandTests(unittest.TestCase):
    def test_style_fields(self):
        self.assertEqual(P.parse_command("font=1"),
                         P.Command(P.PC_FONT, value=1))
        self.assertEqual(P.parse_command("tint=6"),
                         P.Command(P.PC_TINT, value=6))
        self.assertEqual(P.parse_command("tint=7").field, P.PC_NONE)
        self.assertEqual(P.parse_command("level=3").field, P.PC_LEVEL)
        self.assertEqual(P.parse_command("level=4").field, P.PC_NONE)
        self.assertEqual(P.parse_command("h12=0").field, P.PC_H12)
        self.assertEqual(P.parse_command("blink=1").field, P.PC_BLINK)
        self.assertEqual(P.parse_command("power=0").field, P.PC_POWER)
        self.assertEqual(P.parse_command("pause=1").field, P.PC_PAUSE)
        self.assertEqual(P.parse_command("next=0"), P.Command(P.PC_NEXT))
        self.assertEqual(P.parse_command("next=1").field, P.PC_NONE)
        self.assertEqual(P.parse_command("next").field, P.PC_NONE)

    def test_modes(self):
        for i, name in enumerate(("clock", "date", "still", "motion",
                                  "weather")):
            self.assertEqual(P.parse_command("mode=" + name),
                             P.Command(P.PC_MODE, value=i))
        self.assertEqual(P.parse_command("mode=other").field, P.PC_NONE)

    def test_boot_and_intro(self):
        c = P.parse_command("boot=2")
        self.assertEqual((c.field, c.value, c.effect),
                         (P.PC_BOOT, 2, P.PC_DIRECT))
        c = P.parse_command("intro=8&effect=9")
        self.assertEqual((c.field, c.value, c.effect),
                         (P.PC_INTRO, 8, P.PC_SPARKLE))
        c = P.parse_command("intro=7")
        self.assertEqual((c.field, c.value, c.effect),
                         (P.PC_INTRO, 7, P.PC_CENTRE))
        for bad in ("boot=10", "boot=2&effect=10", "intro=-1&effect=0",
                    "intro=2&effect=1x", "boot=2&effect=a"):
            self.assertEqual(P.parse_command(bad).field, P.PC_NONE, bad)

    def test_store_erase(self):
        drawing = "1" + "0" * 255
        c = P.parse_command("store=3" + drawing)
        self.assertEqual((c.field, c.value, c.text),
                         (P.PC_STORE, 2, drawing))
        self.assertEqual(P.parse_command("erase=1"),
                         P.Command(P.PC_ERASE, value=0))
        for bad in ("store=0" + drawing, "store=4" + drawing,
                    "store=1" + "0" * 256, "store=1" + "9" * 256,
                    "store=1" + drawing[:-1], "erase=1&x=1", "erase=0"):
            self.assertEqual(P.parse_command(bad).field, P.PC_NONE, bad)

    def test_schedule(self):
        c = P.parse_command("schedule=100002300")
        self.assertEqual(c.field, P.PC_SCHEDULE)
        self.assertEqual(c.plan, P.Schedule(1, 1, 0, 0, 23, 0))
        self.assertEqual(c.plan.off_minute(), 0)
        self.assertEqual(c.plan.wake_minute(), 23 * 60)
        for bad in ("schedule=223002000", "schedule=123002300",
                    "schedule=124002300", "schedule=1000023000", "schedule=1a0002300"):
            self.assertEqual(P.parse_command(bad).field, P.PC_NONE, bad)
        same = P.parse_command("schedule=101000100")
        self.assertEqual(same.field, P.PC_NONE)


class CityTests(unittest.TestCase):
    def test_valid_and_invalid(self):
        c = P.parse_city("1,302937,1201614,e69dade5b79e")
        self.assertEqual((c.lat, c.lon, c.enabled, c.version),
                         (302937, 1201614, 1, 1))
        c = P.parse_city("0,-900000,-1800000,61")
        self.assertEqual((c.lat, c.lon, c.enabled), (-900000, -1800000, 0))
        bad = ["", "1", "2,0,0,61", "0,1,2,", "0,1,2,1", "0,1,2,zz",
               "1,900001,0,6a", "1,1,-1800001,6a", "1,-,1,67",
               "1,1,2,61&test=0", '1,1,2,61"', "1,1,2," + "a" * 98]
        for wire in bad:
            self.assertIsNone(P.parse_city(wire), wire)
        self.assertIsNotNone(P.parse_city("1,1,2," + "a" * 96))

    def test_weather_command(self):
        c = P.parse_command("weather=1,302937,1201614,e69dade5b79e")
        self.assertEqual(c.field, P.PC_WEATHER)
        self.assertEqual(c.text, "1,302937,1201614,e69dade5b79e")
        self.assertEqual(P.parse_command("weather=1,1,2,zz").field, P.PC_NONE)


class ClipTests(unittest.TestCase):
    def test_static_clip(self):
        body = "pixels=" + "0" * 255 + "4"
        clip = P.parse_clip(body)
        self.assertEqual((clip.period_us, clip.ceiling), (0, 100))
        self.assertEqual(clip.frames[0][255], 4)
        self.assertIsNotNone(P.parse_clip("pixels=" + "0" * 256))
        self.assertIsNone(P.parse_clip("pixels=" + "0" * 255 + "9"))
        self.assertIsNone(P.parse_clip("pixels=" + "0" * 254))

    def test_animated_clip(self):
        frames = [("12345678" * 32) for _ in range(16)]
        body = "loop=2" + "".join(frames)
        self.assertEqual(len(body), P.PC_MAX_FORM)
        clip = P.parse_clip(body)
        self.assertEqual(clip.period_us, 160000)
        self.assertEqual(len(clip.frames), 16)
        self.assertGreater(clip.ceiling, 0)
        self.assertLessEqual(clip.ceiling, 100)
        for speed, period in (("1", 250000), ("3", 125000)):
            self.assertEqual(P.parse_clip("loop=" + speed + "".join(frames)).period_us,
                             period)
        self.assertIsNone(P.parse_clip("loop=4" + "".join(frames)))
        self.assertIsNone(P.parse_clip("loop=2" + "".join(frames)[:-1]))
        self.assertIsNone(P.parse_clip("loop=0" + "".join(frames)))
        # A dense all-white loop needs the minimum fallback; valid but scaled.
        dense = P.parse_clip("loop=2" + "8" * (16 * 256))
        self.assertIsNotNone(dense)
        self.assertEqual(dense.ceiling, 1)


class AlbumTests(unittest.TestCase):
    def test_album_json(self):
        self.assertEqual(P.album_json([None, "1" * 256, None]),
                         '["","' + "1" * 256 + '",""]')


if __name__ == "__main__":
    unittest.main()
