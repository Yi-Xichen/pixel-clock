"""UDP frame protocol tests. No clock or hardware needed."""
import socket
import struct
import threading
import unittest

import pixelclock_desktop.proxy as proxy_module
from pixelclock_desktop.proxy import DeviceError, DeviceProxy


class UdpFrameTests(unittest.TestCase):
    def test_frame_packet_layout(self):
        receiver = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        receiver.bind(("127.0.0.1", 0))
        receiver.settimeout(1)
        port = receiver.getsockname()[1]
        old_port = proxy_module.UDP_PORT
        proxy_module.UDP_PORT = port
        proxy = DeviceProxy("127.0.0.1")
        try:
            body = b"pixels=" + b"8" * 256
            proxy.udp_frame(body, 0x12345678)
            packet, address = receiver.recvfrom(512)
            self.assertEqual(address[0], "127.0.0.1")
            self.assertEqual(packet[:4], b"PCU1")
            self.assertEqual(struct.unpack("!I", packet[4:8])[0], 0x12345678)
            self.assertEqual(packet[8:], b"8" * 256)
        finally:
            proxy.close_udp()
            proxy_module.UDP_PORT = old_port
            receiver.close()

    def test_retries_frame_after_keepalive_close(self):
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.bind(("127.0.0.1", 0))
        listener.listen(2)
        port = listener.getsockname()[1]
        accepted = []

        def serve():
            for index in range(2):
                conn, _ = listener.accept()
                accepted.append(index)
                conn.recv(1024)
                if index == 0:
                    conn.close()
                    continue
                conn.sendall(
                    b"HTTP/1.1 204 No Content\r\n"
                    b"Content-Length: 0\r\nConnection: close\r\n\r\n")
                conn.close()

        threading.Thread(target=serve, daemon=True).start()
        proxy = DeviceProxy("127.0.0.1", port, timeout=1)
        try:
            self.assertEqual(proxy.draw(b"pixels=" + b"0" * 256)[0], 204)
            self.assertEqual(len(accepted), 2)
        finally:
            proxy.close_udp()
            listener.close()

    def test_rejects_invalid_frame(self):
        proxy = DeviceProxy("127.0.0.1")
        with self.assertRaises(DeviceError):
            proxy.udp_frame(b"pixels=short", 1)


if __name__ == "__main__":
    unittest.main()
