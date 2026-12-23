"""Start the desktop software: python run.py [options].

With pythonw.exe (the desktop shortcut / launcher) there is no console, so
startup errors are written to a log file and shown in a message box.
"""

import os
import sys
import traceback
from pathlib import Path

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))


def _log_dir():
    """Keep error.log inside the software directory, not on C: user profiles."""
    return ROOT / "data"


def _report(exc):
    text = "".join(traceback.format_exception(type(exc), exc,
                                             exc.__traceback__))
    log_path = _log_dir() / "error.log"
    try:
        log_path.parent.mkdir(parents=True, exist_ok=True)
        log_path.write_text(text, encoding="utf-8")
    except OSError:
        log_path = None
    message = "像素时钟启动失败：\n\n%s\n\n%s" % (
        str(exc) or type(exc).__name__,
        ("详细信息已写入：\n%s" % log_path) if log_path else "")
    try:
        import ctypes
        ctypes.windll.user32.MessageBoxW(0, message, "像素时钟", 0x10)
    except Exception:
        print(text, file=sys.stderr)


if __name__ == "__main__":
    try:
        from pixelclock_desktop.app import main
        code = main()
    except SystemExit:
        raise
    except Exception as exc:  # noqa: BLE001 - desktop error dialog
        _report(exc)
        sys.exit(1)
    sys.exit(code)
