import http.server
import json
import os
import sys
import threading
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from pixelclock_desktop import discovery


class _ClockStub(http.server.BaseHTTPRequestHandler):
    status = 200
    payload = json.dumps({"version": "8.3.2", "ip": "127.0.0.1",
                          "rgb": "0" * 768}).encode("utf-8")

    def log_message(self, *args):
        pass

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        self.rfile.read(length)
        body = self.payload if self.status == 200 else b""
        self.send_response(self.status)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if body:
            self.wfile.write(body)


class DiscoveryTests(unittest.TestCase):
    def setUp(self):
        _ClockStub.status = 200
        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0),
                                                      _ClockStub)
        self.port = self.server.server_address[1]
        self.thread = threading.Thread(target=self.server.serve_forever,
                                       daemon=True)
        self.thread.start()

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()

    def test_probe_finds_clock(self):
        found = discovery.probe_device("127.0.0.1", self.port, timeout=1)
        self.assertIsNotNone(found)
        self.assertEqual(found["ip"], "127.0.0.1")
        self.assertEqual(found["version"], "8.3.2")
        self.assertEqual(found["device"], "127.0.0.1:%d" % self.port)

    def test_probe_ignores_non_clock(self):
        _ClockStub.status = 404
        self.assertIsNone(discovery.probe_device("127.0.0.1", self.port,
                                                 timeout=1))
        _ClockStub.status = 200
        _ClockStub.payload = b'{"version":"1.0"}'
        self.assertIsNone(discovery.probe_device("127.0.0.1", self.port,
                                                 timeout=1))
        _ClockStub.payload = b"not json"
        self.assertIsNone(discovery.probe_device("127.0.0.1", self.port,
                                                 timeout=1))

    def test_probe_unreachable(self):
        self.assertIsNone(discovery.probe_device("127.0.0.1", 1, timeout=0.5))

    def test_discover_hosts_override(self):
        result = discovery.discover_devices(hosts=["127.0.0.1"], port=self.port,
                                            timeout=1)
        self.assertEqual(result["scanned"], 1)
        self.assertEqual(len(result["devices"]), 1)
        self.assertEqual(result["devices"][0]["version"], "8.3.2")

    def test_local_networks_shape(self):
        nets = discovery.local_ipv4_networks()
        for net in nets:
            self.assertEqual(net.prefixlen, 24)
            self.assertFalse(net.is_loopback)


if __name__ == "__main__":
    unittest.main()
