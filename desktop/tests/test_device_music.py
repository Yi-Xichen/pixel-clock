"""Loopback HTTP tests. No clock, audio hardware or Internet needed."""
import json
import threading
import time
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from unittest.mock import patch

from pixelclock_desktop import DesktopApp, Simulator
from pixelclock_desktop.device_music import Pacer, restore_commands
from pixelclock_desktop.protocol import parse_clip


def wait_for(predicate, timeout=4):
    end = time.monotonic() + timeout
    while not predicate():
        if time.monotonic() > end:
            raise AssertionError("timed out waiting for device music")
        time.sleep(.01)


class ClockHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def do_POST(self):
        srv = self.server
        body = self.rfile.read(int(self.headers["Content-Length"]))
        srv.seen.append((body, self.path, self.headers["Host"], self.headers["Origin"]))
        if srv.offline:
            status, payload = 503, b""
        elif body.startswith(b"pixels=") and srv.reject:
            status, payload = 400, b""
        else:
            if body.startswith(b"pixels="):
                srv.inflight += 1
                srv.peak = max(srv.peak, srv.inflight)
                srv.frame_times.append(time.monotonic())
                srv.release.wait(2)
                time.sleep(srv.delay)
                srv.inflight -= 1
            status, text = srv.sim.handle_draw(body)
            if body.startswith(b"pixels=") and srv.lost_ack:
                self.close_connection = True
                return
            payload = text.encode()
        self.send_response(status)
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        if payload:
            self.wfile.write(payload)


class DeviceTests(unittest.TestCase):
    def setUp(self):
        srv = self.srv = ThreadingHTTPServer(("127.0.0.1", 0), ClockHandler)
        srv.sim = Simulator(boot_intro=False)
        srv.seen, srv.frame_times = [], []
        srv.offline = srv.reject = srv.lost_ack = False
        srv.peak = srv.inflight = srv.delay = 0
        srv.release = threading.Event()
        srv.release.set()
        threading.Thread(target=srv.serve_forever, args=(.025,), daemon=True).start()
        self.addCleanup(srv.server_close)
        self.addCleanup(srv.shutdown)
        self.address = "127.0.0.1:%d" % srv.server_port
        self.app = DesktopApp(mode="device", device=self.address, port=0)
        self.addCleanup(self.app.shutdown)
        self.addCleanup(srv.release.set)

    def start(self, **kwargs):
        result = self.app.music_action("start", dict(source="demo", **kwargs))
        self.assertTrue(result["running"])

    def status(self):
        return self.app.music_action("status")

    def stop(self):
        return self.app.music_action("stop", {})

    def bodies(self):
        return [request[0] for request in self.srv.seen]

    def test_protocol_status_and_default_clock(self):
        self.srv.sim.handle_draw(b"mode=date")
        self.start()
        wait_for(lambda: self.status()["sent"] >= 4)
        live = self.status()
        self.assertEqual(live["device"], self.address)
        self.assertEqual(live["link"], "live")
        self.assertEqual(len(live["rgb"]), 768)
        self.assertIsNotNone(live["latency"])
        self.assertTrue(json.loads(self.app.backend.draw(b"state=1")[1])["music"])
        self.assertIsInstance(json.loads(self.app.backend.draw(b"album=1")[1]), list)
        self.assertTrue(self.status()["running"])
        self.assertFalse(self.stop()["running"])
        self.assertEqual(self.bodies()[0], b"state=1")
        self.assertEqual(self.bodies()[-1], b"mode=clock")
        self.assertEqual(self.srv.sim.panel_frame()["mode"], 0)
        for body, path, host, origin in self.srv.seen:
            self.assertEqual((path, host, origin), ("/draw", self.address, "http://"+self.address))
            if body.startswith(b"pixels="):
                self.assertEqual(len(body), 263)
                self.assertIsNotNone(parse_clip(body.decode()))
        self.assertEqual(self.srv.peak, 1)

    def test_previous_preset_and_pause_after_audio_change(self):
        for cmd in (b"mode=motion", b"next=0", b"next=0", b"pause=1"):
            self.srv.sim.handle_draw(cmd)
        self.start(previous=True)
        wait_for(lambda: self.status()["sent"] >= 2)
        self.app.music_action("settings", {"style": "pulse", "fps": 5})
        wait_for(lambda: self.status()["sent"] >= 4)
        self.stop()
        self.assertEqual(self.bodies()[-4:], [b"mode=motion", b"next=0", b"next=0", b"pause=1"])
        state = self.srv.sim.panel_frame()
        self.assertEqual((state["mode"], state["preset"], state["paused"]), (3, 3, 1))

    def test_manual_takeover_drains_pending_frame(self):
        self.srv.release.clear()
        self.start()
        wait_for(lambda: self.srv.inflight)
        manual = b"pixels="+b"2"*256
        t = threading.Thread(target=self.app.backend.draw, args=(manual,))
        t.start()
        wait_for(lambda: not self.status()["running"])
        self.assertTrue(t.is_alive())
        self.srv.release.set()
        t.join(2)
        self.assertFalse(t.is_alive())
        self.assertEqual(self.bodies()[-1], manual)
        self.assertNotIn(b"mode=clock", self.bodies())
        self.assertEqual(self.srv.peak, 1)

    def test_dropout_backoff_resumes_then_switch_restores(self):
        self.srv.sim.handle_draw(b"mode=weather")
        self.start(previous=True)
        wait_for(lambda: self.status()["sent"] >= 2)
        self.srv.offline = True
        wait_for(lambda: self.status()["link"] == "retry")
        sent = self.status()["sent"]
        self.assertGreater(self.status()["failures"], 0)
        self.assertEqual(self.status()["fps"], 0)
        self.assertEqual(self.app.backend.draw(b"state=1")[0], 502)
        self.srv.offline = False
        wait_for(lambda: self.status()["sent"] > sent)
        self.assertEqual(self.status()["link"], "live")
        self.assertTrue(self.app.apply_settings({"mode": "simulator"})["ok"])
        self.assertEqual(self.bodies()[-1], b"mode=weather")
        self.assertFalse(self.status()["running"])

    def test_stop_offline_reports_unconfirmed_restore(self):
        self.start()
        wait_for(lambda: self.status()["sent"])
        self.srv.offline = True
        wait_for(lambda: self.status()["link"] == "retry")
        self.assertIn("未能确认", self.stop()["message"])
        self.assertEqual(self.bodies()[-1], b"mode=clock")

    def test_first_reply_lost_restores_matching_frame(self):
        self.srv.lost_ack = True
        self.start()
        wait_for(lambda: self.status()["link"] == "retry")
        self.stop()
        self.assertEqual(self.bodies()[-2:], [b"state=1", b"mode=clock"])

    def test_new_manual_mode_while_disconnected_wins(self):
        self.start()
        wait_for(lambda: self.status()["sent"] >= 2)
        self.srv.offline = True
        wait_for(lambda: self.status()["link"] == "retry")
        self.srv.sim.handle_draw(b"mode=date")
        self.srv.offline = False
        wait_for(lambda: not self.status()["running"])
        self.stop()
        self.assertEqual(self.srv.sim.panel_frame()["mode"], 1)
        self.assertNotIn(b"mode=clock", self.bodies())

    def test_slow_device_no_backlog(self):
        self.srv.delay = .13
        self.start(fps=15)
        wait_for(lambda: self.status()["sent"] >= 5)
        self.assertGreaterEqual(self.status()["latency"], 120)
        self.stop()
        self.assertEqual(self.srv.peak, 1)
        for a, b in zip(self.srv.frame_times, self.srv.frame_times[1:]):
            self.assertGreaterEqual(b-a, .17)
        self.assertEqual(self.bodies()[-1], b"mode=clock")

    def test_lyrics_use_normal_device_transport_and_restore(self):
        from pixelclock_desktop.lyrics_matrix import render
        cue = dict(text="Pixel clock", elapsed=1, duration=4, rate=0)
        self.start(lyric=cue)
        wait_for(lambda: self.status()["sent"])
        self.assertIn(b"pixels=" + bytes(48 + ink for ink in render("Pixel clock", 1, 4)),
                      self.bodies())
        self.stop()
        self.assertEqual(self.bodies()[-1], b"mode=clock")

    def test_reject_and_sleep_do_not_write_again(self):
        self.srv.reject = True
        self.start()
        wait_for(lambda: not self.status()["running"])
        self.assertIn("400", self.status()["message"])
        self.assertEqual(len(self.bodies()), 2)
        self.srv.reject = False
        self.srv.sim.handle_draw(b"power=0")
        self.start()
        wait_for(lambda: not self.status()["running"])
        self.assertIn("熄屏", self.status()["message"])
        self.assertEqual(self.bodies()[2:], [b"state=1"])

    def test_sleep_during_stream_and_shutdown(self):
        with patch("pixelclock_desktop.device_music.CHECK_PERIOD", .1):
            self.start()
            wait_for(lambda: self.status()["sent"])
            self.srv.sim.handle_draw(b"power=0")
            wait_for(lambda: not self.status()["running"])
            self.stop()
        self.assertEqual(self.srv.sim.panel_frame()["power"], 0)
        self.srv.sim.handle_draw(b"power=1")
        self.start()
        wait_for(lambda: self.status()["sent"])
        self.app.shutdown()
        self.assertEqual(self.bodies()[-1], b"mode=clock")


class PolicyTests(unittest.TestCase):
    def test_adaptive_rate_and_backoff(self):
        pacer = Pacer()
        self.assertGreater(pacer.success(.2, 15), .07)
        slow = pacer.interval
        for _ in range(50):
            pacer.success(.005, 15)
        self.assertLess(pacer.interval, slow)
        self.assertAlmostEqual(pacer.interval, 1/15)
        self.assertEqual([pacer.failure() for _ in range(6)], [.4, .8, 1.6, 3.2, 4, 4])
        pacer.success(.02, 12)
        self.assertEqual(pacer.failure(), .4)

    def test_restore_choices(self):
        for mode, name in ((0, b"clock"), (1, b"date"), (4, b"weather")):
            self.assertEqual(restore_commands({"mode": mode}, True)[0], [b"mode="+name])
        for mode in (2, 3):
            commands, msg = restore_commands({"mode": mode, "preset": 0}, True)
            self.assertEqual(commands, [b"mode=clock"])
            self.assertIn("临时图案", msg)
