"""Collect the network settings locally. Never put secrets in argv or logs."""
import getpass
import json
import os
import sys
import tempfile
import warnings
from pathlib import Path

HOME_CONFIG = Path.home() / ".config" / "pixel-clock" / "wifi.json"
HEADER = Path(__file__).resolve().parents[1] / "software/pixel_clock/build/private/wifi_local.h"


def validate(ssid, password):
    if not isinstance(ssid, str) or not isinstance(password, str):
        raise ValueError
    if any(c in ssid or c in password for c in ("\x00", "\n", "\r")):
        raise ValueError
    name, key = ssid.encode(), password.encode()
    if not 1 <= len(name) <= 32 or not 8 <= len(key) <= 63:
        raise ValueError
    return name, key


def private_write(path, data):
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    if path.is_symlink():
        raise ValueError
    if path.is_file() and path.read_bytes() == data:
        path.chmod(0o600)
        return
    tmp = None
    try:
        with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
            tmp = Path(stream.name)
            stream.write(data)
        os.replace(tmp, path)
    finally:
        if tmp and tmp.exists():
            tmp.unlink()


def configure():
    if not HOME_CONFIG.is_file() or os.getenv("PIXEL_WIFI_SETUP") == "1":
        if not sys.stdin.isatty():
            sys.exit("请在虚拟机的交互式 Bash 中执行 PIXEL_WIFI_SETUP=1 pixelbuild。")
        print("首次配置 2.4 GHz Wi-Fi。凭据保存在本机，并编入固件，请勿公开固件。")
        ssid = input("Wi-Fi 名称（SSID）> ")
        with warnings.catch_warnings():
            warnings.simplefilter("error", getpass.GetPassWarning)
            key = getpass.getpass("Wi-Fi 密码（不回显）> ")
        name, password = validate(ssid, key)
        private_write(HOME_CONFIG, json.dumps({"ssid": ssid, "password": key}).encode())
    else:
        if HOME_CONFIG.is_symlink():
            raise ValueError
        HOME_CONFIG.chmod(0o600)
        cfg = json.loads(HOME_CONFIG.read_text(encoding="utf-8"))
        name, password = validate(cfg["ssid"], cfg["password"])

    # Numeric byte arrays avoid C escaping, including in UTF-8 SSIDs.
    def literal(buf):
        return "{" + ",".join(str(b) for b in buf) + ",0}"
    header = ("/* Local only. Do not publish. */\n"
              "static const unsigned char pc_ssid[] = " + literal(name) + ";\n"
              "static const unsigned char pc_key[] = " + literal(password) + ";\n")
    private_write(HEADER, header.encode("ascii"))


if __name__ == "__main__":
    try:
        configure()
    except (ValueError, TypeError, KeyError, EOFError, OSError, KeyboardInterrupt, getpass.GetPassWarning):
        sys.exit("Wi-Fi 配置失败。SSID 为 1～32 字节，密码为 8～63 字节。请检查文件权限并执行 PIXEL_WIFI_SETUP=1 pixelbuild。")
