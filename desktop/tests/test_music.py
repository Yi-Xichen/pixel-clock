import builtins
import ctypes
import http.client
import json
import threading
import time
import unittest
from types import SimpleNamespace
from unittest.mock import Mock, patch

import numpy as np

from pixelclock_desktop import audio, DesktopApp, Simulator
from pixelclock_desktop.matrix import MATRIX_BUDGET, Panel, pc_encode_drawing
from pixelclock_desktop.visualize import Analyzer, EDGES, PALETTES, SIZE


def tone(freq):
    return .12*np.sin(2*np.pi*freq*np.arange(SIZE)/audio.RATE)


def wait_until(predicate):
    deadline = time.monotonic() + 3
    while not predicate():
        if time.monotonic() > deadline:
            raise AssertionError("music state did not change")
        time.sleep(.01)


class SpectrumTests(unittest.TestCase):
    def test_frequency_order_and_phase(self):
        self.assertTrue((np.diff(EDGES) > 0).all())
        indices = []
        for freq in (73, 440, 3000, 12000):
            a = Analyzer()
            signal = tone(freq)
            a.feed(np.column_stack((signal, -signal)))
            self.assertTrue(a.analyze(.04, 100))
            indices.append(int(a.levels.argmax()))
            self.assertEqual(indices[-1], np.searchsorted(
                EDGES, round(freq*SIZE/audio.RATE), side='right')-1)
        self.assertEqual(sorted(set(indices)), indices)

    def test_noise_gate_clears_stale_peaks(self):
        a = Analyzer()
        a.feed(tone(440))
        a.analyze(.04, 100)
        a.feed(0.00003*tone(440))
        self.assertFalse(a.analyze(.04, 200))
        for style in ('bars', 'pulse', 'mirror'):
            self.assertEqual(a.pixels(style, 'classic'), [0]*256)

    def test_sensitivity_mirror_and_budget(self):
        a = Analyzer()
        a.feed(tone(220))
        a.analyze(.04, 25)
        low = sum(bool(v) for v in a.pixels('bars', 'classic'))
        a.analyze(.04, 100)
        self.assertGreater(sum(bool(v) for v in a.pixels('bars', 'classic')), low)
        frame = np.array(a.pixels('mirror', 'aurora')).reshape(8, 32)
        np.testing.assert_array_equal(frame, frame[:, ::-1])
        a.levels[:] = a.peaks[:] = 1
        a.energy = a.bass = 1
        for style in ('bars', 'pulse', 'mirror'):
            for palette in PALETTES:
                ink = a.pixels(style, palette)
                self.assertEqual(len(ink), 256)
                self.assertTrue(all(1 <= x <= 8 for x in ink))
                self.assertLessEqual(sum(map(sum, pc_encode_drawing(Panel(), ink))),
                                     MATRIX_BUDGET)


class CaptureTests(unittest.TestCase):
    def test_soundcard_first_import_precedes_worker_com_init(self):
        # SoundCard 0.4.6 initializes COM during import and rejects S_FALSE.
        # Later worker threads see the cached module and need their own COM.
        real_import = builtins.__import__
        sc = object()
        ole = Mock()
        ole.CoInitializeEx.side_effect = [1, 0]
        loaded = False

        def import_module(name, *args, **kwargs):
            nonlocal loaded
            if name != "soundcard":
                return real_import(name, *args, **kwargs)
            if not loaded and ole.CoInitializeEx.called:
                raise RuntimeError("Error 0x100000001")
            loaded = True
            return sc

        with patch.object(audio.sys, "platform", "win32"), \
                patch.object(ctypes, "windll", SimpleNamespace(ole32=ole), create=True), \
                patch("builtins.__import__", side_effect=import_module):
            with audio._windows_audio() as first:
                self.assertIs(first, sc)
            with self.assertRaisesRegex(RuntimeError, "stream error"):
                with audio._windows_audio() as cached:
                    self.assertIs(cached, sc)
                    raise RuntimeError("stream error")
        self.assertEqual(ole.CoInitializeEx.call_count, 2)
        self.assertEqual(ole.CoUninitialize.call_count, 2)

    def test_import_error_includes_original_detail(self):
        real_import = builtins.__import__

        def missing(name, *args, **kwargs):
            if name == "soundcard":
                raise ImportError("DLL load failed: _cffi_backend")
            return real_import(name, *args, **kwargs)

        ole = Mock()
        ole.CoInitializeEx.return_value = 0
        with patch.object(audio.sys, "platform", "win32"), \
                patch.object(ctypes, "windll", SimpleNamespace(ole32=ole), create=True), \
                patch("builtins.__import__", side_effect=missing):
            with self.assertRaisesRegex(RuntimeError, "ImportError.*_cffi_backend"):
                with audio._windows_audio():
                    self.fail("failed import should not yield")
        ole.CoInitializeEx.assert_not_called()

    def test_loopback_only_and_default_rebind(self):
        opened = []

        class Loop:
            isloopback = True

            def __init__(self, key):
                self.id = key

            def recorder(self, samplerate, channels):
                opened.append(self.id)
                return self

            def __enter__(self):
                return self

            def __exit__(self, *_):
                pass

            def record(self, numframes):
                return np.zeros((numframes, 2))

        a, b = [SimpleNamespace(id=i, name=i) for i in ('A', 'B')]
        devices = [Loop('A'), Loop('B'), SimpleNamespace(id='A', isloopback=False)]
        sc = SimpleNamespace(all_speakers=lambda: [a, b],
                             all_microphones=lambda include_loopback: devices,
                             default_speaker=lambda: a)
        stop = threading.Event()
        with patch.object(audio, 'time') as clock:
            clock.monotonic.side_effect = [0, 2, 2, 2, 2]
            stream = audio._capture(sc, 'default', stop)
            self.assertEqual(next(stream)[0], 'A')
            sc.default_speaker = lambda: b
            self.assertEqual(next(stream)[0], 'B')
            stream.close()
        self.assertEqual(opened, ['A', 'B'])


class OverlayTests(unittest.TestCase):
    def setUp(self):
        self.sim = Simulator(boot_intro=False)
        self.music = self.sim.music
        self.addCleanup(self.music.stop)

    def start(self):
        self.music.command('start', {'source': 'demo'})
        wait_until(lambda: self.music.status()['phase'] == 'playing')

    def test_restore_custom_and_paused_animation(self):
        for commands in ([b'pixels='+b'4'*256], [b'mode=motion', b'pause=1']):
            for command in commands:
                self.sim.handle_draw(command)
            before = self.sim.panel_frame()
            self.start()
            self.assertEqual(self.sim.panel_frame()['label'], '音乐律动')
            self.assertTrue(json.loads(self.sim.handle_draw(b'state=1')[1])['music'])
            self.sim.handle_draw(b'album=1')
            self.assertTrue(self.music.status()['running'])
            self.music.command('stop', {})
            self.assertEqual(before, self.sim.panel_frame())

    def test_manual_override_and_sleep(self):
        for cmd in (b'pixels='+b'3'*256, b'mode=date', b'power=0'):
            self.start()
            self.sim.handle_draw(cmd)
            self.assertFalse(self.music.status()['running'])
            self.assertIsNone(self.music.rgb)
        with self.assertRaises(ValueError):
            self.music.command('start', {'source': 'demo'})

    def test_failure_and_late_samples_do_not_overwrite_display(self):
        def error(*args):
            raise RuntimeError('disconnected')
            yield

        with patch.object(audio, 'blocks', error):
            self.music.command('start', {})
            wait_until(lambda: self.music.status()['phase'] == 'error')
        self.assertIsNone(self.music.rgb)
        self.assertIn('disconnected', self.music.message)
        entered, release, done = (threading.Event() for _ in range(3))

        def stalled(*args):
            entered.set()
            release.wait(2)
            try:
                yield 'old', 'old', tone(220)
            finally:
                done.set()

        with patch.object(audio, 'blocks', stalled):
            self.music.command('start', {})
            self.assertTrue(entered.wait(1))
        self.music.command('settings', {'source': 'demo'})
        release.set()
        self.assertTrue(done.wait(1))
        wait_until(lambda: self.music.name == '节拍演示')
        self.assertTrue(self.music.status()['running'])

    def test_silent_stream_then_audio(self):
        loud = threading.Event()

        def samples(source, stop):
            while not stop.wait(.01):
                yield 'a', 'Test', tone(440) if loud.is_set() else np.zeros(SIZE)

        with patch.object(audio, 'blocks', samples):
            self.music.command('start', {})
            wait_until(lambda: self.music.status()['phase'] == 'silent')
            self.assertEqual(self.music.rgb, '0'*768)
            loud.set()
            wait_until(lambda: self.music.status()['phase'] == 'playing')
            self.assertNotEqual(self.music.rgb, '0'*768)


class MusicAPITests(unittest.TestCase):
    def setUp(self):
        self.app = DesktopApp(port=0, boot_intro=False)
        self.addCleanup(self.app.shutdown)

    def api(self, action, data=None, **headers):
        conn = http.client.HTTPConnection('127.0.0.1', self.app.server.server_port, timeout=4)
        try:
            conn.request('GET' if data is None else 'POST', '/api/music/'+action,
                         None if data is None else json.dumps(data),
                         {'Content-Type': 'application/json', **headers})
            res = conn.getresponse()
            return res.status, json.loads(res.read())
        finally:
            conn.close()

    def test_validation_and_local_only(self):
        for bad in ({'fps': 31}, {'sensitivity': True}, {'source': ''},
                    {'style': 'unknown'}, {'palette': 1}, {'other': 1},
                    []):
            self.assertEqual(self.api('start', bad)[0], 400)
        self.assertEqual(self.api('start', {}, Origin='http://another.invalid')[0], 403)
        self.assertEqual(self.api('devices', Host='example.invalid')[0], 403)
        self.assertFalse(self.api('status')[1]['running'])

    def test_live_edits_stop_and_switch(self):
        self.assertEqual(self.api('start', {'source': 'demo'})[0], 200)
        wait_until(lambda: self.api('status')[1]['phase'] == 'playing')
        music = self.app._simulator.music
        session = music.session
        patch_values = dict(style='mirror', palette='aurora', fps=15, sensitivity=125)
        self.assertEqual(self.api('settings', patch_values)[0], 200)
        self.assertIs(session, music.session)
        self.assertEqual(self.api('status')[1]['config'], dict(patch_values, source='demo'))
        self.assertFalse(self.api('stop', {})[1]['running'])
        self.assertTrue(session.is_set())
        self.api('start', {'source': 'demo'})
        self.assertTrue(self.app.apply_settings({'mode': 'device', 'device': '127.0.0.1'})['ok'])
        self.assertFalse(music.status()['running'])
        device = self.api('status')[1]
        self.assertTrue(device['available'])
        self.assertEqual(device['device'], '127.0.0.1')
        self.assertFalse(device['running'])
        self.assertEqual(device['config']['fps'], 12)
        self.assertEqual(self.api('settings', {'fps': 20})[0], 400)
