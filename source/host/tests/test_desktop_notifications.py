import io
import json
from pathlib import Path
from types import SimpleNamespace
import tempfile
import threading
import unittest
from unittest.mock import patch

import desktop_worker
from icon_morph import encode_nibble_mask_b64
from notification_scanner import NotificationItem, NotificationTracker
from rule_engine import DeepSeekRuleEngine, RuleVerdict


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

    def test_key_removal_cancels_pending_notifications_and_restore_only_allows_new_items(self):
        runtime = self.runtime('darwin', notifications_paused=False)
        runtime.on_device_ready('test-port', True)
        self.snapshot(runtime, 'pending')
        self.assertTrue(runtime.tracker._pending_bursts)
        old_version = runtime.rules.version
        self.command(runtime, 'update_config', api_key='  ')
        self.assertFalse(runtime.rules.has_key)
        self.assertFalse(runtime._can_forward_notifications())
        self.assertGreater(runtime.rules.version, old_version)
        self.assertEqual(self.take_ready(runtime), [])
        self.snapshot(runtime, 'while disabled')
        self.command(runtime, 'update_config', api_key='fixture-restored')
        self.assertTrue(runtime._can_forward_notifications())
        self.snapshot(runtime, 'while disabled')
        self.assertEqual(self.take_ready(runtime)[0].title, 'while disabled')
        self.snapshot(runtime, 'after restoration')
        self.assertEqual(self.take_ready(runtime)[0].title, 'after restoration')

    def test_blocked_snapshot_is_not_consumed_before_usb_and_key_are_ready(self):
        runtime = self.runtime('darwin', api_key='', notifications_paused=True)
        self.snapshot(runtime, 'observed-before-ready')
        self.assertEqual(self.take_ready(runtime), [])
        self.command(runtime, 'update_config', api_key='fixture-restored', notifications_paused=False)
        runtime.on_device_ready('test-port', True)
        self.snapshot(runtime, 'observed-before-ready')
        candidate, = self.take_ready(runtime)
        self.assertEqual(candidate.title, 'observed-before-ready')

    def test_list_baseline_is_not_evaluated_but_new_list_cards_and_first_banner_are(self):
        runtime = self.runtime('darwin', notifications_paused=False)
        runtime.on_device_ready('test-port', True)
        old = dict(app_id='fixture.app', app_name='Fixture', os_notification_id='old', title='old list')
        banner = dict(app_id='fixture.app', app_name='Fixture', os_notification_id='banner', title='live banner')
        new = dict(app_id='fixture.app', app_name='Fixture', os_notification_id='new', title='new list')
        self.command(runtime, 'notifications_snapshot', prime=True, items=[old])
        self.assertEqual(self.take_ready(runtime), [])
        self.command(runtime, 'notifications_snapshot', prime=False, items=[old, banner])
        candidate, = self.take_ready(runtime)
        self.assertEqual(candidate.source_ids, ('banner',))
        self.command(runtime, 'notifications_snapshot', prime=False, items=[old, banner, new])
        candidate, = self.take_ready(runtime)
        self.assertEqual(candidate.source_ids, ('new',))
        self.command(runtime, 'notifications_snapshot', prime=False, items=[old, banner, new])
        self.assertEqual(self.take_ready(runtime), [])

    def test_empty_scan_does_not_replay_history_when_list_first_becomes_visible(self):
        runtime = self.runtime('darwin', notifications_paused=False)
        runtime.on_device_ready('test-port', True)
        self.command(runtime, 'notifications_snapshot', prime=True, items=[])
        old = dict(app_id='fixture.app', app_name='Fixture', os_notification_id='old', title='historical list')
        new = dict(app_id='fixture.app', app_name='Fixture', os_notification_id='new', title='new list')
        # Match the native app's separate first-list baseline after an empty AX scan.
        self.command(runtime, 'notifications_snapshot', prime=True, items=[old])
        self.command(runtime, 'notifications_snapshot', prime=False, items=[old])
        self.assertEqual(self.take_ready(runtime), [])
        self.command(runtime, 'notifications_snapshot', prime=False, items=[old, new])
        self.assertEqual(self.take_ready(runtime)[0].source_ids, ('new',))

    def test_tracker_persists_list_baseline_without_replaying_it_after_restart(self):
        store = self.tmp / 'fixture-seen.json'
        old = NotificationItem.build('darwin', 'fixture.app', 'Fixture', 'old', title='old list')
        new = NotificationItem.build('darwin', 'fixture.app', 'Fixture', 'new', title='new list')
        tracker = NotificationTracker(persist_path=store)
        self.assertEqual(tracker.ingest_snapshot([old], prime=True), [])
        restarted = NotificationTracker(persist_path=store)
        self.assertEqual(restarted.ingest_snapshot([old], prime=True), [])
        self.assertEqual(restarted.ingest_snapshot([old, new], prime=False), [new])
        self.assertEqual(restarted.ingest_snapshot([old, new], prime=False), [])

    def test_rule_pause_and_resume_invalidates_inflight_cloud_response(self):
        engine = DeepSeekRuleEngine('fixture-no-network')
        runtime = self.runtime('darwin', notifications_paused=False)
        runtime.on_device_ready('test-port', True)
        self.snapshot(runtime, 'candidate')
        candidate, = self.take_ready(runtime)
        response = json.dumps(dict(choices=[dict(message=dict(content=json.dumps(dict(notify=True))))])).encode()

        def pause_and_resume(*args, **kwargs):
            engine.configure(paused=True)
            engine.configure(paused=False)
            return io.BytesIO(response)

        with patch.object(engine._opener, 'open', side_effect=pause_and_resume):
            verdict = engine.evaluate_candidate(candidate)
        self.assertFalse(verdict.notify)
        self.assertTrue(verdict.stale_discarded)

    def test_malformed_cloud_responses_skip_without_wedging_later_candidates(self):
        runtime = self.runtime('darwin', notifications_paused=False)
        runtime.on_device_ready('test-port', True)
        self.snapshot(runtime, 'candidate')
        candidate, = self.take_ready(runtime)
        malformed = [
            [], None, {}, {'choices': {}}, {'choices': []}, {'choices': [None]},
            {'choices': [{'message': []}]},
            {'choices': [{'message': {'content': None}}]},
        ]
        for content in ('[]', 'null', 'true', '"text"', '{}', '{"notify":"false"}',
                        '{"notify":1}', '{"notify":true,"count":1e999}',
                        '{"notify":true,"confidence":NaN}'):
            malformed.append({'choices': [{'message': {'content': content}}]})
        for logprobs in ([], 'invalid', {'content': [None]}):
            malformed.append({'choices': [{'message': {'content': '{"notify":true}'},
                                          'logprobs': logprobs}]})
        for envelope in malformed:
            with self.subTest(envelope=envelope):
                with patch.object(runtime.rules._opener, 'open',
                                  return_value=io.BytesIO(json.dumps(envelope).encode())):
                    verdict = runtime.rules.evaluate_candidate(candidate)
                self.assertFalse(verdict.notify)
                self.assertTrue(verdict.skipped_error)

        responses = [
            {'choices': [{'message': {'content': '[]'}}]},
            {'choices': [{'message': {'content': '{"notify":true,"template":"done"}'}}]},
        ]
        runtime._eval_queue.extend([(runtime._notification_epoch, candidate)] * 2)
        runtime._evaluating = True
        with patch.object(runtime.rules._opener, 'open', side_effect=[
            io.BytesIO(json.dumps(response).encode()) for response in responses
        ]), patch.object(desktop_worker, 'compile_custom_card', return_value=None):
            runtime._drain_evaluations()
        self.assertFalse(runtime._evaluating)
        self.assertFalse(runtime._eval_queue)
        self.assertEqual(len(runtime.hub._cards), 1)
        self.assertTrue(runtime.recent_hits[0]['matched'])
        self.assertFalse(runtime.recent_hits[1]['matched'])

    def test_candidate_exception_is_private_and_drain_continues(self):
        runtime = self.runtime('darwin', notifications_paused=False)
        runtime.on_device_ready('test-port', True)
        self.snapshot(runtime, 'candidate')
        candidate, = self.take_ready(runtime)
        runtime._eval_queue.extend([(runtime._notification_epoch, candidate)] * 2)
        runtime._evaluating = True
        with patch.object(runtime.rules, 'evaluate_candidate', side_effect=[
            RuntimeError('sensitive-provider-payload'), self.verdict(runtime)
        ]) as evaluate, patch.object(desktop_worker, 'compile_custom_card', return_value=None):
            runtime._drain_evaluations()
        self.assertEqual(evaluate.call_count, 2)
        self.assertFalse(runtime._evaluating)
        self.assertFalse(runtime._eval_queue)
        self.assertEqual(len(runtime.hub._cards), 1)
        self.assertNotIn('sensitive-provider-payload', str(self.events))
        self.assertFalse(runtime.recent_hits[1]['matched'])
        self.assertIn('通知处理异常', runtime.recent_hits[1]['reason'])

        runtime._evaluating = True
        runtime.stop.set()
        runtime._drain_evaluations()
        self.assertFalse(runtime._evaluating)

    def test_drain_restarts_if_candidate_arrives_during_final_cleanup(self):
        runtime = self.runtime('darwin', notifications_paused=False)
        runtime.on_device_ready('test-port', True)
        self.snapshot(runtime, 'candidate')
        candidate, = self.take_ready(runtime)
        runtime._evaluating = True
        real_lock = runtime._eval_lock

        class EnqueueDuringCleanup:
            acquisitions = 0

            def __enter__(self):
                real_lock.acquire()
                self.acquisitions += 1
                # The first lock found an empty queue; enqueue just before finally.
                if self.acquisitions == 2:
                    runtime._eval_queue.append((runtime._notification_epoch, candidate))

            def __exit__(self, *args):
                real_lock.release()

        runtime._eval_lock = EnqueueDuringCleanup()
        with patch.object(desktop_worker.threading, 'Thread') as thread:
            runtime._drain_evaluations()
        thread.assert_called_once_with(target=runtime._drain_evaluations, daemon=True)
        thread.return_value.start.assert_called_once_with()
        self.assertTrue(runtime._evaluating)
        runtime._eval_lock = real_lock
        with patch.object(runtime.rules, 'evaluate_candidate', return_value=self.verdict(runtime)), patch.object(
            desktop_worker, 'compile_custom_card', return_value=None
        ):
            runtime._drain_evaluations()
        self.assertFalse(runtime._evaluating)
        self.assertEqual(len(runtime.hub._cards), 1)

    def test_notification_status_exposes_only_gate_metadata(self):
        runtime = self.runtime('darwin', api_key='private-fixture-key', notifications_paused=False)
        self.command(runtime, 'notification_status', request_id='fixture-request-1')
        event = self.events[-1]
        self.assertEqual(event.args[0], 'notification-status')
        self.assertEqual(event.kwargs, dict(request_id='fixture-request-1', usb_ready=False, has_key=True, paused=False,
                                          forwarding=False, caps=0, proto=1,
                                          queue_length=0, evaluating=False))
        runtime.on_device_ready('private-fixture-port', True)
        runtime.hub.on_caps_reply(2, 5)
        self.snapshot(runtime, 'private-fixture-title')
        candidate, = self.take_ready(runtime)
        runtime._eval_queue.append((runtime._notification_epoch, candidate))
        runtime._evaluating = True
        self.command(runtime, 'notification_status')
        event = self.events[-1]
        self.assertTrue(event.kwargs['forwarding'])
        self.assertEqual(event.kwargs['caps'], 5)
        self.assertEqual(event.kwargs['proto'], 2)
        self.assertEqual(event.kwargs['queue_length'], 1)
        self.assertTrue(event.kwargs['evaluating'])
        for private in ('private-fixture-key', 'private-fixture-port', 'private-fixture-title'):
            self.assertNotIn(private, str(event))
        for invalid_id in ({'unexpected': 'data'}, 'x' * 65, 'invalid request\ncontent'):
            self.command(runtime, 'notification_status', request_id=invalid_id)
            self.assertEqual(self.events[-1].kwargs['request_id'], '')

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

    def test_stdin_preserves_large_icon_snapshot_as_one_command(self):
        runtime = self.runtime('darwin')
        command = json.dumps(dict(cmd='notifications_snapshot', items=[], app_icons={
            f'fixture.app.{index}': dict(mask_b64=encode_nibble_mask_b64([[9] * 64 for _ in range(64)]),
                                        accent_rgb565=0x1234)
            for index in range(32)
        })).encode() + b'\n'
        self.assertGreater(len(command), 65536)
        stop = threading.Event()
        stream = io.BytesIO(command + b'stop\n')
        with patch.object(desktop_worker.sys, 'stdin', SimpleNamespace(buffer=stream)):
            desktop_worker.watch_stdin(runtime, stop)
        self.assertTrue(stop.is_set())
        self.assertEqual(len(runtime._app_icons), 32)

    def test_stdin_stops_without_dispatching_oversized_commands(self):
        runtime = self.runtime('darwin')
        for ending in (b'\n', b''):
            with self.subTest(ending=ending):
                stop = threading.Event()
                stream = io.BytesIO(b'x' * (desktop_worker.MAX_STDIN_COMMAND_BYTES + 100) + ending)
                with patch.object(desktop_worker.sys, 'stdin', SimpleNamespace(buffer=stream)), patch.object(
                    runtime, 'handle_stdin_line'
                ) as handle:
                    desktop_worker.watch_stdin(runtime, stop)
                handle.assert_not_called()
                self.assertTrue(stop.is_set())
                self.assertEqual(stream.tell(), desktop_worker.MAX_STDIN_COMMAND_BYTES + 1)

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
