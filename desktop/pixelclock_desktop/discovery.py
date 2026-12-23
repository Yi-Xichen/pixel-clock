"""Find real Pixel Clock devices on the local LAN.

The firmware does not advertise itself (no mDNS/SSDP); it only runs the
canvas HTTP server on port 80. Discovery therefore probes port 80 on the
local /24 subnet(s) with the same state=1 request the webpage uses.
"""

import concurrent.futures
import http.client
import ipaddress
import json
import socket

PROBE_BODY = b"state=1"


def local_ipv4_networks():
    """Return the /24 networks of the machine's active IPv4 addresses."""
    ips = set()
    try:
        probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            probe.connect(("10.255.255.255", 1))
            ips.add(probe.getsockname()[0])
        finally:
            probe.close()
    except OSError:
        pass
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None,
                                       socket.AF_INET):
            ips.add(info[4][0])
    except OSError:
        pass
    networks = []
    for ip in sorted(ips):
        try:
            addr = ipaddress.IPv4Address(ip)
        except ValueError:
            continue
        if addr.is_loopback or addr.is_link_local or addr.is_unspecified:
            continue
        net = ipaddress.IPv4Network("%s/24" % addr, strict=False)
        if net not in networks:
            networks.append(net)
    return networks[:4]


def probe_device(ip, port=80, timeout=0.6):
    """Return device info if ip:port answers like a Pixel Clock, else None."""
    authority = ip if port == 80 else "%s:%d" % (ip, port)
    headers = {
        "Host": authority,
        "Origin": "http://" + authority,
        "Content-Type": "application/x-www-form-urlencoded",
        "Content-Length": str(len(PROBE_BODY)),
        "Connection": "close",
    }
    conn = None
    try:
        conn = http.client.HTTPConnection(ip, port, timeout=timeout)
        conn.request("POST", "/draw", body=PROBE_BODY, headers=headers)
        response = conn.getresponse()
        data = response.read(65536)
        if response.status != 200:
            return None
        state = json.loads(data.decode("utf-8"))
        rgb = state.get("rgb")
        version = state.get("version")
        if not (isinstance(rgb, str) and len(rgb) == 768 and
                set(rgb) <= set("012345678")):
            return None
        if not (isinstance(version, str) and version):
            return None
        return {
            "ip": ip,
            "device": authority,
            "version": version,
            "state_ip": state.get("ip", ip),
        }
    except (OSError, ValueError, UnicodeDecodeError,
            http.client.HTTPException):
        return None
    finally:
        if conn is not None:
            try:
                conn.close()
            except Exception:
                pass


def discover_devices(timeout=0.5, max_workers=128, networks=None,
                     hosts=None, port=80):
    """Scan local /24 networks (or explicit hosts) for Pixel Clock devices."""
    if hosts is None:
        nets = networks if networks is not None else local_ipv4_networks()
        host_list = []
        seen = set()
        for net in nets:
            for host in net.hosts():
                text = str(host)
                if text not in seen:
                    seen.add(text)
                    host_list.append(text)
        network_names = [str(n) for n in nets]
        host_list = host_list[:1020]
    else:
        host_list = list(hosts)
        network_names = []
    if not host_list:
        return {"devices": [], "networks": network_names, "scanned": 0}
    found = []
    workers = max(1, min(max_workers, len(host_list)))
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
        futures = [pool.submit(probe_device, host, port, timeout)
                   for host in host_list]
        for future in concurrent.futures.as_completed(futures):
            result = future.result()
            if result:
                found.append(result)
    def sort_key(item):
        try:
            return (0, int(ipaddress.IPv4Address(item["ip"])))
        except ValueError:
            return (1, item["ip"])

    found.sort(key=sort_key)
    return {"devices": found, "networks": network_names,
            "scanned": len(host_list)}
