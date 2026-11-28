"""Bounded-lease system virtual microphone bridge (16 kHz mono PCM -> 48 kHz UAC2 / CoreAudio)."""

from array import array
import ctypes
from ctypes import wintypes
import mmap
import os
import struct
import sys
from threading import Lock
import time

LEASE_DURATION_MS = 5000
LEASE_RENEW_INTERVAL_S = 1.8
MAX_RING_BYTES = 64 * 1024

WIN_SHM_MAGIC = 0x49534D57  # 'ISMW'
WIN_SHM_HEADER_BYTES = 64
WIN_SHM_RING_SAMPLES = 32768
WIN_SHM_TOTAL_BYTES = WIN_SHM_HEADER_BYTES + WIN_SHM_RING_SAMPLES * 2

VIRTUAL_SINK_KEYWORDS = (
    'cable input',
    'vb-audio',
    'virtual audio',
    'virtual mic',
    'voicemeeter',
    'blackhole',
    'soundflower',
)


class _WinUsbMicShmSink:
    """Zero-copy Windows shared-memory bridge feeding the built-in UAC 2.0 iScreen Microphone."""

    FILE_MAP_ALL_ACCESS = 0x000F001F
    FILE_MAP_READ = 0x0004

    class WAVEINCAPSW(ctypes.Structure):
        _fields_ = [
            ('wMid', wintypes.WORD),
            ('wPid', wintypes.WORD),
            ('vDriverVersion', wintypes.UINT),
            ('szPname', wintypes.WCHAR * 32),
            ('dwFormats', wintypes.DWORD),
            ('wChannels', wintypes.WORD),
            ('wReserved1', wintypes.WORD),
        ]

    def __init__(self):
        self._k32 = None
        self._winmm = None
        if sys.platform == 'win32':
            self._k32 = ctypes.WinDLL('kernel32', use_last_error=True)
            self._k32.OpenFileMappingW.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR]
            self._k32.OpenFileMappingW.restype = wintypes.HANDLE
            self._k32.MapViewOfFile.argtypes = [
                wintypes.HANDLE, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, ctypes.c_size_t
            ]
            self._k32.MapViewOfFile.restype = ctypes.c_void_p
            self._k32.UnmapViewOfFile.argtypes = [ctypes.c_void_p]
            self._k32.UnmapViewOfFile.restype = wintypes.BOOL
            self._k32.CloseHandle.argtypes = [wintypes.HANDLE]
            self._k32.CloseHandle.restype = wintypes.BOOL
            self._k32.GetTickCount64.argtypes = []
            self._k32.GetTickCount64.restype = ctypes.c_uint64
            self._winmm = ctypes.WinDLL('winmm')

        self._handle = None
        self._view = None
        self._buf = None
        self._last_open_try = 0.0
        self._fallback = _WinWaveOutSink() if sys.platform == 'win32' else None

    @classmethod
    def discover_wavein_name(cls):
        if sys.platform != 'win32':
            return ''
        try:
            winmm = ctypes.WinDLL('winmm')
            count = winmm.waveInGetNumDevs()
            caps = cls.WAVEINCAPSW()
            for dev_id in range(count):
                if winmm.waveInGetDevCapsW(dev_id, ctypes.byref(caps), ctypes.sizeof(caps)) == 0:
                    name = caps.szPname.strip()
                    if 'iscreen' in name.lower():
                        return name
        except OSError:
            pass
        return ''

    def _map_shm(self):
        if not self._k32:
            return False
        if self._view:
            return True
        now = time.monotonic()
        if now - self._last_open_try < 0.8:
            return False
        self._last_open_try = now

        for name in ('Global\\IScreenVirtualMicV1', 'Local\\IScreenVirtualMicV1'):
            h = self._k32.OpenFileMappingW(self.FILE_MAP_ALL_ACCESS, False, name)
            if not h:
                continue
            view = self._k32.MapViewOfFile(h, self.FILE_MAP_ALL_ACCESS, 0, 0, WIN_SHM_TOTAL_BYTES)
            if not view:
                self._k32.CloseHandle(h)
                continue
            buf = (ctypes.c_char * WIN_SHM_TOTAL_BYTES).from_address(view)
            magic, _ = struct.unpack_from('<II', buf, 0)
            if magic != WIN_SHM_MAGIC:
                self._k32.UnmapViewOfFile(view)
                self._k32.CloseHandle(h)
                continue
            self._handle = h
            self._view = view
            self._buf = buf
            return True
        return False

    def open(self):
        if self._map_shm():
            struct.pack_into('<i', self._buf, 20, 1)
            struct.pack_into('<Q', self._buf, 32, self._k32.GetTickCount64())
            return True
        if self._fallback and self._fallback.open():
            return True
        return False

    @property
    def device_name(self):
        if self._map_shm():
            attached = struct.unpack_from('<i', self._buf, 12)[0]
            if attached:
                return self.discover_wavein_name() or 'iScreen Microphone'
        win_in = self.discover_wavein_name()
        if win_in:
            return win_in
        if self._fallback and self._fallback.device_name:
            return self._fallback.device_name
        return ''

    @property
    def host_capturing(self):
        if self._buf is not None:
            return struct.unpack_from('<i', self._buf, 16)[0] != 0
        return False

    def write_pcm16k(self, pcm16_bytes):
        if not self._view and not self._map_shm():
            if self._fallback:
                self._fallback.write_pcm16k(pcm16_bytes)
            return

        pcm48_bytes = upsample_16k_to_48k(pcm16_bytes)
        n_samples = len(pcm48_bytes) // 2
        if n_samples <= 0:
            return

        wpos = struct.unpack_from('<Q', self._buf, 24)[0]
        slot = int(wpos & (WIN_SHM_RING_SAMPLES - 1))
        first = min(n_samples, WIN_SHM_RING_SAMPLES - slot)
        ring_addr = self._view + WIN_SHM_HEADER_BYTES
        ctypes.memmove(ring_addr + slot * 2, pcm48_bytes, first * 2)
        rem = n_samples - first
        if rem > 0:
            tail = memoryview(pcm48_bytes)[first * 2:(first + rem) * 2].tobytes()
            ctypes.memmove(ring_addr, tail, rem * 2)

        struct.pack_into('<Q', self._buf, 24, wpos + n_samples)
        struct.pack_into('<Q', self._buf, 32, self._k32.GetTickCount64())
        struct.pack_into('<i', self._buf, 20, 1)

    def close(self):
        if self._buf is not None:
            try:
                struct.pack_into('<i', self._buf, 20, 0)
            except Exception:
                pass
        self._buf = None
        if self._view and self._k32:
            self._k32.UnmapViewOfFile(self._view)
            self._view = None
        if self._handle and self._k32:
            self._k32.CloseHandle(self._handle)
            self._handle = None
        if self._fallback:
            self._fallback.close()


class _WinWaveOutSink:
    """Secondary fallback waveOut bridge if an external virtual cable endpoint is present."""

    WAVE_FORMAT_PCM = 1
    CALLBACK_NULL = 0

    class WAVEOUTCAPSW(ctypes.Structure):
        _fields_ = [
            ('wMid', wintypes.WORD),
            ('wPid', wintypes.WORD),
            ('vDriverVersion', wintypes.UINT),
            ('szPname', wintypes.WCHAR * 32),
            ('dwFormats', wintypes.DWORD),
            ('wChannels', wintypes.WORD),
            ('wReserved1', wintypes.WORD),
            ('dwSupport', wintypes.DWORD),
        ]

    class WAVEFORMATEX(ctypes.Structure):
        _fields_ = [
            ('wFormatTag', wintypes.WORD),
            ('nChannels', wintypes.WORD),
            ('nSamplesPerSec', wintypes.DWORD),
            ('nAvgBytesPerSec', wintypes.DWORD),
            ('nBlockAlign', wintypes.WORD),
            ('wBitsPerSample', wintypes.WORD),
            ('cbSize', wintypes.WORD),
        ]

    class WAVEHDR(ctypes.Structure):
        _fields_ = [
            ('lpData', ctypes.c_char_p),
            ('dwBufferLength', wintypes.DWORD),
            ('dwBytesRecorded', wintypes.DWORD),
            ('dwUser', ctypes.c_size_t),
            ('dwFlags', wintypes.DWORD),
            ('dwLoops', wintypes.DWORD),
            ('lpNext', ctypes.c_void_p),
            ('reserved', ctypes.c_size_t),
        ]

    WHDR_DONE = 0x00000001
    WHDR_PREPARED = 0x00000002

    def __init__(self):
        self._winmm = ctypes.WinDLL('winmm') if sys.platform == 'win32' else None
        self._handle = ctypes.c_void_p()
        self._device_name = ''
        self._slots = []

    @classmethod
    def discover_virtual_endpoint(cls):
        if sys.platform != 'win32':
            return None, ''
        winmm = ctypes.WinDLL('winmm')
        count = winmm.waveOutGetNumDevs()
        caps = cls.WAVEOUTCAPSW()
        for dev_id in range(count):
            if winmm.waveOutGetDevCapsW(dev_id, ctypes.byref(caps), ctypes.sizeof(caps)) == 0:
                name = caps.szPname.strip()
                low = name.lower()
                if any(k in low for k in VIRTUAL_SINK_KEYWORDS):
                    return dev_id, name
        return None, ''

    def open(self):
        if not self._winmm:
            return False
        if self._handle.value:
            return True
        dev_id, name = self.discover_virtual_endpoint()
        if dev_id is None:
            self._device_name = ''
            return False
        wfx = self.WAVEFORMATEX(
            wFormatTag=self.WAVE_FORMAT_PCM,
            nChannels=1,
            nSamplesPerSec=48000,
            nAvgBytesPerSec=48000 * 2,
            nBlockAlign=2,
            wBitsPerSample=16,
            cbSize=0,
        )
        res = self._winmm.waveOutOpen(
            ctypes.byref(self._handle), dev_id, ctypes.byref(wfx),
            0, 0, self.CALLBACK_NULL
        )
        if res != 0:
            self._handle = ctypes.c_void_p()
            self._device_name = ''
            return False
        self._device_name = name
        return True

    @property
    def device_name(self):
        return self._device_name

    def write_pcm16k(self, pcm16_bytes):
        if not self._handle.value:
            if not self.open():
                return
        pcm48_bytes = upsample_16k_to_48k(pcm16_bytes)
        if not pcm48_bytes:
            return
        still_active = []
        for hdr, buf in self._slots:
            if hdr.dwFlags & self.WHDR_DONE:
                self._winmm.waveOutUnprepareHeader(self._handle, ctypes.byref(hdr), ctypes.sizeof(hdr))
            else:
                still_active.append((hdr, buf))
        if len(still_active) >= 12:
            self._slots = still_active
            return
        buf = ctypes.create_string_buffer(pcm48_bytes, len(pcm48_bytes))
        hdr = self.WAVEHDR()
        hdr.lpData = ctypes.cast(buf, ctypes.c_char_p)
        hdr.dwBufferLength = len(pcm48_bytes)
        if self._winmm.waveOutPrepareHeader(self._handle, ctypes.byref(hdr), ctypes.sizeof(hdr)) == 0:
            if self._winmm.waveOutWrite(self._handle, ctypes.byref(hdr), ctypes.sizeof(hdr)) == 0:
                still_active.append((hdr, buf))
            else:
                self._winmm.waveOutUnprepareHeader(self._handle, ctypes.byref(hdr), ctypes.sizeof(hdr))
        self._slots = still_active

    def close(self):
        if self._winmm and self._handle.value:
            self._winmm.waveOutReset(self._handle)
            for hdr, _ in self._slots:
                if hdr.dwFlags & self.WHDR_PREPARED:
                    self._winmm.waveOutUnprepareHeader(self._handle, ctypes.byref(hdr), ctypes.sizeof(hdr))
            self._winmm.waveOutClose(self._handle)
            self._handle = ctypes.c_void_p()
        self._slots.clear()
        self._device_name = ''


class _MacShmSink:
    """macOS POSIX shared-memory ring sink feeding IScreenAudioPlugIn.driver (/iscreen_vmic_16k)."""

    RING_SAMPLES = 32768
    HEADER_BYTES = 16
    TOTAL_BYTES = HEADER_BYTES + RING_SAMPLES * 2

    def __init__(self):
        self._mm = None
        self._device_name = ''

    @property
    def device_name(self):
        return self._device_name

    def open(self):
        if sys.platform != 'darwin':
            return False
        if self._mm is not None:
            return True
        try:
            libc = ctypes.CDLL('/usr/lib/libSystem.B.dylib')
            libc.shm_open.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_uint]
            libc.shm_open.restype = ctypes.c_int
            fd = libc.shm_open(b'/iscreen_vmic_16k', os.O_CREAT | os.O_RDWR, 0o600)
            if fd < 0:
                return False
            try:
                os.ftruncate(fd, self.TOTAL_BYTES)
                self._mm = mmap.mmap(fd, self.TOTAL_BYTES, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE)
                struct.pack_into('<I', self._mm, 0, 0x49534D43)
                self._device_name = 'iScreen Virtual Microphone (CoreAudio)'
                return True
            finally:
                os.close(fd)
        except OSError:
            self._mm = None
            self._device_name = ''
            return False

    def write_pcm16k(self, pcm16_bytes):
        if self._mm is None and not self.open():
            return
        n_samples = len(pcm16_bytes) // 2
        if n_samples <= 0:
            return
        wpos = struct.unpack_from('<I', self._mm, 8)[0] % self.RING_SAMPLES
        first = min(n_samples, self.RING_SAMPLES - wpos)
        self._mm[self.HEADER_BYTES + wpos * 2:self.HEADER_BYTES + (wpos + first) * 2] = pcm16_bytes[:first * 2]
        rem = n_samples - first
        if rem > 0:
            self._mm[self.HEADER_BYTES:self.HEADER_BYTES + rem * 2] = pcm16_bytes[first * 2:(first + rem) * 2]
        struct.pack_into('<I', self._mm, 8, (wpos + n_samples) % self.RING_SAMPLES)

    def close(self):
        if self._mm is not None:
            try:
                self._mm.close()
            except OSError:
                pass
            self._mm = None
        self._device_name = ''


def upsample_16k_to_48k(pcm16_bytes):
    if not pcm16_bytes or len(pcm16_bytes) < 2:
        return b''
    src = array('h')
    src.frombytes(pcm16_bytes[:len(pcm16_bytes) & ~1])
    if sys.byteorder == 'big':
        src.byteswap()
    n = len(src)
    dst = array('h', [0] * (n * 3))
    for i in range(n):
        cur = src[i]
        nxt = src[i + 1] if i + 1 < n else cur
        base = i * 3
        dst[base] = cur
        dst[base + 1] = (cur * 2 + nxt) // 3
        dst[base + 2] = (cur + nxt * 2) // 3
    if sys.byteorder == 'big':
        dst.byteswap()
    return dst.tobytes()


class VirtualMicrophoneBridge:
    """Manage bounded 16 kHz USB mic leasing and OS virtual microphone endpoint routing."""

    def __init__(self, on_state_change=None):
        self._lock = Lock()
        self._enabled = False
        self._usb_connected = False
        self._ring = bytearray()
        self._last_lease_sent = 0.0
        self._frames_received = 0
        self._rms_level = 0
        self._sink = (
            _WinUsbMicShmSink() if sys.platform == 'win32'
            else (_MacShmSink() if sys.platform == 'darwin' else None)
        )
        self._on_state_change = on_state_change
        self._active_capturing = False
        self._last_reported_host_cap = False

    def set_enabled(self, enabled):
        changed_ctrl = None
        with self._lock:
            enabled = bool(enabled)
            if enabled == self._enabled:
                if enabled and self._usb_connected:
                    if self._sink and not self._sink.device_name:
                        self._sink.open()
                return None
            self._enabled = enabled
            if not enabled:
                self._stop_locked()
                changed_ctrl = 0
            elif self._usb_connected:
                if self._sink:
                    self._sink.open()
                self._active_capturing = True
                self._last_lease_sent = time.monotonic()
                changed_ctrl = LEASE_DURATION_MS
        self._notify()
        return changed_ctrl

    def rearm_lease_if_enabled(self):
        with self._lock:
            if self._enabled and self._usb_connected:
                if self._sink:
                    self._sink.open()
                self._active_capturing = True
                self._last_lease_sent = time.monotonic()
                ctrl = LEASE_DURATION_MS
            else:
                ctrl = None
        if ctrl is not None:
            self._notify()
        return ctrl

    def set_usb_connected(self, connected):
        with self._lock:
            self._usb_connected = bool(connected)
            if not connected:
                self._stop_locked()
            elif self._enabled:
                if self._sink:
                    self._sink.open()
                self._active_capturing = True
                self._last_lease_sent = 0.0
        self._notify()

    def poll_lease_ms(self, now=None):
        mono = time.monotonic() if now is None else float(now)
        notify_needed = False
        ctrl = None
        with self._lock:
            if not (self._enabled and self._usb_connected):
                return None
            if isinstance(self._sink, _WinUsbMicShmSink):
                hcap = self._sink.host_capturing
                if hcap != self._last_reported_host_cap:
                    self._last_reported_host_cap = hcap
                    notify_needed = True
            if mono - self._last_lease_sent >= LEASE_RENEW_INTERVAL_S:
                if self._sink and not self._sink.device_name:
                    self._sink.open()
                self._last_lease_sent = mono
                self._active_capturing = True
                ctrl = LEASE_DURATION_MS
        if notify_needed:
            self._notify()
        return ctrl

    def feed_pcm_16k(self, pcm_bytes):
        if not pcm_bytes:
            return
        with self._lock:
            if not (self._enabled and self._usb_connected):
                return
            self._frames_received += 1
            if len(self._ring) + len(pcm_bytes) > MAX_RING_BYTES:
                overflow = len(self._ring) + len(pcm_bytes) - MAX_RING_BYTES
                del self._ring[:overflow]
            self._ring.extend(pcm_bytes)
            samples = array('h')
            samples.frombytes(pcm_bytes[:len(pcm_bytes) & ~1])
            if samples:
                if sys.byteorder == 'big':
                    samples.byteswap()
                self._rms_level = sum(abs(s) for s in samples) // len(samples)
            sink = self._sink
        if sink:
            sink.write_pcm16k(pcm_bytes)

    def _stop_locked(self):
        self._active_capturing = False
        self._last_reported_host_cap = False
        self._ring.clear()
        self._rms_level = 0
        self._last_lease_sent = 0.0
        if self._sink:
            self._sink.close()

    def status(self):
        with self._lock:
            sink_name = self._sink.device_name if self._sink else ''
            if not sink_name and sys.platform == 'win32':
                sink_name = _WinUsbMicShmSink.discover_wavein_name()
                if not sink_name:
                    _, sink_name = _WinWaveOutSink.discover_virtual_endpoint()
            if isinstance(self._sink, _WinUsbMicShmSink):
                cap = self._active_capturing and self._sink.host_capturing
            else:
                cap = self._active_capturing
            return {
                'enabled': self._enabled,
                'capturing': cap,
                'streaming': self._active_capturing,
                'endpoint': sink_name,
                'driver_ready': bool(sink_name),
                'frames': self._frames_received,
                'level': self._rms_level,
            }

    def close(self):
        with self._lock:
            self._enabled = False
            self._stop_locked()

    def _notify(self):
        if self._on_state_change:
            self._on_state_change(self.status())
