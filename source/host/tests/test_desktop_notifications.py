import json
from pathlib import Path
import tempfile
import threading
import unittest
from unittest.mock import patch

import desktop_worker
from icon_morph import encode_nibble_mask_b64
from rule_engine import RuleVerdict


class DesktopNotificationsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = self.enter_temp_dir()
        self.events = self.use_patch('emit').call_args_list
        self.use_patch('PAIRING_STATE', self.tmp / 'pairing-unused')
        self.use_patch('default_seen_store_path', return_value=None)

    def enter_temp_dir(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        return Path(directory.name)

    def use_patch(self, name, *args, **kwargs):
        patcher = patch.object(desktop_worker, name, *args, **kwargs)
        self.addCleanup(patcher.stop)
        return patcher.start()

    def runtime(self, platform, *, api_key='test-no-network', **options):
        with patch.object(desktop_worker.sys, 'platform', platform):
            runtime = desktop_worker.HostRuntime(dict(api_key=api_key, **options), self.tmp, threading.Event())
        self.addCleanup(runtime.close)
        return runtime

    @staticmethod
    def command(runtime, cmd, **fields):
        return runtime.handle_stdin_line(json.dumps(dict(cmd=cmd, **fields)).encode())

    def snapshot(self, runtime, title, *, prime=False):
        self.command(runtime, 'notifications_snapshot', prime=prime, items=[dict(
            app_id='test.app', app_name='Fixture', os_notification_id=title, title=title, body='test body',
        )])

    @staticmethod
    def take_ready(runtime):
        ready, suppressed = runtime.tracker.flush_ready(force=True)
        assert not suppressed
        return ready

    @staticmethod
    def verdict(runtime):
        return RuleVerdict(True, 'msg', 'msg', 1, 1, 0xFFFF, '', 1.0, 10, runtime.rules.version, 'fixture-match')

    def test_darwin_only_forwards_new_notifications_in_wake_mode_when_opted_in_and_ready(self):
        with patch.object(desktop_worker.sys, 'platform', 'darwin'):
            runtime = self.runtime('darwin', manual_mode='sys_mic')
            self.assertEqual(runtime._compute_effective_mode(), 'wake_word')
            self.assertFalse(runtime._can_forward_notifications())
            runtime.on_device_ready('test-port', True)
            self.assertFalse(runtime._can_forward_notifications())
            self.command(runtime, 'update_config', notifications_paused=False)
            self.snapshot(runtime, 'baseline', prime=True)
            self.snapshot(runtime, 'baseline')
            self.assertEqual(self.take_ready(runtime), [])
            self.snapshot(runtime, 'new notification')
            candidate, = self.take_ready(runtime)
            runtime._eval_queue.append((runtime._notification_epoch, candidate))
            with patch.object(runtime.rules, 'evaluate_candidate', return_value=self.verdict(runtime)):
                runtime._drain_evaluations()
            record = runtime.recent_hits[0]
            self.assertTrue(record['matched'])
            self.assertIsInstance(record['event_id'], int)
            self.assertEqual(len(runtime.hub._cards), 1)
            runtime.on_card_ack(record['event_id'], 'displayed')
            self.assertEqual(self.events[-1].kwargs['ack'], 'displayed')
            runtime.on_device_lost('test-port')
            self.assertFalse(runtime._can_forward_notifications())
            self.assertEqual(len(runtime.hub._cards), 0)

    def test_lock_and_resume_drop_inflight_results(self):
        with patch.object(desktop_worker.sys, 'platform', 'darwin'):
            runtime = self.runtime('darwin', auto_mode_by_screen=False)
            runtime.on_device_ready('test-port', True)
            self.command(runtime, 'update_config', notifications_paused=False)
            self.snapshot(runtime, 'in flight')
            candidate, = self.take_ready(runtime)
            runtime._eval_queue.append((runtime._notification_epoch, candidate))

            def lock_during_evaluation(_):
                self.command(runtime, 'host_power', session_unlocked=False)
                self.command(runtime, 'host_power', session_unlocked=True)
                return self.verdict(runtime)

            with patch.object(runtime.rules, 'evaluate_candidate', side_effect=lock_during_evaluation):
                runtime._drain_evaluations()
            self.assertTrue(runtime._can_forward_notifications())
            self.assertEqual(len(runtime.hub._cards), 0)

    def test_missing_key_blocks_notifications_until_configured(self):
        runtime = self.runtime('darwin', api_key='', notifications_paused=False)
        runtime.on_device_ready('test-port', True)
        self.assertFalse(runtime._can_forward_notifications())
        self.snapshot(runtime, 'before key')
        self.assertEqual(self.take_ready(runtime), [])

        self.command(runtime, 'update_config', api_key='fixture-added')
        self.assertTrue(runtime._can_forward_notifications())
        self.snapshot(runtime, 'new baseline', prime=True)
        self.snapshot(runtime, 'after key')
        candidate, = self.take_ready(runtime)
        self.assertEqual(candidate.title, 'after key')

    def test_native_app_icon_mask_overrides_procedural_emblem(self):
        runtime = self.runtime('darwin', api_key='fixture-no-network')
        grid = [[0] * 64 for _ in range(64)]
        for r in range(8, 24):
            for c in range(8, 24):
                grid[r][c] = 9
        self.command(runtime, 'notifications_snapshot', items=[],
                     app_icons={'fixture.app': {'mask_b64': encode_nibble_mask_b64(grid),
                                                'accent_rgb565': 0x1234}})
        resolved, accent = runtime._resolve_app_icon('Fixture.App', 'Fixture', 0xFFFF)
        self.assertEqual(resolved, grid)
        self.assertEqual(accent, 0x1234)

    def test_windows_still_requires_a_key(self):
        with self.assertRaises(desktop_worker.SetupError):
            self.runtime('win32', api_key='')

    def test_other_hosts_keep_mic_mode_gate(self):
        with patch.object(desktop_worker.sys, 'platform', 'linux'):
            runtime = self.runtime('linux', auto_mode_by_screen=False, manual_mode='wake_word')
            self.assertFalse(runtime._can_forward_notifications())
            self.command(runtime, 'update_config', manual_mode='sys_mic')
            self.assertTrue(runtime._can_forward_notifications())
            self.command(runtime, 'update_config', notifications_paused=True)
            self.assertFalse(runtime._can_forward_notifications())


if __name__ == '__main__':
    unittest.main()
