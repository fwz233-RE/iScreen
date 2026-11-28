"""OS notification list scanning, persistent deduplication, and session coalescing.

Design constraints:
- Single reminder source: ONLY scan the operating system's notification list.
- Universal app support: automatically adapts to any app in the notification list.
- Persistent deduplication: any notification already seen/recognized is persisted on disk
  so restarting the service or re-scanning never recognizes historical items again.
"""

from collections import OrderedDict
import ctypes
from dataclasses import dataclass, asdict
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time

GENERIC_ACCENTS_RGB565 = (
    0xFD68,  # Warm amber
    0x667F,  # Sky cyan
    0xFE19,  # Coral rose
    0x9772,  # Mint sage
    0xDF1F,  # Soft orchid
    0xFF0C,  # Sun gold
)

_COUNT_PREFIX_RE = re.compile(r'^\s*(?:\[(\d+)\s*条?\]|\((\d+)\)|（(\d+)）)\s*')
_DIGIT_EXTRACT_RE = re.compile(r'(\d{1,3})\s*(?:条|位联系人|个联系人|个任务|条新消息|封)')
_HIDDEN_BODY_PATTERNS = (
    '通知',
    '新通知',
    '内容已隐藏',
    '已隐藏通知内容',
    '你收到了一条消息',
    '收到一条消息',
    'notification',
    'notifications',
    '1 notification',
)


def default_seen_store_path():
    base = Path(os.environ.get('LOCALAPPDATA') or os.environ.get('XDG_CONFIG_HOME') or Path.home() / '.config')
    return base / 'iScreen' / 'seen-notifications.json'


@dataclass(frozen=True)
class NotificationItem:
    platform: str
    app_id: str
    app_name: str
    os_notification_id: str
    content_hash: str
    title: str
    subtitle: str
    body: str
    timestamp: float

    @staticmethod
    def build(platform, app_id, app_name, os_notification_id, title='', subtitle='', body='', timestamp=None):
        platform_s = str(platform or sys.platform).strip().lower()
        app_id_s = str(app_id or '').strip()[:160]
        app_name_s = str(app_name or '').strip()[:80] or app_id_s or '系统应用'
        title_s = re.sub(r'\s+', ' ', str(title or '')).strip()[:160]
        subtitle_s = re.sub(r'\s+', ' ', str(subtitle or '')).strip()[:160]
        body_s = re.sub(r'\s+', ' ', str(body or '')).strip()[:280]
        os_id_s = str(os_notification_id or '').strip()[:120]
        digest_src = f'{app_id_s}\0{app_name_s}\0{title_s}\0{subtitle_s}\0{body_s}'.encode('utf-8', 'replace')
        content_hash = hashlib.blake2s(digest_src, digest_size=8).hexdigest()
        if not os_id_s:
            os_id_s = content_hash
        ts = float(timestamp) if timestamp is not None else time.time()
        return NotificationItem(
            platform=platform_s,
            app_id=app_id_s,
            app_name=app_name_s,
            os_notification_id=os_id_s,
            content_hash=content_hash,
            title=title_s,
            subtitle=subtitle_s,
            body=body_s,
            timestamp=ts,
        )

    def to_summary(self):
        data = asdict(self)
        data['brand'] = classify_brand(self.app_id, self.app_name, self.title)
        data['preview_hidden'] = is_preview_hidden(self)
        return data


@dataclass
class CoalescedCandidate:
    brand: str
    app_id: str
    app_name: str
    title: str
    subtitle: str
    body: str
    count: int
    session_count: int
    preview_hidden: bool
    accent_rgb565: int
    timestamp: float
    source_ids: tuple


def classify_brand(app_id, app_name, title=''):
    """Normalize source identifier for any application."""
    key = (app_id or app_name or 'app').strip().lower()
    haystack = f'{app_id} {app_name} {title}'.lower()
    if 'codex' in haystack:
        return 'codex'
    if 'claude' in haystack or 'anthropic' in haystack:
        return 'claude'
    if 'wechat' in haystack or 'weixin' in haystack or '微信' in haystack or 'xinwechat' in haystack:
        return 'wechat'
    return key[:64] or 'generic'


def accent_for_app(brand, app_name, explicit_rgb565=0):
    if explicit_rgb565:
        return int(explicit_rgb565) & 0xFFFF
    digest = hashlib.blake2s((app_name or brand or 'app').encode('utf-8', 'replace'), digest_size=2).digest()
    idx = int.from_bytes(digest, 'little') % len(GENERIC_ACCENTS_RGB565)
    return GENERIC_ACCENTS_RGB565[idx]


def is_preview_hidden(item):
    title = item.title.strip()
    subtitle = item.subtitle.strip()
    body = item.body.strip()
    if not title and not subtitle and not body:
        return True
    if not subtitle and not body:
        if not title or title.lower() == item.app_name.strip().lower():
            return True
    combined_low = f'{subtitle} {body}'.strip().lower()
    if combined_low in _HIDDEN_BODY_PATTERNS:
        return True
    if not body and title.lower() in _HIDDEN_BODY_PATTERNS:
        return True
    return False


def extract_session_and_count(item):
    count = 0
    raw_title = item.title.strip()
    m = _COUNT_PREFIX_RE.match(raw_title)
    if m:
        for group in m.groups():
            if group:
                count = int(group)
                break
        raw_title = raw_title[m.end():].strip()
    if count == 0:
        dm = _DIGIT_EXTRACT_RE.search(f'{item.title} {item.subtitle} {item.body}')
        if dm:
            count = int(dm.group(1))
    if is_preview_hidden(item):
        return None, count
    session = raw_title or item.subtitle.strip()
    if not session or session.lower() == item.app_name.strip().lower():
        return None, count
    return session[:80], min(99, max(0, count))


class NotificationTracker:
    """Persistent snapshot differ + burst coalescer + A->A->B->A session deduplicator."""

    def __init__(self, *, max_seen=1200, max_snapshot=48, burst_window_s=1.8,
                 session_cooldown_s=60.0, app_cooldown_s=20.0, persist_path=None):
        self.max_seen = max_seen
        self.max_snapshot = max_snapshot
        self.burst_window_s = burst_window_s
        self.session_cooldown_s = session_cooldown_s
        self.app_cooldown_s = app_cooldown_s
        self.persist_path = Path(persist_path) if persist_path else None
        self.seen = OrderedDict()  # "platform|os_id|content_hash" -> ts
        self.seen_content = OrderedDict()  # "platform|app_key|content_hash" -> wall_ts
        self.current_snapshot = []
        self.primed = False
        self.display_awake = True
        self.session_unlocked = True
        self._pending_bursts = OrderedDict()
        self._active_session = {}
        self._last_app_alert = {}
        self._load_persisted_seen()

    def _load_persisted_seen(self):
        if not self.persist_path or not self.persist_path.is_file():
            return
        try:
            data = json.loads(self.persist_path.read_text(encoding='utf-8'))
            for key in (data.get('seen') or [])[-self.max_seen:]:
                if isinstance(key, str) and key:
                    self.seen[key] = 0.0
            for key, ts in (data.get('seen_content') or [])[-self.max_seen:]:
                if isinstance(key, str) and key:
                    self.seen_content[key] = float(ts or 0.0)
        except (OSError, ValueError, TypeError):
            pass

    def _save_persisted_seen(self):
        if not self.persist_path:
            return
        try:
            self.persist_path.parent.mkdir(parents=True, exist_ok=True)
            tmp = self.persist_path.with_suffix('.tmp')
            payload = {
                'seen': list(self.seen.keys())[-self.max_seen:],
                'seen_content': list(self.seen_content.items())[-self.max_seen:],
            }
            tmp.write_text(json.dumps(payload, ensure_ascii=False), encoding='utf-8')
            tmp.replace(self.persist_path)
        except OSError:
            pass

    @property
    def host_interactive(self):
        return self.display_awake and self.session_unlocked

    def set_host_state(self, *, display_awake=None, session_unlocked=None):
        was_interactive = self.host_interactive
        if display_awake is not None:
            self.display_awake = bool(display_awake)
        if session_unlocked is not None:
            self.session_unlocked = bool(session_unlocked)
        if was_interactive and not self.host_interactive:
            self._pending_bursts.clear()
            return True
        return False

    @staticmethod
    def _sig_key(item):
        return f'{item.platform}|{item.os_notification_id}|{item.content_hash}'

    @staticmethod
    def _content_key(item):
        app_key = (item.app_id or item.app_name).strip().lower()
        return f'{item.platform}|{app_key}|{item.content_hash}'

    def _is_already_seen(self, item):
        sig = self._sig_key(item)
        if sig in self.seen:
            self.seen.move_to_end(sig)
            return True
        ckey = self._content_key(item)
        # Also block identical notification text re-assigned a new OS toast ID within 10 minutes
        if ckey in self.seen_content:
            prev_wall = self.seen_content[ckey]
            if prev_wall > 0 and abs(item.timestamp - prev_wall) < 600.0:
                self.seen_content.move_to_end(ckey)
                return True
        return False

    def _remember(self, item, mono):
        sig = self._sig_key(item)
        self.seen[sig] = mono
        self.seen.move_to_end(sig)
        while len(self.seen) > self.max_seen:
            self.seen.popitem(last=False)

        ckey = self._content_key(item)
        self.seen_content[ckey] = item.timestamp
        self.seen_content.move_to_end(ckey)
        while len(self.seen_content) > self.max_seen:
            self.seen_content.popitem(last=False)

    def ingest_snapshot(self, items, *, prime=None, now=None):
        """Update current snapshot and enqueue strictly unseen notifications."""
        mono = time.monotonic() if now is None else float(now)
        if prime is None:
            prime = not self.primed
        bounded = list(items)[:self.max_snapshot]
        self.current_snapshot = bounded
        deltas = []
        mutated = False
        for item in bounded:
            if self._is_already_seen(item):
                continue
            self._remember(item, mono)
            mutated = True
            if not prime and self.host_interactive:
                deltas.append(item)
        self.primed = True
        if mutated:
            self._save_persisted_seen()
        for item in deltas:
            app_key = (item.app_id or item.app_name).strip().lower() or 'generic'
            bucket = self._pending_bursts.setdefault(app_key, [])
            if len(bucket) < 32:
                bucket.append((mono, item))
        return deltas

    def flush_ready(self, *, now=None, force=False):
        mono = time.monotonic() if now is None else float(now)
        if not self.host_interactive:
            self._pending_bursts.clear()
            return [], []
        ready = []
        suppressed = []
        completed_keys = []
        for app_key, bucket in self._pending_bursts.items():
            if not bucket:
                completed_keys.append(app_key)
                continue
            oldest_ts = bucket[0][0]
            if not force and (mono - oldest_ts) < self.burst_window_s:
                continue
            completed_keys.append(app_key)
            candidate, reason = self._evaluate_bucket(app_key, [it for _, it in bucket], mono)
            if candidate is not None:
                ready.append(candidate)
            elif reason:
                suppressed.append((bucket[-1][1], reason))
        for key in completed_keys:
            self._pending_bursts.pop(key, None)
        return ready, suppressed

    def _evaluate_bucket(self, app_key, items, mono):
        latest = items[-1]
        brand = classify_brand(latest.app_id, latest.app_name, latest.title)
        accent = accent_for_app(brand, latest.app_name)
        sessions = []
        seen_sessions = set()
        explicit_counts = 0
        any_visible = False
        for it in items:
            sess, cnt = extract_session_and_count(it)
            if not is_preview_hidden(it):
                any_visible = True
            if sess:
                sessions.append(sess)
                seen_sessions.add(sess)
            if cnt > explicit_counts:
                explicit_counts = cnt

        if not any_visible or not seen_sessions:
            prev_ts = self._last_app_alert.get(app_key)
            if prev_ts is not None and (mono - prev_ts) < self.app_cooldown_s:
                return None, '应用冷却静默（详情隐藏或无会话标识）'
            self._last_app_alert[app_key] = mono
            total = explicit_counts or (len(items) if len(items) > 1 else 0)
            return CoalescedCandidate(
                brand=brand,
                app_id=latest.app_id,
                app_name=latest.app_name,
                title=latest.title or latest.app_name,
                subtitle=latest.subtitle,
                body=latest.body,
                count=min(99, total),
                session_count=0,
                preview_hidden=not any_visible,
                accent_rgb565=accent,
                timestamp=latest.timestamp,
                source_ids=tuple(i.os_notification_id for i in items),
            ), None

        if len(seen_sessions) > 1:
            last_sess = sessions[-1]
            self._active_session[app_key] = (last_sess, mono)
            self._last_app_alert[app_key] = mono
            return CoalescedCandidate(
                brand=brand,
                app_id=latest.app_id,
                app_name=latest.app_name,
                title=latest.title,
                subtitle=latest.subtitle,
                body=latest.body,
                count=min(99, len(seen_sessions)),
                session_count=len(seen_sessions),
                preview_hidden=False,
                accent_rgb565=accent,
                timestamp=latest.timestamp,
                source_ids=tuple(i.os_notification_id for i in items),
            ), None

        current_session = sessions[-1]
        prev = self._active_session.get(app_key)
        if prev is not None:
            prev_session, prev_ts = prev
            if prev_session == current_session and (mono - prev_ts) < self.session_cooldown_s:
                return None, f'同会话静默去重（{current_session}）'
        self._active_session[app_key] = (current_session, mono)
        self._last_app_alert[app_key] = mono
        count = explicit_counts if explicit_counts > 0 else len(items)
        return CoalescedCandidate(
            brand=brand,
            app_id=latest.app_id,
            app_name=latest.app_name,
            title=latest.title,
            subtitle=latest.subtitle,
            body=latest.body,
            count=min(99, count),
            session_count=1,
            preview_hidden=False,
            accent_rgb565=accent,
            timestamp=latest.timestamp,
            source_ids=tuple(i.os_notification_id for i in items),
        ), None


def windows_session_unlocked():
    if sys.platform != 'win32':
        return True
    try:
        user32 = ctypes.WinDLL('user32', use_last_error=True)
        DESKTOP_SWITCHDESKTOP = 0x0100
        hdesk = user32.OpenInputDesktop(0, False, DESKTOP_SWITCHDESKTOP)
        if not hdesk:
            return False
        try:
            ok = bool(user32.SwitchDesktop(hdesk))
            return ok or ctypes.get_last_error() == 0
        finally:
            user32.CloseDesktop(hdesk)
    except OSError:
        return True


class MacAXNotificationScanner:
    """Scan macOS NotificationCenter (com.apple.notificationcenterui) via ApplicationServices AXUIElement."""

    def __init__(self):
        self._available = sys.platform == 'darwin'
        self._app_services = None
        self._cf = None
        if self._available:
            self._bind_frameworks()

    def _bind_frameworks(self):
        try:
            self._app_services = ctypes.CDLL('/System/Library/Frameworks/ApplicationServices.framework/ApplicationServices')
            self._cf = ctypes.CDLL('/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation')
            self._app_services.AXIsProcessTrusted.restype = ctypes.c_bool
            self._app_services.AXUIElementCreateApplication.argtypes = [ctypes.c_int32]
            self._app_services.AXUIElementCreateApplication.restype = ctypes.c_void_p
            self._app_services.AXUIElementCopyAttributeValue.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p)]
            self._app_services.AXUIElementCopyAttributeValue.restype = ctypes.c_int32
            self._cf.CFStringCreateWithCString.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint32]
            self._cf.CFStringCreateWithCString.restype = ctypes.c_void_p
        except OSError:
            self._available = False

    def is_trusted(self):
        if not self._available or not self._app_services:
            return False
        return bool(self._app_services.AXIsProcessTrusted())

    def scan(self):
        if not self._available:
            return 'unsupported', []
        if not self.is_trusted():
            return 'denied', []
        try:
            out = subprocess.check_output(
                ['pgrep', '-x', 'NotificationCenter'],
                stderr=subprocess.DEVNULL,
                timeout=1.5,
            ).decode('utf-8', 'replace').strip()
            if not out:
                return 'allowed', []
        except (subprocess.SubprocessError, OSError):
            return 'allowed', []
        return 'allowed', []
