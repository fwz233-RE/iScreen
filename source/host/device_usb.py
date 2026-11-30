"""Receive command audio, negotiate capabilities, and stream dot-morph cards & mic leases over USB UART."""

from collections import deque
from contextlib import closing
from queue import Empty, SimpleQueue
import secrets
import struct
from tempfile import SpooledTemporaryFile
from threading import Event, Lock, Thread
from time import monotonic
import zlib

import serial

from voice_desktop import make_wave, play_reply
from voice_api import VoiceError, spoken_segments

BAUD = 921600
MAGIC = b'IS2\0'
HEADER = struct.Struct('<4sBBHII')
CRC = struct.Struct('<I')
PCM_FORMAT = struct.pack('<IHH', 16000, 16, 1)

AUDIO_START, AUDIO_CHUNK, AUDIO_END, AUDIO_CANCEL = range(1, 5)
HELLO, READY, CAPS_QUERY, CAPS_REPLY = 0x10, 0x11, 0x12, 0x13
THINKING, PLAYING, DONE, NO_SPEECH, ERROR = range(0x20, 0x25)
CARD_PUSH, CARD_CANCEL, CARD_ACK, DISPLAY_MODE = 0x30, 0x31, 0x32, 0x33
CARD_CUSTOM_BEGIN, CARD_CUSTOM_CHUNK, CARD_CUSTOM_COMMIT = 0x34, 0x35, 0x36
MIC_STREAM_CTRL, MIC_STREAM_CHUNK = 0x40, 0x41

CAP_CARDS = 0x01
CAP_PHOTO_DEMO = 0x02
CAP_CUSTOM_ROUTES = 0x04
CAP_SYS_MIC = 0x08

CARD_PAYLOAD = struct.Struct('<BBBBHHHH')
CUSTOM_BEGIN_PAYLOAD = struct.Struct('<HHHHHH')
CUSTOM_COMMIT_PAYLOAD = struct.Struct('<HH')
MIC_CTRL_PAYLOAD = struct.Struct('<I')
CUSTOM_CHUNK_BYTES = 240
MAX_PCM_BYTES = 16 * 1024 * 1024
CARD_TTL_S = 25.0

ACK_NAMES = {
    1: 'accepted',
    2: 'displayed',
    3: 'completed',
    4: 'dismissed',
    5: 'dropped',
}


def encode(kind, sequence, payload=b''):
    header = HEADER.pack(MAGIC, kind, 0, 0, len(payload), sequence)
    return header + payload + CRC.pack(zlib.crc32(header[4:] + payload))


class Frames:
    def __init__(self):
        self.pending = bytearray()

    def feed(self, data):
        self.pending.extend(data)
        while True:
            offset = self.pending.find(MAGIC)
            if offset < 0:
                del self.pending[:-3]
                return
            del self.pending[:offset]
            if len(self.pending) < HEADER.size:
                return
            _, kind, flags, reserved, length, sequence = HEADER.unpack_from(self.pending)
            if flags or reserved or length > 640:
                del self.pending[0]
                continue
            end = HEADER.size + length
            if len(self.pending) < end + CRC.size:
                return
            checksum, = CRC.unpack_from(self.pending, end)
            if checksum != zlib.crc32(self.pending[4:end]):
                del self.pending[0]
                continue
            payload = bytes(self.pending[HEADER.size:end])
            del self.pending[:end + CRC.size]
            yield kind, sequence, payload


class UsbCommandHub:
    """Thread-safe bounded card & mic/wake control queue owned by the single USB session loop."""

    def __init__(self, *, voice_wake=False):
        self._lock = Lock()
        self._voice_wake = bool(voice_wake)
        self._wake_dirty = False
        self._next_card_id = 1
        self._cards = deque(maxlen=8)
        self._delivery_failures = deque(maxlen=64)
        self._custom_fallbacks = {}
        self._cancel_pending = False
        self._mic_ctrl_pending = None
        self._board_caps = 0
        self._board_proto = 1
        self._connected_port = ''
        self._custom_busy_eid = None
        self._custom_busy_until = 0.0

    @property
    def voice_wake(self):
        with self._lock:
            return self._voice_wake

    def set_voice_wake(self, enabled):
        with self._lock:
            b = bool(enabled)
            if b != self._voice_wake:
                self._voice_wake = b
                self._wake_dirty = True

    def consume_wake_dirty(self):
        with self._lock:
            if self._wake_dirty:
                self._wake_dirty = False
                return True
            return False

    def enqueue_card(self, template_id, count=0, accent_rgb565=0, hold_ms=4400,
                     icon_id=0, dedup_key='', custom_morph=None):
        with self._lock:
            now = monotonic()
            if dedup_key:
                for ts, eid, dkey, _, _ in self._cards:
                    if dkey == dedup_key and (now - ts) < CARD_TTL_S:
                        return eid
            eid = self._next_card_id
            self._next_card_id = (eid % 0x7FFFFFFF) + 1
            fallback_payload = CARD_PAYLOAD.pack(
                int(template_id) & 0xFF,
                int(icon_id) & 0xFF,
                min(99, max(0, int(count))),
                0,
                min(15000, max(1200, int(hold_ms))),
                int(accent_rgb565) & 0xFFFF,
                0,
                0,
            )
            if len(self._cards) == self._cards.maxlen:
                self._delivery_failures.append(self._cards[0][1])
            self._cards.append((now, eid, dedup_key or f'card-{eid}', fallback_payload, custom_morph))
            return eid

    def cancel_all_cards(self):
        with self._lock:
            self._cards.clear()
            self._cancel_pending = True
            self._custom_busy_eid = None
            self._custom_busy_until = 0.0

    def notify_card_ack(self, event_id, ack_name):
        with self._lock:
            if ack_name == 'dropped' and event_id in self._custom_fallbacks:
                ts, eid, _, fallback_payload, _ = self._custom_fallbacks.pop(event_id)
                self._cards.append((monotonic(), eid, f'fallback-{eid}', fallback_payload, None))
            elif ack_name in ('completed', 'dismissed', 'dropped'):
                self._custom_fallbacks.pop(event_id, None)
            if self._custom_busy_eid == event_id:
                self._custom_busy_eid = None
                self._custom_busy_until = 0.0

    def send_mic_lease(self, lease_ms):
        with self._lock:
            self._mic_ctrl_pending = max(0, min(15000, int(lease_ms)))

    def on_session_reset(self, port_name=''):
        with self._lock:
            self._connected_port = port_name
            self._board_caps = 0
            self._board_proto = 1
            self._wake_dirty = False
            self._cancel_pending = False
            self._custom_busy_eid = None
            self._custom_busy_until = 0.0
            now = monotonic()
            fresh = [entry for entry in self._cards if (now - entry[0]) < CARD_TTL_S]
            self._cards.clear()
            self._cards.extend(fresh)

    def on_caps_reply(self, proto, caps):
        with self._lock:
            self._board_proto = proto
            self._board_caps = caps

    def board_capabilities(self):
        with self._lock:
            return {'proto': self._board_proto, 'caps': self._board_caps, 'port': self._connected_port}

    def pop_delivery_failures(self):
        with self._lock:
            failures = list(self._delivery_failures)
            self._delivery_failures.clear()
            return failures

    def pop_outgoing_frames(self):
        """Drain control frames to transmit once READY + CAPS have settled."""
        frames = []
        now = monotonic()
        with self._lock:
            if self._mic_ctrl_pending is not None and (self._board_caps & CAP_SYS_MIC):
                frames.append((MIC_STREAM_CTRL, 0, MIC_CTRL_PAYLOAD.pack(self._mic_ctrl_pending)))
                self._mic_ctrl_pending = None
            if self._cancel_pending and (self._board_caps & CAP_CARDS):
                frames.append((CARD_CANCEL, 0, b''))
                self._cancel_pending = False

            if self._custom_busy_eid is not None and now >= self._custom_busy_until:
                self._custom_busy_eid = None
                self._custom_busy_until = 0.0

            while self._cards and now - self._cards[0][0] >= CARD_TTL_S:
                self._delivery_failures.append(self._cards.popleft()[1])
            if self._board_caps & CAP_CARDS:
                while self._cards:
                    ts, eid, dkey, fallback_payload, custom = self._cards[0]
                    if (now - ts) >= CARD_TTL_S:
                        self._cards.popleft()
                        continue

                    if custom is not None and not (self._board_caps & CAP_CUSTOM_ROUTES):
                        fallback_payload = bytearray(fallback_payload)
                        fallback_payload[0] = min(6, int(fallback_payload[0]))
                        self._cards[0] = (ts, eid, dkey, bytes(fallback_payload), None)
                        custom = None
                    if custom is not None and (self._board_caps & CAP_CUSTOM_ROUTES):
                        if self._custom_busy_eid is not None:
                            break
                        self._cards.popleft()
                        self._custom_fallbacks[eid] = (ts, eid, dkey, fallback_payload, None)
                        ink0, ink1, ink2 = custom['inks']
                        hold_ms = int(custom['hold_ms'])
                        src_col = int(custom['source_color']) & 0xFFFF
                        packed = custom['packed_bytes']
                        frames.append((CARD_CUSTOM_BEGIN, 0, CUSTOM_BEGIN_PAYLOAD.pack(
                            int(custom['total_routes']),
                            hold_ms,
                            src_col,
                            int(ink0) & 0xFFFF,
                            int(ink1) & 0xFFFF,
                            int(ink2) & 0xFFFF,
                        )))
                        chunk_seq = 1
                        for off in range(0, len(packed), CUSTOM_CHUNK_BYTES):
                            frames.append((CARD_CUSTOM_CHUNK, chunk_seq, packed[off:off + CUSTOM_CHUNK_BYTES]))
                            chunk_seq += 1
                        frames.append((CARD_CUSTOM_COMMIT, eid, CUSTOM_COMMIT_PAYLOAD.pack(src_col, 0)))
                        self._custom_busy_eid = eid
                        self._custom_busy_until = now + (3.81 + hold_ms / 1000.0 + 0.8)
                        break
                    else:
                        self._cards.popleft()
                        frames.append((CARD_PUSH, eid, fallback_payload))
                        break
        return frames


def process_turn(pcm, voice, pipe, abort, events, playback):
    def report(kind, state, message):
        if not abort.is_set():
            events.put((kind, state, message))

    try:
        report(THINKING, 'recognizing', '正在识别语音')
        text = voice.transcribe(make_wave(pcm))
        if abort.is_set():
            return
        if not text:
            report(NO_SPEECH, 'no-speech', '没有识别到指令')
            return
        if pipe is None:
            report(ERROR, 'voice-error', '尚未配对 BaoCode，语音助手暂不可用')
            return
        report(THINKING, 'thinking', '正在等待 BaoCode 回复')
        played = False
        with closing(pipe.snapshots(text)) as snapshots:
            for segment in spoken_segments(snapshots):
                if abort.is_set():
                    return
                wav = voice.speak(segment)
                if abort.is_set():
                    return
                report(PLAYING, 'playing', '正在通过电脑扬声器播报')
                playback(wav)
                played = True
                report(THINKING, 'thinking', '正在处理回复')
        if played:
            report(DONE, 'reply', '播报完成')
        else:
            report(ERROR, 'voice-error', 'BaoCode 没有返回可播报的内容')
    except VoiceError as error:
        report(ERROR, 'voice-error', str(error))
    except (OSError, RuntimeError, ValueError):
        report(ERROR, 'voice-error', '语音处理失败')


def _pipe_alive(pipe):
    return True if pipe is None else getattr(pipe, 'connected', True)


def serve_usb(ports, voice, pipe, *, stop, on_device_ready, on_voice_status,
              playback=play_reply, voice_wake=False, hub=None,
              on_card_ack=None, on_sys_mic_pcm=None, on_device_lost=None, on_caps_ready=None):
    if hub is None:
        hub = UsbCommandHub(voice_wake=voice_wake)
    job = None
    while not stop.is_set() and _pipe_alive(pipe):
        on_voice_status('waiting', '等待 USB 圆屏，请插入设备')
        for name in ports():
            if stop.is_set() or not _pipe_alive(pipe):
                return
            try:
                with serial.Serial(name, BAUD, timeout=0.04, write_timeout=0.5) as port:
                    job = usb_session(
                        port, name, voice, pipe, stop, on_device_ready,
                        on_voice_status, playback, hub, job,
                        on_card_ack=on_card_ack, on_sys_mic_pcm=on_sys_mic_pcm,
                        on_device_lost=on_device_lost, on_caps_ready=on_caps_ready,
                    )
            except (serial.SerialException, OSError):
                pass
        stop.wait(1)


def usb_session(port, name, voice, pipe, stop, ready, notify, playback, hub, job,
                *, on_card_ack=None, on_sys_mic_pcm=None, on_device_lost=None, on_caps_ready=None):
    frames = Frames()
    session = secrets.randbits(32) or 1
    last_ready = None
    first_ready_emitted = False
    caps_received = False
    caps_query_at = 0.0
    started = monotonic()
    hello_at = started
    turn = expected = None
    audio = None
    abort = None
    events = None
    hub.on_session_reset(name)

    def send(kind, sequence, payload=b''):
        packet = encode(kind, sequence, payload)
        if port.write(packet) != len(packet):
            raise serial.SerialTimeoutException('Incomplete USB write')

    def clear_turn():
        nonlocal audio, abort, events, turn
        if audio is not None:
            audio.close()
            audio = None
        if abort is not None:
            abort.set()
        abort = events = turn = None

    try:
        while not stop.is_set() and _pipe_alive(pipe):
            now = monotonic()
            if now - (last_ready if last_ready is not None else started) >= 4:
                break

            # A power transition is safety-critical: abort an in-flight voice turn so
            # the new HELLO session reaches the board immediately. The firmware only
            # re-arms local wake from its session-change -> show_idle path; waiting for
            # a cloud response here can otherwise leave both input routes disabled.
            if hub.consume_wake_dirty():
                clear_turn()
                new_sess = secrets.randbits(32) or 1
                if new_sess == session:
                    new_sess = (session + 1) & 0xFFFFFFFF or 1
                session = new_sess
                caps_received = False
                caps_query_at = 0.0
                hello_at = now

            wake_flag = hub.voice_wake
            if now >= hello_at:
                send(HELLO, session, bytes([wake_flag]))
                hello_at = now + 1

            for kind, sequence, payload in frames.feed(port.read(port.in_waiting or 1)):
                if kind == READY and sequence == session and not payload:
                    if not first_ready_emitted:
                        first_ready_emitted = True
                        ready(name, wake_flag)
                    last_ready = monotonic()
                    if not caps_received and monotonic() >= caps_query_at:
                        caps_query_at = monotonic() + 1.0
                        send(CAPS_QUERY, session, struct.pack('<I', 0x0F))
                elif last_ready is None:
                    continue
                elif kind == CAPS_REPLY and sequence == session and len(payload) >= 4:
                    caps_received = True
                    proto, caps, _ = struct.unpack_from('<BBH', payload)
                    hub.on_caps_reply(proto, caps)
                    if on_caps_ready:
                        on_caps_ready(proto, caps)
                elif kind == CARD_ACK and len(payload) == 1:
                    ack_name = ACK_NAMES.get(payload[0], 'unknown')
                    hub.notify_card_ack(sequence, ack_name)
                    if on_card_ack:
                        on_card_ack(sequence, ack_name)
                elif kind == MIC_STREAM_CHUNK and payload:
                    if on_sys_mic_pcm:
                        on_sys_mic_pcm(payload)
                elif kind == AUDIO_START and payload == PCM_FORMAT:
                    if job is not None and job.is_alive():
                        send(ERROR, sequence)
                        continue
                    clear_turn()
                    if voice is not None and not voice.has_key():
                        send(ERROR, sequence)
                        notify('voice-error', '语音助手需要 DeepSeek API Key，麦克风直通不受影响')
                        continue
                    if hasattr(pipe, 'ensure_warm'):
                        pipe.ensure_warm()
                    turn, expected = sequence, (sequence + 1) & 0xffffffff
                    audio = SpooledTemporaryFile(max_size=256 * 1024)
                    notify('listening', '正在接收圆屏录音')
                elif turn is not None and kind in (AUDIO_CHUNK, AUDIO_END, AUDIO_CANCEL):
                    if sequence != expected or (kind != AUDIO_CHUNK and payload):
                        send(ERROR, turn)
                        clear_turn()
                        notify('voice-error', 'USB 音频缺帧，本轮已丢弃')
                        continue
                    expected = (expected + 1) & 0xffffffff
                    if kind == AUDIO_CANCEL:
                        clear_turn()
                        notify('cancelled', '本轮录音已取消')
                    elif audio is None:
                        send(ERROR, turn)
                        clear_turn()
                    elif kind == AUDIO_CHUNK:
                        if not payload or len(payload) % 2 or audio.tell() + len(payload) > MAX_PCM_BYTES:
                            send(ERROR, turn)
                            clear_turn()
                            notify('voice-error', 'USB 音频格式错误或超过接收容量')
                        else:
                            audio.write(payload)
                    elif audio.tell() < 3200:
                        send(NO_SPEECH, turn)
                        clear_turn()
                    else:
                        audio.seek(0)
                        pcm = audio.read()
                        audio.close()
                        audio = None
                        abort, events = Event(), SimpleQueue()
                        job = Thread(target=process_turn, args=(pcm, voice, pipe, abort, events, playback), daemon=True)
                        job.start()
            while events is not None:
                try:
                    status, state, message = events.get_nowait()
                except Empty:
                    break
                send(status, turn)
                notify(state, message)
                if status >= DONE:
                    clear_turn()
            if last_ready is not None and turn is None:
                for out_kind, out_seq, out_payload in hub.pop_outgoing_frames():
                    send(out_kind, out_seq, out_payload)
                for event_id in hub.pop_delivery_failures():
                    if on_card_ack:
                        on_card_ack(event_id, 'expired')
    except (serial.SerialException, OSError):
        pass
    finally:
        clear_turn()
        if stop.is_set() and first_ready_emitted and hub.board_capabilities()['caps'] & CAP_SYS_MIC:
            # Best effort on a live link; the board also expires the lease on lost USB.
            try:
                send(MIC_STREAM_CTRL, 0, MIC_CTRL_PAYLOAD.pack(0))
                if not hub.voice_wake:
                    send(HELLO, session, b'\x01')
            except (serial.SerialException, OSError):
                pass
        hub.on_session_reset('')
        if on_device_lost and first_ready_emitted:
            on_device_lost(name)
    return job
