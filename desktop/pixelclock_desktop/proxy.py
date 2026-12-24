"""Real-device backend: forward /draw to the clock on the LAN.

The clock only accepts requests whose Host and Origin name its own IP
(ap/http_form.h), so the proxy rewrites those headers. The original
canvas.html is still served locally and is never modified. Requests reuse
a keep-alive connection when the firmware supports it.
"""

import http.client
import json
import threading
import time

BLANK_RGB = "0" * 768
_MODE_LABELS = ("时钟", "日期", "静态图", "动画", "天气")


class DeviceError(Exception):
    pass


class DeviceProxy:
    def __init__(self, host, port=80, timeout=6):
        self.host = host
        self.port = int(port)
        self.timeout = timeout
        self._lock = threading.Lock()
        self._http_lock = threading.Lock()
        self._conn = None
        self._rgb = BLANK_RGB
        self._state = None
        self._last_ok = 0.0

    def _authority(self):
        return self.host if self.port == 80 else "%s:%d" % (self.host, self.port)

    def _remember(self, parsed):
        # Album reads, saves and erases return slot arrays, not device state.
        if not isinstance(parsed, dict):
            return
        with self._lock:
            rgb = parsed.get("rgb")
            if isinstance(rgb, str) and len(rgb) == 768:
                self._rgb = rgb
            self._state = parsed
            self._last_ok = time.monotonic()

    def _drop_connection(self):
        conn, self._conn = self._conn, None
        if conn is not None:
            try:
                conn.close()
            except OSError:
                pass

    def draw(self, body, *, timeout=None):
        """POST body bytes to the device /draw. Returns (status, body bytes)."""
        timeout_value = self.timeout if timeout is None else timeout
        headers = {
            "Host": self._authority(),
            "Origin": "http://" + self._authority(),
            "Content-Type": "application/x-www-form-urlencoded",
            "Content-Length": str(len(body)),
            "Connection": "keep-alive",
        }
        with self._http_lock:
            try:
                if self._conn is None:
                    self._conn = http.client.HTTPConnection(
                        self.host, self.port, timeout=timeout_value)
                else:
                    self._conn.timeout = timeout_value
                    if self._conn.sock is not None:
                        self._conn.sock.settimeout(timeout_value)
                conn = self._conn
                conn.request("POST", "/draw", body=body, headers=headers)
                response = conn.getresponse()
                data = response.read()
                status = response.status
                if response.will_close:
                    self._drop_connection()
            except (OSError, http.client.HTTPException) as exc:
                self._drop_connection()
                raise DeviceError(str(exc)) from exc
        if status == 200 and data:
            try:
                self._remember(json.loads(data.decode("utf-8")))
            except (ValueError, UnicodeDecodeError):
                pass
        return status, data

    def panel_frame(self):
        with self._lock:
            state = self._state
            rgb = self._rgb
            age = time.monotonic() - self._last_ok if self._last_ok else None
        if not state:
            return {"rgb": BLANK_RGB, "mode": 0, "label": "等待设备",
                    "power": 1, "intro": 0, "paused": 0, "preset": 0,
                    "connected": False, "version": ""}
        mode = state.get("mode", 0)
        label = _MODE_LABELS[mode] if 0 <= mode < len(_MODE_LABELS) else "时钟"
        if state.get("intro"):
            label = "开机动画"
        if not state.get("power"):
            label = "已熄屏"
        elif state.get("weather"):
            label = "天气"
        return {
            "rgb": rgb,
            "mode": mode,
            "label": label,
            "power": state.get("power", 1),
            "intro": state.get("intro", 0),
            "paused": state.get("paused", 0),
            "preset": state.get("preset", 0),
            "connected": age is not None and age < 15,
            "version": state.get("version", ""),
            "ip": state.get("ip", self.host),
        }
