// Compare pilot scene output with the Studio fixed-grid Halftone renderer.
// Usage: node check_native_scenes.mjs <studio-library> <replay-exe> [--wsl] [--all | scene-id]
import { createHash } from 'node:crypto';
import { once } from 'node:events';
import { readFile } from 'node:fs/promises';
import { resolve } from 'node:path';
import { spawn } from 'node:child_process';
import { pathToFileURL } from 'node:url';

const [library, executable, ...options] = process.argv.slice(2);
const wsl = options.includes('--wsl');
const allFrames = options.includes('--all');
const only = options.find((option) => !option.startsWith('--'));
const at = (relative) => pathToFileURL(resolve(library, relative));
const { cellAspect, paint } = await import(at('runtime/canvas.js'));
const { pieces } = JSON.parse(await readFile(at('durations.json'), 'utf8'));
const durations = new Map(pieces.map((piece) => [piece.id, piece.duration_ms]));
const side = 466;
const grid = 64;
const spacing = side / grid;
const frameBytes = grid * grid * 3;

globalThis.Path2D = class {
    circles = [];
    moveTo() {}
    arc(x, y, radius) { this.circles.push([x, y, radius]); }
};

function fixedGrid(meta, art) {
    const pixels = Buffer.alloc(frameBytes);
    const aspect = cellAspect(meta);
    const cw = side / Math.min(meta.cols, meta.rows * aspect), ch = cw * aspect;
    const x = (side - meta.cols * cw) / 2, y = (side - meta.rows * ch) / 2;
    const options = meta.dots || {};
    const density = Math.min(options.density ?? 1.31, 68 * Math.min(cw, ch) / side);
    paint({
        fillStyle: '',
        fill(path) {
            const rgb = Number.parseInt(this.fillStyle.slice(1), 16);
            const rgb565 = ((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 31);
            for (const [px, py, radius] of path.circles) {
                const center = side / 2;
                if ((px - center) ** 2 + (py - center) ** 2 > center ** 2) continue;
                const index = (Math.floor(py / spacing) * grid + Math.floor(px / spacing)) * 3;
                pixels[index] = Math.min(63, Math.max(1, Math.round(radius * 2)));
                pixels.writeUInt16LE(rgb565, index + 1);
            }
        },
    }, art, art.palette || meta.palette, {
        ...options, x, y, cw, ch, density, mode: 'circle', ink: '#e4e4e7', all: true, noStamp: true,
        fixedGrid: { count: grid, spacing }, invert: false, dither: false,
    });
    return pixels;
}

function runReplay(args) {
    const settings = { stdio: ['ignore', 'pipe', 'inherit'] };
    return wsl ? spawn('wsl.exe', ['--exec', executable, ...args], settings) : spawn(executable, args, settings);
}

async function catalogue() {
    const child = runReplay(['--list']);
    const done = once(child, 'close');
    let listing = '';
    child.stdout.setEncoding('utf8');
    for await (const chunk of child.stdout) listing += chunk;
    const [exit] = await done;
    if (exit !== 0 || !listing.trim()) throw new Error('Could not list native scene programs');
    const ids = new Set();
    for (const line of listing.trim().split(/\r?\n/)) {
        const entry = /^([a-z0-9-]+) (\d+)$/.exec(line);
        if (!entry || ids.has(entry[1]) || durations.get(entry[1]) !== Number(entry[2])) {
            throw new Error(`Invalid or out-of-date native scene entry: ${line}`);
        }
        ids.add(entry[1]);
    }
    return [...ids];
}

async function* nativeGrids(id) {
    const child = runReplay(allFrames ? [id, '--all'] : [id]);
    const closed = once(child, 'close');
    let remainder = Buffer.alloc(0);
    try {
        for await (const chunk of child.stdout) {
            const bytes = remainder.length ? Buffer.concat([remainder, chunk]) : chunk;
            let pos = 0;
            while (pos + frameBytes <= bytes.length) {
                yield bytes.subarray(pos, pos + frameBytes);
                pos += frameBytes;
            }
            remainder = bytes.subarray(pos);
        }
        const [exit] = await closed;
        if (exit !== 0 || remainder.length) throw new Error(`Native replay failed for ${id} (exit ${exit})`);
    } finally {
        if (child.exitCode === null) child.kill();
    }
}

const ids = await catalogue();
if (only && !ids.includes(only)) throw new Error(`Unknown native scene: ${only}`);
for (const id of ids.filter((id) => !only || id === only)) {
    const duration = durations.get(id);
    const count = Math.ceil(duration * 30 / 1000);
    const samples = new Set([0, 1, Math.floor(count / 4), Math.floor(count / 2), Math.floor(count * 3 / 4), count - 1, count]);
    const { meta, default: create } = await import(at(`pieces/${id}.js`));
    const draw = create();
    const actualFrames = nativeGrids(id);
    let checked = 0, referenceLit = 0, different = 0, maximumPercent = 0, worstFrame = null;
    let diameterChanges = 0, colorOnlyChanges = 0;
    const expectedHash = createHash('sha256');
    const nativeHash = createHash('sha256');
    for (let index = 0; index <= count; index++) {
        const timestamp = index === count ? (duration * 1000 - 1) / 1e6 : Math.ceil(index * 1e6 / 30) / 1e6;
        const art = draw(timestamp);
        if (!allFrames && !samples.has(index)) continue;
        const next = await actualFrames.next();
        if (next.done) throw new Error(`Missing frame ${index} of ${id}`);
        const actualGrid = next.value;
        const expected = fixedGrid(meta, art);
        expectedHash.update(expected);
        nativeHash.update(actualGrid);
        let lit = 0, changed = 0;
        for (let i = 0; i < frameBytes; i += 3) {
            const actual = actualGrid[i];
            if (!expected[i] && !actual) continue;
            lit++;
            if (actual !== expected[i]) {
                diameterChanges++;
                changed++;
            } else if (actualGrid[i + 1] !== expected[i + 1] || actualGrid[i + 2] !== expected[i + 2]) {
                colorOnlyChanges++;
                changed++;
            }
        }
        referenceLit += lit;
        different += changed;
        if (lit && 100 * changed / lit > maximumPercent) {
            maximumPercent = 100 * changed / lit;
            worstFrame = index;
        }
        ++checked;
    }
    if (!(await actualFrames.next()).done) {
        await actualFrames.return();
        throw new Error(`Extra native frames for ${id}`);
    }
    console.log(JSON.stringify({ id, duration, contentFrames: count, samples: checked,
        different, diameterChanges, colorOnlyChanges, visibleUnion: referenceLit, maxDifferentPercent: maximumPercent, worstFrame,
        reference: expectedHash.digest('hex'), native: nativeHash.digest('hex') }));
    if (maximumPercent > 3) process.exitCode = 1;
}
