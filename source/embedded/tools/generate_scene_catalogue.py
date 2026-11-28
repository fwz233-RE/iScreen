"""Generate the native scene registry from the Animation Studio duration manifest."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import re


DURATION_KINDS = {"main_cycle", "complete_sequence", "recommended_observation"}


def generate(library: Path, scene_root: Path) -> dict[str, str]:
    manifest_bytes = (library / "durations.json").read_bytes()
    manifest = json.loads(manifest_bytes)
    if manifest.get("version") != 1:
        raise ValueError("unsupported Studio duration manifest version")
    pieces = {}
    for piece in manifest["pieces"]:
        scene = piece["id"]
        duration = piece["duration_ms"]
        if (not re.fullmatch(r"[a-z][a-z0-9]*(?:-[a-z0-9]+)*", scene) or scene in pieces
                or type(duration) is not int or not 1000 <= duration <= 120_000
                or piece["duration_kind"] not in DURATION_KINDS):
            raise ValueError(f"invalid or repeated duration record: {scene}")
        pieces[scene] = duration
    sources = {source.stem: source for source in (library / "pieces").glob("*.js")}
    if len(pieces) != 166 or pieces.keys() != sources.keys():
        raise ValueError("duration manifest and Studio library must cover the same 166 works")

    ports = json.loads((scene_root / "native-catalogue.json").read_text(encoding="utf-8"))
    if not isinstance(ports, dict) or not ports or not ports.keys() <= pieces.keys():
        raise ValueError("each native work must appear in the Studio duration manifest")

    lines = ["/* Generated from Animation Studio durations.json. See tools/generate_scene_catalogue.py. */",
             '#include "iscreen_scene.h"', ""]
    files = {}
    for scene, filename in sorted(ports.items()):
        if not isinstance(filename, str) or not re.fullmatch(r"[a-z0-9-]+\.(?:c|cc)", filename):
            raise ValueError(f"invalid native source name for {scene}")
        if filename not in files:
            files[filename] = (scene_root / filename).read_text(encoding="utf-8")
        symbol = f"iscreen_scene_{scene.replace('-', '_')}"
        if not re.search(rf"\b{symbol}\s*=", files[filename]):
            raise ValueError(f"missing scene program {symbol} in {filename}")
        digest = sha256(sources[scene].read_bytes()).hexdigest()
        lines.extend((f"/* {scene}.js SHA-256: {digest} */", f"extern const iscreen_scene_program_t {symbol};"))
    lines += ["", "const iscreen_scene_entry_t iscreen_scenes[] = {"]
    for scene in sorted(ports):
        lines.append(f"    {{&iscreen_scene_{scene.replace('-', '_')}, {pieces[scene]}U}},")
    lines += ["};", "const size_t iscreen_scene_count = sizeof(iscreen_scenes) / sizeof(iscreen_scenes[0]);",
              f'const char iscreen_scene_manifest_hash[] = "{sha256(manifest_bytes).hexdigest()}";', ""]
    cmake = ["# Generated from native-catalogue.json. See tools/generate_scene_catalogue.py.",
             "set(ISCREEN_SCENE_PORTS"]
    cmake.extend(f'    "${{CMAKE_CURRENT_LIST_DIR}}/{name}"' for name in sorted(files))
    cmake.extend((")", ""))
    return {"catalogue.c": "\n".join(lines), "catalogue.cmake": "\n".join(cmake)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("library", type=Path, help="Animation Studio library directory")
    parser.add_argument("--check", action="store_true", help="fail if the generated registry is stale")
    args = parser.parse_args()
    scene_root = Path(__file__).resolve().parents[1] / "scenes"
    for name, generated in generate(args.library, scene_root).items():
        target = scene_root / name
        if args.check:
            if not target.is_file() or target.read_text(encoding="utf-8") != generated:
                parser.exit(1, f"Native scene catalogue is out of date: {name}\n")
        else:
            target.write_text(generated, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
