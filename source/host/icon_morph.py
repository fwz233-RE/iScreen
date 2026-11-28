"""Universal app icon 64x64 halftone dot-matrix & 1.06s trajectory morph compiler.

Converts any OS application's extracted 64x64 4-bit coverage mask (or procedural
monogram fallback) into 12-byte `iscreen_card_route_t` trajectories that morph smoothly
into built-in notification templates (`new`, `msg`, `msg_count`, `done`, `quota`)
within the T5AI firmware's 1,024-route PSRAM custom slot (`CARD_CUSTOM_*`).
"""

import base64
import hashlib
import math
from pathlib import Path
import re
import struct
import zlib

SIDE = 466
GRID_SIDE = 64
MAX_CUSTOM_ROUTES = 1024
TARGET_ROUTE_BUDGET = 960
RADIUS16 = (0, 12, 18, 21, 25, 28, 30, 33, 35, 37, 39, 41, 43, 45, 46, 48)

ROUTE_STRUCT = struct.Struct('<HHHBBBBbb')

# Standard RGB565 typography inks matching firmware aesthetics
INK_CREAM_565 = 0xEF7D   # (235, 239, 235)
INK_SUBTLE_565 = 0xC699  # (200, 211, 204)

_ASSETS_HEADER = Path(__file__).resolve().parents[1] / 'embedded' / 'include' / 'iscreen_card_assets.h'
_CACHED_TEMPLATES = None


def rgb888_to_rgb565(r, g, b):
    return (((int(r) * 31 + 127) // 255) << 11) | (((int(g) * 63 + 127) // 255) << 5) | ((int(b) * 31 + 127) // 255)


def decode_nibble_mask_b64(mask_b64):
    """Decode a base64 2048-byte nibble-packed 64x64 coverage grid (values 0..15)."""
    if not mask_b64:
        return None
    try:
        raw = base64.b64decode(mask_b64)
        if len(raw) != 2048:
            return None
        grid = [[0] * GRID_SIDE for _ in range(GRID_SIDE)]
        idx = 0
        for r in range(GRID_SIDE):
            row = grid[r]
            for c in range(0, GRID_SIDE, 2):
                b = raw[idx]
                idx += 1
                row[c] = (b >> 4) & 0x0F
                row[c + 1] = b & 0x0F
        if sum(1 for r in range(GRID_SIDE) for c in range(GRID_SIDE) if grid[r][c] > 0) < 24:
            return None
        return grid
    except (ValueError, TypeError):
        return None


def encode_nibble_mask_b64(grid):
    """Encode a 64x64 coverage grid (0..15) into a 2048-byte base64 string."""
    buf = bytearray(2048)
    idx = 0
    for r in range(GRID_SIDE):
        for c in range(0, GRID_SIDE, 2):
            hi = max(0, min(15, int(grid[r][c])))
            lo = max(0, min(15, int(grid[r][c + 1])))
            buf[idx] = (hi << 4) | lo
            idx += 1
    return base64.b64encode(bytes(buf)).decode('ascii')


def make_procedural_app_mask(app_key):
    """Deterministic geometric dot-matrix emblem for apps when OS bitmap is unavailable."""
    digest = hashlib.blake2s((app_key or 'app').encode('utf-8', 'replace'), digest_size=8).digest()
    petals = 3 + (digest[0] % 4)
    inner_hole = 5.5 + (digest[1] % 5)
    phase = (digest[2] / 255.0) * math.pi * 2.0
    grid = [[0] * GRID_SIDE for _ in range(GRID_SIDE)]
    for r in range(GRID_SIDE):
        for c in range(GRID_SIDE):
            dx = (c + 0.5) - 32.0
            dy = (r + 0.5) - 32.0
            dist = math.hypot(dx, dy)
            if dist > 23.0 or dist < inner_hole * 0.55:
                continue
            ang = math.atan2(dy, dx) + phase
            limit = 16.5 + 4.2 * math.cos(petals * ang)
            if dist <= limit:
                edge = min(limit - dist, dist - inner_hole * 0.55)
                cov = max(4, min(15, int(round(edge * 4.2))))
                grid[r][c] = cov
    return grid


def _load_builtin_targets():
    """Inflate built-in target typography point sets & 0-99 numerals from firmware assets."""
    global _CACHED_TEMPLATES
    if _CACHED_TEMPLATES is not None:
        return _CACHED_TEMPLATES

    text = _ASSETS_HEADER.read_text(encoding='utf-8')
    n_routes = int(re.search(r'#define\s+ISCREEN_TOTAL_STATIC_ROUTES\s+(\d+)U', text).group(1))
    n_digits = int(re.search(r'#define\s+ISCREEN_TOTAL_DIGIT_DOTS\s+(\d+)U', text).group(1))

    tpl_block = re.search(r'iscreen_card_templates\[.*?\]\s*=\s*\{(.*?)\};', text, re.S).group(1)
    tpl_spans = [
        (int(m.group(1)), int(m.group(2)))
        for m in re.finditer(r'\{(\d+)U,\s*(\d+)U,', tpl_block)
    ]

    dig_block = re.search(r'iscreen_digits\[10\]\s*=\s*\{(.*?)\};', text, re.S).group(1)
    dig_meta = [
        (int(m.group(1)), int(m.group(2)), int(m.group(3)))
        for m in re.finditer(r'\{(\d+)U,\s*(\d+)U,\s*(\d+)U\}', dig_block)
    ]

    blob_block = re.search(r'iscreen_card_blob_deflate\[.*?\]\s*=\s*\{(.*?)\};', text, re.S).group(1)
    comp_bytes = bytes(int(h, 16) for h in re.findall(r'0x([0-9a-fA-F]{2})', blob_block))
    blob = zlib.decompress(comp_bytes, -15)

    n = n_routes
    p_dx = blob[3 * n:4 * n]
    p_dy = blob[4 * n:5 * n]
    p_flags = blob[5 * n:6 * n]
    p_rad = blob[6 * n:7 * n]
    p_dig = blob[10 * n:10 * n + n_digits * 3]

    decoded_routes = []
    x_lo = 0
    y_lo = 0
    for i in range(n):
        x_lo = (x_lo + p_dx[i]) & 0xFF
        y_lo = (y_lo + p_dy[i]) & 0xFF
        fl = p_flags[i]
        x = x_lo | ((fl & 1) << 8)
        y = y_lo | (((fl >> 1) & 1) << 8)
        rad = p_rad[i]
        ink = (fl >> 2) & 3
        decoded_routes.append((x, y, rad, ink))

    digit_dots = []
    for i in range(n_digits):
        dx = struct.unpack_from('b', p_dig, i * 3)[0]
        dy = struct.unpack_from('b', p_dig, i * 3 + 1)[0]
        rad = p_dig[i * 3 + 2]
        digit_dots.append((dx, dy, rad))

    def unique_points(tid, allowed_inks=None):
        off, cnt = tpl_spans[tid]
        seen = set()
        pts = []
        for x, y, rad, ink in decoded_routes[off:off + cnt]:
            if allowed_inks is not None and ink not in allowed_inks:
                continue
            key = (x, y, ink)
            if key not in seen:
                seen.add(key)
                pts.append((x, y, rad, ink))
        return pts

    _CACHED_TEMPLATES = {
        'done': unique_points(6),              # 后台任务状态 | 任务已完成
        'msg': unique_points(5),               # 应用通知提醒 | 收到新消息
        'new': unique_points(4),               # 请在电脑查看 | 有新通知
        'quota': unique_points(1),             # 额度已用尽提醒
        'msg_count_suffix': unique_points(3, allowed_inks=(1, 2)),  # 位联系人 | 发来新消息
        'digits_meta': dig_meta,
        'digit_dots': digit_dots,
    }
    return _CACHED_TEMPLATES


def _build_count_numeral_points(count, tpl_data):
    """Build target points `(x, y, rad, ink=0)` for dynamic 1..99 count on the left."""
    count = max(1, min(99, int(count)))
    dig_meta = tpl_data['digits_meta']
    digit_dots = tpl_data['digit_dots']
    pts = []
    if count < 10:
        off, cnt, _ = dig_meta[count]
        for dx, dy, rad in digit_dots[off:off + cnt]:
            pts.append((110 + dx, 231 + dy, rad, 0))
    else:
        tens, ones = (count // 10) % 10, count % 10
        off1, cnt1, w1_raw = dig_meta[tens]
        off2, cnt2, w2_raw = dig_meta[ones]
        w1 = (w1_raw * 159 + 128) >> 8
        w2 = (w2_raw * 159 + 128) >> 8
        gap = 7
        total_w = w1 + gap + w2
        c1 = 104 - total_w // 2 + w1 // 2
        c2 = 104 + total_w // 2 - w2 // 2
        for off, cnt, cx in ((off1, cnt1, c1), (off2, cnt2, c2)):
            for i in range(0, cnt, 2):
                dx, dy, rad = digit_dots[off + i]
                px = max(36, cx + ((dx * 159) >> 8))
                py = 231 + ((dy * 159) >> 8)
                pr = max(10, (rad * 185 + 128) >> 8)
                pts.append((px, py, pr, 0))
    return pts


def _subsample_points(pts, limit):
    if len(pts) <= limit:
        return pts
    step = len(pts) / float(limit)
    return [pts[int(i * step)] for i in range(limit)]


def _match_points(source_xy, target_xy, start_rad, end_rad):
    """Area-preserving recursive KD-bisection matcher (generate_morph.py algorithm)."""
    n = max(len(source_xy), len(target_xy))

    def expand_indices(radii):
        areas = [float(max(1, r) * max(1, r)) for r in radii]
        total = sum(areas) or 1.0
        extra = n - len(radii)
        cuts = [0]
        acc = 0.0
        for a in areas:
            acc += a
            cuts.append(int(round(extra * acc / total)))
        out = []
        for idx in range(len(radii)):
            out.extend([idx] * max(1, 1 + cuts[idx + 1] - cuts[idx]))
        if len(out) > n:
            del out[n:]
        while len(out) < n:
            out.append(len(radii) - 1)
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


def compile_custom_card(mask_grid, accent_rgb565, template_kind='new', count=0):
    """Compile packed 12-byte route buffer + color metadata for any app's 64x64 icon mask.

    Returns dict:
        total_routes: int (1..1024)
        hold_ms: int
        source_color: int (RGB565)
        inks: (int, int, int) (RGB565)
        packed_bytes: bytes (12 * total_routes)
    """
    tpl = _load_builtin_targets()
    accent = int(accent_rgb565) & 0xFFFF or 0xFD68

    if template_kind == 'msg_count' and count >= 1:
        num_pts = _build_count_numeral_points(count, tpl)
        target_pts = num_pts + tpl['msg_count_suffix']
        inks = (accent, INK_CREAM_565, INK_SUBTLE_565)
        priority_ink = 0
        hold_ms = 4400
    elif template_kind == 'msg':
        target_pts = list(tpl['msg'])
        inks = (INK_SUBTLE_565, accent, 0)
        priority_ink = 1
        hold_ms = 4400
    elif template_kind == 'done':
        target_pts = list(tpl['done'])
        inks = (INK_SUBTLE_565, accent, 0)
        priority_ink = 1
        hold_ms = 4400
    elif template_kind == 'quota':
        target_pts = list(tpl['quota'])
        inks = (INK_CREAM_565, accent, INK_SUBTLE_565)
        priority_ink = 1
        hold_ms = 6400
    else:
        target_pts = list(tpl['new'])
        inks = (INK_SUBTLE_565, accent, 0)
        priority_ink = 1
        hold_ms = 4400

    src_cells = [
        (r, c, max(1, min(15, int(mask_grid[r][c]))))
        for r in range(GRID_SIDE)
        for c in range(GRID_SIDE)
        if mask_grid[r][c] > 0
    ]
    if not src_cells:
        mask_grid = make_procedural_app_mask('fallback')
        src_cells = [
            (r, c, mask_grid[r][c])
            for r in range(GRID_SIDE)
            for c in range(GRID_SIDE)
            if mask_grid[r][c] > 0
        ]

    src_cells = _subsample_points(src_cells, TARGET_ROUTE_BUDGET)
    target_pts = _subsample_points(target_pts, TARGET_ROUTE_BUDGET)

    src_xy = [(((2 * c + 1) * SIDE + 64) // 128, ((2 * r + 1) * SIDE + 64) // 128) for r, c, _ in src_cells]
    src_rad = [RADIUS16[cov] for _, _, cov in src_cells]
    tgt_xy = [(max(8, min(SIDE - 9, int(x))), max(8, min(SIDE - 9, int(y)))) for x, y, _, _ in target_pts]
    tgt_rad = [max(8, min(48, int(rad))) for _, _, rad, _ in target_pts]
    tgt_ink = [max(0, min(2, int(ink))) for _, _, _, ink in target_pts]

    pairs = _match_points(src_xy, tgt_xy, src_rad, tgt_rad)
    if len(pairs) > MAX_CUSTOM_ROUTES:
        pairs = pairs[:MAX_CUSTOM_ROUTES]

    xs = [tgt_xy[b][0] for _, b in pairs]
    xmin = min(xs)
    xspan = max(1, max(xs) - xmin)
    mean_x = sum(p[0] for p in src_xy) / len(src_xy)
    mean_y = sum(p[1] for p in src_xy) / len(src_xy)

    packed = bytearray(len(pairs) * 12)
    off = 0
    max_center_dist = SIDE / 2.0 - 9.0
    for a, b in pairs:
        r, c, cov = src_cells[a]
        sx, sy = src_xy[a]
        tx, ty = tgt_xy[b]
        rad = tgt_rad[b]
        ink = tgt_ink[b]
        prio = (ink == priority_ink)
        delay = (16 * (tx - xmin)) // xspan + (0 if prio else (22 + (16 if ink == 2 else 0)))
        dur = 174 if prio else 193
        if delay + dur > 256:
            delay = max(0, 256 - dur)

        lx, ly = sx - mean_x, sy - mean_y
        bx = max(-96, min(96, int(round(5.0 - 0.09 * ly))))
        by = max(-96, min(96, int(round(-14.0 + 0.09 * lx))))

        # Keep midpoint of quadratic arc strictly inside the circular AMOLED safe zone
        mid_x = 0.5 * (sx + tx) + bx
        mid_y = 0.5 * (sy + ty) + by
        if math.hypot(mid_x - 233.0, mid_y - 233.0) > max_center_dist:
            bx = int(bx * 0.35)
            by = int(by * 0.35)

        start_u16 = ((cov & 0x0F) << 12) | ((r & 0x3F) << 6) | (c & 0x3F)
        ROUTE_STRUCT.pack_into(packed, off, start_u16, tx, ty, rad, ink, delay, dur, bx, by)
        off += 12

    return {
        'total_routes': len(pairs),
        'hold_ms': hold_ms,
        'source_color': accent,
        'inks': inks,
        'packed_bytes': bytes(packed),
    }
