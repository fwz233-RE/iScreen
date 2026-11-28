"""Desktop audio helpers for the USB iScreen voice bridge."""

from array import array
import io
import subprocess
import sys
import tempfile
from pathlib import Path
import wave

from voice_api import VoiceError

RATE = 16000
MAX_REPLY_SECONDS = 32
WAKE_PHRASE = '小智同学'


def make_wave(pcm):
    output = io.BytesIO()
    with wave.open(output, 'wb') as writer:
        writer.setparams((1, 2, RATE, 0, 'NONE', 'not compressed'))
        writer.writeframes(pcm)
    return output.getvalue()


def playback_pcm(audio):
    try:
        with wave.open(io.BytesIO(audio)) as reader:
            if reader.getnchannels() != 1 or reader.getsampwidth() != 2:
                raise ValueError()
            rate = reader.getframerate()
            if not 8000 <= rate <= 48000:
                raise ValueError()
            raw = reader.readframes(rate * MAX_REPLY_SECONDS)
        source = array('h')
        source.frombytes(raw)
        if not source:
            raise ValueError()
    except (ValueError, EOFError, wave.Error):
        raise VoiceError(502, 'DeepSeek 返回的音频无法播放') from None
    if sys.byteorder == 'big':
        source.byteswap()
    if rate != RATE:
        # Average input samples over each output interval when downsampling.
        count = len(source) * RATE // rate
        result = array('h')
        for index in range(count):
            start = index * rate // RATE
            end = (index + 1) * rate // RATE
            result.append(int(sum(source[start:max(start + 1, end)]) / max(1, end - start)))
        source = result
    if sys.byteorder == 'big':
        source.byteswap()
    return source.tobytes()


def play_reply(audio):
    wav = make_wave(playback_pcm(audio))
    try:
        if sys.platform == 'win32':
            import winsound
            winsound.PlaySound(wav, winsound.SND_MEMORY | winsound.SND_NODEFAULT)
        elif sys.platform == 'darwin':
            with tempfile.TemporaryDirectory(prefix='iscreen-playback-') as directory:
                path = Path(directory) / 'reply.wav'
                path.write_bytes(wav)
                subprocess.run(['/usr/bin/afplay', str(path)], check=True,
                               timeout=MAX_REPLY_SECONDS + 8, stdin=subprocess.DEVNULL,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        else:
            raise VoiceError(502, '当前系统不支持 iScreen 语音播放')
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        raise VoiceError(502, '电脑语音播放失败，请检查默认音频输出') from error
