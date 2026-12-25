"""Read the current Windows System Media Transport Controls session."""
import asyncio
import sys
import time


def _seconds(value):
    """Convert a WinRT TimeSpan or a Python duration to seconds."""
    if value is None:
        return None
    total = getattr(value, "total_seconds", None)
    if callable(total):
        return float(total())
    ticks = getattr(value, "duration", None)
    if ticks is not None:
        return float(ticks) / 10_000_000
    if isinstance(value, (int, float)):
        return float(value)
    return None


def _status_name(value):
    if value is None:
        return "unknown"
    text = str(value).rsplit(".", 1)[-1].lower()
    return text.replace("_", "-")


async def _read_session():
    from winrt.windows.media.control import (
        GlobalSystemMediaTransportControlsSessionManager,
    )

    manager = await GlobalSystemMediaTransportControlsSessionManager.request_async()
    session = manager.get_current_session()
    if session is None:
        return {"available": True, "session": False, "status": "none"}

    properties = await session.try_get_media_properties_async()
    playback = session.get_playback_info()
    timeline = session.get_timeline_properties()
    position = _seconds(getattr(timeline, "position", None))
    duration = _seconds(getattr(timeline, "end_time", None))
    if duration is not None:
        start = _seconds(getattr(timeline, "start_time", None)) or 0
        duration -= start
    return {
        "available": True,
        "session": True,
        "app": getattr(session, "source_app_user_model_id", "") or "",
        "title": getattr(properties, "title", "") or "",
        "artist": getattr(properties, "artist", "") or "",
        "album": getattr(properties, "album_title", "") or "",
        "status": _status_name(getattr(playback, "playback_status", None)),
        "position": max(0.0, position or 0.0),
        "duration": max(0.0, duration) if duration is not None else None,
        "updated": time.monotonic(),
    }


def read():
    """Return a JSON-safe snapshot without raising on unsupported systems."""
    if sys.platform != "win32":
        return {"available": False, "session": False,
                "error": "SMTC 仅支持 Windows。"}
    try:
        return asyncio.run(_read_session())
    except ImportError as exc:
        return {"available": False, "session": False,
                "error": "缺少 Windows SMTC 依赖，请重新运行启动脚本。"}
    except Exception as exc:
        return {"available": False, "session": False,
                "error": "SMTC 读取失败：%s" % str(exc)[:180]}
