"""Synthesize, train and evaluate the iScreen Mandarin wake-word candidate in WSL."""

import argparse
from array import array
from concurrent.futures import ThreadPoolExecutor
import csv
import json
import math
from pathlib import Path
import random
import sys
import threading
import wave

PHRASE = "客服小祥"
TRAIN_NEGATIVES = (
    "客服小强", "客服小张", "客服小杨", "客服小象", "客服小唐", "克服想象",
    "客服电话", "客服小王", "小祥你好", "联系客服", "小智同学", "客服",
    "小祥", "请问这个订单怎么取消", "今天的天气怎么样", "把亮度再调高一点",
    "客服小向", "科普小祥", "呼叫客服小熊", "请打开电脑上的音乐",
)
TEST_NEGATIVES = (
    "客服小赵", "客服小军", "客户小祥", "客服小想", "客服小巷", "客服小响",
    "客服小梁", "客服小常", "小祥客服", "商场客服台", "告诉我今天的新闻",
    "电脑正在播放语音", "请问遇到这种情况怎么办", "小智同学",
)
EXTRA_TRAIN_NEGATIVES = (
    "客服小江", "客服小爽", "客服小香", "客服小钱", "客服小项", "客服小先",
    "课服小象", "克服小伤", "客户想象", "小祥客服在吗", "小祥你好呀",
    "客服来帮忙", "电脑播报结束", "找一下人工客服", "客服经理在吗", "你能听到我吗",
)
FRESH_TEST_NEGATIVES = (
    "客服小蒋", "客服小夏", "客服小商", "客服小向前", "客服小孙", "克服想法",
    "客户小强", "客服小唐的同事", "小祥已经下班了", "客服人员正在处理",
    "附近有一家商店", "请你先等一下", "先把这段语音播完", "打开新的应用程序",
)
RATE = 16000
SAMPLES = 25600
FFT = 512
HOP = 256
BANDS = 32
_tts = threading.local()


def synthesize(args):
    sys.path.append(str(args.tts_env.resolve()))
    import sherpa_onnx

    directory = args.output / ("expanded-clips" if args.expand else "clips")
    directory.mkdir(exist_ok=True)
    rng = random.Random(3711)
    voices = rng.sample(range(187), 42)
    if args.expand:
        unused = sorted(set(range(187)) - set(voices))
        training = [("train", speaker, EXTRA_TRAIN_NEGATIVES)
                    for speaker in rng.sample(unused, 46)]
        held_out = sorted(set(unused) - {speaker for _, speaker, _ in training})
        jobs = training + [("fresh", speaker, FRESH_TEST_NEGATIVES)
                           for speaker in rng.sample(held_out, 10)]
    else:
        jobs = [("train", speaker, TRAIN_NEGATIVES) if index < 30 else
                ("cal" if index < 36 else "test", speaker, TEST_NEGATIVES)
                for index, speaker in enumerate(voices)]

    def synthesize_speaker(item):
        split, speaker, negatives = item
        if not hasattr(_tts, "engine"):
            vits = sherpa_onnx.OfflineTtsVitsModelConfig(
                model=str(args.tts_model / "vits-zh-hf-fanchen-C.onnx"),
                lexicon=str(args.tts_model / "lexicon.txt"), tokens=str(args.tts_model / "tokens.txt"),
            )
            config = sherpa_onnx.OfflineTtsConfig(
                model=sherpa_onnx.OfflineTtsModelConfig(vits=vits, num_threads=1))
            _tts.engine = sherpa_onnx.OfflineTts(config)
            if _tts.engine.sample_rate != RATE or _tts.engine.num_speakers != 187:
                raise ValueError("Unexpected Fanchen-C model")
        engine = _tts.engine
        speaker_rng = random.Random(speaker)
        phrases = [(PHRASE, speed, "wake") for speed in (84, 94, 104, 116, 128)]
        phrases.extend((text, speaker_rng.choice((89, 100, 113)), f"negative{n:02d}")
                       for n, text in enumerate(negatives))
        for text, speed, label in phrases:
            path = directory / f"{split}-{speaker:03d}-{label}-{speed}.wav"
            if path.exists():
                continue
            result = engine.generate(text, sid=speaker, speed=speed / 100)
            samples = array("h", (max(-32768, min(32767, round(x * 32767))) for x in result.samples))
            if not samples:
                raise RuntimeError(f"Empty synthesis for speaker {speaker}, phrase {text!r}")
            temp = path.with_suffix(".tmp")
            with wave.open(str(temp), "wb") as wav:
                wav.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
                wav.writeframes(samples.tobytes())
            temp.replace(path)
        return speaker

    with ThreadPoolExecutor(max_workers=4) as workers:
        for index, _ in enumerate(workers.map(synthesize_speaker, jobs), 1):
            if index % 6 == 0 or index == len(jobs):
                print(f"Generated {index}/{len(jobs)} voices", flush=True)


def pitch_features(pcm, np):
    """Return relative log pitch and voicing from normalized autocorrelation."""
    frames = np.lib.stride_tricks.sliding_window_view(pcm, FFT, axis=-1)[..., ::HOP, :]
    frames = frames - frames.mean(axis=-1, keepdims=True)
    min_lag, max_lag = RATE // 420, RATE // 65
    autocorr = np.fft.irfft(np.abs(np.fft.rfft(frames, n=2 * FFT, axis=-1)) ** 2, axis=-1)
    energy = np.pad(np.cumsum(frames ** 2, axis=-1), [(0, 0)] * (frames.ndim - 1) + [(1, 0)])
    lags = np.arange(min_lag - 1, max_lag + 2)
    normalizer = np.sqrt(np.maximum(energy[..., FFT - lags] * (energy[..., -1:] - energy[..., lags]), 1e-10))
    correlation = autocorr[..., lags] / normalizer
    peaks = ((correlation[..., 1:-1] > correlation[..., :-2]) &
             (correlation[..., 1:-1] >= correlation[..., 2:]))
    strength = np.where(peaks, correlation[..., 1:-1], 0.)
    # Prefer the shortest lag close to the strongest peak to avoid octave errors.
    strong = (strength >= 0.9 * strength.max(axis=-1, keepdims=True)) & (strength >= 0.53)
    index = strong.argmax(axis=-1)
    voiced = strong.any(axis=-1) & (energy[..., -1] >= FFT * 0.0025 ** 2)
    frequency = np.log2(RATE / (min_lag + index))
    # A clipped mean of voiced frames gives a reference even for very short clips.
    center = (frequency * voiced).sum(axis=-1, keepdims=True) / np.maximum(voiced.sum(axis=-1, keepdims=True), 1)
    pitch = np.where(voiced, (frequency - center).clip(-1, 1), 0.)
    return np.stack((pitch, voiced.astype(np.float32)), axis=-1).astype(np.float32)


def feature_extractor(tf, np, *, pitch=False):
    mel = tf.signal.linear_to_mel_weight_matrix(BANDS, FFT // 2 + 1, RATE, 60.0, 7600.0)

    def features(pcm, align=False):
        spectrum = tf.abs(tf.signal.stft(pcm, FFT, HOP, FFT)) ** 2
        energy = tf.matmul(spectrum, mel)
        # Normalize to the peak of the window and floor the dynamic range at 50 dB.
        peak = tf.maximum(tf.reduce_max(energy, axis=(-2, -1), keepdims=True), 1e-4)
        relative = tf.maximum(energy / peak, 1e-5)
        logmel = (tf.math.log(relative) / 5 + 1)[..., None]
        if pitch:
            # Give the convolution a few neighboring bins for each pitch channel.
            tone = np.repeat(pitch_features(pcm, np), 4, axis=-1)[..., None]
            logmel = tf.concat((logmel, tone), axis=-2)
        if align:
            # Resize time after feature extraction to preserve pitch and formants.
            frames = (SAMPLES - FFT) // HOP + 1
            logmel = tf.image.resize(logmel, (frames, BANDS + (8 if pitch else 0)))
        return logmel.numpy()

    return features


def read_pcm(path, np):
    with wave.open(str(path), "rb") as wav:
        if (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) != (RATE, 1, 2):
            raise ValueError(f"Expected 16 kHz mono PCM16 WAV: {path}")
        if not wav.getnframes():
            raise ValueError(f"Empty WAV: {path}")
        return np.frombuffer(wav.readframes(wav.getnframes()), dtype="<i2").astype(np.float32) / 32768


WINDOW_STRIDE = 1024
VAD_HOP = 320
VAD_END = 9
VAD_LIMIT = 90


def utterance_windows(pcm, np):
    """End-of-speech detector using the same 20 ms block size as the device."""
    # A silent prefix models the initialized idle state. The suffix flushes the last phrase.
    pcm = np.pad(pcm, (VAD_HOP * 2, VAD_HOP * (VAD_END + 2)))
    usable = len(pcm) - len(pcm) % VAD_HOP
    blocks = pcm[:usable].reshape(-1, VAD_HOP)
    levels = np.sqrt(np.mean(blocks * blocks, axis=1))
    noise = 0.001
    start = None
    quiet = 0
    for index, level in enumerate(levels):
        loud = level > max(0.0035, noise * 2.8)
        if start is None:
            if loud:
                start = index
                quiet = 0
            else:
                noise = (0.93 * noise + 0.07 * level)
            continue
        quiet = 0 if loud else quiet + 1
        if quiet < VAD_END and index - start < VAD_LIMIT:
            continue
        last = index - quiet + 1
        if last - start >= 8:
            yield pcm[max(0, start - 2) * VAD_HOP:min(index + 1, last + 3) * VAD_HOP]
        start = None


def sliding_windows(pcm, np):
    return np.lib.stride_tricks.sliding_window_view(pcm, SAMPLES)[::WINDOW_STRIDE]


def make_scorer(tf, np, binary):
    engine = tf.lite.Interpreter(model_content=binary, num_threads=1)
    engine.allocate_tensors()
    input_info, output_info = engine.get_input_details()[0], engine.get_output_details()[0]
    frames = (SAMPLES - FFT) // HOP + 1
    shape = tuple(input_info["shape"])
    if (shape not in ((1, frames, BANDS, 1), (1, frames, BANDS + 8, 1)) or
            tuple(output_info["shape"]) != (1, 2) or
            input_info["dtype"] != np.int8 or output_info["dtype"] != np.int8):
        raise ValueError("Expected an iScreen INT8 wake model")
    input_scale, input_bias = input_info["quantization"]
    output_scale, output_bias = output_info["quantization"]
    if input_scale <= 0 or output_scale <= 0:
        raise ValueError("Expected per-tensor input and output quantization")

    def score(windows):
        quantized = np.rint(np.asarray(windows) / input_scale + input_bias).clip(-128, 127).astype(np.int8)
        for window in quantized:
            engine.set_tensor(input_info["index"], window[None, ...])
            engine.invoke()
            yield int(engine.get_tensor(output_info["index"])[0, 1])

    return score, output_scale, output_bias, shape[2] == BANDS + 8


def consecutive_score(scores):
    previous = next(scores)
    best = -128
    for score in scores:
        best = max(best, min(previous, score))
        previous = score
    return best


def evaluate(args):
    sys.path.insert(0, str(args.tf_env.resolve()))
    import numpy as np
    import tensorflow as tf

    score_windows, scale, bias, pitch = make_scorer(tf, np, args.model.read_bytes())
    features = feature_extractor(tf, np, pitch=pitch)
    for path in args.wav:
        pcm = read_pcm(path, np)
        if args.sliding:
            windows = sliding_windows(np.pad(pcm, (SAMPLES, RATE // 3)), np)
            scores = (score for i in range(0, len(windows), 64)
                      for score in score_windows(features(windows[i:i + 64])))
            probability = (consecutive_score(scores) - bias) * scale
        else:
            probability = max(((score - bias) * scale for phrase in utterance_windows(pcm, np)
                               for score in score_windows(features(phrase[None, ...], align=True))), default=0.)
        print(f"{path.name}\t{probability:.4f}\t{'wake' if probability >= args.threshold else 'no wake'}")


def human_recordings(manifest):
    """Read labeled WAVs and prevent a speaker from crossing dataset splits."""
    seen_paths = set()
    speaker_splits = {}
    with manifest.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream)
        if not reader.fieldnames or set(reader.fieldnames) != {"path", "speaker", "split", "label"}:
            raise ValueError("Recording manifest requires path,speaker,split,label columns")
        recordings = []
        for row in reader:
            path, speaker, split, label = (row.get(key) for key in ("path", "speaker", "split", "label"))
            if (None in row or not path or not speaker or split not in ("train", "cal", "test")
                    or label not in ("wake", "negative")):
                raise ValueError(f"Invalid recording manifest row {reader.line_num}")
            clip = (manifest.parent / path).resolve()
            if clip in seen_paths or speaker_splits.setdefault(speaker, split) != split:
                raise ValueError(f"Repeated clip or speaker split overlap at row {reader.line_num}")
            seen_paths.add(clip)
            recordings.append((clip, split, label == "wake"))
    if not recordings:
        raise ValueError("Recording manifest is empty")
    return recordings


def train(args):
    sys.path.insert(0, str(args.tf_env.resolve()))
    import numpy as np
    from scipy import signal
    import tensorflow as tf

    tf.keras.utils.set_random_seed(2907)
    tf.config.threading.set_intra_op_parallelism_threads(3)
    tf.config.threading.set_inter_op_parallelism_threads(1)
    rng = np.random.default_rng(3711)
    features = feature_extractor(tf, np, pitch=args.pitch)

    def augment(pcm):
        length = int(len(pcm) * rng.uniform(0.83, 1.17))
        pcm = np.interp(np.arange(length) * len(pcm) / length, np.arange(len(pcm)), pcm).astype(np.float32)
        for delay in rng.integers(200, 2000, size=2):
            if delay < len(pcm):
                pcm[delay:] += pcm[:-delay].copy() * rng.uniform(-0.2, 0.28)
        lo, hi = rng.uniform(55, 500), rng.uniform(3000, 7900)
        sos = signal.butter(2, [lo, hi], btype="bandpass", fs=RATE, output="sos")
        pcm = signal.sosfilt(sos, pcm).astype(np.float32)
        return pcm * rng.uniform(0.3, 1.05)

    recordings = []
    directories = [args.output / "clips"]
    if args.expand:
        directories.append(args.output / "expanded-clips")
    speaker_splits = {}
    counts = {}
    for directory in directories:
        for path in sorted(directory.glob("*.wav")):
            split, speaker, label, _ = path.stem.split("-")
            if speaker_splits.setdefault(speaker, split) != split:
                raise ValueError(f"Synthetic voice {speaker} occurs in multiple splits")
            counts[(directory.name, split)] = counts.get((directory.name, split), 0) + 1
            recordings.append((path, split, label == "wake", "synthetic"))
    if args.expand and (counts.get(("expanded-clips", "train")) != 46 * (5 + len(EXTRA_TRAIN_NEGATIVES))
                        or counts.get(("expanded-clips", "fresh")) != 10 * (5 + len(FRESH_TEST_NEGATIVES))):
        raise ValueError("Expanded corpus is incomplete. Finish synthesize --expand first.")
    if args.recordings:
        recordings.extend((*row, "human") for row in human_recordings(args.recordings))
    if len({path.resolve() for path, *_ in recordings}) != len(recordings):
        raise ValueError("A WAV occurs in both the generated corpus and recording manifest")

    train_rows, labels = [], []
    evaluations = {"cal": [], "test": []}
    if args.expand:
        evaluations["fresh"] = []
    for path, split, wake, source in recordings:
        pcm = read_pcm(path, np)
        variants = (10 if wake else 4) if split == "train" else 2
        for variant in range(variants):
            audio = augment(pcm) if variant else pcm
            if variant:
                audio = audio + rng.normal(0, 0.003, len(audio)).astype(np.float32)
            segments = list(utterance_windows(audio, np))
            rows = [features(segment[None, ...], align=True)[0] for segment in segments]
            if split != "train":
                evaluations[split].append((path.stem, variant, wake, source, rows))
                continue
            if wake and len(rows) != 1:
                continue  # A split target does not contain the whole wake phrase.
            train_rows.extend(rows)
            labels.extend([int(wake)] * len(rows))
            if wake and variant % 3 == 0:
                segment = segments[0]
                stop = int(len(segment) * rng.uniform(0.42, 0.68))
                train_rows.append(features(segment[None, :stop], align=True)[0])
                labels.append(0)
    if set(labels) != {0, 1} or any({row[2] for row in entries} != {False, True}
                                    for entries in evaluations.values()):
        raise ValueError("Training, calibration and test splits must each contain both classes")
    x = np.asarray(train_rows, dtype=np.float32)
    y = np.asarray(labels, dtype=np.int32)
    del train_rows

    L = tf.keras.layers
    inputs = L.Input(shape=x.shape[1:])
    h = L.Conv2D(24, (5, 5), strides=(2, 2), padding="same", use_bias=False)(inputs)
    h = L.ReLU()(L.BatchNormalization()(h))
    for channels, stride in ((24, 1), (32, 2), (48, 1), (48, 1)):
        h = L.DepthwiseConv2D(3, strides=stride, padding="same", use_bias=False)(h)
        h = L.ReLU()(L.BatchNormalization()(h))
        h = L.Conv2D(channels, 1, use_bias=False)(h)
        h = L.ReLU()(L.BatchNormalization()(h))
    h = L.AveragePooling2D(pool_size=(5, 4))(h)
    h = L.Flatten()(h)
    h = L.Dense(32, activation="relu")(h)
    outputs = L.Dense(2, activation="softmax")(L.Dropout(0.15)(h))
    model = tf.keras.Model(inputs, outputs)
    model.compile(optimizer=tf.keras.optimizers.Adam(0.001), loss="sparse_categorical_crossentropy")
    print(f"Training with {len(x)} windows", flush=True)
    for epoch in range(args.epochs):
        if epoch == 20:
            model.optimizer.learning_rate.assign(0.0003)
        indices = rng.permutation(len(x))
        losses = [float(model.train_on_batch(x[batch], y[batch]))
                  for batch in np.array_split(indices, max(1, len(x) // 96))]
        if epoch % 5 == 4 or epoch + 1 == args.epochs:
            print(f"Epoch {epoch + 1}: training loss {np.mean(losses):.4f}", flush=True)

    export = args.results / "saved"
    model.export(str(export), input_signature=[tf.TensorSpec((1, *x.shape[1:]), tf.float32)])
    converter = tf.lite.TFLiteConverter.from_saved_model(str(export))
    converter.optimizations = [tf.lite.Optimize.DEFAULT]
    representative = rng.choice(len(x), min(200, len(x)), replace=False)
    converter.representative_dataset = lambda: ([x[i:i + 1]] for i in representative)
    converter.target_spec.supported_ops = [tf.lite.OpsSet.TFLITE_BUILTINS_INT8]
    converter.inference_input_type = tf.int8
    converter.inference_output_type = tf.int8
    binary = converter.convert()
    artifact = args.results / "kefu_xiaoxiang_int8.tflite"
    artifact.write_bytes(binary)
    print(f"Exported {artifact.name} ({len(binary)} bytes)", flush=True)

    report = score_evaluation(tf, np, binary, evaluations)
    (args.results / "evaluation.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")


def detection_counts(rows, threshold):
    positive = [score for _, _, wake, _, score in rows if wake]
    negative = [score for _, _, wake, _, score in rows if not wake]
    return {"hits": sum(score >= threshold for score in positive), "positives": len(positive),
            "false_triggers": sum(score >= threshold for score in negative), "negatives": len(negative)}


def score_evaluation(tf, np, binary, evaluations):
    score_windows, out_scale, out_bias, pitch = make_scorer(tf, np, binary)
    report = {"phrase": PHRASE, "model_bytes": len(binary), "sample_rate": RATE,
              "frontend": "speech-segment aligned log-mel with pitch" if pitch else "speech-segment aligned log-mel",
              "output_scale": out_scale, "output_zero_point": out_bias, "results": {}}
    for split, entries in evaluations.items():
        scores = [(name, variant, wake, source, max(score_windows(frames), default=-129))
                  for name, variant, wake, source, frames in entries]
        if split == "cal":
            negatives = [score for _, _, wake, _, score in scores if not wake]
            threshold = max(max(negatives) + 1, math.ceil(0.85 / out_scale + out_bias))
            report["threshold"] = (threshold - out_bias) * out_scale if threshold <= 127 else None
            if report["threshold"] is None:
                print("No INT8 threshold can reject every calibration negative", flush=True)
        result = {"scores": scores, "by_source": {}, "at_0_90": {}}
        for source in sorted({row[3] for row in scores}):
            source_rows = [row for row in scores if row[3] == source]
            fixed = detection_counts(source_rows, math.ceil(0.90 / out_scale + out_bias))
            result["at_0_90"][source] = fixed
            print(f"{split} ({source}) at 0.90: {fixed['hits']}/{fixed['positives']} positives, "
                  f"{fixed['false_triggers']}/{fixed['negatives']} false triggers", flush=True)
            result["by_source"][source] = detection_counts(source_rows, threshold) if threshold <= 127 else None
        report["results"][split] = result
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage", choices=("synthesize", "train", "evaluate"))
    parser.add_argument("output", type=Path, help="Training workspace used to resolve dependencies and data")
    parser.add_argument("--tf-env", type=Path, help="Directory containing the TensorFlow and SciPy packages")
    parser.add_argument("--results", type=Path, help="New directory for training outputs")
    parser.add_argument("--recordings", type=Path, help="CSV manifest of additional labeled WAVs")
    parser.add_argument("--epochs", type=int, default=30, help="Number of training epochs")
    parser.add_argument("--expand", action="store_true", help="Use the expanded corpus and fresh evaluation split")
    parser.add_argument("--pitch", action="store_true", help="Train with relative pitch and voicing features")
    parser.add_argument("--model", type=Path, help="INT8 model to evaluate")
    parser.add_argument("--wav", type=Path, nargs="+", help="16 kHz mono PCM16 clips to evaluate")
    parser.add_argument("--threshold", type=float, default=0.90)
    parser.add_argument("--sliding", action="store_true", help="Use the v2 sliding-window frontend")
    args = parser.parse_args()
    if args.stage == "evaluate" and (not args.model or not args.wav or not 0 < args.threshold <= 1):
        parser.error("evaluate requires --model, --wav and a threshold in (0, 1]")
    if args.stage == "train" and args.epochs < 1:
        parser.error("training requires at least one epoch")
    args.output = args.output.resolve()
    args.tts_env = args.output / "tts-env"
    args.tts_model = args.output / "model-files"
    args.tf_env = args.tf_env or args.output / "tf-env"
    if args.stage == "synthesize":
        synthesize(args)
    elif args.stage == "evaluate":
        evaluate(args)
    else:
        args.results = (args.results or args.output / "candidate").resolve()
        args.results.mkdir(parents=True, exist_ok=False)
        train(args)


if __name__ == "__main__":
    main()
