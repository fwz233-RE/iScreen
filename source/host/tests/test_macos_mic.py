import json
import os
from pathlib import Path
from types import SimpleNamespace
import struct
import tempfile
import threading
import unittest
from unittest.mock import patch

import desktop_worker
from device_usb import (AUDIO_START, CAP_SYS_MIC, CAPS_QUERY, CAPS_REPLY, ERROR, HELLO, MIC_STREAM_CTRL,
                        PCM_FORMAT, READY, Frames, UsbCommandHub, encode, usb_session)
from macos_mic import ENDPOINT_NAMES, LEASE_MS, MacLoopbackSink, MacMicController, _read_ready


class FixtureSink:
    available = True
    device_name = ''

    def __init__(self):
        self.chunks = []

    def open(self):
        self.device_name = 'iScreen 麦克风' if self.available else ''
        return self.available

    def close(self):
        self.device_name = ''

    def write_pcm16k(self, pcm):
        if not self.device_name:
            return False
        self.chunks.append(pcm)
        return True


class MacLoopbackSinkTests(unittest.TestCase):
    def test_discovery_accepts_only_supported_endpoints(self):
        sink = MacLoopbackSink()
        for label in (*ENDPOINT_NAMES, 'Built-in Speakers', ''):
            with self.subTest(label=label), patch('macos_mic.subprocess.run') as run:
                run.return_value = SimpleNamespace(stdout=(label + '\n').encode())
                self.assertEqual(sink.discover(), label if label in ENDPOINT_NAMES else '')

    def test_open_uses_actual_route_and_clears_label_on_close(self):
        sink = MacLoopbackSink()
        for label in ENDPOINT_NAMES:
            with self.subTest(label=label), tempfile.TemporaryFile() as pcm, tempfile.TemporaryFile() as ack:
                ack.write(f'READY {label}\n'.encode())
                ack.seek(0)
                with patch('macos_mic.subprocess.Popen') as popen:
                    child = popen.return_value
                    child.poll.return_value = None
                    child.stdin, child.stdout = pcm, ack
                    self.assertTrue(sink.open())
                    self.assertEqual(sink.device_name, label)
                    self.assertTrue(sink.write_pcm16k(b'\x01\x02'))
                    pcm.seek(0)
                    self.assertEqual(pcm.read(), b'\x01\x02')
                    sink.close()
                    self.assertEqual(sink.device_name, '')
                    child.terminate.assert_called_once()

    def test_ready_handshake_handles_partial_reads_and_rejects_non_routes(self):
        for chunks, expected in (([b'RE', 'ADY iScreen 麦'.encode(), '克风\n'.encode()], 'iScreen 麦克风'),
                                 ([b'READY Built-in Speakers\n'], ''), ([b'READY\n'], ''), ([b''], '')):
            with self.subTest(chunks=chunks), tempfile.TemporaryFile() as pipe:
                with patch.object(os, 'read', side_effect=chunks):
                    self.assertEqual(_read_ready(pipe), expected)


class MacMicTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        for target in ('emit', 'PAIRING_STATE', 'default_seen_store_path'):
            kwargs = {'return_value': None} if target != 'PAIRING_STATE' else {'new': self.root / 'unused.json'}
            patcher = patch.object(desktop_worker, target, **kwargs)
            patcher.start()
            self.addCleanup(patcher.stop)

    @staticmethod
    def lease(hub):
        leases = [struct.unpack('<I', b)[0] for kind, _, b in hub.pop_outgoing_frames() if kind == MIC_STREAM_CTRL]
        return leases[-1] if leases else None

    @staticmethod
    def command(runtime, cmd, **fields):
        runtime.handle_stdin_line(json.dumps(dict(cmd=cmd, **fields)).encode())

    def start(self, **options):
        sink = FixtureSink()
        with patch.object(desktop_worker.sys, 'platform', 'darwin'), patch.object(
            desktop_worker, 'MacMicController', side_effect=lambda hub: MacMicController(hub, sink)
        ):
            runtime = desktop_worker.HostRuntime(options, self.root, threading.Event())
        self.addCleanup(runtime.close)
        return runtime, sink

    def test_auto_requires_supported_board_and_unlocked_session(self):
        runtime, sink = self.start(auto_mode_by_screen=True, display_awake=True, session_unlocked=False)
        runtime.on_device_ready('fixture', True)
        self.assertEqual(runtime._reconcile_work_mode(), 'wake_word')
        runtime.hub.on_caps_reply(2, CAP_SYS_MIC)
        runtime.on_caps_ready(2, CAP_SYS_MIC)
        self.assertEqual(runtime._reconcile_work_mode(), 'wake_word')
        self.assertIsNone(self.lease(runtime.hub))
        self.command(runtime, 'host_power', session_unlocked=True)
        self.assertEqual(runtime._compute_effective_mode(), 'sys_mic')
        self.assertEqual(self.lease(runtime.hub), LEASE_MS)
        self.assertFalse(runtime.hub.voice_wake)
        pcm = b'\x12\x34' * 320
        runtime.on_sys_mic_pcm(pcm)
        self.assertEqual(sink.chunks, [pcm])
        self.assertTrue(runtime._mic_status()['capturing'])
        self.command(runtime, 'host_power', display_awake=False)
        self.assertTrue(runtime.hub.voice_wake)
        self.assertEqual(self.lease(runtime.hub), 0)
        runtime.on_sys_mic_pcm(pcm)
        self.assertEqual(sink.chunks, [pcm])
        self.assertFalse(runtime._mic_status()['capturing'])

    def test_route_loss_and_usb_loss_release_lease(self):
        runtime, sink = self.start(manual_mode='sys_mic')
        runtime.on_device_ready('fixture', True)
        runtime.hub.on_caps_reply(2, CAP_SYS_MIC)
        runtime.on_caps_ready(2, CAP_SYS_MIC)
        sink.available = False
        self.assertEqual(runtime._reconcile_work_mode(), 'wake_word')
        self.assertIsNone(self.lease(runtime.hub))
        sink.available = True
        self.assertEqual(runtime._reconcile_work_mode(), 'sys_mic')
        self.assertEqual(self.lease(runtime.hub), LEASE_MS)
        sink.available = False
        self.assertEqual(runtime._reconcile_work_mode(), 'wake_word')
        self.assertEqual(self.lease(runtime.hub), 0)
        sink.available = True
        self.assertEqual(runtime._reconcile_work_mode(), 'sys_mic')
        runtime.on_device_lost('fixture')
        self.assertEqual(runtime._compute_effective_mode(), 'wake_word')
        self.assertEqual(self.lease(runtime.hub), 0)

    def test_manual_mode_does_not_bypass_lock_or_wake_choice(self):
        runtime, _ = self.start(auto_mode_by_screen=False, manual_mode='sys_mic')
        runtime.on_device_ready('fixture', True)
        runtime.hub.on_caps_reply(2, CAP_SYS_MIC)
        runtime.on_caps_ready(2, CAP_SYS_MIC)
        self.assertEqual(runtime._reconcile_work_mode(), 'sys_mic')
        self.command(runtime, 'host_power', session_unlocked=False)
        self.assertEqual(runtime._compute_effective_mode(), 'wake_word')
        self.command(runtime, 'update_config', manual_mode='wake_word')
        self.command(runtime, 'host_power', session_unlocked=True)
        self.assertEqual(runtime._compute_effective_mode(), 'wake_word')
        self.assertEqual(self.lease(runtime.hub), 0)

    def test_orderly_stop_revokes_usb_lease_and_restores_wake(self):
        stop = threading.Event()
        outbound = []

        class FixturePort:
            pending = b''

            @property
            def in_waiting(self):
                return len(self.pending)

            def write(self, packet):
                kind, sequence, payload = next(iter(Frames().feed(packet)))
                outbound.append((kind, payload))
                if kind == HELLO:
                    self.pending += encode(READY, sequence)
                if kind == CAPS_QUERY:
                    self.pending += encode(CAPS_REPLY, sequence, struct.pack('<BBH', 2, CAP_SYS_MIC, 0))
                return len(packet)

            def read(self, size):
                result, self.pending = self.pending[:size], self.pending[size:]
                return result

        usb_session(FixturePort(), 'fixture', None, None, stop, lambda *_: None, lambda *_: None,
                    lambda *_: None, UsbCommandHub(voice_wake=False), None, on_caps_ready=lambda *_: stop.set())
        self.assertEqual(outbound[-2:], [(MIC_STREAM_CTRL, b'\0' * 4), (HELLO, b'\x01')])

    def test_missing_key_rejects_cloud_turn_but_keeps_usb_session(self):
        runtime, _ = self.start()
        sent = []
        events = []
        start_sequence = 10

        class FixturePort:
            pending = b''

            @property
            def in_waiting(self):
                return len(self.pending)

            def write(self, packet):
                kind, sequence, payload = next(Frames().feed(packet))
                sent.append((kind, sequence))
                if kind == HELLO:
                    self.pending += encode(READY, sequence)
                elif kind == CAPS_QUERY:
                    self.pending += encode(AUDIO_START, start_sequence, PCM_FORMAT)
                    self.pending += encode(CAPS_REPLY, sequence, struct.pack('<BBH', 2, CAP_SYS_MIC, 0))
                return len(packet)

            def read(self, size):
                data, self.pending = self.pending[:size], self.pending[size:]
                return data

        with patch.object(runtime.pipe, 'ensure_warm') as warm, patch.object(runtime.voice, 'transcribe') as asr:
            usb_session(FixturePort(), 'fixture', runtime.voice, runtime.pipe, runtime.stop, lambda *_: None,
                        lambda state, message: events.append(state), lambda *_: None, runtime.hub, None,
                        on_caps_ready=lambda *_: runtime.stop.set())
            warm.assert_not_called()
            asr.assert_not_called()
        self.assertIn((ERROR, start_sequence), sent)
        self.assertIn('voice-error', events)
        self.assertTrue(runtime.stop.is_set())  # CAPS reply was still processed after rejecting the turn.

    def test_stale_pcm_is_not_shown_as_capture(self):
        hub = UsbCommandHub(voice_wake=True)
        hub.on_caps_reply(2, CAP_SYS_MIC)
        mic = MacMicController(hub, FixtureSink())
        self.addCleanup(mic.close)
        with patch('macos_mic.time.monotonic', side_effect=[100.0, 100.1, 100.5, 101.2]):
            self.assertEqual(mic.apply(True), 'sys_mic')
            mic.feed(b'\x01\x00')
            self.assertTrue(mic.status()['capturing'])
            stale = mic.status()
            self.assertTrue(stale['driver_ready'])
            self.assertFalse(stale['capturing'])

    def test_lease_renewal_is_bounded(self):
        hub = UsbCommandHub(voice_wake=True)
        hub.on_caps_reply(2, CAP_SYS_MIC)
        mic = MacMicController(hub, FixtureSink())
        with patch('macos_mic.time.monotonic', side_effect=[100.0, 100.5, 101.3]):
            mic.apply(True)
            self.assertEqual(self.lease(hub), LEASE_MS)
            mic.apply(True)
            self.assertIsNone(self.lease(hub))
            mic.apply(True)
            self.assertEqual(self.lease(hub), LEASE_MS)
        mic.close()
        self.assertEqual(self.lease(hub), 0)
        self.assertTrue(hub.voice_wake)
        self.assertEqual(mic.apply(True), 'wake_word')
