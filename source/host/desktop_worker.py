"""Coordinator for USB iScreen: screen-aware System Mic <-> Wake Word arbitration, icon morphing, and voice."""

import argparse
from collections import deque
import ctypes
import gc
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time

from serial.tools import list_ports

from device_usb import CAP_SYS_MIC, UsbCommandHub, serve_usb
from macos_mic import MacLoopbackSink, MacMicController
from icon_morph import compile_custom_card, decode_nibble_mask_b64, make_procedural_app_mask
from notification_scanner import (
    NotificationItem,
    NotificationTracker,
    default_seen_store_path,
    windows_session_unlocked,
)
from rule_engine import DEFAULT_RULES, DeepSeekRuleEngine
from virtual_mic import VirtualMicrophoneBridge
from voice_api import DeepSeekVoice, LazyVoicePipe
from voice_desktop import WAKE_PHRASE

ROOT = Path(__file__).resolve().parent
STATE_ROOT = Path(os.environ.get('LOCALAPPDATA') or os.environ.get('XDG_CONFIG_HOME') or Path.home() / '.config')
PAIRING_STATE = STATE_ROOT / 'iscreen' / 'baocode-pairing.json'
NO_WINDOW = getattr(subprocess, 'CREATE_NO_WINDOW', 0)

_STDOUT_LOCK = threading.Lock()


class SetupError(Exception):
    pass


def emit(state, message, **extra):
    payload = {'state': state, 'message': message}
    if extra:
        payload.update(extra)
    line = json.dumps(payload, ensure_ascii=False)
    with _STDOUT_LOCK:
        print(line, flush=True)


def trim_process_memory():
    gc.collect()
    if sys.platform == 'win32':
        try:
            k32 = ctypes.WinDLL('kernel32')
            k32.SetProcessWorkingSetSize(k32.GetCurrentProcess(), ctypes.c_size_t(-1), ctypes.c_size_t(-1))
        except OSError:
            pass
    elif sys.platform == 'darwin':
        try:
            libc = ctypes.CDLL(None)
            relieve = libc.malloc_zone_pressure_relief
            relieve.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
            relieve.restype = ctypes.c_size_t
            relieve(None, 0)
        except (OSError, AttributeError):
            pass


def board_ports():
    if sys.platform == 'darwin':
        from macos_usb import macos_board_ports

        return macos_board_ports()
    ports = [port for port in list_ports.comports() if (port.vid, port.pid) == (0x1A86, 0x55D2)]
    return sorted(port.device for port in ports if 'SERIAL-B' not in (port.description or '').upper())


def discovery():
    endpoint = MacLoopbackSink().discover() if sys.platform == 'darwin' else VirtualMicrophoneBridge().status().get('endpoint', '')
    return {
        'ports': board_ports(),
        'paired': PAIRING_STATE.is_file(),
        'default_rules': DEFAULT_RULES,
        'mic_endpoint': endpoint,
    }


def read_request(channel):
    line = channel.readline(32768)
    if not line or not line.endswith(b'\n'):
        raise SetupError('未收到完整的启动设置')
    request = json.loads(line)
    if not isinstance(request, dict):
        raise SetupError('启动设置无效')
    for field in ('api_key', 'pairing', 'serial'):
        if not isinstance(request.get(field, ''), str):
            raise SetupError('启动设置无效')
    return request


def launch_bridge(pairing_code, folder):
    runtime = Path(os.environ.get('LOCALAPPDATA') or tempfile.gettempdir()) / 'iscreen-host-runtime'
    portable = runtime / 'dart-sdk-20261119/dart-sdk/bin/dart.exe'
    bridge = os.environ.get('ISCREEN_BRIDGE_DIR') or ROOT
    dart = os.environ.get('ISCREEN_DART') or (portable if portable.is_file() else 'dart')
    package_config = runtime / 'host-check-20261119/.dart_tool/package_config.json'
    if bridge == ROOT and not (ROOT / '.dart_tool/package_config.json').is_file() and package_config.is_file():
        command = [str(dart), f'--packages={package_config}', str(ROOT / 'bin/iscreen_bao_bridge.dart')]
    else:
        command = [str(dart), 'run', 'bin/iscreen_bao_bridge.dart']
    command += ['--voice-pipe', '--state-file', str(PAIRING_STATE)]
    pairing_file = folder / f'pairing-{int(time.monotonic() * 1000)}.txt'
    if pairing_code:
        pairing_file.write_text(pairing_code, encoding='utf-8')
        command += ['--pairing-file', str(pairing_file)]
    env = os.environ.copy()
    if (runtime / 'pub-cache').is_dir():
        env.setdefault('PUB_CACHE', str(runtime / 'pub-cache'))
    env.pop('DEEPSEEK_API_KEY', None)
    try:
        child = subprocess.Popen(command, cwd=bridge, env=env, stdin=subprocess.PIPE,
                                 stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                                 encoding='utf-8', creationflags=NO_WINDOW)
    except OSError as error:
        pairing_file.unlink(missing_ok=True)
        raise SetupError('无法启动 BaoCode 桥接程序。请检查 Dart 运行环境。') from error
    return child, pairing_file


class HostRuntime:
    """Coordinate screen-state mode switching (System Mic <-> Wake Word), icon morph cards, and voice."""

    def __init__(self, request, folder, stop):
        self.stop = stop
        self.folder = folder
        api_key = request.get('api_key', '').strip()
        if not api_key and sys.platform != 'darwin':
            raise SetupError('请先填写 DeepSeek API Key')

        self.voice = DeepSeekVoice(api_key)
        self.rules = DeepSeekRuleEngine(api_key)
        self.rules.configure(rules=request.get('rules'), disabled_sources=request.get('disabled_sources'))
        self.tracker = NotificationTracker(persist_path=default_seen_store_path())
        if 'display_awake' in request:
            self.tracker.set_host_state(
                display_awake=request.get('display_awake'),
                session_unlocked=request.get('session_unlocked', True),
            )

        self._mode_lock = threading.Lock()
        self._native_notifications = sys.platform == 'darwin'
        self._mac_mode_lock = threading.RLock()
        self._mac_mic_capable = False
        self._mac_mic_caps_known = False
        self._mac_mic_effective = 'wake_word'
        default_manual = 'wake_word' if self._native_notifications else 'sys_mic'
        self.auto_mode_by_screen = bool(request.get('auto_mode_by_screen', not self._native_notifications))
        raw_manual = str(request.get('manual_mode', default_manual)).strip()
        self.manual_mode = raw_manual if raw_manual in ('sys_mic', 'wake_word') else default_manual
        self._applied_mode = None

        initial_mode = self._compute_effective_mode()
        self.hub = UsbCommandHub(voice_wake=(initial_mode == 'wake_word'))
        self.vmic = None if self._native_notifications else VirtualMicrophoneBridge(on_state_change=self._on_vmic_state)
        self._mac_mic = MacMicController(self.hub) if self._native_notifications else None
        self._mac_mic_status = None

        self.recent_hits = deque(maxlen=24)
        self._eval_queue = deque(maxlen=24)
        self._eval_lock = threading.Lock()
        self._evaluating = False
        self._eval_event = threading.Event()
        self._icon_lock = threading.Lock()
        self._app_icons = {}
        self._usb_ready = False
        self._connected_port = ''
        self._notifications_paused = bool(request.get('notifications_paused', self._native_notifications))
        self._notification_lock = threading.Lock()
        self._notification_epoch = 0
        self._sync_notification_gate()
        self._reconcile_work_mode(force=True, notify_ui=False)

        self.pipe = LazyVoicePipe(
            lambda code='': launch_bridge(code, self.folder),
            has_saved_pairing=PAIRING_STATE.is_file(),
            on_event=emit,
        )
        pairing_code = request.get('pairing', '').strip()
        if pairing_code:
            # Voice provisioning must not delay USB readiness or stop the notification service.
            emit('connecting', '正在完成 BaoCode 一次性配对…')
            self.pipe.ensure_warm(pairing_code)

    def _compute_effective_mode(self):
        if self._native_notifications:
            return self._mac_mic_effective
        with self._mode_lock:
            if self.auto_mode_by_screen:
                return 'sys_mic' if self.tracker.host_interactive else 'wake_word'
            return self.manual_mode

    def _can_forward_notifications(self):
        if not self.tracker.host_interactive or self._notifications_paused:
            return False
        if self._native_notifications:
            return self._usb_ready and self.voice.has_key()
        return self._compute_effective_mode() == 'sys_mic'

    def _sync_notification_gate(self):
        enabled = self._can_forward_notifications()
        self.rules.configure(paused=not enabled)
        if not enabled:
            self._notification_epoch += 1
            self.tracker.clear_pending()
            with self._eval_lock:
                self._eval_queue.clear()
            self.hub.cancel_all_cards()

    def _mic_status(self):
        return self._mac_mic.status() if self._mac_mic else self.vmic.status()

    def _reconcile_mac_mic(self, *, force=False, notify_ui=True):
        with self._mac_mode_lock:
            with self._mode_lock:
                auto = self.auto_mode_by_screen
                manual = self.manual_mode
            wanted = self._mac_mic_capable and self.tracker.host_interactive and (auto or manual == 'sys_mic')
            mode = self._mac_mic.apply(wanted and not self.stop.is_set())
            self._mac_mic_effective = mode
            mic = self._mac_mic.status()
            mic['board_capable'] = self._mac_mic_capable
            mic['caps_known'] = self._mac_mic_caps_known
            fingerprint = (mode, mic['endpoint'], mic['capturing'], mic['board_capable'], mic['caps_known'])
            if notify_ui and (force or fingerprint != self._mac_mic_status):
                self._mac_mic_status = fingerprint
                emit('mode-switched', '麦克风直通' if mode == 'sys_mic' else '小智语音唤醒',
                     effective_mode=mode, auto_mode_by_screen=auto, manual_mode=manual, mic=mic)
            return mode

    def _reconcile_work_mode(self, *, force=False, notify_ui=True):
        if self._mac_mic:
            return self._reconcile_mac_mic(force=force, notify_ui=notify_ui)
        target = self._compute_effective_mode()
        with self._mode_lock:
            if not force and target == self._applied_mode:
                return target
            self._applied_mode = target
            auto_flag = self.auto_mode_by_screen
            manual_val = self.manual_mode

        with self._notification_lock:
            self._sync_notification_gate()

        if target == 'sys_mic':
            self.hub.set_voice_wake(False)
            ctrl = self.vmic.set_enabled(True)
            if ctrl is not None:
                self.hub.send_mic_lease(ctrl)
            desc = '电脑麦克风模式（已关闭「小智同学」唤醒，圆屏麦克风直通系统，通知正常提醒）'
        else:
            ctrl = self.vmic.set_enabled(False)
            if ctrl is not None:
                self.hub.send_mic_lease(ctrl)
            self.hub.set_voice_wake(True)
            desc = f'「{WAKE_PHRASE}」唤醒模式（系统麦克风已释放，通知已自动静默）'

        if notify_ui:
            port_prefix = f'圆屏已连接（{self._connected_port}）· ' if self._connected_port else ''
            emit(
                'mode-switched',
                port_prefix + desc,
                effective_mode=target,
                auto_mode_by_screen=auto_flag,
                manual_mode=manual_val,
                mic=self.vmic.status(),
            )
        return target

    def _on_vmic_state(self, st):
        emit('mic-status', '系统麦克风采集中' if st['capturing'] else '系统麦克风待机', mic=st)

    def _ingest_app_icons(self, icons_dict):
        if not isinstance(icons_dict, dict):
            return
        with self._icon_lock:
            for app_key, spec in icons_dict.items():
                if not isinstance(spec, dict):
                    continue
                grid = decode_nibble_mask_b64(spec.get('mask_b64', ''))
                accent = int(spec.get('accent_rgb565', 0)) & 0xFFFF
                if grid is not None:
                    self._app_icons[str(app_key).strip().lower()] = (grid, accent)

    def _resolve_app_icon(self, app_id, app_name, fallback_accent):
        keys = [k.strip().lower() for k in (app_id, app_name) if k and k.strip()]
        with self._icon_lock:
            for k in keys:
                if k in self._app_icons:
                    grid, acc = self._app_icons[k]
                    return grid, (acc or fallback_accent)
        grid = make_procedural_app_mask(app_id or app_name or 'app')
        return grid, fallback_accent

    def handle_stdin_line(self, raw_line):
        text = raw_line.decode('utf-8', 'replace').strip()
        if not text:
            return True
        if text == 'stop':
            return False
        try:
            msg = json.loads(text)
        except ValueError:
            return True
        if not isinstance(msg, dict):
            return True
        cmd = msg.get('cmd')
        if cmd == 'stop':
            return False
        if cmd == 'update_config':
            api_key = msg.get('api_key')
            if isinstance(api_key, str) and api_key.strip():
                with self._notification_lock:
                    self.rules.configure(api_key=api_key)
                    self.voice.set_key(api_key)
                    self._sync_notification_gate()
            ver = self.rules.configure(
                rules=msg.get('rules') if 'rules' in msg else None,
                disabled_sources=msg.get('disabled_sources') if 'disabled_sources' in msg else None,
            )

            mode_changed = False
            with self._mode_lock:
                if 'auto_mode_by_screen' in msg:
                    new_auto = bool(msg['auto_mode_by_screen'])
                    if new_auto != self.auto_mode_by_screen:
                        self.auto_mode_by_screen = new_auto
                        mode_changed = True
                if 'manual_mode' in msg and msg['manual_mode'] in ('sys_mic', 'wake_word'):
                    if msg['manual_mode'] != self.manual_mode:
                        self.manual_mode = msg['manual_mode']
                        mode_changed = True

            if 'notifications_paused' in msg:
                with self._notification_lock:
                    self._notifications_paused = bool(msg['notifications_paused'])
                    self._sync_notification_gate()
            if mode_changed:
                self._reconcile_work_mode(force=True, notify_ui=True)
            else:
                emit(
                    'config-updated',
                    f'设置已生效（规则版本 v{ver}）',
                    rule_version=ver,
                    effective_mode=self._compute_effective_mode(),
                    mic=self._mic_status(),
                )
            if 'pairing' in msg and isinstance(msg['pairing'], str) and msg['pairing'].strip():
                self.pipe.ensure_warm(msg['pairing'].strip(), timeout_s=0.0)
        elif cmd == 'host_power':
            with self._mac_mode_lock:
                with self._notification_lock:
                    self.tracker.set_host_state(
                        display_awake=msg.get('display_awake'),
                        session_unlocked=msg.get('session_unlocked'),
                    )
                    self._sync_notification_gate()
                self._reconcile_work_mode(force=False, notify_ui=True)
        elif cmd == 'trim_memory':
            trim_process_memory()
            emit('memory-trimmed', '后台已执行内存清理')
        elif cmd == 'notifications_snapshot':
            if 'app_icons' in msg:
                self._ingest_app_icons(msg.get('app_icons'))
            raw_items = msg.get('items') or []
            parsed = []
            for entry in raw_items[:48]:
                if isinstance(entry, dict):
                    parsed.append(NotificationItem.build(
                        entry.get('platform', sys.platform),
                        entry.get('app_id', ''),
                        entry.get('app_name', ''),
                        entry.get('os_notification_id', ''),
                        title=entry.get('title', ''),
                        subtitle=entry.get('subtitle', ''),
                        body=entry.get('body', ''),
                        timestamp=entry.get('timestamp'),
                    ))
            with self._notification_lock:
                prime = msg.get('prime') if self._can_forward_notifications() else True
                self.tracker.ingest_snapshot(parsed, prime=prime)
            self._eval_event.set()
        return True

    def background_loop(self):
        next_mem_trim = time.monotonic() + 30.0
        while not self.stop.is_set():
            self._eval_event.wait(0.5)
            self._eval_event.clear()
            if self.stop.is_set():
                break
            now = time.monotonic()

            if sys.platform == 'win32':
                unlocked = windows_session_unlocked()
                with self._notification_lock:
                    if unlocked != self.tracker.session_unlocked:
                        self.tracker.set_host_state(session_unlocked=unlocked)
                        self._sync_notification_gate()
                self._reconcile_work_mode(force=False, notify_ui=True)

            with self._notification_lock:
                ready, suppressed = self.tracker.flush_ready(now=now)
                for item, reason in suppressed:
                    self._record_scan(item.app_name, item.title, False, reason, 0)
                if ready:
                    with self._eval_lock:
                        self._eval_queue.extend((self._notification_epoch, cand) for cand in ready)
                        start_drain = not self._evaluating
                        self._evaluating = True
                    if start_drain:
                        threading.Thread(target=self._drain_evaluations, daemon=True).start()

            if self._mac_mic:
                self._reconcile_mac_mic()
            else:
                lease_ms = self.vmic.poll_lease_ms(now=now)
                if lease_ms is not None:
                    self.hub.send_mic_lease(lease_ms)

            self.pipe.poll_hibernate()
            if now >= next_mem_trim:
                next_mem_trim = now + 60.0
                trim_process_memory()

    def _drain_evaluations(self):
        while not self.stop.is_set():
            with self._eval_lock:
                if not self._eval_queue:
                    self._evaluating = False
                    return
                epoch, cand = self._eval_queue.popleft()
            with self._notification_lock:
                if epoch != self._notification_epoch or not self._can_forward_notifications():
                    continue
            verdict = self.rules.evaluate_candidate(cand)
            with self._notification_lock:
                if epoch != self._notification_epoch or not self._can_forward_notifications():
                    continue
            if verdict.stale_discarded:
                self._record_scan(cand.app_name, cand.title, False, verdict.reason, verdict.latency_ms)
                continue
            if verdict.skipped_error:
                self._record_scan(cand.app_name, cand.title, False, verdict.skipped_error, verdict.latency_ms)
                emit('rule-skip', verdict.skipped_error, app=cand.app_name, latency_ms=verdict.latency_ms)
                continue
            if not verdict.notify:
                self._record_scan(cand.app_name, cand.title, False, verdict.reason, verdict.latency_ms)
                continue

            mask_grid, accent_565 = self._resolve_app_icon(cand.app_id, cand.app_name, verdict.accent_rgb565)
            custom_morph = None
            try:
                custom_morph = compile_custom_card(
                    mask_grid,
                    accent_565,
                    template_kind=verdict.morph_kind,
                    count=verdict.count,
                )
            except Exception:
                custom_morph = None

            hold_ms = 6400 if verdict.morph_kind == 'quota' else 4400
            dedup_key = f'{cand.app_id or cand.app_name}:{verdict.morph_kind}:{verdict.count}:{cand.title[:32]}'
            with self._notification_lock:
                if (self.stop.is_set() or epoch != self._notification_epoch
                        or not self._can_forward_notifications() or verdict.rule_version != self.rules.version):
                    continue
                eid = self.hub.enqueue_card(
                    verdict.template_id,
                    count=verdict.count,
                    accent_rgb565=accent_565,
                    hold_ms=hold_ms,
                    dedup_key=dedup_key,
                    custom_morph=custom_morph,
                )
                self._record_scan(cand.app_name, cand.title, True, verdict.reason, verdict.latency_ms, event_id=eid)
            emit(
                'card-pushed',
                f'已排队等待圆屏确认：{cand.app_name} · {verdict.reason}',
                event_id=eid,
                app=cand.app_name,
                title=cand.title[:64],
                morph_kind=verdict.morph_kind,
                count=verdict.count,
                latency_ms=verdict.latency_ms,
            )

    def _record_scan(self, app_name, title, matched, reason, latency_ms, *, event_id=None):
        entry = {
            'ts': int(time.time()),
            'app': app_name[:32],
            'title': (title or app_name)[:64],
            'matched': bool(matched),
            'reason': reason[:64],
            'latency_ms': int(latency_ms),
        }
        if event_id is not None:
            entry['event_id'] = event_id
        self.recent_hits.appendleft(entry)
        emit('scan-record', f'{app_name}: {reason}', record=entry)

    def on_device_ready(self, port, local_wake_enabled):
        with self._notification_lock:
            self._usb_ready = True
            self._sync_notification_gate()
        self._connected_port = port
        if self.vmic:
            self.vmic.set_usb_connected(True)
        eff = self._reconcile_work_mode(force=True, notify_ui=False)
        mode_hint = '当前直通为电脑系统麦克风' if eff == 'sys_mic' else f'可喊「{WAKE_PHRASE}」唤醒'
        emit(
            'ready',
            f'圆屏 USB 已连接（{port}），{mode_hint}',
            port=port,
            paired=self.pipe.paired,
            effective_mode=eff,
            mic=self._mic_status(),
        )

    def on_caps_ready(self, proto, caps):
        if self._mac_mic:
            with self._mac_mode_lock:
                self._mac_mic_capable = bool(caps & CAP_SYS_MIC)
                self._mac_mic_caps_known = True
            # Keep link servicing independent of Core Audio startup.
            self._eval_event.set()
            return
        ctrl = self.vmic.rearm_lease_if_enabled()
        if ctrl is not None:
            self.hub.send_mic_lease(ctrl)

    def on_device_lost(self, port):
        with self._notification_lock:
            self._usb_ready = False
            if self._native_notifications:
                self._notifications_paused = True
                self._sync_notification_gate()
        self._connected_port = ''
        if self._mac_mic:
            with self._mac_mode_lock:
                self._mac_mic_capable = False
                self._mac_mic_caps_known = False
                self._reconcile_mac_mic()
        else:
            self.vmic.set_usb_connected(False)
        emit('waiting', '圆屏连接已断开，等待重新插入 USB…')

    def on_card_ack(self, event_id, ack_status):
        # Publish the correlated scan-record before any immediately returning ACK.
        with self._notification_lock:
            emit('card-ack', f'卡片 #{event_id} {ack_status}', event_id=event_id, ack=ack_status)

    def on_sys_mic_pcm(self, pcm_bytes):
        if self._mac_mic:
            self._mac_mic.feed(pcm_bytes)
        else:
            self.vmic.feed_pcm_16k(pcm_bytes)

    def close(self):
        (self._mac_mic or self.vmic).close()
        self.pipe.close()


def watch_stdin(runtime, stop):
    try:
        while not stop.is_set():
            raw = sys.stdin.buffer.readline(65536)
            if not raw:
                break
            if not runtime.handle_stdin_line(raw):
                break
    except OSError:
        pass
    finally:
        stop.set()


def run_worker():
    stop = threading.Event()
    try:
        request = read_request(sys.stdin.buffer)
        with tempfile.TemporaryDirectory(prefix='iscreen-host-') as temp:
            runtime = HostRuntime(request, Path(temp), stop)
            try:
                stdin_thread = threading.Thread(target=watch_stdin, args=(runtime, stop), daemon=True)
                bg_thread = threading.Thread(target=runtime.background_loop, daemon=True)
                stdin_thread.start()
                bg_thread.start()
                serve_usb(
                    board_ports,
                    runtime.voice,
                    runtime.pipe,
                    stop=stop,
                    on_device_ready=runtime.on_device_ready,
                    on_voice_status=emit,
                    voice_wake=runtime.hub.voice_wake,
                    hub=runtime.hub,
                    on_card_ack=runtime.on_card_ack,
                    on_sys_mic_pcm=runtime.on_sys_mic_pcm,
                    on_device_lost=runtime.on_device_lost,
                    on_caps_ready=runtime.on_caps_ready,
                )
            finally:
                stop.set()
                runtime.close()
    except SetupError as error:
        emit('error', str(error))
        return 1
    except Exception:
        emit('error', '桌面后台发生未预期异常')
        return 1
    emit('stopped', '后台服务已停止')
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--discover', action='store_true')
    args = parser.parse_args()
    if args.discover:
        print(json.dumps(discovery(), ensure_ascii=False), flush=True)
        return 0
    return run_worker()


if __name__ == '__main__':
    raise SystemExit(main())
