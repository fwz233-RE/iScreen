// Encode immutable photo swatches, not animation frames.
// Run: node --experimental-vm-modules bake-photo-scenes.mjs <studio-library-root>
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { fileURLToPath } from 'node:url';
import { deflateRawSync } from 'node:zlib';

const here = path.dirname(fileURLToPath(import.meta.url));
const library = path.resolve(process.argv[2]);
const formatter = (values, width) => Array.from({ length: Math.ceil(values.length / width) }, (_, i) =>
    '    ' + values.slice(i * width, (i + 1) * width).join(', ')).join(',\n');

for (const id of ['ocean-sunset', 'starry-ridge', 'temple-sunset']) {
    const file = path.join(library, 'pieces', `${id}.js`);
    const code = fs.readFileSync(file, 'utf8').replace(/^(import .* from "\.\.\/lib\/image\.js";)$/m,
        'const imagePiece = (meta, data, motion) => ({data, motion});');
    const mod = new vm.SourceTextModule(code, { identifier: file });
    await mod.link(() => { throw new Error(`Unexpected import in ${id}`); });
    await mod.evaluate();
    const { meta, default: { data, motion } } = mod.namespace;
    const keys = Object.keys(meta.palette);
    if (meta.cols !== 192 || meta.rows !== 108 || meta.cell !== 'square' || meta.dots?.tone?.sat !== .82 ||
        keys.length === 0 || keys.length > 64 || data.color.length !== meta.rows || data.level.length !== meta.rows ||
        Object.keys(motion).some(key => !['palms', 'birds', 'shooting'].includes(key))) {
        throw new Error(`Unsupported photo settings: ${id}`);
    }
    const rgb = keys.map(key => Number.parseInt(meta.palette[key].slice(1), 16));
    const luma = rgb.map(c => 0.2126 * (c >> 16) + 0.7152 * ((c >> 8) & 255) + 0.0722 * (c & 255));
    const dark = luma.indexOf(Math.min(...luma)), light = luma.indexOf(Math.max(...luma));
    const source = Buffer.alloc(meta.cols * meta.rows * 2);
    for (let y = 0; y < meta.rows; ++y) {
        if (data.color[y].length !== meta.cols || data.level[y].length !== meta.cols)
            throw new Error(`Invalid ${id} artwork row ${y}`);
        for (let x = 0; x < meta.cols; ++x) {
            const color = keys.indexOf(data.color[y][x]);
            const ink = data.level[y][x].charCodeAt(0) - 48;
            if (color < 0 || ink < 0 || ink > 7) throw new Error(`Invalid ${id} swatch at ${x},${y}`);
            const cell = y * meta.cols + x;
            const swatch = color * 8 + ink;
            source[cell] = swatch & 255;
            source[meta.cols * meta.rows + cell] = swatch >> 8;
        }
    }
    const compressed = Array.from(deflateRawSync(source, { level: 9 }));
    const fileText = '// Generated immutable source photo swatch planes by bake-photo-scenes.mjs.\n' +
        `static const uint8_t pixels_deflate[] = {\n${formatter(compressed, 20)}\n};\n` +
        `static const uint32_t colors[] = {\n${formatter(rgb.map(c => `0x${c.toString(16).padStart(6, '0')}`), 8)}\n};\n` +
        `static constexpr Motion motion = {${Boolean(motion.palms)}, ${motion.birds ?? 0}, ${Boolean(motion.shooting)}, ${dark}, ${light}};\n`;
    fs.writeFileSync(path.join(here, `${id}.inc`), fileText);
    console.log(`${id} ${source.length} → ${compressed.length} bytes`);
}
