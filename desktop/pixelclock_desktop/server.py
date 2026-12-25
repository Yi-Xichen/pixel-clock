"""Local HTTP server compatible with the firmware's canvas.c endpoint.

It also serves the desktop-only settings page and its JSON API; the
original canvas.html is served byte-for-byte from ap/canvas.html.
"""

import json
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from . import audio, paths, smtc
from .proxy import DeviceError
from .device_music import DeviceMusic
from .protocol import PC_MAX_FORM

MAX_API_BODY = 8192


class SimBackend:
    """Serves the original canvas.html backed by the simulated device."""

    def __init__(self, simulator):
        self.simulator = simulator
        self._html = None
        self._html_lock = threading.Lock()

    def html(self):
        if self._html is None:
            with self._html_lock:
                self._html = paths.CANVAS_HTML.read_bytes()
        return self._html

    def draw(self, body):
        status, text = self.simulator.handle_draw(body)
        return status, text.encode("utf-8")

    def panel_frame(self):
        return self.simulator.panel_frame()


class ProxyBackend:
    """Serves the original canvas.html and forwards /draw to a real clock."""

    def __init__(self, proxy):
        self.proxy = proxy
        self.music = DeviceMusic(proxy)
        self._html = None
        self._html_lock = threading.Lock()

    def html(self):
        if self._html is None:
            with self._html_lock:
                self._html = paths.CANVAS_HTML.read_bytes()
        return self._html

    def draw(self, body):
        try:
            return self.music.draw(body)
        except DeviceError:
            return 502, b""

    def panel_frame(self):
        return self.proxy.panel_frame()


class CanvasServer(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, address, service):
        super().__init__(address, _Handler)
        self.service = service


class _Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "PixelClockDesktop/1.4.0"

    def log_message(self, fmt, *args):  # keep the console quiet
        pass

    @property
    def service(self):
        return self.server.service

    @property
    def backend(self):
        return self.server.service.backend

    def _send(self, status, body=b"", content_type=None, same_origin=False):
        self.send_response(status)
        if content_type:
            self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        # The settings page is embedded in an iframe of the panel window.
        self.send_header("X-Frame-Options",
                         "SAMEORIGIN" if same_origin else "DENY")
        self.send_header("Connection", "close")
        self.end_headers()
        if body and self.command != "HEAD":
            self.wfile.write(body)
        self.close_connection = True

    def _send_json(self, status, data):
        body = json.dumps(data, ensure_ascii=False).encode("utf-8")
        self._send(status, body, "application/json; charset=utf-8")

    def _path(self):
        return self.path.split("?", 1)[0]

    def _read_json(self):
        length_header = self.headers.get("Content-Length")
        if length_header is None or not length_header.isdigit():
            return None
        length = int(length_header)
        if length <= 0 or length > MAX_API_BODY:
            return None
        raw = self.rfile.read(length)
        if len(raw) != length:
            return None
        try:
            return json.loads(raw.decode("utf-8"))
        except (ValueError, UnicodeDecodeError):
            return None

    def _music_local(self):
        # Never let a LAN client or third-party page initiate system capture.
        host = self.headers.get("Host", "").lower()
        port = self.server.server_port
        allowed = {"127.0.0.1:%d" % port, "localhost:%d" % port}
        if port == 80:
            allowed.update({"127.0.0.1", "localhost"})
        origin = self.headers.get("Origin")
        if (self.client_address[0] != "127.0.0.1" or host not in allowed
                or (origin is not None and origin != "http://" + host)
                or self.headers.get("Sec-Fetch-Site") == "cross-site"):
            self._send_json(403, {"error": "请在本机窗口使用音乐律动。"})
            return False
        return True

    def do_GET(self):
        path = self._path()
        if path in ("/api/music/status", "/api/music/devices", "/api/music/smtc"):
            if not self._music_local():
                return
            if path.endswith("/status"):
                self._send_json(200, self.service.music_action("status"))
            elif path.endswith("/smtc"):
                self._send_json(200, smtc.read())
            else:
                try:
                    data = {"devices": audio.devices()}
                except Exception as exc:
                    data = {"devices": [], "error": str(exc)[:180]}
                self._send_json(200, data)
        elif path in ("/music.js", "/music.css"):
            mime = "text/javascript" if path.endswith("js") else "text/css"
            self._send(200, (paths.ASSETS_DIR / path[1:]).read_bytes(), mime + "; charset=utf-8")
        elif path in ("/app", "/app/"):
            self._send(200, paths.ASSETS_DIR.joinpath("shell.html").read_bytes(),
                       "text/html; charset=utf-8")
        elif path in ("/", "/index.html"):
            # The desktop shell embeds the untouched original page in an iframe.
            self._send(200, self.backend.html(),
                       "text/html; charset=utf-8", same_origin=True)
        elif path == "/panel":
            self._send(200, paths.ASSETS_DIR.joinpath("panel.html").read_bytes(),
                       "text/html; charset=utf-8")
        elif path == "/settings":
            self._send(200, paths.ASSETS_DIR.joinpath("settings.html").read_bytes(),
                       "text/html; charset=utf-8", same_origin=True)
        elif path == "/panel/frame":
            self._send_json(200, self.backend.panel_frame())
        elif path == "/api/settings":
            self._send_json(200, self.service.get_status())
        elif path == "/api/settings/schema":
            self._send_json(200, {
                "modes": [
                    {"value": "simulator", "label": "模拟器",
                     "description": "无需硬件，内置完整模拟时钟"},
                    {"value": "device", "label": "真实时钟",
                     "description": "通过局域网控制真实的 BK7258 时钟"},
                ],
            })
        else:
            self._send(404)

    def _handle_api_post(self, path):
        if path.startswith("/api/music/"):
            if not self._music_local():
                return
            if self.headers.get_content_type() != "application/json":
                self._send_json(415, {"error": "请使用 JSON"})
                return
        data = self._read_json()
        if data is None:
            self._send_json(400, {"ok": False, "error": "请求格式无效"})
            return
        if path in ("/api/music/start", "/api/music/stop", "/api/music/settings"):
            try:
                result = self.service.music_action(path.rsplit("/", 1)[1], data)
            except ValueError as exc:
                self._send_json(400, {"error": str(exc)})
                return
            self._send_json(200 if result["available"] else 409, result)
        elif path == "/api/settings":
            self._send_json(200, self.service.apply_settings(data))
        elif path == "/api/test-device":
            device = data.get("device", "") if isinstance(data, dict) else ""
            if not isinstance(device, str):
                device = ""
            self._send_json(200, self.service.test_device(device))
        elif path == "/api/discover":
            self._send_json(200, self.service.discover())
        else:
            self._send(404)

    def do_POST(self):
        path = self._path()
        if path.startswith("/api/"):
            self._handle_api_post(path)
            return
        if path != "/draw":
            self._send(404)
            return
        content_type = self.headers.get("Content-Type", "")
        if content_type.split(";", 1)[0].strip().lower() != \
                "application/x-www-form-urlencoded":
            self._send(400)
            return
        origin = self.headers.get("Origin")
        host = self.headers.get("Host", "")
        if origin is not None and origin != "http://" + host:
            self._send(403)
            return
        length_header = self.headers.get("Content-Length")
        if length_header is None or not length_header.isdigit():
            self._send(400)
            return
        length = int(length_header)
        if length <= 0 or length > PC_MAX_FORM:
            self._send(400)
            return
        body = self.rfile.read(length)
        if len(body) != length:
            self._send(400)
            return
        status, data = self.backend.draw(body)
        if status == 204:
            self._send(204)
        elif status == 200:
            self._send(200, data, "application/json; charset=utf-8")
        else:
            self._send(status)


def start_server(service, host="127.0.0.1", port=8765):
    """Start the HTTP server in a daemon thread. Returns (server, thread, url)."""
    server = CanvasServer((host, port), service)
    thread = threading.Thread(target=server.serve_forever,
                              name="pixelclock-http", daemon=True)
    thread.start()
    bound = server.server_address[1]
    display_host = host if host not in ("0.0.0.0", "") else "127.0.0.1"
    return server, thread, "http://%s:%d/" % (display_host, bound)
