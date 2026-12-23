import http.client
import json
import os
from pathlib import Path
import sys
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from pixelclock_desktop import paths
from pixelclock_desktop.app import (DesktopApp, load_settings, parse_device, port_in_use, probe_existing_instance)
from pixelclock_desktop.proxy import DeviceError, DeviceProxy


def request(url, method, path, body=None, headers=None):
    host, port = url.replace("http://", "").rstrip("/").split(":")
    conn = http.client.HTTPConnection(host, int(port), timeout=5)
    try:
        conn.request(method, path, body=body, headers=headers or {})
        response = conn.getresponse()
        return response.status, dict(response.getheaders()), response.read()
    finally:
        conn.close()


class ServerTests(unittest.TestCase):
    def setUp(self):
        self.app = DesktopApp(mode="simulator", host="127.0.0.1", port=0,
                              state_file=None, boot_intro=False)
        self.url = self.app.url

    def tearDown(self):
        self.app.shutdown()

    def test_serves_original_canvas_html(self):
        status, headers, body = request(self.url, "GET", "/")
        self.assertEqual(status, 200)
        self.assertEqual(body, paths.CANVAS_HTML.read_bytes())
        self.assertIn("text/html", headers.get("Content-Type", ""))
        self.assertEqual(headers.get("Cache-Control"), "no-store")
        self.assertEqual(headers.get("X-Frame-Options"), "SAMEORIGIN")

    def test_single_window_shell(self):
        status, headers, body = request(self.url, "GET", "/app")
        self.assertEqual(status, 200)
        self.assertIn("text/html", headers.get("Content-Type", ""))
        html = body.decode("utf-8")
        for text in ("像素画板", "设置", "设备信息", "canvasFrame",
                     "设备控制中心", "nav.tabs,#themeBtn{display:none",
                     "data-theme-set", "pc_theme"):
            self.assertIn(text, html)
        # The auxiliary panel view and the duplicated top tabs were removed.
        self.assertNotIn("viewPanel", html)
        self.assertNotIn('data-view="panel"', html)
        self.assertIn("switchFrameTab('control')", html)
        self.assertEqual(body, paths.ASSETS_DIR.joinpath("shell.html").read_bytes())

    def test_panel_pages(self):
        status, _, body = request(self.url, "GET", "/panel")
        self.assertEqual(status, 200)
        self.assertIn("32×8", body.decode("utf-8"))
        status, headers, body = request(self.url, "GET", "/panel/frame")
        self.assertEqual(status, 200)
        frame = json.loads(body)
        self.assertEqual(len(frame["rgb"]), 768)
        self.assertTrue(frame["connected"])
        status, _, _ = request(self.url, "GET", "/missing")
        self.assertEqual(status, 404)

    def test_draw_roundtrip(self):
        host = self.url.replace("http://", "").rstrip("/")
        headers = {"Content-Type": "application/x-www-form-urlencoded",
                   "Origin": "http://" + host}
        status, hdrs, body = request(self.url, "POST", "/draw", "state=1",
                                     headers)
        self.assertEqual(status, 200)
        state = json.loads(body)
        self.assertEqual(state["version"], "8.3.2")
        self.assertEqual(len(state["rgb"]), 768)
        status, _, body = request(self.url, "POST", "/draw", "font=1", headers)
        self.assertEqual(status, 200)
        self.assertEqual(json.loads(body)["font"], 1)
        status, _, body = request(self.url, "POST", "/draw",
                                  "pixels=" + "1" + "0" * 255, headers)
        self.assertEqual((status, body), (204, b""))
        status, _, body = request(self.url, "POST", "/draw", "album=1", headers)
        self.assertEqual(json.loads(body), ["", "", ""])
        status, _, _ = request(self.url, "POST", "/draw", "bogus=1", headers)
        self.assertEqual(status, 400)
        status, _, _ = request(self.url, "POST", "/draw", "state=1",
                               {"Content-Type": "text/plain"})
        self.assertEqual(status, 400)
        status, _, _ = request(self.url, "POST", "/draw", "state=1",
                               {"Content-Type":
                                "application/x-www-form-urlencoded",
                                "Origin": "http://evil.example"})
        self.assertEqual(status, 403)

    def test_rejects_oversize_body(self):
        headers = {"Content-Type": "application/x-www-form-urlencoded"}
        body = "a" * 5000
        status, _, _ = request(self.url, "POST", "/draw", body, headers)
        self.assertEqual(status, 400)


class FakeDevice(BaseHTTPRequestHandler):
    rc = 200
    payload = b'{"rgb":"' + b"0" * 768 + b'","mode":0,"power":1,"version":"8.3.2"}'
    seen = []

    def log_message(self, *args):
        pass

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(length)
        FakeDevice.seen.append((self.path, self.headers.get("Host"),
                                self.headers.get("Origin"),
                                self.headers.get("Content-Type"), body))
        payload = FakeDevice.payload if FakeDevice.rc == 200 else b""
        self.send_response(FakeDevice.rc)
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        if payload:
            self.wfile.write(payload)


class ProxyTests(unittest.TestCase):
    def setUp(self):
        FakeDevice.seen = []
        FakeDevice.rc = 200
        self.device = ThreadingHTTPServer(("127.0.0.1", 0), FakeDevice)
        self.device_port = self.device.server_address[1]
        self.thread = threading.Thread(target=self.device.serve_forever,
                                       daemon=True)
        self.thread.start()

    def tearDown(self):
        self.device.shutdown()
        self.device.server_close()

    def test_forwards_with_device_origin(self):
        proxy = DeviceProxy("127.0.0.1", self.device_port)
        status, data = proxy.draw(b"state=1")
        self.assertEqual(status, 200)
        self.assertEqual(json.loads(data)["version"], "8.3.2")
        path, host, origin, ctype, body = FakeDevice.seen[0]
        self.assertEqual(path, "/draw")
        self.assertEqual(host, "127.0.0.1:%d" % self.device_port)
        self.assertEqual(origin, "http://127.0.0.1:%d" % self.device_port)
        self.assertEqual(ctype, "application/x-www-form-urlencoded")
        self.assertEqual(body, b"state=1")
        frame = proxy.panel_frame()
        self.assertTrue(frame["connected"])
        self.assertEqual(frame["label"], "时钟")

    def test_album_responses_pass_through_without_replacing_state(self):
        # Exercise both HTTP hops. A handler exception used to close the
        # connection before the browser received the clock's JSON array.
        app = DesktopApp(mode="device", device="127.0.0.1:%d" % self.device_port,
                         host="127.0.0.1", port=0)
        self.addCleanup(app.shutdown)
        self.addCleanup(setattr, FakeDevice, "payload", FakeDevice.payload)
        headers = {"Content-Type": "application/x-www-form-urlencoded"}
        image = "4" * 256
        for command, slots in (
                ("album=1", ["", "", ""]),
                ("store=1" + image, [image, "", ""]),
                ("album=1", [image, "", ""]),
                ("erase=1", ["", "", ""])):
            with self.subTest(command=command[:7]):
                if command.startswith("store"):
                    rgb = "024" * 256
                    FakeDevice.payload = json.dumps(
                        dict(rgb=rgb, mode=1, power=1, version="8.3.2")).encode()
                    self.assertEqual(request(app.url, "POST", "/draw",
                                             "state=1", headers)[0], 200)
                    self.assertEqual(app.backend.panel_frame()["rgb"], rgb)
                before = app.backend.panel_frame()
                FakeDevice.payload = json.dumps(slots).encode()
                status, _, data = request(app.url, "POST", "/draw", command, headers)
                self.assertEqual(status, 200)
                self.assertEqual(data, FakeDevice.payload)
                self.assertEqual(FakeDevice.seen[-1][-1], command.encode())
                self.assertEqual(app.backend.panel_frame(), before)

    def test_unreachable_device(self):
        proxy = DeviceProxy("127.0.0.1", 1, timeout=1)
        with self.assertRaises(DeviceError):
            proxy.draw(b"state=1")
        frame = proxy.panel_frame()
        self.assertFalse(frame["connected"])

    def test_parse_device(self):
        self.assertEqual(parse_device("192.168.1.50"), ("192.168.1.50", 80))
        self.assertEqual(parse_device("http://clock.local:8080/"),
                         ("clock.local", 8080))
        with self.assertRaises(ValueError):
            parse_device("")
        with self.assertRaises(ValueError):
            parse_device("https://192.168.1.50")


class SettingsTests(unittest.TestCase):
    def setUp(self):
        import tempfile
        self.tmp = tempfile.TemporaryDirectory()
        self.settings_file = os.path.join(self.tmp.name, "settings.json")
        self.app = DesktopApp(mode="simulator", host="127.0.0.1", port=0,
                              state_file=None, boot_intro=False,
                              settings_path=self.settings_file)
        self.url = self.app.url
        FakeDevice.seen = []
        FakeDevice.rc = 200
        self.device = ThreadingHTTPServer(("127.0.0.1", 0), FakeDevice)
        self.device_port = self.device.server_address[1]
        self.thread = threading.Thread(target=self.device.serve_forever,
                                       daemon=True)
        self.thread.start()

    def tearDown(self):
        self.app.shutdown()
        self.device.shutdown()
        self.device.server_close()
        self.tmp.cleanup()

    def post_json(self, path, data):
        status, _, body = request(
            self.url, "POST", path, json.dumps(data),
            {"Content-Type": "application/json"})
        self.assertEqual(status, 200)
        return json.loads(body)

    def test_settings_pages_and_status(self):
        status, _, body = request(self.url, "GET", "/settings")
        self.assertEqual(status, 200)
        self.assertIn("运行模式", body.decode("utf-8"))
        status, _, body = request(self.url, "GET", "/api/settings")
        info = json.loads(body)
        self.assertEqual(info["app"], "pixelclock-desktop")
        self.assertEqual(info["mode"], "simulator")
        self.assertEqual(info["device_label"], "模拟器")
        self.assertEqual(info["url"], self.url)
        self.assertEqual(info["app_url"], self.url + "app")
        self.assertTrue(info["settings_path"].endswith("settings.json"))
        self.assertTrue(probe_existing_instance(self.url))
        port = int(self.url.replace("http://", "").rstrip("/").split(":")[1])
        self.assertTrue(port_in_use("127.0.0.1", port))

    def test_live_switch_between_modes(self):
        result = self.post_json("/api/settings", {"mode": "device",
                                                  "device": ""})
        self.assertFalse(result["ok"])
        self.assertIn("地址", result["error"])
        result = self.post_json("/api/settings", {"mode": "bogus"})
        self.assertFalse(result["ok"])
        result = self.post_json("/api/settings", {"mode": "simulator",
                                                  "sim_persist": "yes"})
        self.assertFalse(result["ok"])

        host = self.url.replace("http://", "").rstrip("/")
        headers = {"Content-Type": "application/x-www-form-urlencoded",
                   "Origin": "http://" + host}
        status, _, body = request(self.url, "POST", "/draw", "state=1",
                                  headers)
        self.assertEqual(json.loads(body)["version"], "8.3.2")

        result = self.post_json("/api/test-device",
                                {"device": "127.0.0.1:%d" % self.device_port})
        self.assertTrue(result["ok"], result)
        self.assertEqual(result["version"], "8.3.2")
        self.assertFalse(self.post_json("/api/test-device",
                                        {"device": ""})["ok"])
        self.assertFalse(self.post_json("/api/test-device",
                                        {"device": "127.0.0.1:1"})["ok"])

        result = self.post_json("/api/settings", {
            "mode": "device",
            "device": "127.0.0.1:%d" % self.device_port,
            "sim_persist": False, "sim_boot_intro": False})
        self.assertTrue(result["ok"], result)
        self.assertEqual(result["mode"], "device")
        self.assertEqual(result["device_label"],
                         "127.0.0.1:%d" % self.device_port)
        FakeDevice.seen.clear()
        status, _, body = request(self.url, "POST", "/draw", "state=1",
                                  headers)
        self.assertEqual(status, 200)
        self.assertEqual(len(FakeDevice.seen), 1)
        self.assertNotIn("font", json.loads(body))
        with open(self.settings_file, encoding="utf-8") as stream:
            saved = json.load(stream)
        self.assertEqual(saved["mode"], "device")
        self.assertEqual(saved["device"], "127.0.0.1:%d" % self.device_port)
        status, _, body = request(self.url, "GET", "/")
        self.assertEqual(body, paths.CANVAS_HTML.read_bytes())

        result = self.post_json("/api/settings", {
            "mode": "simulator",
            "device": "127.0.0.1:%d" % self.device_port,
            "sim_persist": False, "sim_boot_intro": False})
        self.assertTrue(result["ok"], result)
        self.assertEqual(result["mode"], "simulator")
        status, _, body = request(self.url, "POST", "/draw", "state=1",
                                  headers)
        state = json.loads(body)
        self.assertEqual(state["version"], "8.3.2")
        self.assertIn("font", state)
        with open(self.settings_file, encoding="utf-8") as stream:
            self.assertEqual(json.load(stream)["mode"], "simulator")

    def test_discover_endpoint(self):
        original = self.app.discover
        self.app.discover = lambda timeout=0.5: {
            "ok": True, "networks": ["192.168.1.0/24"], "scanned": 254,
            "devices": [{"ip": "192.168.1.50", "device": "192.168.1.50",
                         "version": "8.3.2"}]}
        try:
            result = self.post_json("/api/discover", {})
            self.assertTrue(result["ok"])
            self.assertEqual(result["devices"][0]["device"], "192.168.1.50")
            self.assertEqual(result["scanned"], 254)
        finally:
            self.app.discover = original

    def test_settings_survive_restart(self):
        result = self.post_json("/api/settings", {
            "mode": "simulator", "device": "10.0.0.7",
            "sim_persist": False, "sim_boot_intro": False})
        self.assertTrue(result["ok"], result)
        stored = load_settings(self.settings_file)
        self.assertEqual(stored["device"], "10.0.0.7")
        self.assertFalse(stored["sim_persist"])
        self.assertFalse(stored["sim_boot_intro"])


class DataDirTests(unittest.TestCase):
    def test_runtime_data_stays_in_software_directory(self):
        from pixelclock_desktop.app import (data_dir, default_settings_file,
                                            default_state_file)
        app_dir = Path(__file__).resolve().parent.parent
        self.assertEqual(data_dir(), app_dir / "data")
        self.assertEqual(default_settings_file(), app_dir / "data" / "settings.json")
        self.assertEqual(default_state_file(), app_dir / "data" / "device_state.json")
        lowered = str(data_dir()).lower()
        self.assertTrue(lowered.startswith(str(app_dir).lower()))
        for forbidden in ("appdata", "localappdata", "users"):
            self.assertNotIn(forbidden, lowered)


if __name__ == "__main__":
    unittest.main()
