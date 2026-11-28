"""Local-only PCM transport to the bundled, explicitly routed Core Audio helper."""

import os
from pathlib import Path
import select
import subprocess
import time
from threading import RLock

LEASE_MS = 3000
RENEW_SECONDS = 1.0
PCM_RECENT_SECONDS = 1.0
ENDPOINT_NAMES = ('iScreen 麦克风',)
ENDPOINT_BYTES = {name.encode('utf-8'): name for name in ENDPOINT_NAMES}


def _read_ready(pipe, timeout=1.25):
    deadline = time.monotonic() + timeout
    frame = bytearray()
    while len(frame) < 64:
        ready, _, _ = select.select([pipe], [], [], max(0, deadline - time.monotonic()))
        if not ready:
            return ''
        chunk = os.read(pipe.fileno(), 64 - len(frame))
        if not chunk:
            return ''
        frame.extend(chunk)
        if b'\n' in frame:
            if frame.startswith(b'READY ') and frame.endswith(b'\n'):
                return ENDPOINT_BYTES.get(bytes(frame[6:-1]), '')
            return ''
    return ''


class MacLoopbackSink:
    def __init__(self):
        self._process = None
        self._name = ''
        self._retry_at = 0.0
        self._helper = Path(__file__).resolve().parent.parent / 'mic' / 'iscreen-mic-output'

    @property
    def device_name(self):
        return self._name if self._process is not None and self._process.poll() is None else ''

    def discover(self):
        try:
            result = subprocess.run([str(self._helper), '--discover'], stdin=subprocess.DEVNULL,
                                    stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=2, check=True)
        except (OSError, subprocess.SubprocessError):
            return ''
        return ENDPOINT_BYTES.get(result.stdout.strip(), '')

    def open(self):
        if self.device_name:
            return True
        if time.monotonic() < self._retry_at:
            return False
        self.close()
        self._retry_at = time.monotonic() + 5.0
        try:
            self._process = subprocess.Popen([str(self._helper), '--stream'], stdin=subprocess.PIPE,
                                             stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
            child = self._process
            name = _read_ready(child.stdout)
            if name and child.poll() is None:
                os.set_blocking(child.stdin.fileno(), False)
                child.stdout.close()
                self._name = name
                self._retry_at = 0.0
                return True
        except OSError:
            pass
        self.close()
        return False

    def write_pcm16k(self, pcm):
        # IS2 uses at most 640 bytes per chunk, below PIPE_BUF; writes are all-or-none.
        if not self.device_name or not 0 < len(pcm) <= 640 or len(pcm) % 2:
            return False
        try:
            return os.write(self._process.stdin.fileno(), pcm) == len(pcm)
        except OSError:
            return False

    def close(self):
        child, self._process = self._process, None
        self._name = ''
        if child is None:
            return
        try:
            child.terminate()  # Stop immediately, without draining pending PCM from the pipe.
            child.wait(timeout=0.15)
        except subprocess.TimeoutExpired:
            child.kill()
            child.wait()
        finally:
            child.stdin.close()
            child.stdout.close()


class MacMicController:
    """Exclusive worker-side route owner. A ready board, live sink and unlocked session are required."""

    def __init__(self, hub, sink=None):
        self._hub = hub
        self._sink = sink if sink is not None else MacLoopbackSink()
        self._lock = RLock()
        self._closed = False
        self._mode = 'wake_word'
        self._renew_at = 0.0
        self._frames = 0
        self._last_pcm_at = None

    def apply(self, wanted):
        """Caller serializes power, USB and policy changes before setting wanted."""
        with self._lock:
            if self._closed:
                return 'wake_word'
            if self._mode == 'sys_mic' and (not wanted or not self._sink.device_name):
                self._stop_locked()
                return self._mode
            if wanted and self._sink.open():
                self._hub.set_voice_wake(False)
                now = time.monotonic()
                if self._mode != 'sys_mic' or now >= self._renew_at:
                    self._hub.send_mic_lease(LEASE_MS)
                    self._renew_at = now + RENEW_SECONDS
                self._mode = 'sys_mic'
            elif self._mode == 'sys_mic':
                self._stop_locked()
            return self._mode

    def _stop_locked(self):
        self._sink.close()
        self._hub.send_mic_lease(0)
        self._hub.set_voice_wake(True)
        self._mode = 'wake_word'
        self._renew_at = 0.0
        self._frames = 0
        self._last_pcm_at = None

    def feed(self, pcm):
        with self._lock:
            if self._mode == 'sys_mic' and self._sink.write_pcm16k(pcm):
                self._frames += 1
                self._last_pcm_at = time.monotonic()

    def status(self):
        with self._lock:
            endpoint = self._sink.device_name
            receiving = bool(endpoint and self._last_pcm_at is not None and
                             time.monotonic() - self._last_pcm_at < PCM_RECENT_SECONDS)
            return {'endpoint': endpoint, 'driver_ready': bool(endpoint), 'capturing': receiving,
                    'streaming': bool(endpoint), 'enabled': self._mode == 'sys_mic', 'frames': self._frames}

    def close(self):
        with self._lock:
            self._closed = True
            self._stop_locked()
