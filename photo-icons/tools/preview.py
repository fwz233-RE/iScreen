"""Export the firmware's four notifications and animated transitions (cc and Pillow)."""
import ctypes
from pathlib import Path
import subprocess
import tempfile

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / "source" / "embedded"
SIDE = 466
PHOTO_ICON, PHOTO_REVEAL, PHOTO_TEXT = 1, 2, 3


class Pose(ctypes.Structure):
    _fields_ = [("stage", ctypes.c_uint16), ("progress", ctypes.c_uint16)]


def main():
    shape = Image.new("L", (SIDE, SIDE))
    ImageDraw.Draw(shape).ellipse((0, 0, SIDE - 1, SIDE - 1), fill=255)
    bezel = Image.new("RGB", (SIDE, SIDE), (28, 30, 33))
    gap = 12
    sheet = Image.new("RGB", (2 * (SIDE + gap) + gap, 4 * (SIDE + gap) + gap), (28, 30, 33))
    study = ROOT / "concepts" / "dot-morph"
    study.mkdir(parents=True, exist_ok=True)
    layouts = Image.new("RGB", (2 * SIDE + 3 * gap, 2 * (SIDE + 54) + 3 * gap), (28, 30, 33))
    titles = ("Codex", "Codex", "Claude Code", "WeChat")
    try:
        label_font = ImageFont.truetype("DejaVuSans.ttf", 25)
    except OSError:
        label_font = ImageFont.load_default()
    frames, delays = [], []
    with tempfile.TemporaryDirectory() as tmp:
        library = Path(tmp) / "photo_render.so"
        subprocess.run(["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-fPIC", "-shared",
                        "-I", str(APP / "include"), "-I", str(ROOT / "art"), str(APP / "src/photo_render.c"),
                        "-o", str(library), "-lm"], check=True)
        lib = ctypes.CDLL(str(library))
        lib.photo_render.argtypes = (ctypes.c_uint, Pose, ctypes.c_int32, ctypes.c_bool,
                                     ctypes.POINTER(ctypes.c_uint16), ctypes.c_size_t)
        lib.photo_render.restype = None
        lib.photo_pose_at.argtypes, lib.photo_pose_at.restype = (ctypes.c_uint, ctypes.c_uint32), Pose
        lib.photo_card_duration.argtypes, lib.photo_card_duration.restype = (ctypes.c_uint,), ctypes.c_uint32
        pixels = (ctypes.c_uint16 * (SIDE * SIDE))()

        def frame(card, pose, angle=0):
            lib.photo_render(card, pose, angle, False, pixels, SIDE)
            image = Image.frombytes("RGB", (SIDE, SIDE), bytes(pixels), "raw", "BGR;16")
            assert not Image.composite(Image.new("RGB", image.size), image, shape).getbbox(), f"clipped card {card}"
            return Image.composite(image, bezel, shape)

        for card in range(4):
            icon, text = frame(card, Pose(PHOTO_ICON, 256)), frame(card, Pose(PHOTO_TEXT, 256))
            assert icon.tobytes() != text.tobytes()
            assert icon.tobytes() == frame(card, Pose(PHOTO_REVEAL, 0)).tobytes()
            assert text.tobytes() == frame(card, Pose(PHOTO_REVEAL, 256)).tobytes()
            left, y = gap + (card % 2) * (SIDE + gap), gap + (card // 2) * (SIDE + gap + 54)
            layouts.paste(text, (left, y))
            ImageDraw.Draw(layouts).text((left + SIDE // 2, y + SIDE + 12), titles[card], anchor="mt",
                                         font=label_font, fill=(203, 208, 205))
            if card == 3:
                still = [frame(card, Pose(PHOTO_REVEAL, p)) for p in range(0, 257, 8)]
                durations = [1050] + [30, 30, 40] * 10 + [30, 3700]
                still[0].save(study / "wechat.gif", save_all=True, append_images=still[1:], loop=0,
                             duration=durations, disposal=1, optimize=True)
            top = gap + card * (SIDE + gap)
            sheet.paste(icon, (gap, top))
            sheet.paste(text, (SIDE + 2 * gap, top))
            for progress in (64, 128, 192, 256):
                for angle in (375, 900, 1800, 2675):
                    frame(card, Pose(PHOTO_REVEAL, progress), angle)
            length = lib.photo_card_duration(card)
            previous = None
            for t in range(0, length, 80):
                pose = lib.photo_pose_at(card, t)
                duration = min(80, length - t)
                key = (pose.stage, pose.progress)
                if key == previous:
                    delays[-1] += duration
                else:
                    frames.append(frame(card, pose).resize((320, 320), getattr(Image, "Resampling", Image).LANCZOS))
                    delays.append(duration)
                    previous = key
            print(f"Card {card + 1}: {length} ms; icon, transition and caption inside circular aperture")
    layouts.save(study / "layouts.png")
    sheet.save(ROOT / "preview.png")
    frames[0].save(ROOT / "carousel.gif", save_all=True, append_images=frames[1:], loop=0,
                   duration=delays, disposal=1, optimize=True)


if __name__ == "__main__":
    main()
