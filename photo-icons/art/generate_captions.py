"""Regenerate photo_captions.h with Windows GDI+; Python standard library only.
Run: python -I generate_captions.py --font C:/Windows/Fonts/NotoSansSC-VF.ttf
The font stays external. Font name/license/cmap and circular bounds are checked.
Rasterization uses 4x area sampling, 4-bit coverage, and hand-composed lines.
"""
import argparse
import base64
import hashlib
import json
import math
from pathlib import Path
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent


def font_metadata(path, chars):
    data = path.read_bytes()
    n = struct.unpack_from('>H', data, 4)[0]
    tables = {}
    for i in range(n):
        tag, _, offset, size = struct.unpack_from('>4sIII', data, 12 + 16*i)
        tables[tag] = data[offset:offset+size]
    names = tables[b'name']
    _, count, start = struct.unpack_from('>HHH', names)
    values = []
    for i in range(count):
        platform, _, _, _, length, offset = struct.unpack_from('>6H', names, 6+12*i)
        raw = names[start+offset:start+offset+length]
        values.append(raw.decode('utf-16-be' if platform in (0, 3) else 'latin1', errors='replace'))
    joined = '\n'.join(values)
    assert 'Noto Sans SC' in joined, 'Expected Noto Sans SC'
    assert 'Open Font License' in joined, 'Expected embedded OFL license notice'
    cmap = tables[b'cmap']
    supported = set()
    for i in range(struct.unpack_from('>H', cmap, 2)[0]):
        platform, encoding, offset = struct.unpack_from('>HHI', cmap, 4+8*i)
        if platform not in (0, 3):
            continue
        fmt = struct.unpack_from('>H', cmap, offset)[0]
        if fmt == 12:
            groups = struct.unpack_from('>I', cmap, offset+12)[0]
            for j in range(groups):
                first, last, gid = struct.unpack_from('>III', cmap, offset+16+12*j)
                for char in chars:
                    cp = ord(char)
                    if first <= cp <= last and gid + cp-first != 0:
                        supported.add(char)
        elif fmt == 4:
            count = struct.unpack_from('>H', cmap, offset+6)[0]//2
            ends = offset+14
            starts, deltas, ranges = ends+2*count+2, ends+4*count+2, ends+6*count+2
            for char in chars:
                cp = ord(char)
                for j in range(count):
                    a = struct.unpack_from('>H', cmap, starts+2*j)[0]
                    b = struct.unpack_from('>H', cmap, ends+2*j)[0]
                    if a <= cp <= b:
                        delta = struct.unpack_from('>h', cmap, deltas+2*j)[0]
                        ro = struct.unpack_from('>H', cmap, ranges+2*j)[0]
                        gid = (cp+delta)&65535 if not ro else struct.unpack_from('>H', cmap, ranges+2*j+ro+2*(cp-a))[0]
                        if ro and gid:
                            gid = (gid+delta)&65535
                        if gid:
                            supported.add(char)
                        break
    assert supported >= chars, f'Missing glyphs: {chars-supported}'
    return hashlib.sha256(data).hexdigest()


RASTER = r'''
param([string]$FontPath, [string]$InputPath, [string]$OutputPath)
Add-Type -AssemblyName System.Drawing
$pc = New-Object System.Drawing.Text.PrivateFontCollection
$pc.AddFontFile($FontPath)
$spec = Get-Content -LiteralPath $InputPath -Raw -Encoding UTF8 | ConvertFrom-Json
$result = @{}
foreach ($item in $spec) {
    $bitmap = New-Object System.Drawing.Bitmap 160,160
    $g = [System.Drawing.Graphics]::FromImage($bitmap)
    $g.Clear([System.Drawing.Color]::Black)
    $g.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::AntiAliasGridFit
    $font = New-Object System.Drawing.Font ($pc.Families[0]),80,([System.Drawing.FontStyle]::Regular),([System.Drawing.GraphicsUnit]::Pixel)
    $g.DrawString([string]$item.char,$font,[System.Drawing.Brushes]::White,20,0,[System.Drawing.StringFormat]::GenericTypographic)
    $minX=160; $minY=160; $maxX=-1; $maxY=-1
    for($y=0;$y -lt 160;$y++){for($x=0;$x -lt 160;$x++){
        if($bitmap.GetPixel($x,$y).R -gt 8){
            $minX=[Math]::Min($minX,$x);$minY=[Math]::Min($minY,$y)
            $maxX=[Math]::Max($maxX,$x);$maxY=[Math]::Max($maxY,$y)
        }
    }}
    if($maxX -lt 0){throw 'Empty glyph'}
    $w=$maxX-$minX+1; $h=$maxY-$minY+1
    $scale=[double]$item.ink/[Math]::Max($w,$h)
    $tw=[Math]::Max(1,[Math]::Round($w*$scale));$th=[Math]::Max(1,[Math]::Round($h*$scale))
    $dots=New-Object System.Collections.Generic.List[object]
    for($y=0;$y -lt $th;$y++){for($x=0;$x -lt $tw;$x++){
        $sum=0
        for($sy=0;$sy -lt 4;$sy++){for($sx=0;$sx -lt 4;$sx++){
            $px=[Math]::Min($maxX,$minX+[int][Math]::Floor(($x+($sx+0.5)/4)*$w/$tw))
            $py=[Math]::Min($maxY,$minY+[int][Math]::Floor(($y+($sy+0.5)/4)*$h/$th))
            $sum+=$bitmap.GetPixel($px,$py).R
        }}
        $v=[int][Math]::Round($sum*15/(16*255))
        if($v -ge 2){$dots.Add(@([int]$x,[int]$y,$v))}
    }}
    $result[[string]$item.key]=@{width=$tw;height=$th;dots=$dots.ToArray()}
    $font.Dispose();$g.Dispose();$bitmap.Dispose()
}
[System.IO.File]::WriteAllText($OutputPath,($result|ConvertTo-Json -Depth 8 -Compress),[System.Text.UTF8Encoding]::new($false))
$pc.Dispose()
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--font', type=Path, required=True)
    args = parser.parse_args()
    design = json.loads((ROOT/'caption_design.json').read_text(encoding='utf-8'))
    chars = set(''.join(line for card in design['cards'] for line in card['lines']))
    # Check the punctuation too, although the comma is intentionally a line break.
    sha = font_metadata(args.font, chars | {'，'})
    specs = {(char, card['ink']) for card in design['cards'] for line in card['lines'] for char in line}
    with tempfile.TemporaryDirectory(prefix='iscreen-caption-raster-') as tmp:
        temp = Path(tmp)
        script, inp, out = temp/'raster.ps1', temp/'input.json', temp/'output.json'
        script.write_text(RASTER, encoding='utf-8-sig')
        inp.write_text(json.dumps([{'char': c, 'ink': s, 'key': f'{ord(c)}_{s}'} for c,s in sorted(specs)], ensure_ascii=False), encoding='utf-8')
        subprocess.run(['powershell.exe','-NoProfile','-ExecutionPolicy','Bypass','-File',str(script),'-FontPath',str(args.font.resolve()),'-InputPath',str(inp),'-OutputPath',str(out)], check=True)
        glyphs = json.loads(out.read_text(encoding='utf-8-sig'))
    text = ['/* Generated by generate_captions.py. Noto Sans SC, SIL OFL 1.1.', f' * Source font SHA-256: {sha}', ' * Application labels are metadata; caption dots contain only the exact messages. */', '#ifndef PHOTO_CAPTIONS_H', '#define PHOTO_CAPTIONS_H', '#include <stdint.h>', '#define PHOTO_TEXT_GRID 116', '#define PHOTO_CAPTION_COUNT 4', 'typedef struct { uint8_t x, y, coverage, line; } photo_text_dot_t;', 'typedef struct { const photo_text_dot_t *dots; uint16_t count; uint8_t line_count; } photo_caption_t;']
    reports = []
    all_dots = []
    for index, card in enumerate(design['cards']):
        assert ''.join(card['lines']) == card['message'].replace('，','')
        cell, step = card['cell'], card['line_step']
        height = cell + step*(len(card['lines'])-1)
        top = (116-height)//2
        points = []
        for line_index, line in enumerate(card['lines']):
            left = (116-len(line)*cell)//2
            for col, char in enumerate(line):
                glyph = glyphs[f'{ord(char)}_{card["ink"]}']
                ox = left+col*cell+(cell-int(glyph['width']))//2
                oy = top+line_index*step+(cell-int(glyph['height']))//2
                assert glyph['dots'], f'Empty glyph {char}'
                points.extend((ox+x,oy+y,v,line_index) for x,y,v in glyph['dots'])
        assert len(points) < 65536
        assert len({(x,y) for x,y,_,_ in points}) == len(points)
        for x,y,v,l in points:
            assert 0 <= x < 116 and 0 <= y < 116 and 1 <= v <= 15 and 0 <= l < len(card['lines'])
        radius = max(math.hypot(x-57.5,y-57.5) for x,y,_,_ in points)
        # Radial distance is rotation invariant. Allow a 2px rendered dot radius.
        assert radius <= design['safe_radius'], (index,radius)
        assert 4*radius+2 < 233
        text.append(f'/* {card["app"]}: {card["message"]} */')
        text.append(f'static const photo_text_dot_t photo_caption_{index}_dots[] = {{')
        text.extend('    '+','.join('{%d,%d,%d,%d}'%p for p in points[i:i+8])+',' for i in range(0,len(points),8))
        text.append('};')
        reports.append(f'{index}: {card["app"]} | {" / ".join(card["lines"])} | {len(points)} dots | radius {radius:.3f} | edge clearance {233-4*radius-2:.2f}px (2px dot radius)')
        all_dots.append(points)
    text.append('static const photo_caption_t photo_captions[PHOTO_CAPTION_COUNT] = {')
    for i,card in enumerate(design['cards']):
        text.append(f'    {{photo_caption_{i}_dots, (uint16_t)(sizeof(photo_caption_{i}_dots)/sizeof(photo_caption_{i}_dots[0])), {len(card["lines"])}}},')
    text.extend(['};','#endif',''])
    (ROOT/'photo_captions.h').write_text('\n'.join(text), encoding='utf-8')
    print('Header ready:', ROOT/'photo_captions.h')
    print('Font SHA-256:', sha)
    print('All message glyphs and comma present; all rotations safe by radial bound.')
    print('\n'.join(reports))
    # Contact sheet is diagnostic typography, not a product preview or animation.
    svg = ['<svg xmlns="http://www.w3.org/2000/svg" width="932" height="932" viewBox="0 0 932 932"><rect width="932" height="932" fill="#111820"/>']
    for i, points in enumerate(all_dots):
        dx,dy=(i%2)*466,(i//2)*466
        svg.append(f'<circle cx="{dx+233}" cy="{dy+233}" r="231" fill="#18212a" stroke="#51606b"/>')
        for x,y,v,l in points:
            svg.append(f'<circle cx="{dx+3+4*x}" cy="{dy+3+4*y}" r="1.65" fill="#f5f2e8" opacity="{v/15:.3f}"/>')
    svg.append('</svg>')
    (ROOT/'caption_glyph_proof.svg').write_text(''.join(svg), encoding='utf-8')


if __name__ == '__main__':
    main()
