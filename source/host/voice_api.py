"""DeepSeek speech requests and the lazy/hibernating BaoCode voice pipe."""

import io
import json
import re
from queue import Empty, Full, Queue
import subprocess
from threading import Event, Lock, Thread
from time import monotonic, sleep
from urllib.error import HTTPError, URLError
from urllib.request import HTTPRedirectHandler, Request, build_opener
import uuid
import wave


class VoiceError(Exception):
    def __init__(self, status, message):
        super().__init__(message)
        self.status = status


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        return None


class DeepSeekVoice:
    base_url = 'https://api.deepseek.com/v1/tools/'

    def __init__(self, key=''):
        self._lock = Lock()
        self.key = key
        self.opener = build_opener(NoRedirect())
        self.last_metrics = {'asr_ms': 0, 'tts_ms': 0, 'last_error': ''}

    def set_key(self, key):
        with self._lock:
            self.key = (key or '').strip()

    def has_key(self):
        with self._lock:
            return bool(self.key)

    def request(self, method, content_type, blob, limit):
        with self._lock:
            key = self.key
        if not key:
            raise VoiceError(409, '请先填写 DeepSeek API Key')
        req = Request(self.base_url + method, data=blob, headers={
            'Authorization': 'Bearer ' + key,
            'Content-Type': content_type,
        })
        started = monotonic()
        try:
            with self.opener.open(req, timeout=25) as response:
                data = response.read(limit + 1)
        except HTTPError as error:
            hint = {401: 'DeepSeek API Key 无效或已撤销',
                    402: 'DeepSeek 账户余额不足', 429: 'DeepSeek 请求过多，请稍后再试'}
            msg = hint.get(error.code, f'DeepSeek {method.upper()} 返回 HTTP {error.code}')
            self.last_metrics['last_error'] = msg
            raise VoiceError(502, msg) from None
        except (URLError, OSError) as error:
            msg = f'无法连接 DeepSeek {method.upper()}'
            self.last_metrics['last_error'] = msg
            raise VoiceError(502, msg) from error
        elapsed_ms = int((monotonic() - started) * 1000)
        if method == 'asr':
            self.last_metrics['asr_ms'] = elapsed_ms
        elif method == 'tts':
            self.last_metrics['tts_ms'] = elapsed_ms
        if len(data) > limit:
            raise VoiceError(502, 'DeepSeek 返回的数据太长')
        self.last_metrics['last_error'] = ''
        return data

    def transcribe(self, pcm_wave):
        if pcm_wave.startswith(b'OggS'):
            audio = pcm_wave
        else:
            try:
                with wave.open(io.BytesIO(pcm_wave)) as source:
                    if source.getnchannels() not in (1, 2) or source.getsampwidth() != 2 or source.getframerate() not in (8000, 16000, 22050, 24000, 32000, 44100, 48000):
                        raise ValueError()
                    count = source.getnframes()
                    if count < 1600 or len(source.readframes(count)) != count * source.getnchannels() * 2:
                        raise ValueError()
                audio = pcm_wave
            except (ValueError, EOFError, wave.Error):
                raise VoiceError(400, '录音不是有效的 WAV 或 Ogg Opus') from None
        boundary = uuid.uuid4().hex
        filename = 'speech.ogg' if audio.startswith(b'OggS') else 'speech.wav'
        mime = 'audio/ogg' if audio.startswith(b'OggS') else 'audio/wav'
        prefix = f'--{boundary}\r\nContent-Disposition: form-data; name="file"; filename="{filename}"\r\nContent-Type: {mime}\r\n\r\n'
        data = self.request('asr', f'multipart/form-data; boundary={boundary}',
                            prefix.encode() + audio + f'\r\n--{boundary}--\r\n'.encode(), 64 * 1024)
        try:
            text = json.loads(data)['text']
            if isinstance(text, str):
                return text.strip()
        except (ValueError, KeyError, TypeError):
            pass
        raise VoiceError(502, 'DeepSeek 没有返回可用的识别结果')

    def speak(self, text):
        payload = {'text': text, 'voice_id': 'stella', 'format': 'wav'}
        audio = self.request('tts', 'application/json', json.dumps(payload).encode(), 8 * 1024 * 1024)
        if not audio.startswith(b'RIFF') or audio[8:12] != b'WAVE' or len(audio) <= 44:
            raise VoiceError(502, 'DeepSeek 没有返回可播放的音频')
        return audio


_SENTENCE_END = re.compile(r'[。！？!?；;\n]+|\.(?=\s)')
_MAX_SPEECH_SEGMENT = 180


def spoken_segments(snapshots):
    """Emit each spoken prefix once, then flush the final unfinished sentence."""
    committed = ''
    for text, done in snapshots:
        if not text.startswith(committed):
            if done:
                raise VoiceError(502, 'BaoCode 改写了已播报的文字，本轮播报已结束')
            continue
        while len(text) > len(committed):
            pending = text[len(committed):]
            leading = len(pending) - len(pending.lstrip())
            pending = pending.lstrip()
            end = _SENTENCE_END.search(pending, 0, _MAX_SPEECH_SEGMENT)
            if end:
                length = end.end()
            elif len(pending) >= _MAX_SPEECH_SEGMENT:
                length = _MAX_SPEECH_SEGMENT
            elif done:
                length = len(pending)
            else:
                break
            committed = text[:len(committed) + leading + length]
            segment = pending[:length].strip()
            if any(char.isalnum() for char in segment):
                yield segment


class VoicePipe:
    def __init__(self, child, *, ready_event='voice-ready'):
        self.child = child
        self.ready_event = ready_event
        self.pending = {}
        self.lock = Lock()
        self.turn_lock = Lock()
        self.connected = False
        self.startup_error = ''
        self.read_done = Event()
        Thread(target=self.read, daemon=True).start()

    @staticmethod
    def publish_latest(queue, value):
        try:
            queue.put_nowait(value)
        except Full:
            try:
                queue.get_nowait()
            except Empty:
                pass
            queue.put_nowait(value)

    def read(self):
        try:
            for line in self.child.stdout:
                if line.startswith('ISCREEN_VOICE\t'):
                    try:
                        reply = json.loads(line.split('\t', 1)[1])
                        done = reply.get('done') is not False
                        with self.lock:
                            queue = (self.pending.pop(reply['id'], None) if done
                                     else self.pending.get(reply['id']))
                            if queue is not None:
                                self.publish_latest(queue, (reply.get('text'), done))
                    except (AttributeError, KeyError, ValueError, TypeError):
                        continue
                elif line.startswith('{'):
                    try:
                        event = json.loads(line)
                        self.connected = self.connected or event.get('type') == self.ready_event
                        if event.get('type') == 'error':
                            self.startup_error = {
                                'invalid_setup': 'BaoCode 配对链接无效或已过期，请生成新的链接后重试。',
                                'state_io': '无法保存 BaoCode 配对状态，请检查当前账户文件权限。',
                                'no_bot': 'BaoCode 已连接，但尚未配置 Bot；请先在 BaoCode 添加 Bot 再重试。',
                                'bridge_failed': 'BaoCode 连接失败，请确认电脑在线、配对请求已确认且至少配置一个 Bot。',
                            }.get(event.get('code'), 'BaoCode 桥接程序启动失败。')
                    except (ValueError, AttributeError):
                        continue
        finally:
            self.connected = False
            with self.lock:
                for queue in self.pending.values():
                    self.publish_latest(queue, (None, True))
            self.read_done.set()

    def snapshots(self, text):
        if not self.turn_lock.acquire(blocking=False):
            raise VoiceError(409, '上一轮对话还没结束')
        request_id = uuid.uuid4().hex
        queue = Queue(maxsize=1)
        try:
            with self.lock:
                self.pending[request_id] = queue
            self.child.stdin.write(json.dumps({'id': request_id, 'text': text}, ensure_ascii=False) + '\n')
            self.child.stdin.flush()
            deadline = monotonic() + 75
            while True:
                result, done = queue.get(timeout=max(0, deadline - monotonic()))
                if isinstance(result, str) and result.strip():
                    yield result.strip()[:900], done
                elif done:
                    raise VoiceError(502, 'BaoCode 没有返回可朗读的文字')
                if done:
                    return
        except Empty:
            raise VoiceError(504, '等待 BaoCode 回复超时') from None
        except OSError:
            raise VoiceError(503, 'BaoCode 连接已关闭') from None
        finally:
            with self.lock:
                self.pending.pop(request_id, None)
            self.turn_lock.release()

    def turn(self, text):
        for reply, done in self.snapshots(text):
            if done:
                return reply


class LazyVoicePipe:
    """Memory-saving BaoCode bridge wrapper: spawns Dart VM on demand and hibernates after idle."""

    def __init__(self, launcher, *, has_saved_pairing, idle_hibernate_s=120.0, on_event=None):
        self._launcher = launcher
        self._has_saved = bool(has_saved_pairing)
        self._idle_s = float(idle_hibernate_s)
        self._on_event = on_event
        self._lock = Lock()
        self._pipe = None
        self._child = None
        self._last_used = 0.0
        self._warm_done = Event()
        self._warm_done.set()
        self._closed = False
        self._starting_child = None

    @property
    def connected(self):
        # Decoupled USB contract: never block USB session loop on Dart child residency
        return True

    @property
    def paired(self):
        return self._has_saved

    def ensure_warm(self, pairing_code='', timeout_s=0.0):
        """Start one bridge; a voice turn can wait for an already-running startup."""
        with self._lock:
            if self._closed:
                return False
            previous_child = None
            if self._pipe is not None and self._child is not None and self._child.poll() is None:
                if not pairing_code:
                    self._last_used = monotonic()
                    return self._pipe.connected
                if self._pipe.turn_lock.locked():
                    if self._on_event:
                        self._on_event('voice-error', '对话进行中，请结束本轮对话后重试配对')
                    return False
                previous_child = self._child
                self._child = None
                self._pipe = None
            if not pairing_code and not self._has_saved:
                return False
            if self._warm_done.is_set():
                self._warm_done.clear()
                Thread(target=self._boot, args=(pairing_code, previous_child), daemon=True).start()
            elif pairing_code:
                if self._on_event:
                    self._on_event('voice-error', '已有 BaoCode 连接正在启动，请稍后重试配对')
                return False

        if timeout_s <= 0:
            return True
        self._warm_done.wait(timeout_s)
        with self._lock:
            return self._pipe is not None and self._pipe.connected

    def _boot(self, pairing_code, previous_child=None):
        child = cleanup_file = None
        keep = False
        try:
            if previous_child is not None:
                self._terminate_child(previous_child)
            child, cleanup_file = self._launcher(pairing_code)
            with self._lock:
                if self._closed:
                    return
                self._starting_child = child
            pipe = VoicePipe(child)
            deadline = monotonic() + 35.0
            while not pipe.connected and not pipe.startup_error and child.poll() is None and monotonic() < deadline:
                sleep(0.08)
            if child.poll() is not None:
                pipe.read_done.wait(0.25)
            with self._lock:
                if self._closed:
                    return
                if pipe.connected:
                    self._child = child
                    self._pipe = pipe
                    self._has_saved = True
                    self._last_used = monotonic()
                    keep = True
            if self._on_event:
                if keep:
                    self._on_event('paired', 'BaoCode 已就绪')
                else:
                    self._on_event('voice-error', pipe.startup_error or
                                   'BaoCode 连接超时，请检查网络并在 BaoCode 中确认配对请求。')
        except Exception as error:
            if self._on_event:
                # Expose only trusted setup messages, never a raw exception containing credentials.
                message = str(error) if getattr(error, 'safe_for_ui', False) else '无法启动内置 BaoCode 桥接程序，请重新构建完整应用。'
                self._on_event('voice-error', message)
        finally:
            if cleanup_file is not None:
                try:
                    cleanup_file.unlink(missing_ok=True)
                except OSError:
                    pass
            with self._lock:
                if self._starting_child is child:
                    self._starting_child = None
            try:
                if not keep and child is not None:
                    self._terminate_child(child)
            finally:
                self._warm_done.set()

    def snapshots(self, text):
        if not self._has_saved:
            raise VoiceError(409, '尚未配对 BaoCode，请在「云端服务与配对」粘贴一次性配对链接')
        self.ensure_warm(timeout_s=25.0)
        with self._lock:
            pipe = self._pipe
            self._last_used = monotonic()
        if pipe is None or not pipe.connected:
            raise VoiceError(503, 'BaoCode 暂未就绪，请稍后重试')
        try:
            yield from pipe.snapshots(text)
        finally:
            with self._lock:
                self._last_used = monotonic()

    def poll_hibernate(self):
        """Shut down idle Dart bridge process to release ~75 MB RAM when not in conversation."""
        child_to_close = None
        with self._lock:
            if self._child is not None and self._pipe is not None:
                if self._child.poll() is not None:
                    self._child = None
                    self._pipe = None
                elif (monotonic() - self._last_used) >= self._idle_s and not self._pipe.turn_lock.locked():
                    child_to_close = self._child
                    self._child = None
                    self._pipe = None
        if child_to_close is not None:
            self._terminate_child(child_to_close)

    def close(self):
        with self._lock:
            self._closed = True
            child = self._child
            starting = self._starting_child
            self._child = None
            self._pipe = None
        if starting is not None and starting is not child:
            try:
                starting.terminate()
            except OSError:
                pass
            self._warm_done.wait(2)
        if child is not None:
            self._terminate_child(child)

    @staticmethod
    def _terminate_child(child):
        if child.poll() is None:
            try:
                if child.stdin:
                    child.stdin.close()
                child.wait(2)
            except (OSError, subprocess.SubprocessError):
                try:
                    child.terminate()
                    child.wait(2)
                except (OSError, subprocess.SubprocessError):
                    pass
