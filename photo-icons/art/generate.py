"""Rebuild photo_masks.h: python -I path/to/art/generate.py
Standard library only; no network, executable SVG, fonts, or raster dependencies.
Editable source geometry and provenance hashes are in design.json.
"""
import hashlib
import json
import math
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parent
SIDE, SS = 64, 16


def polygons(path):
    """Flatten the reference SVG path subset, including relative elliptical arcs."""
    tokens = re.findall(r'[A-Za-z]|[-+]?(?:\d*\.\d+|\d+\.?\d*)(?:[eE][-+]?\d+)?', path)
    i, x, y, start, cmd = 0, 0., 0., (0., 0.), None
    result, points = [], []
    while i < len(tokens):
        if tokens[i].isalpha():
            cmd = tokens[i]
            i += 1
        relative, op = cmd.islower(), cmd.upper()
        if op == 'Z':
            if points:
                result.append(points)
                points = []
            x, y = start
            cmd = None
            continue
        count = {'M': 2, 'L': 2, 'H': 1, 'V': 1, 'C': 6, 'A': 7}[op]
        # Arc flags may be adjacent in SVG (e.g. '0 013.046'). Consume
        # these as single characters rather than general numeric tokens.
        if op == 'A':
            for flag_position in (3, 4):
                at = i + flag_position
                text = tokens[at]
                assert text[0] in '01', text
                if len(text) > 1:
                    tokens[at:at+1] = [text[0], text[1:]]
        v = list(map(float, tokens[i:i+count]))
        i += count
        ox, oy = x, y
        if op in ('M', 'L'):
            x, y = v
            if relative:
                x, y = x+ox, y+oy
            if op == 'M':
                if points:
                    result.append(points)
                points, start = [], (x, y)
                cmd = 'l' if relative else 'L'
            points.append((x, y))
        elif op == 'H':
            x = v[0] + (ox if relative else 0)
            points.append((x, y))
        elif op == 'V':
            y = v[0] + (oy if relative else 0)
            points.append((x, y))
        elif op == 'C':
            a, b, c, d, x, y = v
            if relative:
                a, b, c, d, x, y = a+ox, b+oy, c+ox, d+oy, x+ox, y+oy
            for k in range(1, 25):
                t = k/24
                u = 1-t
                points.append((u**3*ox+3*u*u*t*a+3*u*t*t*c+t**3*x,
                               u**3*oy+3*u*u*t*b+3*u*t*t*d+t**3*y))
        elif op == 'A':
            rx, ry, rotation, large, sweep, x, y = v
            if relative:
                x, y = x+ox, y+oy
            rx, ry = abs(rx), abs(ry)
            phi = math.radians(rotation)
            co, si = math.cos(phi), math.sin(phi)
            dx, dy = (ox-x)/2, (oy-y)/2
            xp, yp = co*dx+si*dy, -si*dx+co*dy
            scale = max(1., math.sqrt(xp*xp/(rx*rx)+yp*yp/(ry*ry)))
            rx, ry = rx*scale, ry*scale
            top = max(0., rx*rx*ry*ry-rx*rx*yp*yp-ry*ry*xp*xp)
            bottom = rx*rx*yp*yp+ry*ry*xp*xp
            factor = math.sqrt(top/bottom) * (-1 if large == sweep else 1)
            cxp, cyp = factor*rx*yp/ry, -factor*ry*xp/rx
            cx, cy = co*cxp-si*cyp+(ox+x)/2, si*cxp+co*cyp+(oy+y)/2
            a = math.atan2((yp-cyp)/ry, (xp-cxp)/rx)
            b = math.atan2((-yp-cyp)/ry, (-xp-cxp)/rx)
            delta = (b-a) % (2*math.pi)
            if not sweep:
                delta -= 2*math.pi
            for k in range(1, 25):
                t = a + delta*k/24
                points.append((cx+co*rx*math.cos(t)-si*ry*math.sin(t),
                               cy+si*rx*math.cos(t)+co*ry*math.sin(t)))
    if points:
        result.append(points)
    return result


def sample_paths(paths, transform):
    """Even-odd scan conversion at 16x16 samples per logical grid cell."""
    counts = [[0]*SIDE for _ in range(SIDE)]
    transformed = [[transform(x, y) for x, y in p] for path in paths for p in polygons(path)]
    for sy in range(SIDE*SS):
        yy = (sy+.5)/SS
        hits = []
        for poly in transformed:
            for a, b in zip(poly, poly[1:]+poly[:1]):
                if (a[1] <= yy < b[1]) or (b[1] <= yy < a[1]):
                    hits.append(a[0]+(yy-a[1])*(b[0]-a[0])/(b[1]-a[1]))
        hits.sort()
        assert len(hits) % 2 == 0
        for left, right in zip(hits[::2], hits[1::2]):
            for sx in range(max(0, math.ceil(left*SS-.5)), min(SIDE*SS, math.ceil(right*SS-.5))):
                counts[sy//SS][sx//SS] += 1
    return counts


def rgb565(rgb):
    r, g, b = rgb
    return ((r*31+127)//255 << 11) | ((g*63+127)//255 << 5) | ((b*31+127)//255)


def main():
    data = json.loads((ROOT/'design.json').read_text(encoding='utf-8'))
    codex = sample_paths([data['codex_path']], lambda x,y: (9+x*46/24, 9+y*46/24))
    wechat = sample_paths(data['wechat_paths'], lambda x,y: (9+(x-3.33331)*46/73.33329, 13+(y-12.617)*46/73.33329))
    # Unicode block elements are exact 2x2 occupancy, not guessed pixels.
    # Treat each terminal cell as half as wide as tall: subcells are 1:2.
    glyphs = {' ': ('00', '00'), '█': ('11', '11'),
              '▐': ('01', '01'), '▌': ('10', '10'),
              '▛': ('11', '10'), '▜': ('11', '01'),
              '▘': ('10', '00'), '▝': ('01', '00')}
    cells = set()
    for line_index, (line, offset) in enumerate(zip(data['clawd_terminal_lines'], data['clawd_line_subcell_offsets'])):
        for column, glyph in enumerate(line):
            for dy, bits in enumerate(glyphs[glyph]):
                for dx, bit in enumerate(bits):
                    if bit == '1':
                        cells.add((offset+column*2+dx, line_index*2+dy))
    xmin, xmax = min(x for x,y in cells), max(x for x,y in cells)
    ymin, ymax = min(y for x,y in cells), max(y for x,y in cells)
    assert (xmax-xmin+1, ymax-ymin+1) == (15, 5)
    # One final occupied subcell row is the four feet: 20% of height.
    assert sum(y == ymax for x,y in cells) == 4
    clawd_path = ' '.join(f'M{x} {y}h1v1h-1z' for x,y in sorted(cells))
    clawd = sample_paths([clawd_path], lambda x,y: (10+(x-xmin)*44/15, 16+(y-ymin)*6.4))
    colors = [(189, 200, 255), (217, 119, 87), (7, 193, 96)]
    masks, stats = [], []
    for name, counts in zip(('Codex', 'Claude Code / Clawd', 'WeChat'), (codex, clawd, wechat)):
        mask = [[(0x10 | max(1, min(15, (n*15+SS*SS//2)//(SS*SS)))) if n else 0 for n in row] for row in counts]
        coords = [(x,y) for y,row in enumerate(mask) for x,v in enumerate(row) if v]
        assert all(math.hypot(abs(x+.5-32)+.5, abs(y+.5-32)+.5) < 29 for x,y in coords)
        assert all(v == 0 or (v >> 4 == 1 and 1 <= (v & 15) <= 15) for row in mask for v in row)
        assert any(v == 0x1f for row in mask for v in row)
        stats.append(f'{name}: bounds x={min(x for x,y in coords)}..{max(x for x,y in coords)}, y={min(y for x,y in coords)}..{max(y for x,y in coords)}, occupied={len(coords)}')
        masks.append(mask)
    lines = ['/* Generated by generate.py; edit design.json, then regenerate.',
             ' * Order: Codex, Claude Code (Clawd), WeChat.',
             ' * High nibble: palette index. Low nibble: AREA coverage / 15.',
             ' * Byte 0 is empty black; scale dot radius by sqrt(coverage / 15).',
             ' * Palette words are numerical RGB565, not byte-swapped bus values.',
             ' */', '#ifndef ISCREEN_PHOTO_MASKS_H', '#define ISCREEN_PHOTO_MASKS_H',
             '#include <stdint.h>', '#define PHOTO_ICON_COUNT 3', '#define PHOTO_GRID_SIDE 64', '',
             'static const uint16_t photo_palettes[PHOTO_ICON_COUNT][16] = {']
    for color in colors:
        lines.append('    {0x0000, 0x%04X},' % rgb565(color))
    lines += ['};', '', 'static const uint8_t photo_masks[PHOTO_ICON_COUNT][PHOTO_GRID_SIDE][PHOTO_GRID_SIDE] = {']
    for mask in masks:
        lines.append('    {')
        for row in mask:
            lines.append('        {'+', '.join(f'0x{v:02X}' for v in row)+'},')
        lines.append('    },')
    lines += ['};', '', '#endif /* ISCREEN_PHOTO_MASKS_H */', '']
    output = '\n'.join(lines).encode('ascii')
    (ROOT/'photo_masks.h').write_bytes(output)
    print('\n'.join(stats))
    print('Payload: 12288 mask bytes + 96 palette bytes; unused palette entries zero-initialized.')
    print('photo_masks.h SHA256:', hashlib.sha256(output).hexdigest())


if __name__ == '__main__':
    main()
