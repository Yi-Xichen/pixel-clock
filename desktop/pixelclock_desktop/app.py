"""Desktop service and launcher.

One local HTTP server, one active backend (simulator or real clock). The
backend can be switched at runtime from the settings page; both windows pick
up the change on their next poll without restarting the application.
"""

import json
import os
import socket
import sys
import tempfile
import threading
import webbrowser
from pathlib import Path

from .proxy import DeviceProxy
from .server import ProxyBackend, SimBackend, start_server
from .simulator import Simulator

APP_ID = "pixelclock-desktop"
SETTINGS_DEFAULTS = {
    "mode": "simulator",     # "simulator" | "device"
    "device": "",            # host[:port] of a real clock
    "host": "127.0.0.1",
    "port": 8765,
    "sim_persist": True,
    "sim_boot_intro": True,
}


def data_dir():
    """Runtime data lives next to the software (portable, never in AppData)."""
    return Path(__file__).resolve().parent.parent / "data"


def default_state_file():
    return data_dir() / "device_state.json"


def default_settings_file():
    return data_dir() / "settings.json"


def parse_device(text):
    if not text:
        raise ValueError("请先填写时钟地址，例如 192.168.1.50")
    text = text.strip()
    if text.startswith("http://"):
        text = text[7:]
    if text.startswith("https://"):
        raise ValueError("时钟只提供 HTTP 局域网页面")
    text = text.rstrip("/")
    if "/" in text:
        raise ValueError("设备地址只填 IP 或 IP:端口")
    if ":" in text:
        host, port = text.rsplit(":", 1)
        if not host or not port.isdigit() or not (1 <= int(port) <= 65535):
            raise ValueError("设备端口无效: " + text)
        return host, int(port)
    if not text:
        raise ValueError("请先填写时钟地址，例如 192.168.1.50")
    return text, 80


def load_settings(path=None):
    settings = dict(SETTINGS_DEFAULTS)
    if path is None:
        return settings
    try:
        data = json.loads(Path(path).read_text("utf-8"))
    except (OSError, ValueError):
        return settings
    if not isinstance(data, dict):
        return settings
    if data.get("mode") in ("simulator", "device"):
        settings["mode"] = data["mode"]
    if isinstance(data.get("device"), str):
        settings["device"] = data["device"].strip()
    if isinstance(data.get("host"), str) and data["host"]:
        settings["host"] = data["host"]
    if isinstance(data.get("port"), int) and 0 <= data["port"] <= 65535:
        settings["port"] = data["port"]
    for key in ("sim_persist", "sim_boot_intro"):
        if isinstance(data.get(key), bool):
            settings[key] = data[key]
    return settings


def save_settings(path, settings):
    if path is None:
        return
    path = Path(path)
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        fd, tmp = tempfile.mkstemp(dir=str(path.parent))
        with os.fdopen(fd, "w", encoding="utf-8") as stream:
            json.dump(settings, stream, ensure_ascii=False, indent=2)
        os.replace(tmp, path)
    except OSError:
        pass


class DesktopApp:
    """Owns the backend(s), the local HTTP server and the desktop windows."""

    def __init__(self, mode=None, device=None, host=None, port=None,
                 state_file=None, boot_intro=None, settings_path=None,
                 sim_persist=None):
        self._lock = threading.RLock()
        if settings_path is not None:
            settings = load_settings(settings_path)
        else:
            settings = dict(SETTINGS_DEFAULTS)
            settings["sim_persist"] = state_file is not None
        if mode is not None:
            settings["mode"] = mode
        if device is not None:
            settings["device"] = str(device).strip()
        if host is not None:
            settings["host"] = host
        if port is not None:
            settings["port"] = int(port)
        if boot_intro is not None:
            settings["sim_boot_intro"] = bool(boot_intro)
        if sim_persist is not None:
            settings["sim_persist"] = bool(sim_persist)
        if settings["mode"] not in ("simulator", "device"):
            raise ValueError("未知模式: " + str(settings["mode"]))
        self._settings_path = Path(settings_path) if settings_path else None
        self._state_file_override = Path(state_file) if state_file else None
        self._settings = settings
        self._simulator = None
        self._proxy = None
        self._backend = None
        self._device_label = ""
        self._weather_stop = None
        self._weather_thread = None
        self._main_window = None
        self.stop_event = threading.Event()

        self._start_backend(settings)
        try:
            self.server, self.thread, self.url = start_server(
                self, settings["host"], settings["port"])
        except OSError:
            self._stop_weather()
            if self._simulator is not None and self._simulator.persist_path:
                with self._simulator._lock:
                    self._simulator._persist()
            raise
        self.panel_url = self.url + "panel"
        self.settings_url = self.url + "settings"
        self.app_url = self.url + "app"

    # ----------------------------------------------------------- backend
    @property
    def backend(self):
        return self._backend

    def _simulator_persist_path(self, settings):
        if self._state_file_override is not None:
            return self._state_file_override
        return default_state_file() if settings["sim_persist"] else None

    def _start_weather(self, simulator):
        self._weather_stop = threading.Event()
        stop = self._weather_stop
        thread = threading.Thread(target=self._weather_loop,
                                  args=(simulator, stop),
                                  name="pixelclock-weather", daemon=True)
        self._weather_thread = thread
        thread.start()

    def _weather_loop(self, simulator, stop):
        while not stop.is_set():
            try:
                simulator.weather_tick()
            except Exception:
                pass
            stop.wait(1.0)

    def _stop_weather(self):
        if self._weather_stop is not None:
            self._weather_stop.set()
            self._weather_stop = None
            self._weather_thread = None

    def _start_backend(self, settings):
        """Create the backend described by settings. Caller holds the lock."""
        mode = settings["mode"]
        if isinstance(self._backend, ProxyBackend):
            self._backend.music.stop()
        if mode == "device":
            dev_host, dev_port = parse_device(settings["device"])
            if self._simulator is not None:
                self._simulator.music.stop()
            self._stop_weather()
            self._persist_simulator()
            self._simulator = None
            self._proxy = DeviceProxy(dev_host, dev_port)
            self._backend = ProxyBackend(self._proxy)
            self._device_label = dev_host if dev_port == 80 \
                else "%s:%d" % (dev_host, dev_port)
            return
        if self._simulator is None:
            self._simulator = Simulator(
                boot_intro=settings["sim_boot_intro"],
                persist_path=self._simulator_persist_path(settings))
            self._start_weather(self._simulator)
        else:
            # Keep the running simulator when only its options change.
            self._simulator.persist_path = self._simulator_persist_path(settings)
            if self._simulator.persist_path is not None:
                with self._simulator._lock:
                    self._simulator._persist()
        self._proxy = None
        self._backend = SimBackend(self._simulator)
        self._device_label = "模拟器"

    def _persist_simulator(self):
        sim = self._simulator
        if sim is not None and sim.persist_path is not None:
            with sim._lock:
                sim._persist()

    # ----------------------------------------------------------- settings API
    def get_status(self):
        with self._lock:
            status = dict(self._settings)
            state_file = ""
            if self._simulator is not None and self._simulator.persist_path:
                state_file = str(self._simulator.persist_path)
            elif self._settings["mode"] == "simulator" and \
                    self._settings["sim_persist"]:
                state_file = str(self._simulator_persist_path(self._settings))
            status.update({
                "app": APP_ID,
                "device_label": self._device_label,
                "url": self.url,
                "panel_url": self.panel_url,
                "settings_url": self.settings_url,
                "app_url": self.app_url,
                "settings_path": str(self._settings_path)
                if self._settings_path else "",
                "sim_state_file": state_file,
            })
            return status

    def apply_settings(self, patch):
        """Validate and apply settings live. Returns a JSON-friendly dict."""
        if not isinstance(patch, dict):
            return {"ok": False, "error": "设置格式无效"}
        with self._lock:
            new = dict(self._settings)
            if "mode" in patch:
                if patch["mode"] not in ("simulator", "device"):
                    return {"ok": False, "error": "未知模式"}
                new["mode"] = patch["mode"]
            if "device" in patch:
                if not isinstance(patch["device"], str):
                    return {"ok": False, "error": "设备地址无效"}
                new["device"] = patch["device"].strip()
            for key in ("sim_persist", "sim_boot_intro"):
                if key in patch:
                    if not isinstance(patch[key], bool):
                        return {"ok": False, "error": "开关参数无效"}
                    new[key] = patch[key]
            if new["mode"] == "device":
                try:
                    parse_device(new["device"])
                except ValueError as exc:
                    return {"ok": False, "error": str(exc)}
            old = self._settings
            try:
                if not (old["mode"] == "simulator" and
                        new["mode"] == "simulator"):
                    self._start_backend(new)
                else:
                    # Same backend: update persistence and remember boot flag.
                    self._start_backend(new)
            except Exception as exc:  # keep old backend on failure
                try:
                    self._start_backend(old)
                except Exception:
                    pass
                return {"ok": False, "error": "切换失败: %s" % exc}
            self._settings = new
            save_settings(self._settings_path, new)
            result = {"ok": True}
            result.update(self.get_status())
            return result

    def test_device(self, device):
        """Try one state request against a real clock address."""
        try:
            dev_host, dev_port = parse_device(device)
        except ValueError as exc:
            return {"ok": False, "error": str(exc)}
        proxy = DeviceProxy(dev_host, dev_port, timeout=3)
        try:
            status, data = proxy.draw(b"state=1")
        except Exception as exc:
            return {"ok": False, "error": "无法连接设备：%s" % exc}
        if status != 200 or not data:
            return {"ok": False, "error": "设备返回 HTTP %d" % status}
        try:
            state = json.loads(data.decode("utf-8"))
        except (ValueError, UnicodeDecodeError):
            return {"ok": False, "error": "设备响应不是有效的状态数据"}
        version = state.get("version", "")
        ip = state.get("ip", dev_host)
        return {"ok": True, "ip": ip, "version": version,
                "message": "已连接 V%s（%s）" % (version, ip)}

    def discover(self, timeout=0.5):
        """Scan the local LAN for real Pixel Clock devices."""
        from . import discovery
        result = discovery.discover_devices(timeout=timeout)
        result["ok"] = True
        return result

    def reload_settings(self):
        """Pick up a settings file edited outside the app (not used by UI)."""
        with self._lock:
            data = load_settings(self._settings_path)
            return self.apply_settings(data)

    # ------------------------------------------------------------- windows
    def print_urls(self):
        print("像素时钟主界面:", self.app_url)
        print("原始控制中心:  ", self.url)
        if self._settings["mode"] == "device":
            print("已连接真实设备:", self._device_label)

    def run(self, gui=True):
        self.print_urls()
        if not gui:
            self.wait_forever()
            return
        try:
            import webview
        except Exception:
            webview = None
        if webview is None:
            self.run_in_browser()
            return
        try:
            self._run_webview(webview)
        except Exception as exc:
            print("内嵌窗口启动失败，改用系统浏览器:", exc)
            self.run_in_browser()
        finally:
            self.shutdown()

    def _run_webview(self, webview):
        class _Api:
            @staticmethod
            def quit():
                window = self._main_window
                if window is not None:
                    try:
                        window.destroy()
                    except Exception:
                        pass

        window = webview.create_window(
            "像素时钟 · 设备控制中心", self.app_url,
            width=1210, height=830, min_size=(920, 620),
            js_api=_Api())
        self._main_window = window
        icon = os.path.join(os.path.dirname(__file__), "assets",
                            "pixelclock.ico")
        storage = data_dir() / "webview"
        try:
            storage.mkdir(parents=True, exist_ok=True)
        except OSError:
            pass
        try:
            webview.start(icon=icon if os.path.exists(icon) else None,
                          private_mode=False, storage_path=str(storage))
        except TypeError:
            webview.start()

    def run_in_browser(self):
        webbrowser.open(self.app_url)
        self.wait_forever()

    def wait_forever(self):
        try:
            while not self.stop_event.wait(0.5):
                pass
        except KeyboardInterrupt:
            pass
        finally:
            self.shutdown()

    def music_action(self, action, patch=None):
        # Serialize starts with backend replacement and shutdown.
        with self._lock:
            if self.stop_event.is_set():
                return {"available": False, "running": False, "message": "软件正在退出。"}
            music = self._simulator.music if self._simulator else self._backend.music
            if action == "status":
                return music.status()
            return music.command(action, patch)

    def shutdown(self):
        with self._lock:
            self.stop_event.set()
            if isinstance(self._backend, ProxyBackend):
                self._backend.music.stop()
            if self._simulator is not None:
                self._simulator.music.stop()
        try:
            self.server.shutdown()
            self.server.server_close()
        except Exception:
            pass
        self._stop_weather()
        self._persist_simulator()


def probe_existing_instance(url, timeout=1.0):
    """Return True when url is a running PixelClock desktop server."""
    import urllib.request
    try:
        with urllib.request.urlopen(url + "api/settings", timeout=timeout) as res:
            data = json.loads(res.read(4096).decode("utf-8"))
            return data.get("app") == APP_ID
    except Exception:
        return False


def port_in_use(host, port):
    if not port:
        return False
    target = "127.0.0.1" if host in ("0.0.0.0", "", "::") else host
    try:
        with socket.create_connection((target, port), timeout=0.5):
            return True
    except OSError:
        return False


def attach_to_existing(url, gui=True):
    """Open the main window of an already running instance and return."""
    app_url = url + "app"
    if not gui:
        print("像素时钟已在运行:", app_url)
        return
    try:
        import webview
    except Exception:
        webbrowser.open(app_url)
        return
    try:
        storage = data_dir() / "webview"
        storage.mkdir(parents=True, exist_ok=True)
        webview.create_window("像素时钟 · 设备控制中心", app_url,
                              width=1210, height=830, min_size=(920, 620))
        webview.start(private_mode=False, storage_path=str(storage))
    except Exception:
        webbrowser.open(app_url)


def main(argv=None):
    import argparse
    parser = argparse.ArgumentParser(
        prog="pixelclock-desktop",
        description="桌面像素时钟控制中心与像素画板的 Python 软件（复用原始 canvas.html）")
    parser.add_argument("--mode", choices=("simulator", "device"), default=None,
                        help="后端类型；不填则沿用设置页保存的选择")
    parser.add_argument("--device", metavar="IP[:PORT]",
                        help="真实时钟地址（仅 --mode device 使用）")
    parser.add_argument("--host", default=None,
                        help="本地服务监听地址；不填则沿用设置（默认 127.0.0.1）")
    parser.add_argument("--port", type=int, default=None,
                        help="本地服务端口；不填则沿用设置（默认 8765）")
    parser.add_argument("--state-file", metavar="PATH",
                        help="模拟器持久化文件，默认 desktop\\data\\device_state.json")
    parser.add_argument("--settings-file", metavar="PATH",
                        help="应用设置文件，默认 desktop\\data\\settings.json")
    parser.add_argument("--no-persist", action="store_true",
                        help="本次运行不读写模拟器状态文件")
    parser.add_argument("--no-boot-intro", action="store_true",
                        help="本次运行模拟器不播放开机动画")
    parser.add_argument("--no-gui", action="store_true",
                        help="不打开桌面窗口，只运行本地服务")
    parser.add_argument("--version", action="version",
                        version="pixelclock-desktop 1.4.0")
    args = parser.parse_args(argv)

    settings_path = (Path(args.settings_file) if args.settings_file
                     else default_settings_file())
    stored = load_settings(settings_path)
    effective = dict(stored)
    if args.mode is not None:
        effective["mode"] = args.mode
    if args.device is not None:
        effective["device"] = args.device
    if args.host is not None:
        effective["host"] = args.host
    if args.port is not None:
        effective["port"] = args.port
    if args.mode == "device" and not effective["device"]:
        parser.error("--mode device 需要 --device IP[:PORT]")

    # A second double-click should reuse the running instance instead of
    # failing on the busy port.
    if args.port is None and effective["port"] and args.mode is None:
        existing = "http://127.0.0.1:%d/" % effective["port"]
        if port_in_use(effective["host"], effective["port"]) and \
                probe_existing_instance(existing):
            attach_to_existing(existing, gui=not args.no_gui)
            return 0

    try:
        app = DesktopApp(
            mode=args.mode, device=args.device, host=args.host,
            port=args.port, state_file=args.state_file,
            boot_intro=False if args.no_boot_intro else None,
            sim_persist=False if args.no_persist else None,
            settings_path=settings_path)
    except OSError:
        raise RuntimeError(
            "本地端口 %s 已被其他程序占用。请关闭占用该端口的程序，或使用 --port 指定其他端口。"
            % effective["port"])
    app.run(gui=not args.no_gui)
    return 0


if __name__ == "__main__":
    sys.exit(main())
