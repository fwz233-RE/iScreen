"""Compile the photo carousel's typography and trajectories with Pillow and NumPy.

python -I generate_morph.py --font /path/to/NotoSansSC-VF.ttf
Only the compiled points and colours are used on the board.
"""
import argparse
from collections import deque
from dataclasses import dataclass
from pathlib import Path
import re

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
SIDE = 466
SS = 3
RADIUS16 = np.array([0, 12, 18, 21, 25, 28, 30, 33, 35, 37, 39, 41, 43, 45, 46, 48])


@dataclass(frozen=True)
class TypeRun:
    text: str
    anchor_x: int         # Visible centre, or left ink edge for count labels.
    mid_y: int
    size: int
    weight: int
    pitch: int
    color: tuple
    left: bool = False


CREAM, SUBTLE = (235, 239, 235), (200, 211, 204)
LILAC, CLAY, JADE = (190, 202, 253), (229, 142, 107), (27, 217, 116)
LAYOUTS = [
    ('codex_done', 0, [TypeRun('您的所有任务', 233, 172, 42, 540, 3, SUBTLE),
                       TypeRun('已完成', 233, 256, 89, 670, 5, LILAC)]),
    ('codex_quota', 0, [TypeRun('您的 5 小时额度', 233, 155, 41, 560, 3, CREAM),
                        TypeRun('已用尽', 233, 233, 82, 680, 5, LILAC),
                        TypeRun('还有 3 个任务待完成', 233, 311, 37, 550, 3, SUBTLE)]),
    ('claude_done', 1, [TypeRun('有一个任务', 110, 172, 45, 550, 3, CREAM, True),
                        TypeRun('已完成', 110, 255, 87, 660, 5, CLAY, True)]),
    ('wechat', 2, [TypeRun('3', 110, 231, 182, 670, 5, JADE),
                   TypeRun('位联系人', 179, 200, 53, 590, 4, CREAM, True),
                   TypeRun('发来新消息', 179, 265, 44, 540, 3, SUBTLE, True)]),
]


def glyphs(run, font_path):
    font = ImageFont.truetype(str(font_path), run.size * SS)
    font.set_variation_by_axes([run.weight])
    box = font.getbbox(run.text)
    glyph = Image.new('L', (box[2] - box[0] + 4, box[3] - box[1] + 4))
    ImageDraw.Draw(glyph).text((2-box[0], 2-box[1]), run.text, font=font, fill=255)
    glyph = glyph.crop(glyph.getbbox())
    x = run.anchor_x * SS if run.left else run.anchor_x * SS - glyph.width // 2
    y = run.mid_y * SS - glyph.height // 2
    mask = Image.new('L', (SIDE * SS, SIDE * SS))
    mask.paste(glyph, (x, y))
    count = SIDE // run.pitch
    inset = (SIDE - count * run.pitch) // 2
    end = inset + count * run.pitch
    region = mask.crop((inset*SS, inset*SS, end*SS, end*SS))
    coverage = np.asarray(region.resize((count, count), Image.Resampling.BOX)) / 255.0
    row, col = np.nonzero(coverage >= 0.12)
    xy = inset + np.column_stack((col, row)) * run.pitch + run.pitch // 2
    radius = np.rint(np.sqrt(coverage[row, col]) * run.pitch * 0.445 * 16).astype(int)
    return xy, radius


def front_bubble(cells, coords):
    # The two full-coverage interiors have separate connected components. Assign
    # each boundary dot to its closest interior, including at the narrow seam.
    seeds = set(zip(*np.nonzero(cells >= 8)))
    components = []
    while seeds:
        group = [seeds.pop()]
        queue = deque(group)
        while queue:
            y, x = queue.popleft()
            for point in ((y, x-1), (y, x+1), (y-1, x), (y+1, x)):
                if point in seeds:
                    seeds.remove(point)
                    group.append(point)
                    queue.append(point)
        components.append(np.asarray(group))
    assert len(components) == 2
    components.sort(key=lambda c: c[:, 0].mean())
    distance = [np.square(coords[:, None] - group).sum(axis=2).min(axis=1) for group in components]
    return distance[1] < distance[0]


def match(source, target, start_radius, end_radius):
    """Split/merge neighbouring dots, keeping every endpoint in the route table."""
    n = max(len(source), len(target))

    def indices(radius):
        area = radius.astype(float)**2
        cuts = np.rint((n-len(radius))*np.cumsum(area)/area.sum()).astype(int)
        return np.repeat(np.arange(len(radius)), 1+np.diff(np.r_[0, cuts]))

    def pair(a, b):
        if len(a) == 1:
            return [(a[0], b[0])]
        axis = int(np.argmax(np.ptp(source[a], axis=0) + np.ptp(target[b], axis=0)))
        a = a[np.lexsort((source[a, 1-axis], source[a, axis]))]
        b = b[np.lexsort((target[b, 1-axis], target[b, axis]))]
        mid = len(a)//2
        return pair(a[:mid], b[:mid]) + pair(a[mid:], b[mid:])

    return np.asarray(pair(indices(start_radius), indices(end_radius))).T


def routes(key, cells, layout, font_path):
    row, col = np.nonzero(cells)
    source = ((2*np.column_stack((col, row))+1)*SIDE+64)//128
    coverage = cells[row, col]
    runs = [glyphs(run, font_path) for run in layout]
    target = np.concatenate([xy for xy, _ in runs])
    radius = np.concatenate([r for _, r in runs])
    ink = np.repeat(np.arange(len(runs)), [len(r) for _, r in runs])
    groups = [(np.arange(len(source)), np.arange(len(target)))]
    if key == 'wechat':
        front = front_bubble(cells, np.column_stack((row, col)))
        groups = [(np.flatnonzero(front), np.flatnonzero(ink == 0)),
                  (np.flatnonzero(~front), np.flatnonzero(ink != 0))]
    output = []
    for group, (src, dest) in enumerate(groups):
        a, b = match(source[src], target[dest], RADIUS16[coverage[src]], radius[dest])
        a, b = src[a], dest[b]
        priority = (ink[b] == 1) if len(groups) == 1 else (ink[b] == 0)
        x = target[b, 0]
        delay = 16*(x-x.min()) // max(1, np.ptp(x)) + np.where(priority, 0, 23 + 19*(ink[b] == 2))
        duration = np.where(priority, 174, 193)
        # Each bubble follows its own shallow arc. Word groups have distinct
        # settling times, with the large numeral or central result settling first.
        bend = (0, 27) if key == 'wechat' and group == 0 else (4, -26) if key == 'wechat' else (5, -14)
        local = source[a] - source[src].mean(axis=0)
        arc = np.rint(bend + 0.09*np.column_stack((-local[:, 1], local[:, 0]))).astype(int)
        packed = (coverage[a]<<12) | (row[a]<<6) | col[a]
        records = np.column_stack((packed, target[b], radius[b], ink[b], delay, duration, arc))
        assert np.all(delay+duration <= 256) and np.all(np.abs(arc) < 128)
        for t in np.linspace(0, 1, 65):
            positions = source[a]*(1-t) + target[b]*t + arc*4*t*(1-t)
            assert np.max(np.linalg.norm(positions-233, axis=1) + 3) < SIDE/2 - 8, key
        output.extend(records.tolist())
    return output


def rgb565(rgb):
    r, g, b = rgb
    return ((r*31+127)//255)<<11 | ((g*63+127)//255)<<5 | (b*31+127)//255


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--font', type=Path, required=True)
    args = parser.parse_args()
    assert ImageFont.truetype(str(args.font), 48).getname()[0] == 'Noto Sans SC'
    palettes, masks = (HERE/'photo_masks.h').read_text().split('static const uint8_t photo_masks', 1)
    icons = np.array([int(h, 16)&15 for h in re.findall(r'0x([0-9a-fA-F]{2})\b', masks)]).reshape(3, 64, 64)
    colors = [int(h, 16) for h in re.findall(r'\{0x0000,\s*0x([0-9a-fA-F]{4})\}', palettes)]
    lines = ['/* Generated by generate_morph.py. Typography: Noto Sans SC (SIL OFL). */',
             '#ifndef PHOTO_MORPH_H', '#define PHOTO_MORPH_H', '#include <stdint.h>',
             'typedef struct { uint16_t start, x, y; uint8_t radius, ink, delay, duration; int8_t bend_x, bend_y; } photo_route_t;',
             'typedef struct { const photo_route_t *routes; uint16_t count, source_color, inks[3]; } photo_morph_t;']
    cards = []
    for key, icon, layout in LAYOUTS:
        data = routes(key, icons[icon], layout, args.font)
        assert 0 < len(data) < 65536
        lines.append('/* ' + ' | '.join(run.text for run in layout) + ' */')
        lines.append(f'static const photo_route_t {key}[] = {{')
        for i in range(0, len(data), 4):
            lines.append('    ' + ', '.join('{'+','.join(map(str, fields))+'}' for fields in data[i:i+4]) + ',')
        lines.append('};')
        inks = ', '.join(f'0x{rgb565(run.color):04x}' for run in layout)
        cards.append(f'    {{{key}, sizeof({key})/sizeof({key}[0]), 0x{colors[icon]:04x}, {{{inks}}}}},')
        print(key, len(data), 'routes')
    t = np.arange(257)/256.0
    eased = np.rint(256*t**3*(10-15*t+6*t*t)).astype(int)
    lines += ['static const photo_morph_t photo_morphs[] = {', *cards, '};', 'static const uint16_t photo_ease[257] = {']
    lines.extend('    '+', '.join(map(str, eased[i:i+16]))+',' for i in range(0, 257, 16))
    lines += ['};', '#endif', '']
    (HERE/'photo_morph.h').write_text('\n'.join(lines), encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
