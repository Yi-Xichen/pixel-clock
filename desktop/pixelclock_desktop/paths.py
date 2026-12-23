"""Locations of the firmware sources reused by the desktop software."""

from pathlib import Path

APP_DIR = Path(__file__).resolve().parent.parent
PIXEL_CLOCK_DIR = APP_DIR.parent / "software" / "pixel_clock"
AP_DIR = PIXEL_CLOCK_DIR / "ap"
ASSETS_DIR = Path(__file__).resolve().parent / "assets"

CANVAS_HTML = AP_DIR / "canvas.html"
CONTROL_H = AP_DIR / "control.h"
PRESETS_H = AP_DIR / "presets.h"
