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

from device_usb import UsbCommandHub, serve_usb
from icon_morph import compile_custom_card, decode_nibble_mask_b64, make_procedural_app_mask
from notification_scanner import (
    MacAXNotificationScanner,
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


def board_ports():
    ports = [port for port in list_ports.comports() if (port.vid, port.pid) == (0x1A86, 0x55D2)]
    return sorted(port.device for port in ports if 'SERIAL-B' not in (port.description or '').upper())


def discovery():
    vmic = VirtualMicrophoneBridge()
    return {
        'ports': board_ports(),
        'paired': PAIRING_STATE.is_file(),
        'default_rules': DEFAULT_RULES,
        'mic_endpoint': vmic.status().get('endpoint', ''),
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
        raise SetupError('无法启动 BaoCode 桥接程序。请检查 Dart 运行环境。') from error
    return child, pairing_file


class HostRuntime:
    """Coordinate screen-state mode switching (System Mic <-> Wake Word), icon morph cards, and voice."""

    def __init__(self, request, folder, stop):
        self.stop = stop
        self.folder = folder
        api_key = request.get('api_key', '').strip()
        if not api_key:
            raise SetupError('请先填写 DeepSeek API Key')

        self.voice = DeepSeekVoice(api_key)
        self.rules = DeepSeekRuleEngine(api_key)
        self.rules.configure(
            rules=request.get('rules'),
            paused=request.get('notifications_paused', False),
            disabled_sources=request.get('disabled_sources'),
        )
        self.tracker = NotificationTracker(persist_path=default_seen_store_path())
        if 'display_awake' in request:
            self.tracker.set_host_state(
                display_awake=request.get('display_awake'),
                session_unlocked=request.get('session_unlocked', True),
            )

        self._mode_lock = threading.Lock()
        self.auto_mode_by_screen = bool(request.get('auto_mode_by_screen', True))
        raw_manual = str(request.get('manual_mode', 'sys_mic')).strip()
        self.manual_mode = raw_manual if raw_manual in ('sys_mic', 'wake_word') else 'sys_mic'
        self._applied_mode = None

        initial_mode = self._compute_effective_mode()
        self.hub = UsbCommandHub(voice_wake=(initial_mode == 'wake_word'))
        self.vmic = VirtualMicrophoneBridge(on_state_change=self._on_vmic_state)

        self.recent_hits = deque(maxlen=24)
        self._eval_queue = deque(maxlen=24)
        self._eval_lock = threading.Lock()
        self._eval_event = threading.Event()
        self._icon_lock = threading.Lock()
        self._app_icons = {}
        self._usb_ready = False
        self._connected_port = ''
        self._mac_scanner = MacAXNotificationScanner() if sys.platform == 'darwin' else None

        self._reconcile_work_mode(force=True, notify_ui=False)

        pairing_code = request.get('pairing', '').strip()
        has_saved = PAIRING_STATE.is_file()
        self.pipe = LazyVoicePipe(
            lambda code='': launch_bridge(code, self.folder),
            has_saved_pairing=has_saved,
            on_event=emit,
        )
        if pairing_code:
            emit('connecting', '正在完成 BaoCode 一次性配对…')
            if not self.pipe.ensure_warm(pairing_code, timeout_s=45.0):
                raise SetupError('BaoCode 配对未完成，请检查一次性配对链接与网络')

    def _compute_effective_mode(self):
        with self._mode_lock:
            if self.auto_mode_by_screen:
                return 'sys_mic' if self.tracker.host_interactive else 'wake_word'
            return self.manual_mode

    def _reconcile_work_mode(self, *, force=False, notify_ui=True):
        target = self._compute_effective_mode()
        with self._mode_lock:
            if not force and target == self._applied_mode:
                return target
            self._applied_mode = target
            auto_flag = self.auto_mode_by_screen
            manual_val = self.manual_mode

        if target == 'sys_mic':
            # Screen ON / System Mic Mode: disarm '小智同学' wake word, enable USB system mic & notifications
            self.rules.configure(paused=False)
            self.hub.set_voice_wake(False)
            ctrl = self.vmic.set_enabled(True)
            if ctrl is not None:
                self.hub.send_mic_lease(ctrl)
            desc = '电脑麦克风模式（已关闭「小智同学」唤醒，圆屏麦克风直通系统，通知正常提醒）'
        else:
            # Screen OFF / Wake Word Mode: release system mic, arm '小智同学' wake word, silence notifications
            self.rules.configure(paused=True)
            self.hub.cancel_all_cards()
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
            if 'api_key' in msg and isinstance(msg['api_key'], str) and msg['api_key'].strip():
                self.voice.set_key(msg['api_key'])
                self.rules.configure(api_key=msg['api_key'])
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

            if mode_changed:
                self._reconcile_work_mode(force=True, notify_ui=True)
            else:
                emit(
                    'config-updated',
                    f'设置已生效（规则版本 v{ver}）',
                    rule_version=ver,
                    effective_mode=self._compute_effective_mode(),
                    mic=self.vmic.status(),
                )
            if 'pairing' in msg and isinstance(msg['pairing'], str) and msg['pairing'].strip():
                self.pipe.ensure_warm(msg['pairing'].strip(), timeout_s=0.0)
        elif cmd == 'host_power':
            should_cancel = self.tracker.set_host_state(
                display_awake=msg.get('display_awake'),
                session_unlocked=msg.get('session_unlocked'),
            )
            if should_cancel:
                self.hub.cancel_all_cards()
            self._reconcile_work_mode(force=False, notify_ui=True)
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
            prime = msg.get('prime')
            self.tracker.ingest_snapshot(parsed, prime=prime)
            self._eval_event.set()
        return True

    def background_loop(self):
        next_mac_scan = 0.0
        next_mem_trim = time.monotonic() + 30.0
        while not self.stop.is_set():
            self._eval_event.wait(0.5)
            self._eval_event.clear()
            if self.stop.is_set():
                break
            now = time.monotonic()

            if sys.platform == 'win32':
                unlocked = windows_session_unlocked()
                if self.tracker.set_host_state(session_unlocked=unlocked):
                    self.hub.cancel_all_cards()
                self._reconcile_work_mode(force=False, notify_ui=True)
            elif self._mac_scanner is not None and now >= next_mac_scan:
                next_mac_scan = now + 2.5
                perm, items = self._mac_scanner.scan()
                if perm == 'allowed':
                    self.tracker.ingest_snapshot(items)

            ready, suppressed = self.tracker.flush_ready(now=now)
            for item, reason in suppressed:
                self._record_scan(item.app_name, item.title, False, reason, 0)
            if ready:
                with self._eval_lock:
                    for cand in ready:
                        self._eval_queue.append(cand)
                threading.Thread(target=self._drain_evaluations, daemon=True).start()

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
                    return
                cand = self._eval_queue.popleft()
            verdict = self.rules.evaluate_candidate(cand)
            if verdict.stale_discarded:
                self._record_scan(cand.app_name, cand.title, False, verdict.reason, verdict.latency_ms)
                continue
            if verdict.skipped_error:
                self._record_scan(cand.app_name, cand.title, False, verdict.skipped_error, verdict.latency_ms)
                emit('rule-skip', verdict.skipped_error, app=cand.app_name, latency_ms=verdict.latency_ms)
                continue
            if not verdict.notify or self._compute_effective_mode() != 'sys_mic':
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
            eid = self.hub.enqueue_card(
                verdict.template_id,
                count=verdict.count,
                accent_rgb565=accent_565,
                hold_ms=hold_ms,
                dedup_key=dedup_key,
                custom_morph=custom_morph,
            )
            self._record_scan(cand.app_name, cand.title, True, verdict.reason, verdict.latency_ms)
            emit(
                'card-pushed',
                f'已上屏提醒：{cand.app_name} · {verdict.reason}',
                event_id=eid,
                app=cand.app_name,
                title=cand.title[:64],
                morph_kind=verdict.morph_kind,
                count=verdict.count,
                latency_ms=verdict.latency_ms,
            )

    def _record_scan(self, app_name, title, matched, reason, latency_ms):
        entry = {
            'ts': int(time.time()),
            'app': app_name[:32],
            'title': (title or app_name)[:64],
            'matched': bool(matched),
            'reason': reason[:64],
            'latency_ms': int(latency_ms),
        }
        self.recent_hits.appendleft(entry)
        emit('scan-record', f'{app_name}: {reason}', record=entry)

    def on_device_ready(self, port, local_wake_enabled):
        self._usb_ready = True
        self._connected_port = port
        self.vmic.set_usb_connected(True)
        eff = self._reconcile_work_mode(force=True, notify_ui=False)
        mode_hint = '当前直通为电脑系统麦克风' if eff == 'sys_mic' else f'可喊「{WAKE_PHRASE}」唤醒'
        emit(
            'ready',
            f'圆屏 USB 已连接（{port}），{mode_hint}',
            port=port,
            paired=self.pipe.paired,
            effective_mode=eff,
            mic=self.vmic.status(),
        )

    def on_caps_ready(self, proto, caps):
        ctrl = self.vmic.rearm_lease_if_enabled()
        if ctrl is not None:
            self.hub.send_mic_lease(ctrl)

    def on_device_lost(self, port):
        self._usb_ready = False
        self._connected_port = ''
        self.vmic.set_usb_connected(False)
        emit('waiting', '圆屏连接已断开，等待重新插入 USB…')

    def on_card_ack(self, event_id, ack_status):
        emit('card-ack', f'卡片 #{event_id} {ack_status}', event_id=event_id, ack=ack_status)

    def on_sys_mic_pcm(self, pcm_bytes):
        self.vmic.feed_pcm_16k(pcm_bytes)

    def close(self):
        self.vmic.close()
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
