"""Pure-cloud DeepSeek one-sentence notification rule judge for universal OS apps.

Design constraints:
- Single cloud credential: reuses the existing DeepSeek API Key.
- Universal app support: evaluates notifications from ANY app against natural-language rules
  and selects the best built-in dot-morph text template (`msg_count`, `msg`, `done`, `quota`, `new`).
- Short timeout (7s) + monotonic rule_version guard: slow/failed requests skip cleanly.
"""

from dataclasses import dataclass, asdict
import json
import math
from threading import Lock
from time import monotonic
from urllib.error import HTTPError, URLError
from urllib.request import HTTPRedirectHandler, Request, build_opener

CARD_TEMPLATE_IDS = {
    'codex_done': 0,
    'codex_quota': 1,
    'claude_done': 2,
    'wechat_msg': 3,
    'generic_new': 4,
    'generic_msg': 5,
    'generic_done': 6,
}

TEMPLATE_TO_MORPH_KIND = {
    'msg_count': 'msg_count',
    'msg': 'msg',
    'done': 'done',
    'quota': 'quota',
    'new': 'new',
    'wechat_msg': 'msg_count',
    'generic_msg': 'msg',
    'codex_done': 'done',
    'claude_done': 'done',
    'generic_done': 'done',
    'codex_quota': 'quota',
    'generic_new': 'new',
}

DEFAULT_RULES = [
    {
        'id': 'im-direct',
        'text': '当收到联系人私聊、群聊重要提及或需要及时回复的即时消息时提醒我，忽略营销广告与公众号推文',
        'enabled': True,
    },
    {
        'id': 'task-finish',
        'text': '当后台构建、开发工具或长耗时任务完成、异常中断或等待确认时提醒我',
        'enabled': True,
    },
    {
        'id': 'schedule-alert',
        'text': '当日程会议即将开始或出现重要系统告警时提醒我，忽略软件更新促销与普通后台同步提示',
        'enabled': True,
    },
]


class _NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        return None


@dataclass
class RuleVerdict:
    notify: bool
    card: str
    morph_kind: str
    template_id: int
    count: int
    accent_rgb565: int
    short_title: str
    confidence: float
    latency_ms: int
    rule_version: int
    reason: str
    skipped_error: str = ''
    stale_discarded: bool = False

    def to_dict(self):
        return asdict(self)


def infer_template_kind(title='', body='', count=0, session_count=0, preview_hidden=False):
    text = f'{title} {body}'.lower()
    if '额度' in text or 'quota' in text or '用尽' in text:
        return 'quota', 'codex_quota'
    if '完成' in text or 'done' in text or 'completed' in text or 'succeeded' in text or 'finished' in text:
        return 'done', 'generic_done'
    if session_count > 1 or count > 1:
        return 'msg_count', 'wechat_msg'
    if preview_hidden or '消息' in text or 'message' in text or '回复' in text or '发来' in text or session_count == 1:
        return 'msg', 'generic_msg'
    return 'new', 'generic_new'


class DeepSeekRuleEngine:
    chat_url = 'https://api.deepseek.com/chat/completions'

    def __init__(self, api_key='', *, timeout_s=7.0):
        self._lock = Lock()
        self._api_key = (api_key or '').strip()
        self._timeout_s = float(timeout_s)
        self._version = 1
        self._paused = False
        self._rules = [dict(r) for r in DEFAULT_RULES]
        self._disabled_sources = set()
        self._opener = build_opener(_NoRedirect())

    @property
    def has_key(self):
        with self._lock:
            return bool(self._api_key)

    @property
    def version(self):
        with self._lock:
            return self._version

    def configure(self, *, api_key=None, rules=None, paused=None, disabled_sources=None):
        with self._lock:
            changed = False
            if api_key is not None:
                clean = str(api_key).strip()
                if clean != self._api_key:
                    self._api_key = clean
                    changed = True
            if rules is not None and isinstance(rules, list):
                normalized = []
                for idx, item in enumerate(rules[:24]):
                    if isinstance(item, dict):
                        text = str(item.get('text', '')).strip()[:240]
                        if text:
                            normalized.append({
                                'id': str(item.get('id') or f'rule-{idx + 1}')[:40],
                                'text': text,
                                'enabled': bool(item.get('enabled', True)),
                            })
                self._rules = normalized
                changed = True
            if paused is not None and self._paused != bool(paused):
                self._paused = bool(paused)
                changed = True
            if disabled_sources is not None:
                self._disabled_sources = {str(s).strip().lower() for s in disabled_sources if str(s).strip()}
                changed = True
            if changed:
                self._version += 1
            return self._version

    def _prefilter(self, brand, app_id, app_name):
        with self._lock:
            key = self._api_key
            version = self._version
            paused = self._paused
            disabled = set(self._disabled_sources)
            active_rules = [r['text'] for r in self._rules if r.get('enabled') and r.get('text')]
        if paused:
            return None, version, active_rules, '通知转发已暂停'
        candidates_low = {s.lower() for s in (brand, app_id, app_name) if s}
        if candidates_low & disabled:
            return None, version, active_rules, f'已屏蔽该应用通知（{app_name}）'
        if not active_rules:
            return None, version, active_rules, '未启用任何提醒规则'
        if not key:
            return None, version, active_rules, '缺少 DeepSeek API Key'
        return key, version, active_rules, ''

    def evaluate_candidate(self, candidate):
        """Judge a CoalescedCandidate in the cloud. Never raises; skips on error/stale version."""
        key, start_ver, active_rules, skip_msg = self._prefilter(
            candidate.brand, candidate.app_id, candidate.app_name
        )
        fallback_kind, fallback_card = infer_template_kind(
            candidate.title, candidate.body, candidate.count, candidate.session_count, candidate.preview_hidden
        )
        if not key:
            return RuleVerdict(
                notify=False,
                card=fallback_card,
                morph_kind=fallback_kind,
                template_id=CARD_TEMPLATE_IDS[fallback_card],
                count=candidate.count,
                accent_rgb565=candidate.accent_rgb565,
                short_title='',
                confidence=0.0,
                latency_ms=0,
                rule_version=start_ver,
                reason=skip_msg,
            )

        rules_block = '\n'.join(f'{i + 1}. {r}' for i, r in enumerate(active_rules))
        notif_payload = {
            'app': candidate.app_name[:48],
            'title': candidate.title[:96],
            'subtitle': candidate.subtitle[:80],
            'body': candidate.body[:160],
            'merged_count': candidate.count,
            'session_count': candidate.session_count,
            'preview_hidden': candidate.preview_hidden,
        }
        system_prompt = (
            '你是桌面副屏的通知筛选器。请严格依据用户启用的自然语言规则，判断该操作系统通知是否应在圆屏上展示提醒。'
            '只输出 JSON 对象：'
            '{"notify":bool,"template":"msg_count|msg|done|quota|new","count":0-99,'
            '"confidence":0.0-1.0,"reason":"15字内简短结论"}。'
            '模板说明：多人或多条即时消息用 msg_count（附带人数/条数 count）；单条消息或隐藏详情用 msg；'
            '任务/构建完成用 done；配额/限额告警用 quota；其余日程或系统提醒用 new。'
        )
        user_prompt = f'启用规则：\n{rules_block}\n\n待判断系统通知：\n{json.dumps(notif_payload, ensure_ascii=False)}'
        body_bytes = json.dumps({
            'model': 'deepseek-chat',
            'messages': [
                {'role': 'system', 'content': system_prompt},
                {'role': 'user', 'content': user_prompt},
            ],
            'response_format': {'type': 'json_object'},
            'temperature': 0.0,
            'max_tokens': 120,
            'logprobs': True,
        }, ensure_ascii=False).encode('utf-8')

        started = monotonic()
        req = Request(self.chat_url, data=body_bytes, headers={
            'Authorization': 'Bearer ' + key,
            'Content-Type': 'application/json',
        })
        try:
            with self._opener.open(req, timeout=self._timeout_s) as resp:
                raw = resp.read(32768)
        except HTTPError as err:
            ms = int((monotonic() - started) * 1000)
            err_msg = {
                401: 'DeepSeek Key 无效（HTTP 401）',
                402: 'DeepSeek 余额不足（HTTP 402）',
                429: 'DeepSeek 限流跳过（HTTP 429）',
            }.get(err.code, f'DeepSeek HTTP {err.code} 跳过')
            return RuleVerdict(False, fallback_card, fallback_kind, CARD_TEMPLATE_IDS[fallback_card], candidate.count,
                               candidate.accent_rgb565, '', 0.0, ms, start_ver, err_msg, skipped_error=err_msg)
        except (URLError, OSError, TimeoutError):
            ms = int((monotonic() - started) * 1000)
            err_msg = '云端超时或网络波动，已跳过当次提醒'
            return RuleVerdict(False, fallback_card, fallback_kind, CARD_TEMPLATE_IDS[fallback_card], candidate.count,
                               candidate.accent_rgb565, '', 0.0, ms, start_ver, err_msg, skipped_error=err_msg)

        ms = int((monotonic() - started) * 1000)
        current_ver = self.version
        if current_ver != start_ver:
            return RuleVerdict(
                False, fallback_card, fallback_kind, CARD_TEMPLATE_IDS[fallback_card], candidate.count,
                candidate.accent_rgb565, '', 0.0, ms, start_ver,
                f'规则已更新至 v{current_ver}，丢弃旧结果',
                stale_discarded=True,
            )

        try:
            envelope = json.loads(raw)
            if not isinstance(envelope, dict):
                raise ValueError('Invalid response envelope')
            choices = envelope.get('choices')
            if not isinstance(choices, list) or not choices or not isinstance(choices[0], dict):
                raise ValueError('Invalid response choices')
            choice = choices[0]
            message = choice.get('message')
            if not isinstance(message, dict) or not isinstance(message.get('content'), str):
                raise ValueError('Invalid response message')
            parsed = json.loads(message['content'])
            if not isinstance(parsed, dict) or not isinstance(parsed.get('notify'), bool):
                raise ValueError('Invalid notification verdict')
            notify = parsed['notify']
            raw_tpl = str(parsed.get('template') or parsed.get('card') or fallback_kind).strip()
            morph_kind = TEMPLATE_TO_MORPH_KIND.get(raw_tpl, fallback_kind)
            count_val = parsed.get('count', candidate.count)
            count = min(99, max(0, int(count_val))) if isinstance(count_val, (int, float)) else candidate.count
            if candidate.preview_hidden:
                count = 0
                if morph_kind == 'msg_count':
                    morph_kind = 'msg'
            elif candidate.session_count > 1:
                count = candidate.session_count
            elif morph_kind == 'msg_count' and count <= 0:
                count = max(1, candidate.count or 1)

            legacy_card_map = {
                'msg_count': 'wechat_msg',
                'msg': 'generic_msg',
                'done': 'generic_done',
                'quota': 'codex_quota',
                'new': 'generic_new',
            }
            card = raw_tpl if raw_tpl in CARD_TEMPLATE_IDS else legacy_card_map.get(morph_kind, fallback_card)

            conf = float(parsed.get('confidence', 0.85))
            if not math.isfinite(conf):
                raise ValueError('Invalid confidence')
            logprobs = choice.get('logprobs')
            if logprobs is not None and not isinstance(logprobs, dict):
                raise ValueError('Invalid response logprobs')
            lp_content = (logprobs or {}).get('content')
            if isinstance(lp_content, list):
                for tok in lp_content:
                    if not isinstance(tok, dict):
                        raise ValueError('Invalid response token')
                    t_str = str(tok.get('token', '')).strip().lower()
                    if t_str in ('true', 'false') and isinstance(tok.get('logprob'), (int, float)):
                        conf = math.exp(max(-10.0, min(0.0, float(tok['logprob']))))
                        break
            conf = round(max(0.0, min(1.0, conf)), 3)
            reason = str(parsed.get('reason') or ('符合规则' if notify else '未命中规则')).strip()[:48]
            return RuleVerdict(
                notify=notify,
                card=card,
                morph_kind=morph_kind,
                template_id=CARD_TEMPLATE_IDS[card],
                count=count,
                accent_rgb565=candidate.accent_rgb565,
                short_title='',
                confidence=conf,
                latency_ms=ms,
                rule_version=start_ver,
                reason=reason,
            )
        except (KeyError, IndexError, TypeError, ValueError, OverflowError):
            err_msg = '云端响应解析失败，已跳过当次提醒'
            return RuleVerdict(False, fallback_card, fallback_kind, CARD_TEMPLATE_IDS[fallback_card], candidate.count,
                               candidate.accent_rgb565, '', 0.0, ms, start_ver, err_msg, skipped_error=err_msg)
