import json
import os
import sys
import tempfile
import unittest
from datetime import datetime, timezone
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from pixelclock_desktop.simulator import Simulator
from pixelclock_desktop.weather import Sample

# 2026-12-23 12:00:00 Beijing time (04:00 UTC)
NOON = datetime(2026, 12, 23, 4, 0, 0, tzinfo=timezone.utc).timestamp()


class FakeClock:
    def __init__(self, t=NOON):
        self.t = float(t)

    def __call__(self):
        return self.t

    def advance(self, seconds):
        self.t += seconds


class SimulatorTests(unittest.TestCase):
    def make(self, **kwargs):
        self.clock = FakeClock()
        kwargs.setdefault("boot_intro", False)
        return Simulator(clock=self.clock, fetcher=kwargs.pop("fetcher", self.fake_fetch), **kwargs)

    def fake_fetch(self, city, utc, version):
        return Sample(stamp=utc, degrees=23, code=1, day=1), 0, 0, 0

    def draw(self, sim, body):
        status, text = sim.handle_draw(body.encode("utf-8"))
        return status, json.loads(text) if text else None

    def state(self, sim):
        status, data = self.draw(sim, "state=1")
        self.assertEqual(status, 200)
        self.assertEqual(len(data["rgb"]), 768)
        self.assertTrue(set(data["rgb"]) <= set("012345678"))
        return data

    def test_default_state(self):
        sim = self.make()
        s = self.state(sim)
        self.assertEqual(s["version"], "8.3.2")
        self.assertEqual(s["synced"], 1)
        self.assertEqual(s["time"], 12 * 3600)
        self.assertEqual(s["date"], 1223)
        self.assertEqual((s["font"], s["tint"], s["level"], s["h12"], s["blink"]),
                         (0, 0, 3, 0, 1))
        self.assertEqual((s["power"], s["mode"], s["boot"], s["effect"]),
                         (1, 0, 2, 0))
        self.assertEqual((s["timer"], s["off"], s["wake"]), (0, 23 * 60, 7 * 60))
        self.assertEqual((s["filled"], s["preset"], s["paused"], s["save"]),
                         (0, 0, 0, 0))
        self.assertGreater(s["rgb"].count("024"), 0)

    def test_boot_intro_default(self):
        self.clock = FakeClock()
        sim = Simulator(clock=self.clock, fetcher=self.fake_fetch, boot_intro=True)
        s = self.state(sim)
        self.assertEqual(s["intro"], 0)
        self.clock.advance(0.6)
        s = self.state(sim)
        self.assertEqual((s["intro"], s["mode"]), (2, 3))
        self.clock.advance(2.6)
        s = self.state(sim)
        self.assertEqual((s["intro"], s["mode"], s["preset"]), (0, 0, 0))

    def test_style_save_debounce(self):
        sim = self.make()
        s, data = self.draw(sim, "font=1")
        self.assertEqual((data["font"], data["save"]), (1, 1))
        self.clock.advance(1.5)
        self.assertEqual(self.state(sim)["save"], 1)
        self.clock.advance(0.6)
        s = self.state(sim)
        self.assertEqual(s["save"], 0)
        # Reverting before the deadline cancels the pending save.
        self.draw(sim, "tint=3")
        self.draw(sim, "tint=0")
        self.assertEqual(self.state(sim)["save"], 0)

    def test_clock_render_responds_to_options(self):
        sim = self.make()
        self.clock.advance(1)  # odd second: blinking hides the colon
        base = self.state(sim)["rgb"]
        s, data = self.draw(sim, "blink=0")
        self.assertNotEqual(data["rgb"], base)
        s, data = self.draw(sim, "font=1")
        s, data = self.draw(sim, "tint=1")
        self.assertIn("400", data["rgb"])  # tint 1 = (4,0,0)
        s, data = self.draw(sim, "h12=1")
        self.assertEqual(data["h12"], 1)
        s, data = self.draw(sim, "power=0")
        self.assertEqual((data["power"], data["rgb"]), (0, "0" * 768))
        s, data = self.draw(sim, "power=1")
        self.assertNotEqual(data["rgb"], "0" * 768)
        s, data = self.draw(sim, "level=0")
        self.assertEqual(data["level"], 0)

    def test_modes_presets_and_next(self):
        sim = self.make()
        s, d = self.draw(sim, "mode=still")
        self.assertEqual((d["mode"], d["preset"], d["paused"]), (2, 1, 0))
        image1 = d["rgb"]
        s, d = self.draw(sim, "next=0")
        self.assertEqual(d["preset"], 2)
        self.assertNotEqual(d["rgb"], image1)
        s, d = self.draw(sim, "mode=motion")
        self.assertEqual((d["mode"], d["preset"], d["paused"]), (3, 1, 0))
        first = d["rgb"]
        self.clock.advance(0.16)
        second = self.state(sim)["rgb"]
        self.assertNotEqual(first, second)
        s, d = self.draw(sim, "pause=1")
        self.assertEqual(d["paused"], 1)
        frozen = d["rgb"]
        self.clock.advance(1.0)
        self.assertEqual(self.state(sim)["rgb"], frozen)
        s, d = self.draw(sim, "pause=0")
        self.assertEqual(d["paused"], 0)
        self.clock.advance(0.16)
        self.assertNotEqual(self.state(sim)["rgb"], frozen)
        s, d = self.draw(sim, "next=0")
        self.assertEqual(d["preset"], 2)
        s, d = self.draw(sim, "mode=clock")
        self.assertEqual((d["mode"], d["preset"], d["paused"]), (0, 0, 0))
        s, d = self.draw(sim, "mode=weather")
        self.assertEqual(d["mode"], 4)

    def test_custom_clip_and_animation(self):
        sim = self.make()
        drawing = "1" + "0" * 255
        status, body = sim.handle_draw(("pixels=" + drawing).encode())
        self.assertEqual((status, body), (204, ""))
        s = self.state(sim)
        self.assertEqual((s["mode"], s["preset"]), (2, 0))
        self.assertEqual(s["rgb"][:3], "800")
        s, d = self.draw(sim, "next=0")
        self.assertEqual(d["preset"], 1)
        frames = "".join(("12345678" * 32).translate(
            str.maketrans("12345678", "12345678"[(f % 8):] + "12345678"[:f % 8]))
            for f in range(16))
        body = "loop=3" + frames
        status, _ = sim.handle_draw(body.encode())
        self.assertEqual(status, 204)
        s = self.state(sim)
        self.assertEqual((s["mode"], s["preset"]), (3, 0))
        frame0 = s["rgb"]
        self.clock.advance(0.125)
        self.assertNotEqual(self.state(sim)["rgb"], frame0)
        # After the 16 frames the loop repeats.
        self.clock.advance(0.125 * 15)
        self.assertEqual(self.state(sim)["rgb"], frame0)
        self.assertEqual(self.draw(sim, "loop=2" + frames * 15)[0], 400)
        self.assertEqual(self.draw(sim, "pixels=" + "0" * 255)[0], 400)

    def test_intro_and_effects(self):
        sim = self.make()
        s, d = self.draw(sim, "intro=1&effect=9")
        self.assertEqual((d["intro"], d["mode"]), (1, 3))
        first = d["rgb"]
        self.clock.advance(0.16)
        self.assertNotEqual(self.state(sim)["rgb"], first)
        self.clock.advance(2.5)
        s = self.state(sim)
        self.assertEqual((s["intro"], s["mode"]), (0, 0))
        # Sound-alarm style: intro is ignored while asleep.
        self.draw(sim, "power=0")
        s, d = self.draw(sim, "intro=1")
        self.assertEqual(d["intro"], 0)

    def test_album_boot_and_bare_presets(self):
        sim = self.make()
        art = "12340000" * 32
        status, data = self.draw(sim, "store=1" + art)
        self.assertEqual(status, 200)
        self.assertEqual(data, [art, "", ""])
        status, data = self.draw(sim, "album=1")
        self.assertEqual(data, [art, "", ""])
        s = self.state(sim)
        self.assertEqual(s["filled"], 1)
        # Boot animation referencing the album slot.
        s, d = self.draw(sim, "boot=7&effect=8")
        self.assertEqual((d["boot"], d["effect"]), (7, 8))
        self.assertEqual(self.draw(sim, "erase=1")[1], [art, "", ""])
        s, d = self.draw(sim, "boot=0&effect=0")
        self.assertEqual((d["boot"], d["effect"]), (0, 0))
        self.assertEqual(self.draw(sim, "erase=1")[1], ["", "", ""])
        self.assertEqual(self.draw(sim, "erase=1"), (200, ["", "", ""]))
        self.assertEqual(self.draw(sim, "store=4" + art)[0], 400)
        # intros can play the stored album slot
        self.draw(sim, "store=2" + art)
        s, d = self.draw(sim, "intro=8&effect=1")
        self.assertEqual((d["intro"], d["mode"]), (8, 3))
        s, d = self.draw(sim, "boot=9&effect=0")
        self.assertEqual((d["boot"], d["effect"]), (0, 0))  # slot 3 empty -> unchanged
        s, d = self.draw(sim, "boot=8&effect=3")
        self.assertEqual((d["boot"], d["effect"]), (8, 3))

    def test_weather_save_fetch_and_cache(self):
        sim = self.make()
        s, d = self.draw(sim, "weather=1,302937,1201614,e69dade5b79e")
        self.assertEqual((d["wxOn"], d["lat"], d["lon"], d["wxName"]),
                         (1, 302937, 1201614, "e69dade5b79e"))
        self.assertEqual(d["quality"], 0)
        sim.weather_tick()
        s = self.state(sim)
        self.assertEqual((s["quality"], s["temp"], s["code"], s["day"],
                          s["wxFail"], s["wxRc"]), (1, 23, 1, 1, 0, 0))
        self.clock.advance(1801)
        self.assertEqual(self.state(sim)["quality"], 2)
        self.clock.advance(5400)  # > 2 h since sample: expired
        s = self.state(sim)
        self.assertEqual((s["quality"], s["mode"]), (0, 0))
        # Manual weather mode shows placeholder without usable data.
        s, d = self.draw(sim, "mode=weather")
        self.assertEqual(d["mode"], 4)
        self.assertNotEqual(d["rgb"], "0" * 768)
        # Saving the same city again is idempotent; changing city clears data.
        s, d = self.draw(sim, "weather=1,302937,1201614,e69dade5b79e")
        self.assertEqual(s, 200)
        s, d = self.draw(sim, "weather=0,302937,1201614,e69dade5b79e")
        self.assertEqual((d["wxOn"], d["quality"], d["wxFail"]), (0, 0, 0))

    def test_weather_fetch_failure(self):
        def failing(city, utc, version):
            return None, -68, 0, 0
        sim = self.make(fetcher=failing)
        self.draw(sim, "weather=1,302937,1201614,e69dade5b79e")
        sim.weather_tick()
        s = self.state(sim)
        self.assertEqual((s["wxFail"], s["wxRc"], s["quality"]), (1, -68, 0))

    def test_weather_cycle_in_clock_mode(self):
        sim = self.make()
        self.draw(sim, "weather=1,302937,1201614,e69dade5b79e")
        self.draw(sim, "blink=0")
        sim.weather_tick()
        clock_rgb = self.state(sim)["rgb"]
        self.clock.advance(30.0)
        s = self.state(sim)
        self.assertEqual(s["weather"], 1)
        self.assertNotEqual(s["rgb"], clock_rgb)
        self.clock.advance(5.0)
        s = self.state(sim)
        self.assertEqual((s["weather"], s["rgb"]), (0, clock_rgb))

    def to_local(self, hours, minutes):
        """Move the fake clock to a Beijing time on the same (or next) day."""
        self.clock.t = NOON + (hours * 3600 + minutes * 60 - 12 * 3600)

    def test_daily_plan(self):
        sim = self.make()
        # off 00:00, wake 02:30, enabled
        s, d = self.draw(sim, "schedule=100000230")
        self.assertEqual((d["timer"], d["off"], d["wake"]), (1, 0, 150))
        self.assertEqual(d["power"], 1)
        self.to_local(23, 59)
        self.assertEqual(self.state(sim)["power"], 1)
        self.clock.advance(60)  # crosses midnight into the dark window
        s = self.state(sim)
        self.assertEqual((s["power"], s["rgb"]), (0, "0" * 768))
        # Manual wake override survives ticks inside the same interval.
        s, d = self.draw(sim, "power=1")
        self.assertEqual(d["power"], 1)
        self.clock.advance(60)
        self.assertEqual(self.state(sim)["power"], 1)
        # Entering the wake interval restores the plan.
        self.to_local(2, 30)
        s = self.state(sim)
        self.assertEqual(s["power"], 1)
        # Next day's dark interval puts it back to sleep.
        self.to_local(0, 30)
        s = self.state(sim)
        self.assertEqual(s["power"], 0)
        # Saving a disabled plan while scheduled-asleep wakes the panel.
        s, d = self.draw(sim, "schedule=023000700")
        self.assertEqual((d["timer"], d["power"]), (0, 1))
        # A cross-midnight plan can sleep and wake again.
        self.to_local(23, 0)
        s, d = self.draw(sim, "schedule=123000700")
        self.assertEqual((d["timer"], d["power"]), (1, 0))
        self.to_local(7, 0)
        s, d = self.draw(sim, "schedule=123000700")
        self.assertEqual((d["timer"], d["power"]), (1, 1))

    def test_persistence(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "state.json"
            sim = self.make(persist_path=path)
            self.draw(sim, "font=1")
            self.clock.advance(2.1)
            self.state(sim)  # completes the debounced save
            art = "12340000" * 32
            self.draw(sim, "store=2" + art)
            self.draw(sim, "boot=8&effect=4")
            self.draw(sim, "schedule=101000140")
            self.draw(sim, "weather=1,302937,1201614,e69dade5b79e")
            sim.weather_tick()
            self.assertTrue(path.exists())
            self.clock2 = FakeClock(self.clock.t)
            sim2 = Simulator(clock=self.clock2, boot_intro=False,
                             fetcher=self.fake_fetch, persist_path=path)
            s = self.state(sim2)
            self.assertEqual((s["font"], s["boot"], s["effect"]),
                             (1, 8, 4))
            self.assertEqual((s["timer"], s["off"], s["wake"]), (1, 60, 100))
            self.assertEqual((s["wxOn"], s["wxName"], s["lat"]),
                             (1, "e69dade5b79e", 302937))
            self.assertEqual(s["filled"], 2)
            self.assertEqual(self.draw(sim2, "album=1")[1][1], art)

    def test_http_body_rules(self):
        sim = self.make()
        self.assertEqual(sim.handle_draw(b"unknown=1")[0], 400)
        self.assertEqual(sim.handle_draw(b"state=1")[0], 200)
        self.assertEqual(sim.handle_draw(b"album=1")[0], 200)
        self.assertEqual(sim.handle_draw(b"\xff\xfe")[0], 400)
        self.assertEqual(sim.handle_draw(b"weather=1,1,2,zz")[0], 400)
        self.assertEqual(sim.handle_draw(b"next=1")[0], 400)

    def test_panel_frame(self):
        sim = self.make()
        frame = sim.panel_frame()
        self.assertEqual(len(frame["rgb"]), 768)
        self.assertEqual((frame["connected"], frame["label"]), (True, "时钟"))
        self.draw(sim, "power=0")
        frame = sim.panel_frame()
        self.assertEqual((frame["label"], frame["rgb"]), ("已熄屏", "0" * 768))


if __name__ == "__main__":
    unittest.main()
