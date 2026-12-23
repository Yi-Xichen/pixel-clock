import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from pixelclock_desktop import weather as W
from pixelclock_desktop.protocol import City

HEADER = ("HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n"
          "latitude,longitude,elevation,utc_offset_seconds,timezone,timezone_abbreviation\n"
          "30.26,120.14,11,0,GMT,GMT\n\n"
          "time,temperature_2m (°C),weather_code (wmo code),is_day ()\n")


class WeatherTests(unittest.TestCase):
    def test_parse_rounding_and_validation(self):
        t = 1797774300
        s = W.parse_response(HEADER + "1797774300,-0.5,73,0\n", t)
        self.assertEqual((s.stamp, s.degrees, s.code, s.day),
                         (t, -1, 73, 0))
        s = W.parse_response(HEADER + "1797774300,24.5,2,1\r\n", t)
        self.assertEqual((s.degrees, s.code, s.day), (25, 2, 1))
        for bad, utc in ((HEADER + "1797774300,99.5,2,1\n", t),
                         (HEADER + "1797774300,0.1,4,0\n", t),
                         (HEADER + "1797774300,NaN,1,1\n", t),
                         (HEADER + "1797774300,9.1,0,1", t),
                         (HEADER + "1797774300,9.1,0,1\n", t + 7201),
                         ("HTTP/1.1 500 Error\r\n\r\n", t)):
            self.assertIsNone(W.parse_response(bad, utc))

    def test_quality(self):
        t = 1797774300
        state = W.WeatherState(city=City(lat=1, lon=2, enabled=1, name="61"))
        self.assertEqual(W.quality(state, t, W.PC_SYNCED), 0)
        state.data = W.Sample(stamp=t, degrees=20, code=1, day=1)
        self.assertEqual(W.quality(state, t, W.PC_SYNCED), 1)
        self.assertEqual(W.quality(state, t + 1, W.PC_JOINING), 2)
        state.failed = 1
        self.assertEqual(W.quality(state, t, W.PC_SYNCED), 2)
        self.assertEqual(W.quality(state, t + 7200, W.PC_OFFLINE), 2)
        self.assertEqual(W.quality(state, t + 7201, W.PC_SYNCED), 0)
        self.assertEqual(W.quality(state, t - 301, W.PC_SYNCED), 0)

    def test_phase(self):
        start = 0
        start, ph = W.phase(start, 10, 1)
        self.assertEqual((start, ph), (10, 0))
        self.assertEqual(W.phase(start, 30000009, 1)[1], 0)
        self.assertEqual(W.phase(start, 30000010, 1)[1], 1)
        self.assertEqual(W.phase(start, 35000009, 1)[1], 20)
        self.assertEqual(W.phase(start, 35000010, 1)[1], 0)
        self.assertEqual(W.phase(start, 65000010, 1)[1], 1)
        start, ph = W.phase(start, 65000011, 0)
        self.assertEqual((start, ph), (0, 0))
        start, ph = W.phase(start, 68000000, 1)
        self.assertEqual((start, ph), (68000000, 0))

    def test_url(self):
        c = City(lat=302937, lon=-1201614, enabled=1, name="61")
        self.assertEqual(W.coordinate(302937), "30.2937")
        self.assertEqual(W.coordinate(-1201614), "-120.1614")
        self.assertEqual(W.coordinate(0), "0.0000")
        url = W.build_url(c)
        self.assertIn("latitude=30.2937&longitude=-120.1614", url)
        self.assertIn("format=csv", url)

    def test_parse_http_body(self):
        t = 1797774300
        body = ("latitude,longitude,elevation,utc_offset_seconds,timezone,timezone_abbreviation\n"
                "30.26,120.14,11,0,GMT,GMT\n\n"
                "time,temperature_2m (°C),weather_code (wmo code),is_day ()\n"
                "%d,18.4,1,1\n" % t)
        s = W.parse_http_response(body, t)
        self.assertEqual((s.degrees, s.code, s.day), (18, 1, 1))


if __name__ == "__main__":
    unittest.main()
