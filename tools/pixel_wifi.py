"""Embed the offline setup page and a local AP key. Never read router credentials."""
import json
import os
import re
import secrets
import sys
import tempfile
from pathlib import Path

KEY = Path.home() / ".config" / "pixel-clock" / "ap.key"
APP = Path(__file__).resolve().parents[1] / "software/pixel_clock"
PRIVATE = APP / "build/private"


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
    if KEY.is_symlink():
        raise ValueError
    key = KEY.read_text("ascii").strip() if KEY.exists() else secrets.token_hex(8)
    if not re.fullmatch("[0-9a-f]{16}", key):
        raise ValueError
    private_write(KEY, (key + "\n").encode("ascii"))
    parts = (APP / "ap/setup.html").read_text("utf-8").split("<!--saved-->")
    if len(parts) != 3:
        raise ValueError
    header = 'static const char pc_setup_key[] = "' + key + '";\n'
    for name, part in zip(("start", "saved", "end"), parts):
        header += "static const char page_" + name + "[] =\n"
        header += "\n".join(json.dumps(line, ensure_ascii=False)
                            for line in part.splitlines(keepends=True)) + ";\n"
    private_write(PRIVATE / "wifi_local.h", header.encode("utf-8"))


if __name__ == "__main__":
    try:
        if sys.argv[1:] == ["--show"]:
            if sys.stderr.isatty():
                print("热点 PixelClock-Setup  密码 " + KEY.read_text("ascii").strip(),
                      file=sys.stderr)
                print("手机连接后访问 http://192.168.4.1/ ，请勿公开热点密码或固件。", file=sys.stderr)
        else:
            configure()
    except (ValueError, OSError):
        sys.exit("无法生成配网页面或读取热点密码，请检查 ~/.config/pixel-clock/ap.key 和工程目录权限。")
