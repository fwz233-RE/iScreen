"""Generate compact DEFLATE-compressed notification card morph assets and dynamic numeral glyphs.

Runs with standard-library Python + Windows GDI+ (no Pillow/NumPy required):
  python -I source/embedded/tools/generate_cards.py --font C:/Windows/Fonts/NotoSansSC-VF.ttf

Uses delta-coded planar streams compressed with raw RFC 1951 DEFLATE (~18 KiB total in Flash)
inflated once into PSRAM at boot so OTA partition keeps comfortable headroom below 2,940 KiB.
"""

import argparse
import json
import math
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[3]
PHOTO_ART = ROOT / 'photo-icons' / 'art'
OUT_HEADER = ROOT / 'source' / 'embedded' / 'include' / 'iscreen_card_assets.h'

SIDE = 466
GRID_SIDE = 64
RADIUS16 = (0, 12, 18, 21, 25, 28, 30, 33, 35, 37, 39, 41, 43, 45, 46, 48)

CREAM = (235, 239, 235)
SUBTLE = (200, 211, 204)
AMBER = (253, 173, 72)


def rgb565(rgb):
    r, g, b = rgb
    return (((r * 31 + 127) // 255) << 11) | (((g * 63 + 127) // 255) << 5) | ((b * 31 + 127) // 255)


def make_generic_bell_mask():
    ss = 8
    mask = [[0] * GRID_SIDE for _ in range(GRID_SIDE)]
    for gy in range(GRID_SIDE):
        for gx in range(GRID_SIDE):
            if math.hypot(abs(gx + 0.5 - 32.0) + 0.5, abs(gy + 0.5 - 32.0) + 0.5) >= 28.5:
                continue
            hits = 0
            for sy in range(ss):
                py = gy + (sy + 0.5) / ss
                for sx in range(ss):
                    px = gx + (sx + 0.5) / ss
                    dx = px - 32.0
                    inside = False
                    if math.hypot(dx, py - 12.8) <= 2.35:
                        inside = True
                    elif 14.0 <= py <= 33.0:
                        t = (py - 14.0) / 19.0
                        half_w = 3.2 + 12.2 * (math.sin(t * math.pi * 0.5) ** 0.78)
                        if abs(dx) <= half_w:
                            inside = True
                    elif 33.0 < py <= 42.5:
                        t = (py - 33.0) / 9.5
                        half_w = 15.4 + 4.8 * (t ** 1.35)
                        if abs(dx) <= half_w and (py <= 40.5 or abs(dx) <= half_w - 0.9):
                            inside = True
                    if not inside and math.hypot(dx, py - 48.2) <= 4.1 and py >= 45.2:
                        inside = True
                    if not inside and math.hypot(px - 46.5, py - 16.5) <= 3.6:
                        inside = True
                    if inside and 3.6 < math.hypot(px - 46.5, py - 16.5) <= 5.4:
                        inside = False
                    if inside:
                        hits += 1
            if hits:
                mask[gy][gx] = max(1, min(15, (hits * 15 + (ss * ss) // 2) // (ss * ss)))
    return mask


GDI_RASTER_PS1 = r'''
param([string]$FontPath, [string]$SpecPath, [string]$OutPath)
Add-Type -AssemblyName System.Drawing
$pc = New-Object System.Drawing.Text.PrivateFontCollection
$pc.AddFontFile($FontPath)
$family = $pc.Families[0]
$specs = Get-Content -LiteralPath $SpecPath -Raw -Encoding UTF8 | ConvertFrom-Json
$results = @{}
$ss = 3
$side = 466
foreach ($sp in $specs) {
    $fontPx = [int]$sp.size * $ss
    $style = if ([int]$sp.weight -ge 620) { [System.Drawing.FontStyle]::Bold } else { [System.Drawing.FontStyle]::Regular }
    $font = New-Object System.Drawing.Font($family, $fontPx, $style, [System.Drawing.GraphicsUnit]::Pixel)
    $tmpBmp = New-Object System.Drawing.Bitmap(1600, 600)
    $tg = [System.Drawing.Graphics]::FromImage($tmpBmp)
    $tg.Clear([System.Drawing.Color]::Black)
    $tg.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::AntiAlias
    $fmt = [System.Drawing.StringFormat]::GenericTypographic
    $fmt.FormatFlags = $fmt.FormatFlags -bor [System.Drawing.StringFormatFlags]::MeasureTrailingSpaces
    $tg.DrawString([string]$sp.text, $font, [System.Drawing.Brushes]::White, 40, 40, $fmt)
    $rect = New-Object System.Drawing.Rectangle(0, 0, $tmpBmp.Width, $tmpBmp.Height)
    $bd = $tmpBmp.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $bytes = New-Object byte[]($bd.Stride * $tmpBmp.Height)
    [System.Runtime.InteropServices.Marshal]::Copy($bd.Scan0, $bytes, 0, $bytes.Length)
    $tmpBmp.UnlockBits($bd)
    $minX = $tmpBmp.Width; $minY = $tmpBmp.Height; $maxX = -1; $maxY = -1
    $stride = $bd.Stride
    for ($y = 0; $y -lt $tmpBmp.Height; $y++) {
        $rowOff = $y * $stride
        for ($x = 0; $x -lt $tmpBmp.Width; $x++) {
            if ($bytes[$rowOff + $x * 4 + 2] -gt 6) {
                if ($x -lt $minX) { $minX = $x }
                if ($y -lt $minY) { $minY = $y }
                if ($x -gt $maxX) { $maxX = $x }
                if ($y -gt $maxY) { $maxY = $y }
            }
        }
    }
    if ($maxX -lt 0) { throw ("Empty text raster: " + $sp.text) }
    $gw = $maxX - $minX + 1
    $gh = $maxY - $minY + 1
    $pitch = [int]$sp.pitch
    $count = [Math]::Floor($side / $pitch)
    $inset = [Math]::Floor(($side - $count * $pitch) / 2)
    $pasteX = if ([bool]$sp.left) { [int]$sp.anchor_x * $ss } else { [int]$sp.anchor_x * $ss - [Math]::Floor($gw / 2) }
    $pasteY = [int]$sp.mid_y * $ss - [Math]::Floor($gh / 2)

    $maskBmp = New-Object System.Drawing.Bitmap(($side * $ss), ($side * $ss))
    $mg = [System.Drawing.Graphics]::FromImage($maskBmp)
    $mg.Clear([System.Drawing.Color]::Black)
    $srcRect = New-Object System.Drawing.Rectangle($minX, $minY, $gw, $gh)
    $dstRect = New-Object System.Drawing.Rectangle($pasteX, $pasteY, $gw, $gh)
    $mg.DrawImage($tmpBmp, $dstRect, $srcRect, [System.Drawing.GraphicsUnit]::Pixel)

    $mRect = New-Object System.Drawing.Rectangle(0, 0, $maskBmp.Width, $maskBmp.Height)
    $mbd = $maskBmp.LockBits($mRect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $mBytes = New-Object byte[]($mbd.Stride * $maskBmp.Height)
    [System.Runtime.InteropServices.Marshal]::Copy($mbd.Scan0, $mBytes, 0, $mBytes.Length)
    $maskBmp.UnlockBits($mbd)
    $mStride = $mbd.Stride
    $boxSide = $pitch * $ss
    $boxArea = [double]($boxSide * $boxSide * 255)
    $pts = New-Object System.Collections.Generic.List[object]
    for ($r = 0; $r -lt $count; $r++) {
        $sy0 = ($inset + $r * $pitch) * $ss
        for ($c = 0; $c -lt $count; $c++) {
            $sx0 = ($inset + $c * $pitch) * $ss
            $sum = 0
            for ($dy = 0; $dy -lt $boxSide; $dy++) {
                $ro = ($sy0 + $dy) * $mStride + $sx0 * 4 + 2
                for ($dx = 0; $dx -lt $boxSide; $dx++) {
                    $sum += $mBytes[$ro + $dx * 4]
                }
            }
            $cov = $sum / $boxArea
            if ($cov -ge 0.12) {
                $px = $inset + $c * $pitch + [Math]::Floor($pitch / 2)
                $py = $inset + $r * $pitch + [Math]::Floor($pitch / 2)
                $rad = [int][Math]::Round([Math]::Sqrt($cov) * $pitch * 0.445 * 16.0)
                $pts.Add(@($px, $py, $rad))
            }
        }
    }
    $results[[string]$sp.id] = @{ width_px = [Math]::Ceiling($gw / [double]$ss); points = $pts.ToArray() }
    $mg.Dispose(); $maskBmp.Dispose(); $tg.Dispose(); $tmpBmp.Dispose(); $font.Dispose()
}
[System.IO.File]::WriteAllText($OutPath, ($results | ConvertTo-Json -Depth 6 -Compress), [System.Text.UTF8Encoding]::new($false))
$pc.Dispose()
'''


def rasterize_runs(font_path, specs):
    with tempfile.TemporaryDirectory(prefix='iscreen-cards-') as tmp:
        td = Path(tmp)
        ps1, inp, out = td / 'raster.ps1', td / 'specs.json', td / 'out.json'
        ps1.write_text(GDI_RASTER_PS1, encoding='utf-8-sig')
        inp.write_text(json.dumps(specs, ensure_ascii=False), encoding='utf-8')
        subprocess.run([
            'powershell.exe', '-NoProfile', '-ExecutionPolicy', 'Bypass',
            '-File', str(ps1), '-FontPath', str(font_path),
            '-SpecPath', str(inp), '-OutPath', str(out),
        ], check=True)
        return json.loads(out.read_text(encoding='utf-8'))


def match_points(source_xy, target_xy, start_rad, end_rad):
    n = max(len(source_xy), len(target_xy))

    def expand_indices(radii):
        areas = [float(r * r) for r in radii]
        total = sum(areas) or 1.0
        extra = n - len(radii)
        cuts = [0]
        acc = 0.0
        for a in areas:
            acc += a
            cuts.append(int(round(extra * acc / total)))
        out = []
        for idx in range(len(radii)):
            out.extend([idx] * (1 + cuts[idx + 1] - cuts[idx]))
        return out

    def ptp(pts, indices, axis):
        vals = [pts[i][axis] for i in indices]
        return max(vals) - min(vals)

    def pair(a_idx, b_idx):
        if len(a_idx) == 1:
            return [(a_idx[0], b_idx[0])]
        span_x = ptp(source_xy, a_idx, 0) + ptp(target_xy, b_idx, 0)
        span_y = ptp(source_xy, a_idx, 1) + ptp(target_xy, b_idx, 1)
        axis = 0 if span_x >= span_y else 1
        other = 1 - axis
        a_sorted = sorted(a_idx, key=lambda i: (source_xy[i][axis], source_xy[i][other]))
        b_sorted = sorted(b_idx, key=lambda i: (target_xy[i][axis], target_xy[i][other]))
        mid = len(a_sorted) // 2
        return pair(a_sorted[:mid], b_sorted[:mid]) + pair(a_sorted[mid:], b_sorted[mid:])

    return pair(expand_indices(start_rad), expand_indices(end_rad))


def build_routes(mask, run_points, priority_ink=1, bend=(5, -14)):
    src_cells = [(r, c, mask[r][c]) for r in range(GRID_SIDE) for c in range(GRID_SIDE) if mask[r][c] > 0]
    src_xy = [(((2 * c + 1) * SIDE + 64) // 128, ((2 * r + 1) * SIDE + 64) // 128) for r, c, _ in src_cells]
    src_rad = [RADIUS16[cov] for _, _, cov in src_cells]
    tgt_xy, tgt_rad, tgt_ink = [], [], []
    for ink_idx, pts in enumerate(run_points):
        for px, py, rad in pts:
            tgt_xy.append((int(px), int(py)))
            tgt_rad.append(int(rad))
            tgt_ink.append(ink_idx)

    pairs = match_points(src_xy, tgt_xy, src_rad, tgt_rad)
    xs = [tgt_xy[b][0] for _, b in pairs]
    xmin, xspan = min(xs), max(1, max(xs) - min(xs))
    mean_x = sum(p[0] for p in src_xy) / len(src_xy)
    mean_y = sum(p[1] for p in src_xy) / len(src_xy)

    records = []
    for a, b in pairs:
        r, c, cov = src_cells[a]
        sx, sy = src_xy[a]
        tx, ty = tgt_xy[b]
        rad = tgt_rad[b]
        ink = tgt_ink[b]
        prio = (ink == priority_ink)
        delay = (16 * (tx - xmin)) // xspan + (0 if prio else (23 + (19 if ink == 2 else 0)))
        dur = 174 if prio else 193
        lx, ly = sx - mean_x, sy - mean_y
        bx = int(round(bend[0] - 0.09 * ly))
        by = int(round(bend[1] + 0.09 * lx))
        packed_start = (cov << 12) | (r << 6) | c
        assert 0 <= delay + dur <= 256 and -127 <= bx <= 127 and -127 <= by <= 127
        for step in range(17):
            t = step / 16.0
            px = sx * (1.0 - t) + tx * t + bx * 4.0 * t * (1.0 - t)
            py = sy * (1.0 - t) + ty * t + by * 4.0 * t * (1.0 - t)
            assert math.hypot(px - 233.0, py - 233.0) + 3.0 < SIDE / 2.0 - 6.0
        records.append((packed_start, tx, ty, rad, ink, delay, dur, bx, by))
    return records


def parse_existing_photo_morph():
    text = (PHOTO_ART / 'photo_morph.h').read_text(encoding='utf-8')
    cards = {}
    for name in ('codex_done', 'codex_quota', 'claude_done', 'wechat'):
        m = re.search(rf'static const photo_route_t {name}\[\] = \{{(.*?)\}};', text, re.S)
        assert m, f'Missing {name} in photo_morph.h'
        tuples = re.findall(r'\{(-?\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+)\}', m.group(1))
        cards[name] = [tuple(map(int, t)) for t in tuples]
    meta = {}
    for m in re.finditer(r'\{(\w+),\s*sizeof\(\1\)/sizeof\(\1\[0\]\),\s*0x([0-9a-fA-F]+),\s*\{([^}]+)\}\}', text):
        inks = [int(x.strip(), 16) for x in m.group(3).split(',') if x.strip()]
        while len(inks) < 3:
            inks.append(0)
        meta[m.group(1)] = (int(m.group(2), 16), inks[:3])
    return cards, meta


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--font', type=Path, default=Path('C:/Windows/Fonts/NotoSansSC-VF.ttf'))
    args = parser.parse_args()
    assert args.font.is_file(), f'Font not found: {args.font}'

    existing_routes, existing_meta = parse_existing_photo_morph()
    bell_mask = make_generic_bell_mask()

    specs = [
        {'id': 'gen_new_0', 'text': '请在电脑查看', 'anchor_x': 233, 'mid_y': 174, 'size': 40, 'weight': 540, 'pitch': 4, 'left': False},
        {'id': 'gen_new_1', 'text': '有新通知', 'anchor_x': 233, 'mid_y': 256, 'size': 78, 'weight': 670, 'pitch': 5, 'left': False},
        {'id': 'gen_msg_0', 'text': '应用通知提醒', 'anchor_x': 233, 'mid_y': 174, 'size': 40, 'weight': 540, 'pitch': 4, 'left': False},
        {'id': 'gen_msg_1', 'text': '收到新消息', 'anchor_x': 233, 'mid_y': 256, 'size': 70, 'weight': 670, 'pitch': 5, 'left': False},
        {'id': 'gen_done_0', 'text': '后台任务状态', 'anchor_x': 233, 'mid_y': 174, 'size': 40, 'weight': 540, 'pitch': 4, 'left': False},
        {'id': 'gen_done_1', 'text': '任务已完成', 'anchor_x': 233, 'mid_y': 256, 'size': 70, 'weight': 670, 'pitch': 5, 'left': False},
    ]
    for d in range(10):
        specs.append({'id': f'd1_{d}', 'text': str(d), 'anchor_x': 110, 'mid_y': 231, 'size': 168, 'weight': 670, 'pitch': 5, 'left': False})

    rasters = rasterize_runs(args.font, specs)
    gen_new_routes = build_routes(bell_mask, [rasters['gen_new_0']['points'], rasters['gen_new_1']['points']], priority_ink=1)
    gen_msg_routes = build_routes(bell_mask, [rasters['gen_msg_0']['points'], rasters['gen_msg_1']['points']], priority_ink=1)
    gen_done_routes = build_routes(bell_mask, [rasters['gen_done_0']['points'], rasters['gen_done_1']['points']], priority_ink=1)

    templates = [
        ('codex_done', existing_routes['codex_done'], existing_meta['codex_done'][0], existing_meta['codex_done'][1], 4400),
        ('codex_quota', existing_routes['codex_quota'], existing_meta['codex_quota'][0], existing_meta['codex_quota'][1], 6400),
        ('claude_done', existing_routes['claude_done'], existing_meta['claude_done'][0], existing_meta['claude_done'][1], 4400),
        ('wechat_msg', existing_routes['wechat'], existing_meta['wechat'][0], existing_meta['wechat'][1], 4400),
        ('generic_new', gen_new_routes, rgb565(AMBER), [rgb565(SUBTLE), rgb565(AMBER), 0], 4400),
        ('generic_msg', gen_msg_routes, rgb565(AMBER), [rgb565(SUBTLE), rgb565(CREAM), 0], 4400),
        ('generic_done', gen_done_routes, rgb565(AMBER), [rgb565(SUBTLE), rgb565(AMBER), 0], 4400),
    ]

    all_routes = []
    offsets = []
    cursor = 0
    for name, rlist, src_col, inks, hold in templates:
        offsets.append((name, cursor, len(rlist), src_col, inks, hold))
        all_routes.extend(rlist)
        cursor += len(rlist)

    # Delta-coded byte-split planar layout (10 bytes/route -> ~50% tighter DEFLATE!)
    # Planes (each length = total_routes bytes, except x/y split into delta mod 256 + high bit):
    #   0: cov (0..15)
    #   1: delta_row (uint8 mod 256)
    #   2: delta_col (uint8 mod 256)
    #   3: delta_x_lo (uint8, x mod 512 delta)
    #   4: x_hi (0 or 1) | (y_hi << 1) | (ink << 2) | ((dur == 174) << 4)
    #   5: delta_y_lo (uint8)
    #   6: radius
    #   7: delay
    #   8: delta_bx (uint8 mod 256)
    #   9: delta_by (uint8 mod 256)
    total_routes = len(all_routes)
    p_cov = bytearray(total_routes)
    p_drow = bytearray(total_routes)
    p_dcol = bytearray(total_routes)
    p_dx = bytearray(total_routes)
    p_dy = bytearray(total_routes)
    p_flags = bytearray(total_routes)
    p_rad = bytearray(total_routes)
    p_delay = bytearray(total_routes)
    p_dbx = bytearray(total_routes)
    p_dby = bytearray(total_routes)

    pr = pc = px = py = pbx = pby = 0
    for i, (start, x, y, rad, ink, delay, dur, bx, by) in enumerate(all_routes):
        cov = (start >> 12) & 15
        row = (start >> 6) & 63
        col = start & 63
        assert dur in (174, 193) and 0 <= x < 512 and 0 <= y < 512 and 0 <= ink < 4
        p_cov[i] = cov
        p_drow[i] = (row - pr) & 0xFF
        p_dcol[i] = (col - pc) & 0xFF
        p_dx[i] = ((x & 0xFF) - (px & 0xFF)) & 0xFF
        p_dy[i] = ((y & 0xFF) - (py & 0xFF)) & 0xFF
        p_flags[i] = ((x >> 8) & 1) | (((y >> 8) & 1) << 1) | ((ink & 3) << 2) | ((1 if dur == 174 else 0) << 4)
        p_rad[i] = rad
        p_delay[i] = delay
        p_dbx[i] = (bx - pbx) & 0xFF
        p_dby[i] = (by - pby) & 0xFF
        pr, pc, px, py, pbx, pby = row, col, x, y, bx, by

    # Also pack single-scale numeral dots (3 bytes/dot: dx int8, dy_from_231 int8, radius uint8) inside DEFLATE!
    digit_meta = []
    p_digits = bytearray()
    dot_cursor = 0
    for d in range(10):
        info = rasters[f'd1_{d}']
        pts = info['points']
        digit_meta.append((dot_cursor, len(pts), int(info['width_px'])))
        for dx_px, dy_py, rad in pts:
            dx = int(dx_px) - 110
            dy = int(dy_py) - 231
            assert -127 <= dx <= 127 and -127 <= dy <= 127 and 0 < rad <= 63
            p_digits += struct.pack('<bbB', dx, dy, int(rad))
            dot_cursor += 1

    blob = bytes(p_cov + p_drow + p_dcol + p_dx + p_dy + p_flags + p_rad + p_delay + p_dbx + p_dby + p_digits)
    compressor = zlib.compressobj(level=9, method=zlib.DEFLATED, wbits=-15)
    compressed = compressor.compress(blob) + compressor.flush()
    assert zlib.decompress(compressed, wbits=-15) == blob

    eased = [int(round(256.0 * ((i / 256.0) ** 3) * (10.0 - 15.0 * (i / 256.0) + 6.0 * ((i / 256.0) ** 2)))) for i in range(257)]

    lines = [
        '/* Auto-generated by source/embedded/tools/generate_cards.py. Do not hand-edit. */',
        '#ifndef ISCREEN_CARD_ASSETS_H',
        '#define ISCREEN_CARD_ASSETS_H',
        '#include <stdint.h>',
        f'#define ISCREEN_BUILTIN_CARD_COUNT {len(templates)}U',
        f'#define ISCREEN_TOTAL_STATIC_ROUTES {total_routes}U',
        f'#define ISCREEN_TOTAL_DIGIT_DOTS {dot_cursor}U',
        f'#define ISCREEN_BLOB_RAW_BYTES {len(blob)}U',
        f'#define ISCREEN_COMPRESSED_BYTES {len(compressed)}U',
        '',
        'typedef struct {',
        '    uint16_t offset;',
        '    uint16_t count;',
        '    uint16_t source_color;',
        '    uint16_t inks[3];',
        '    uint16_t default_hold_ms;',
        '} iscreen_card_template_meta_t;',
        '',
        'typedef struct { int8_t dx; int8_t dy; uint8_t radius; } iscreen_digit_dot_t;',
        'typedef struct { uint16_t offset, count; uint8_t width_px; } iscreen_digit_glyph_t;',
        '',
        'static const iscreen_card_template_meta_t iscreen_card_templates[ISCREEN_BUILTIN_CARD_COUNT] = {',
    ]
    for name, off, cnt, scol, inks, hold in offsets:
        lines.append(f'    /* {name} */ {{{off}U, {cnt}U, 0x{scol:04X}U, {{0x{inks[0]:04X}U, 0x{inks[1]:04X}U, 0x{inks[2]:04X}U}}, {hold}U}},')
    lines.append('};')
    lines.append('')
    lines.append('static const uint16_t iscreen_card_ease[257] = {')
    for i in range(0, 257, 16):
        lines.append('    ' + ', '.join(str(v) for v in eased[i:i + 16]) + ',')
    lines.append('};')
    lines.append('')
    lines.append('static const iscreen_digit_glyph_t iscreen_digits[10] = {')
    for off, cnt, w in digit_meta:
        lines.append(f'    {{{off}U, {cnt}U, {w}U}},')
    lines.append('};')
    lines.append('')
    lines.append('static const uint8_t iscreen_card_blob_deflate[ISCREEN_COMPRESSED_BYTES] = {')
    for i in range(0, len(compressed), 16):
        lines.append('    ' + ', '.join(f'0x{b:02X}' for b in compressed[i:i + 16]) + ',')
    lines.append('};')
    lines.append('#endif')
    lines.append('')

    OUT_HEADER.write_text('\n'.join(lines), encoding='utf-8', newline='\n')
    print(f'Generated {OUT_HEADER}')
    print(f'Templates: {len(templates)}, Routes: {total_routes}, DigitDots: {dot_cursor}')
    print(f'Raw blob: {len(blob)} B -> DEFLATE: {len(compressed)} B ({len(compressed)/1024:.1f} KiB total!)')


if __name__ == '__main__':
    main()
