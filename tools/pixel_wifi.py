"""Embed the offline setup page without reading or generating credentials."""
import json
import os
import sys
import tempfile
from pathlib import Path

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
    html = (APP / "ap/setup.html").read_text("utf-8")
    start, rest = html.split("<!--networks-->")
    fields, saved, end = rest.split("<!--saved-->")
    header = ""
    for name, part in (("start", start), ("fields", fields), ("saved", saved), ("end", end)):
        header += "static const char page_" + name + "[] =\n"
        header += "\n".join(json.dumps(line, ensure_ascii=False)
                            for line in part.splitlines(keepends=True)) + ";\n"
    private_write(PRIVATE / "wifi_local.h", header.encode("utf-8"))
    canvas = (APP / "ap/canvas.html").read_text("utf-8")
    lines = (json.dumps(line, ensure_ascii=False) for line in canvas.splitlines(keepends=True))
    canvas_header = "static const char canvas_html[] =\n" + "\n".join(lines) + ";\n"
    private_write(PRIVATE / "canvas_page.h", canvas_header.encode("utf-8"))


if __name__ == "__main__":
    try:
        configure()
    except (ValueError, OSError):
        sys.exit("无法生成配网页面，请检查 setup.html 和构建目录权限。")
