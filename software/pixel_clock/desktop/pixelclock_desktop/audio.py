"""Local output capture. Only matched WASAPI loopback endpoints are opened."""
from contextlib import contextmanager
import sys
import time

RATE = 48000
BLOCK = 480  # 10 ms, independent of the requested display rate


@contextmanager
def _windows_audio():
    if sys.platform != "win32":
        raise RuntimeError("系统声音需要 Windows，可选择「节拍演示」试用。")
    # SoundCard 0.4.6 calls CoInitializeEx at import and treats S_FALSE as
    # an error. Let it import first on this worker, before taking our own
    # COM reference. A cached import does not initialize subsequent threads.
    try:
        import soundcard
    except Exception as exc:
        detail = f"{type(exc).__name__}: {exc}"
        raise RuntimeError(f"无法加载 soundcard（{detail}）") from exc

    import ctypes
    ole = ctypes.windll.ole32
    result = ole.CoInitializeEx(None, 0)
    if result < 0:
        raise RuntimeError(f"音频线程 COM 初始化失败（0x{result & 0xffffffff:08X}）")
    try:
        yield soundcard
    finally:
        # Both S_OK and S_FALSE must be balanced on this thread.
        ole.CoUninitialize()


def _outputs(sc):
    loops = {m.id: m for m in sc.all_microphones(include_loopback=True)
             if getattr(m, "isloopback", False)}
    return {s.id: (s.name, loops[s.id]) for s in sc.all_speakers()
            if s.id in loops}


def devices():
    with _windows_audio() as sc:
        default = sc.default_speaker()
        return [{"id": key, "name": name, "default": bool(default and default.id == key)}
                for key, (name, _) in _outputs(sc).items()]


def _default_id(sc):
    device = sc.default_speaker()
    if not device:
        raise RuntimeError("没有默认播放设备，请连接耳机或扬声器。")
    return device.id


def _capture(sc, source, stop):
    while not stop.is_set():
        key = _default_id(sc) if source == "default" else source
        output = _outputs(sc).get(key)
        if not output:
            raise RuntimeError("找不到该设备的回环通道，请刷新并选择实际播放设备。")
        name, loop = output
        check = time.monotonic() + 1
        try:
            with loop.recorder(samplerate=RATE, channels=2) as recorder:
                while not stop.is_set():
                    block = recorder.record(numframes=BLOCK)
                    yield key, name, block
                    if source == "default" and time.monotonic() >= check:
                        check = time.monotonic() + 1
                        if _default_id(sc) != key:
                            break
        except Exception:
            # A hot-unplug may invalidate the stream before the next check.
            if stop.is_set():
                return
            if source != "default" or _default_id(sc) == key:
                raise


def _demo(stop):
    """Generate samples, not pre-rendered frames. No audio device is opened."""
    import numpy as np
    sample = 0
    deadline = time.monotonic()
    while not stop.is_set():
        t = (sample + np.arange(BLOCK)) / RATE
        beat = t * 2
        signal = 0.24 * np.sin(2*np.pi*73*t) * np.exp(-6*(beat % 1))
        for i, freq in enumerate((135, 211, 338, 470, 718, 1150, 1660, 2490, 3840, 7010, 12300)):
            envelope = np.exp(-4*((beat*(1+i%3) + i*0.37) % 1))
            signal += (0.12 - i*0.006) * envelope * np.sin(2*np.pi*freq*t)
        sample += BLOCK
        deadline = max(deadline + BLOCK/RATE, time.monotonic())
        if not stop.wait(max(0, deadline - time.monotonic())):
            yield "demo", "节拍演示", signal


def blocks(source, stop):
    if source == "demo":
        yield from _demo(stop)
    else:
        with _windows_audio() as sc:
            yield from _capture(sc, source, stop)
