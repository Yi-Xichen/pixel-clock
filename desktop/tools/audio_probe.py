"""Stage-1 audio capture probe for the Pixel Clock desktop app.

For every Windows playback endpoint that has a matching WASAPI loopback
device, play a short 440 Hz tone directly to that endpoint with `soundcard`
while recording its loopback stream, then check that the tone appears in the
captured waveform. Also reports the current default output endpoint.

Usage:
    .venv\\Scripts\\python.exe tools\\audio_probe.py
Exit code 0 means at least one playback endpoint's loopback capture works
(and the default endpoint's result is printed for diagnostics).
"""

import math
import sys
import threading
import time

import numpy as np

TONE_HZ = 440.0
TONE_SECONDS = 1.5
RECORD_SECONDS = 3.0
SAMPLE_RATE = 44100
BLOCK_SECONDS = 0.2


def make_tone(rate=SAMPLE_RATE, seconds=TONE_SECONDS, freq=TONE_HZ,
              amplitude=0.3):
    t = np.arange(int(rate * seconds)) / rate
    mono = (amplitude * np.sin(2 * math.pi * freq * t)).astype(np.float32)
    return np.stack([mono, mono], axis=1).copy()


def analyze(data, rate, tone_hz=TONE_HZ):
    mono = data.mean(axis=1) if data.ndim > 1 else data
    block = int(rate * BLOCK_SECONDS)
    windows = []
    for start in range(0, len(mono) - block + 1, block):
        part = mono[start:start + block]
        rms = float(np.sqrt(np.mean(part.astype(np.float64) ** 2)))
        windows.append((start / rate, rms, part))
    if not windows:
        return {"error": "captured too few frames"}
    peak_time, peak_rms, peak_part = max(windows, key=lambda item: item[1])
    spectrum = np.abs(np.fft.rfft(peak_part * np.hanning(len(peak_part))))
    freqs = np.fft.rfftfreq(len(peak_part), 1.0 / rate)
    band = (freqs >= 50) & (freqs <= 4000)
    peak_freq = float(freqs[band][np.argmax(spectrum[band])])
    # Skip the last two blocks (tone has finished by then).
    silence_rms = max(rms for _, rms, _ in windows[-2:])
    return {
        "peak_time": round(peak_time, 2),
        "peak_rms": peak_rms,
        "peak_freq": peak_freq,
        "silence_rms": silence_rms,
        "windows": [(round(t, 2), round(rms, 5)) for t, rms, _ in windows],
    }


def probe_speaker(sc, speaker, loop, rate=SAMPLE_RATE):
    tone = make_tone(rate)
    play_error = []

    def play():
        time.sleep(0.2)
        try:
            speaker.play(tone, samplerate=rate)
        except Exception as exc:  # reported below
            play_error.append(exc)

    thread = threading.Thread(target=play)
    thread.start()
    chunks = []
    block = int(rate * BLOCK_SECONDS)
    try:
        with loop.recorder(samplerate=rate, channels=2) as rec:
            started = time.monotonic()
            while time.monotonic() - started < RECORD_SECONDS:
                chunks.append(rec.record(numframes=block))
    except Exception as exc:
        thread.join(timeout=3)
        return {"ok": False, "error": "capture failed: %s" % exc}
    thread.join(timeout=3)
    if play_error:
        return {"ok": False, "error": "playback failed: %s" % play_error[0]}
    if not chunks:
        return {"ok": False, "error": "no frames captured"}
    data = np.concatenate(chunks, axis=0)
    result = analyze(data, rate)
    result["rate"] = rate
    result["frames"] = int(len(data))
    result["channels"] = int(data.shape[1]) if data.ndim > 1 else 1
    result["ok"] = (
        result.get("peak_rms", 0.0) > 0.01
        and abs(result.get("peak_freq", 0.0) - TONE_HZ) <= 8.0
        and result.get("silence_rms", 0.0) < result.get("peak_rms", 0.0) * 0.5
    )
    return result


def main():
    try:
        import soundcard as sc
    except Exception as exc:
        print("cannot import soundcard:", exc)
        return 1
    from importlib.metadata import version
    print("numpy", np.__version__, "| soundcard", version("soundcard"))
    default = sc.default_speaker()
    mics = sc.all_microphones(include_loopback=True)
    loops = {m.id: m for m in mics if getattr(m, "isloopback", False)}
    print("default speaker:", default.name if default else "<none>")

    results = []
    for speaker in sc.all_speakers():
        loop = loops.get(speaker.id)
        if loop is None:
            continue
        is_default = default is not None and speaker.id == default.id
        print("\n[%s] %s" % ("DEFAULT" if is_default else "endpoint",
                             speaker.name))
        result = probe_speaker(sc, speaker, loop)
        result["speaker"] = speaker.name
        result["id"] = speaker.id
        result["default"] = is_default
        results.append(result)
        print("  ok=%s peak_rms=%.5f peak_freq=%.1f Hz peak_at=%.2fs "
              "silence_rms=%.5f" % (
                  result.get("ok"), result.get("peak_rms", 0.0),
                  result.get("peak_freq", 0.0), result.get("peak_time", 0.0),
                  result.get("silence_rms", 0.0)))
        if "error" in result:
            print("  error:", result["error"])

    working = [r for r in results if r.get("ok")]
    print("\nsummary: %d/%d endpoints captured the 440 Hz tone"
          % (len(working), len(results)))
    default_result = next((r for r in results if r.get("default")), None)
    if default_result is not None and not default_result.get("ok"):
        print("note: the Windows default output endpoint did not return the "
              "tone; check whether it is muted/zero-volume or disconnected.")
    if working:
        print("PASS: WASAPI loopback capture works (e.g. %s)."
              % working[0]["speaker"])
        return 0
    print("FAIL: no loopback endpoint captured the test tone.")
    return 1


if __name__ == "__main__":
    sys.exit(main())
