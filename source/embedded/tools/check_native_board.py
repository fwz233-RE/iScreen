"""Summarize a native-playback serial capture against the Studio durations."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import re


BOOT = re.compile(r"native scene playlist (\d+) items, manifest ([0-9a-f]+)")
FINISHED = re.compile(
    r"native scene ([a-z0-9-]+) final frame (\d+) displayed, configured (\d+) ms, elapsed (\d+) ms"
)
WINDOW = re.compile(
    r"native (\d+) frames in (\d+) ms, late (\d+), flush errors (\d+), black (\d+), "
    r"max gen/draw/DMA/gap (\d+)/(\d+)/(\d+)/(\d+) ms"
)
FAULT = re.compile(
    r"AP crash happend|Assert at:\s*[^\s:]+:\d+|"
    r"native scene stopped on render error \([a-z0-9-]+\)"
)
MIC = re.compile(r"iScreen mic: frames=(\d+) dropped=(\d+)")
KWS = re.compile(r"iScreen KWS: inference queue full, skipped segments=(\d+)")
PREPARED = re.compile(r"native scene ([a-z0-9-]+) prepared, reset (\d+) ms, first render (\d+) ms")
TRANSITION = re.compile(r"native scene ([a-z0-9-]+) transition complete(?:, first gap (\d+) ms, max gap (\d+) ms)?")
SEQUENCE_ERROR = re.compile(r"native scene ([a-z0-9-]+) frame sequence error, expected (\d+), displayed (\d+)")


def summarize(text, durations, expected_count):
    boots = list(BOOT.finditer(text))
    if not boots:
        raise ValueError("Capture does not include a native catalogue boot line")
    boot = boots[-1]
    if int(boot[1]) != expected_count:
        raise ValueError(f"Expected {expected_count} native works, got {boot[1]}")
    matching_boots = [item for item in boots if item.groups() == boot.groups()]
    faults = [match.group() for match in FAULT.finditer(text, matching_boots[0].end())]
    text = text[boot.end():]

    completed = {}
    for match in FINISHED.finditer(text):
        scene = match[1]
        final_frame, configured, elapsed = map(int, match.groups()[1:])
        if durations.get(scene) != configured or final_frame != (configured * 30 + 999) // 1000:
            raise ValueError(f"Unexpected duration or terminal frame for {scene}")
        completed.setdefault(scene, {"duration_ms": configured, "final_frame": final_frame, "elapsed_ms": []})
        completed[scene]["elapsed_ms"].append(elapsed)

    windows = [tuple(map(int, match.groups())) for match in WINDOW.finditer(text)]
    empty_run_ms = longest_empty_run_ms = 0
    for frames, elapsed, *_ in windows:
        empty_run_ms = empty_run_ms + elapsed if frames == 0 else 0
        longest_empty_run_ms = max(longest_empty_run_ms, empty_run_ms)
    preparation = {}
    for scene, reset, first in PREPARED.findall(text):
        preparation.setdefault(scene, []).append({"reset_ms": int(reset), "first_render_ms": int(first)})
    transitions = {}
    for scene, first, maximum in TRANSITION.findall(text):
        if first:
            transitions.setdefault(scene, []).append({"first_gap_ms": int(first), "max_gap_ms": int(maximum)})
    transition_max = max((row["max_gap_ms"] for rows in transitions.values() for row in rows), default=None)
    microphone_samples = [tuple(map(int, m.groups())) for m in MIC.finditer(text)]
    voice_ready = text.find("authenticated voice bridge ready")
    online_finished = {m[1] for m in FINISHED.finditer(text, voice_ready)} if voice_ready >= 0 else set()
    return {
        "completed_count": len(completed),
        "missing": sorted(durations.keys() - completed.keys()),
        "matching_boots": len(matching_boots),
        "faults": faults,
        "max_terminal_overrun_ms": max((max(row["elapsed_ms"]) - row["duration_ms"]
                                         for row in completed.values()), default=None),
        "manifest_sha256": boot[2],
        "frames_per_second": round(sum(row[0] for row in windows) * 1000 / sum(row[1] for row in windows), 3)
        if windows else None,
        "max_frame_interval_ms": max((row[8] for row in windows), default=None),
        "longest_empty_window_run_ms": longest_empty_run_ms,
        "late_submissions": sum(row[2] for row in windows),
        "flush_errors": sum(row[3] for row in windows),
        "black_frames": sum(row[4] for row in windows),
        "voice_ready_observed": voice_ready >= 0,
        "online_completed_count": len(online_finished),
        "mic_frames_observed": max((frames for frames, _ in microphone_samples), default=None),
        "mic_dropped_frames": max((dropped for _, dropped in microphone_samples), default=None),
        "kws_skipped_segments_observed": max((int(m[1]) for m in KWS.finditer(text)), default=0),
        "completed": completed,
        "preparation": preparation,
        "frame_sequence_errors": [match.group() for match in SEQUENCE_ERROR.finditer(text)],
        "max_transition_gap_ms": transition_max,
        "missing_transition_timings": sorted(set(list(completed)[1:]) - transitions.keys()),
        "transition_timings": transitions,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("durations", type=Path)
    native_root = Path(__file__).resolve().parents[1] / "scenes"
    parser.add_argument("--catalogue", type=Path, default=native_root / "native-catalogue.json",
                        help="native catalogue used to build the captured image")
    parser.add_argument("--max-terminal-overrun-ms", type=int,
                        help="fail when a scene exceeds its duration by more than this many milliseconds")
    parser.add_argument("--max-transition-gap-ms", type=int,
                        help="require measured transition gaps within this limit")
    args = parser.parse_args()
    if args.max_terminal_overrun_ms is not None and args.max_terminal_overrun_ms < 0:
        parser.error("the allowed overrun must be nonnegative")
    if args.max_transition_gap_ms is not None and args.max_transition_gap_ms < 0:
        parser.error("the allowed transition gap must be nonnegative")
    ports = json.loads(args.catalogue.read_text(encoding="utf-8"))
    manifest_bytes = args.durations.read_bytes()
    manifest = json.loads(manifest_bytes)
    durations = {piece["id"]: piece["duration_ms"] for piece in manifest["pieces"] if piece["id"] in ports}
    if len(durations) != len(ports):
        parser.error("The duration manifest must cover the native catalogue")
    try:
        summary = summarize(args.capture.read_text(encoding="utf-8", errors="replace"), durations, len(ports))
    except ValueError as error:
        parser.error(str(error))
    if summary["manifest_sha256"] != sha256(manifest_bytes).hexdigest():
        parser.error("The flashed duration manifest does not match the supplied file")
    print(json.dumps(summary, indent=2))
    overrun = summary["max_terminal_overrun_ms"]
    over_budget = (args.max_terminal_overrun_ms is not None and overrun is not None
                   and overrun > args.max_terminal_overrun_ms)
    gap = summary["max_transition_gap_ms"]
    transition_failed = (args.max_transition_gap_ms is not None and
                         (summary["missing_transition_timings"] or gap is None or
                          gap > args.max_transition_gap_ms))
    failed = (summary["missing"] or summary["matching_boots"] != 1 or summary["faults"]
              or summary["flush_errors"] or summary["black_frames"] or over_budget
              or summary["frame_sequence_errors"] or transition_failed
              or summary["longest_empty_window_run_ms"] >= 10_000)
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
