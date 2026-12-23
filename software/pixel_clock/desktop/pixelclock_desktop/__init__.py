"""Pixel Clock Desktop: LAN control center and pixel canvas as Python software."""

from .app import DesktopApp, main
from .simulator import Simulator

__all__ = ["DesktopApp", "Simulator", "main"]
__version__ = "1.2.0"
