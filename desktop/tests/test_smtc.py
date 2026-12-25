import unittest
from unittest.mock import patch

from pixelclock_desktop import smtc


class SmtcTests(unittest.TestCase):
    def test_seconds_accepts_common_winrt_shapes(self):
        class Ticks:
            duration = 20_000_000

        self.assertAlmostEqual(smtc._seconds(Ticks()), 2.0)
        self.assertEqual(smtc._seconds(3), 3.0)
        self.assertIsNone(smtc._seconds(None))

    def test_read_is_graceful_outside_windows(self):
        with patch.object(smtc.sys, "platform", "linux"):
            state = smtc.read()
        self.assertFalse(state["available"])
        self.assertFalse(state["session"])
        self.assertIn("Windows", state["error"])

    def test_read_reports_missing_dependency(self):
        with patch.object(smtc.sys, "platform", "win32"), \
                patch.object(smtc, "_read_session", side_effect=ImportError("missing")):
            state = smtc.read()
        self.assertFalse(state["available"])
        self.assertIn("SMTC", state["error"])
