import pathlib
import subprocess
import sys
import tempfile
import threading
import unittest

from voice_api import LazyVoicePipe


class LazyVoicePipeTest(unittest.TestCase):
    def test_concurrent_voice_turn_reuses_warming_bridge(self):
        with tempfile.TemporaryDirectory() as folder:
            calls = []
            allow_launch = threading.Event()
            started = threading.Event()

            def launch(code):
                calls.append(code)
                started.set()
                if not allow_launch.wait(3):
                    raise RuntimeError('test launcher timed out')
                child = subprocess.Popen([sys.executable, '-u', '-c',
                    'import sys; print(\'{"type":"voice-ready"}\'); sys.stdin.read()'],
                    stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
                self.addCleanup(child.stdout.close)
                self.addCleanup(child.stdin.close)
                return child, pathlib.Path(folder) / 'pairing-fixture'

            pipe = LazyVoicePipe(launch, has_saved_pairing=True)
            self.addCleanup(pipe.close)
            self.assertTrue(pipe.ensure_warm())
            self.assertTrue(started.wait(2))
            result = []
            waiter = threading.Thread(target=lambda: result.append(pipe.ensure_warm(timeout_s=3)))
            waiter.start()
            allow_launch.set()
            waiter.join(4)
            self.assertEqual(result, [True])
            self.assertEqual(calls, [''])
            pipe.close()
            self.assertFalse(pipe.ensure_warm())

    def test_new_pairing_replaces_live_bridge(self):
        calls = []
        allow_launch = threading.Event()
        started = threading.Event()

        def launch(code):
            calls.append(code)
            started.set()
            child = subprocess.Popen([sys.executable, '-u', '-c',
                'import sys; print(\'{"type":"voice-ready"}\'); sys.stdin.read()'],
                stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
            self.addCleanup(child.stdout.close)
            self.addCleanup(child.stdin.close)
            return child, pathlib.Path(tempfile.gettempdir()) / 'pairing-fixture'

        pipe = LazyVoicePipe(launch, has_saved_pairing=True)
        self.addCleanup(pipe.close)
        pipe.ensure_warm(timeout_s=2)
        self.assertEqual(calls, [''])
        self.assertTrue(pipe.ensure_warm('replacement-pairing', timeout_s=2))
        self.assertEqual(calls, ['', 'replacement-pairing'])

    def test_bridge_startup_failure_surfaces_safe_reason_not_raw_secret(self):
        events = []
        def launch(_):
            child = subprocess.Popen([sys.executable, '-u', '-c',
                'print(\'{"type":"error","code":"invalid_setup","message":"sensitive-pairing-fixture"}\')'],
                stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
            self.addCleanup(child.stdout.close)
            self.addCleanup(child.stdin.close)
            return child, None
        pipe = LazyVoicePipe(launch, has_saved_pairing=False, on_event=lambda *event: events.append(event))
        self.addCleanup(pipe.close)
        self.assertFalse(pipe.ensure_warm('fixture', timeout_s=2))
        self.assertIn('配对链接无效或已过期', events[0][1])
        self.assertNotIn('sensitive-pairing-fixture', events[0][1])

    def test_pairing_failure_does_not_end_local_usb_session(self):
        events = []

        def launch(_):
            raise OSError('test detail must not surface')

        pipe = LazyVoicePipe(launch, has_saved_pairing=False, on_event=lambda *event: events.append(event))
        self.addCleanup(pipe.close)
        self.assertFalse(pipe.ensure_warm('fixture', timeout_s=2))
        self.assertTrue(pipe.connected)
        self.assertFalse(pipe.paired)
        self.assertEqual(events[0][0], 'voice-error')
        self.assertNotIn('test detail', events[0][1])


if __name__ == '__main__':
    unittest.main()
