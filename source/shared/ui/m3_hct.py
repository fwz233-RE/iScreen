"""Material Design 3 (Material You) HCT / OKLCH-aligned tonal palette generator.

Pure Python standard library implementation shared as the reference color engine
for Windows and macOS native low-memory hosts (zero WebView runtime overhead).
"""

import json
import math
from pathlib import Path

TOKENS_PATH = Path(__file__).resolve().parent / 'm3-tokens.json'


def _srgb_to_linear(c):
    v = c / 255.0
    return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4


def _linear_to_srgb(v):
    v = max(0.0, min(1.0, v))
    u = 12.92 * v if v <= 0.0031308 else 1.055 * (v ** (1.0 / 2.4)) - 0.055
    return int(round(max(0.0, min(255.0, u * 255.0))))


def rgb_to_oklch(r, g, b):
    lr, lg, lb = _srgb_to_linear(r), _srgb_to_linear(g), _srgb_to_linear(b)
    l_ = (0.4122214708 * lr + 0.5363325363 * lg + 0.0514459929 * lb) ** (1.0 / 3.0)
    m_ = (0.2119034982 * lr + 0.6806995451 * lg + 0.1073969566 * lb) ** (1.0 / 3.0)
    s_ = (0.0883024619 * lr + 0.2817188376 * lg + 0.6299787005 * lb) ** (1.0 / 3.0)
    L = 0.2104542553 * l_ + 0.7936177850 * m_ - 0.0040720468 * s_
    a = 1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_
    b_ = 0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_
    C = math.hypot(a, b_)
    h = math.degrees(math.atan2(b_, a)) % 360.0
    return L * 100.0, C, h


def _oklch_in_gamut(L_pct, C, h_deg):
    L = max(0.0, min(1.0, L_pct / 100.0))
    rad = math.radians(h_deg)
    a, b = C * math.cos(rad), C * math.sin(rad)
    l_ = (L + 0.3963377774 * a + 0.2158037573 * b) ** 3
    m_ = (L - 0.1055613458 * a - 0.0638541728 * b) ** 3
    s_ = (L - 0.0894841775 * a - 1.2914855480 * b) ** 3
    lr = +4.0767416621 * l_ - 3.3077115913 * m_ + 0.2309699292 * s_
    lg = -1.2684380046 * l_ + 2.6097574011 * m_ - 0.3413193965 * s_
    lb = -0.0041960863 * l_ - 0.7034186147 * m_ + 1.7076147010 * s_
    return (-0.0005 <= lr <= 1.0005 and -0.0005 <= lg <= 1.0005 and -0.0005 <= lb <= 1.0005), (lr, lg, lb)


def tonal_rgb(hue_deg, chroma, tone):
    """Map Material 3 tone (0..100) + hue + target chroma into sRGB with gamut binary search."""
    if tone <= 0:
        return (0, 0, 0)
    if tone >= 100:
        return (255, 255, 255)
    lo, hi = 0.0, max(0.0, chroma)
    best = (tone / 100.0, tone / 100.0, tone / 100.0)
    ok, rgb = _oklch_in_gamut(tone, hi, hue_deg)
    if ok:
        best = rgb
    else:
        for _ in range(18):
            mid = (lo + hi) * 0.5
            ok, rgb = _oklch_in_gamut(tone, mid, hue_deg)
            if ok:
                best = rgb
                lo = mid
            else:
                hi = mid
    return (_linear_to_srgb(best[0]), _linear_to_srgb(best[1]), _linear_to_srgb(best[2]))


def parse_hex(color_hex):
    text = color_hex.strip().lstrip('#')
    if len(text) != 6:
        raise ValueError(f'Invalid hex color: {color_hex}')
    return int(text[0:2], 16), int(text[2:4], 16), int(text[4:6], 16)


def format_hex(rgb):
    return f'#{rgb[0]:02X}{rgb[1]:02X}{rgb[2]:02X}'


def generate_scheme(seed_hex, dark=False):
    tokens = json.loads(TOKENS_PATH.read_text(encoding='utf-8'))
    r, g, b = parse_hex(seed_hex)
    _, seed_c, hue = rgb_to_oklch(r, g, b)
    primary_c = max(0.11, min(0.20, seed_c if seed_c > 0.03 else 0.13))
    secondary_c = primary_c * 0.36
    tertiary_c = primary_c * 0.55
    neutral_c = 0.014
    neutral_var_c = 0.028
    tones = tokens['tones']['dark' if dark else 'light']
    scheme = {}
    for role, tone in tones.items():
        if role.startswith('primary') or role.startswith('onPrimary'):
            rgb = tonal_rgb(hue, primary_c, tone)
        elif role.startswith('secondary') or role.startswith('onSecondary'):
            rgb = tonal_rgb(hue, secondary_c, tone)
        elif role.startswith('tertiary') or role.startswith('onTertiary'):
            rgb = tonal_rgb((hue + 60.0) % 360.0, tertiary_c, tone)
        elif 'Variant' in role or role.startswith('outline'):
            rgb = tonal_rgb(hue, neutral_var_c, tone)
        else:
            rgb = tonal_rgb(hue, neutral_c, tone)
        scheme[role] = format_hex(rgb)
    scheme['error'] = '#FFB4AB' if dark else '#BA1A1A'
    scheme['onError'] = '#690005' if dark else '#FFFFFF'
    scheme['errorContainer'] = '#93000A' if dark else '#FFDAD6'
    scheme['onErrorContainer'] = '#FFDAD6' if dark else '#410002'
    return scheme


def load_tokens():
    return json.loads(TOKENS_PATH.read_text(encoding='utf-8'))
