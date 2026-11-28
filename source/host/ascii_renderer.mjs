import { readdir } from 'node:fs/promises';
import { createInterface } from 'node:readline';
import { cellAspect, paint } from './ascii_magic/runtime/canvas.js';
import { compressBlock } from './ascii_lz4.mjs';

const side = 466;
const center = side / 2;
const maxDots = 4200;
const root = new URL('./ascii_magic/pieces/', import.meta.url);
const categories = new Map([
    ['landscapes', 89], ['solids', 25], ['cosmos', 18], ['motion-lab', 18], ['weather', 16],
]);
const pieces = [];
const names = [];
const counts = new Map();
for (const name of (await readdir(root)).filter(name => /^[a-z0-9-]+\.js$/.test(name)).sort()) {
    const module = await import(new URL(name, root));
    const category = module.meta.category;
    if (!categories.has(category)) continue;
    pieces.push(module);
    names.push(name);
    counts.set(category, (counts.get(category) || 0) + 1);
}
for (const [category, expected] of categories) {
    if (counts.get(category) !== expected) throw new Error(`Unexpected artwork count for ${category}`);
}

// Capture the upstream canvas painter's circle commands for the board to rasterize.
globalThis.Path2D = class {
    circles = [];
    moveTo() {}
    arc(x, y, radius) { this.circles.push([x, y, radius]); }
};

const gridCount = 64;
const gridSpacing = side / gridCount;

function frame(scene, time, fixed = false) {
    const { meta, draw } = scene;
    const art = draw(time);
    const aspect = cellAspect(meta);
    const cw = side / Math.min(meta.cols, meta.rows * aspect);
    const ch = cw * aspect;
    const x = (side - meta.cols * cw) / 2;
    const y = (side - meta.rows * ch) / 2;
    const options = meta.dots || {};
    const density = Math.min(options.density ?? 1.31, 68 * Math.min(cw, ch) / side);
    const bytes = fixed ? Buffer.alloc(gridCount * gridCount * 3) : Buffer.allocUnsafe(maxDots * 5);
    let count = 0;
    const ctx = {
        fillStyle: '',
        fill(path) {
            const rgb = Number.parseInt(this.fillStyle.slice(1), 16);
            const rgb565 = ((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 31);
            for (const [px, py, radius] of path.circles) {
                if ((px - center) ** 2 + (py - center) ** 2 > center ** 2) continue;
                const diameter = Math.min(63, Math.max(1, Math.round(radius * 2)));
                if (fixed) {
                    const col = Math.floor(px / gridSpacing), row = Math.floor(py / gridSpacing);
                    const offset = (row * gridCount + col) * 3;
                    bytes[offset] = diameter;
                    bytes.writeUInt16LE(rgb565, offset + 1);
                    continue;
                }
                if (count === maxDots) throw new Error('Dot frame exceeds its wire limit');
                const dot = Math.min(465, Math.round(px)) | (Math.min(465, Math.round(py)) << 9) |
                    (diameter << 18);
                const offset = count++ * 5;
                bytes.writeUIntLE(dot, offset, 3);
                bytes.writeUInt16LE(rgb565, offset + 3);
            }
        },
    };
    paint(ctx, art, art.palette || meta.palette, {
        ...options, x, y, cw, ch, density, mode: 'circle', ink: '#e4e4e7', all: true, noStamp: true,
        ...(fixed ? { fixedGrid: { count: gridCount, spacing: gridSpacing }, invert: false, dither: false } : {}),
    });
    return fixed ? bytes : bytes.subarray(0, count * 5);
}

function load(index) {
    if (!Number.isInteger(index) || index < 0 || index >= pieces.length) throw new Error('Unknown artwork');
    const mod = pieces[index];
    return { meta: mod.meta, draw: mod.default() };
}

const cache = new Map();

if (process.argv.includes('--check')) {
    let nonempty = 0;
    for (let index = 0; index < pieces.length; index++) {
        const scene = load(index);
        let visible = false;
        for (const time of [0, 0.5, 2, 3.5]) {
            if (frame(scene, time).length > 0) visible = true;
        }
        if (visible) nonempty++;
    }
    console.log(`${pieces.length} playable modules, ${nonempty} with visible samples`);
} else {
    for await (const line of createInterface({ input: process.stdin })) {
        try {
            const { index, time, fixed, sequence, catalog } = JSON.parse(line);
            if (catalog === true) {
                console.log(JSON.stringify({ names }));
                continue;
            }
            let scene = cache.get(index);
            if (!scene) {
                scene = load(index);
                if (cache.size >= 4) cache.delete(cache.keys().next().value);
                cache.set(index, scene);
            }
            if (sequence) {
                const { fps, count, start = 0 } = sequence;
                const raw = Buffer.concat(Array.from({ length: count }, (_, i) => frame(scene, (start + i) / fps, true)));
                const block = compressBlock(raw);
                const compressed = block.length < raw.length;
                console.log(JSON.stringify({ dots: (compressed ? block : raw).toString('base64'), compressed }));
            } else {
                console.log(JSON.stringify({ dots: frame(scene, time, fixed).toString('base64') }));
            }
        } catch (error) {
            console.error(error);
            console.log('{"error":true}');
        }
    }
}
