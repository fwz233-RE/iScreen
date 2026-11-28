// Bake only immutable original artwork, palettes, and lunar surface tables.
// Run: node --experimental-vm-modules bake-pilot-scenes.mjs <studio-library-root>
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import {fileURLToPath} from 'node:url';
import {deflateRawSync} from 'node:zlib';
import { compressBlock } from '../../host/ascii_lz4.mjs';
const root = path.resolve(process.argv[2]);
const here = path.dirname(fileURLToPath(import.meta.url));
const cache = new Map();
const compactLandscapes = [
  'black-sand-falls', 'granite-valley-falls', 'thundering-falls-rainbow',
  'giraffes-below-peak', 'stone-pillar-forest', 'grand-canyon-rim', 'red-rock-outback-dusk',
  'turquoise-lake-canoe', 'basalt-column-coast', 'redwood-forest-light',
  'glacier-lagoon-ice', 'baobab-avenue-dusk', 'bamboo-grove-path',
  'sea-cliff-puffins', 'terraced-lakes-falls',
  'bamboo-raft-karsts', 'granite-towers-lake', 'lagoon-overwater-huts', 'glacier-calving-front',
  'tulip-fields-windmill', 'desert-oasis-palms', 'rainforest-river-canoe', 'lava-meets-ocean',
  'fuji-dawn-lake', 'sea-torii-sunset', 'autumn-pagoda-maples',
  'summit-cloud-sea', 'camel-caravan-dusk', 'desert-camp-milky-way',
  'viaduct-steam-train', 'autumn-road-cyclist', 'canal-golden-hour', 'paddy-buffalo-sunrise',
  'great-wall-sunset',
];
const preciseLandscapes = ['limestone-bay-junks', 'fjord-ferry-passage', 'slot-canyon-light', 'desert-buttes-road',
  'salt-flat-mirror', 'white-travertine-pools', 'elephants-at-waterhole'];
// Each entry must pass complete timeline replay with its selected precision.
const fractionalLandscapes = new Set([
  'limestone-bay-junks', 'rainforest-falls-mist', 'salt-flat-mirror',
  'cliff-village-sea', 'elephants-at-waterhole', 'switchback-dusk-drive', 'moonlit-mausoleum',
  'river-lantern-festival', 'stilt-village-sunset',
]);
const sixBitLandscapes = new Set([
  'slot-canyon-light', 'fjord-ferry-passage', 'white-travertine-pools', 'balloon-valley-sunrise',
]);
const compressedMasks = new Set([
  'cliff-lighthouse-night', 'cliff-village-sea', 'desert-buttes-road', 'elephants-at-waterhole',
  'limestone-bay-junks', 'moonlit-mausoleum', 'rainforest-falls-mist', 'river-lantern-festival',
  'salt-flat-mirror', 'stilt-village-sunset', 'switchback-dusk-drive',
]);
const localLandscapes = new Map([
  ['cliff-lighthouse-night', ['const F = makeFrame(rgb, layer, PAL);', '{rgb, layer, pal:PAL}']],
  ...['rainforest-falls-mist', 'cliff-village-sea', 'switchback-dusk-drive', 'canal-golden-hour', 'paddy-buffalo-sunrise'].map(id =>
    [id, ['const base = C.rgb.slice(), out = C.rgb, enc = encoder(PAL);', '{rgb:C.rgb, layer:kind, pal:PAL}']]),
  ...['fuji-dawn-lake', 'sea-torii-sunset', 'autumn-pagoda-maples', 'balloon-valley-sunrise', 'camel-caravan-dusk'].map(id =>
    [id, ['const F = makeFrame(rgb, layer, PAL);', '{rgb, layer, pal:PAL}']]),
  ...['viaduct-steam-train', 'autumn-road-cyclist'].map(id =>
    [id, ['const out = new Float32Array(W * H * 3), adj = new Int8Array(W * H), keyCache = new Map();', '{rgb, layer:mask, pal:PAL}']]),
  ['summit-cloud-sea', ['  // the climbers', '{rgb, layer:mask, pal:PAL}']],
  ['moonlit-mausoleum', ['const adj = new Int8Array(W * H);', '{rgb, layer:mask, pal:PAL}']],
  ...['river-lantern-festival', 'stilt-village-sunset'].map(id =>
    [id, ['const out = new Float32Array(W * H * 3)', '{rgb, layer:mask, pal:PAL}']]),
  ['great-wall-sunset', ['const out = new Float32Array(W * H * 3)', '{rgb, layer:mask, pal:PAL, crest}']],
]);
async function load(file) {
  file = path.resolve(file);
  if (cache.has(file)) return cache.get(file);
  let code = fs.readFileSync(file, 'utf8');
  const id = path.basename(file, '.js');
  if (!localLandscapes.has(id) && (compactLandscapes.includes(id) || preciseLandscapes.includes(id))) {
    code += '\nexport const baked = {rgb:base.rgb, layer:base.mask, pal:PAL};';
  }
  if (localLandscapes.has(id)) {
    const [marker, asset] = localLandscapes.get(id);
    if (!code.includes(marker)) throw new Error(`Static artwork extraction point changed: ${id}`);
    code = code.replace(marker, `return ${asset};\n${marker}`);
  }
  if (file.endsWith('moon-phases.js')) code = code.replace('const PER = 18;', 'return {alb,nzs,nxs,stars,pal:all};\nconst PER = 18;');
  if (id === 'chladni-figures') {
    const marker = 'const cnt = new Uint8Array(cols * rows);';
    if (!code.includes(marker)) throw new Error(`Geometry extraction point changed: ${id}`);
    code = code.replace(marker, `return {target};\n${marker}`);
  }
  const mod = new vm.SourceTextModule(code, {identifier:file});
  cache.set(file, mod);
  await mod.link((specifier, parent) => load(path.resolve(path.dirname(parent.identifier), specifier)));
  return mod;
}
function array(name, values, type = 'float') {
  const data = values.map(v => type === 'float' ? (Number.isInteger(v) ? v+'.0f' : Math.fround(v).toPrecision(9)+'f') : String(v));
  return `static const ${type} ${name}[${values.length}] = {\n${Array.from({length:Math.ceil(data.length/12)},(_,i)=>'  '+data.slice(i*12,i*12+12).join(',')).join(',\n')}\n};\n`;
}
function verticalPrediction(planes, width, pixels, channels, horizontal) {
  const residual = Buffer.from(planes);
  for (let channel = 0; channel < channels; ++channel) {
    const start = channel * pixels;
    for (let i = 0; i < pixels; ++i) {
      const at = start + i;
      const above = i >= width ? planes[at - width] : 0;
      const hasLeft = horizontal && i % width !== 0;
      const left = hasLeft ? planes[at - 1] : 0;
      const diagonal = hasLeft && i >= width ? planes[at - width - 1] : 0;
      residual[at] = planes[at] - above - left + diagonal;
    }
  }
  return residual;
}
const ids = [...new Set(['moon-phases', 'chladni-figures', ...localLandscapes.keys(), ...preciseLandscapes, ...compactLandscapes])];
const selected = process.argv.slice(3);
if (selected.some(id => !ids.includes(id))) throw new Error('Unknown scene asset');
for (const id of ids.filter(id => selected.length === 0 || selected.includes(id))) {
  const mod = await load(path.join(root,'pieces',id+'.js'));
  await mod.evaluate();
  const compact = compactLandscapes.includes(id);
  const b = mod.namespace.baked ?? mod.namespace.default();
  let out = '// Generated by bake-pilot-scenes.mjs from original static artwork; do not edit.\n';
  if (sixBitLandscapes.has(id)) {
    const width = mod.namespace.meta.cols, pixels = b.layer.length;
    const planes = Buffer.alloc(6 * pixels), delta = Buffer.alloc(6 * pixels);
    for (let i = 0; i < pixels; ++i) {
      for (let c = 0; c < 3; ++c) {
        const q = Math.floor(Math.max(0, Math.min(255, b.rgb[3 * i + c])) * 64);
        planes[(2 * c) * pixels + i] = q & 255;
        planes[(2 * c + 1) * pixels + i] = q >> 8;
      }
    }
    for (let c = 0; c < 6; ++c) {
      for (let i = 0; i < pixels; ++i) {
        const at = c * pixels + i;
        delta[at] = planes[at] - (i % width ? planes[at - 1] : 0);
      }
    }
    const inputs = [planes, delta, verticalPrediction(planes, width, pixels, 6, false),
                    verticalPrediction(planes, width, pixels, 6, true)];
    const candidates = inputs.map(input => deflateRawSync(input, {level: 9}));
    const predictor = candidates.reduce((best, bytes, i) => bytes.length < candidates[best].length ? i : best, 0);
    const encoded = Buffer.concat([Buffer.from([1]), candidates[predictor]]);
    out += array('base_rgb_asset', Array.from(encoded), 'uint8_t');
    out += `static constexpr unsigned base_rgb_layout = ${160 + predictor};\n`;
    const usesMask = id !== 'slot-canyon-light';
    if (usesMask) {
      const mask = deflateRawSync(b.layer, {level: 9});
      out += array('mask_asset', Array.from(mask), 'uint8_t');
    }
    out += `static void reset_asset(pilot::Painting &painting${usesMask ? ', uint8_t *layer' : ''}) {\n`;
    out += '  painting.reset_background(base_rgb_asset, sizeof base_rgb_asset, base_rgb_layout);\n';
    if (usesMask) {
      out += '  painting.valid_background = painting.valid_background &&\n';
      out += '      iscreen_scene_inflate(mask_asset, sizeof mask_asset, layer, pilot::N);\n';
    }
    out += '}\n';
    out += array('palette', b.pal.flat());
    out += array('palette_rgb', Object.values(mod.namespace.meta.palette).map(h => parseInt(h.slice(1), 16)), 'uint32_t');
    console.log(`${id} static six-bit fractions: ${encoded.length} bytes`);
  } else if (b.rgb) {
    let raw;
    if (compact) {
      // The source encoder truncates RGB before its nearest-palette lookup.
      // Preserve those integer values and combine the RGB and mask in one block.
      raw = Buffer.alloc(b.rgb.length + b.layer.length);
      for (let i = 0; i < b.rgb.length; ++i) raw[i] = Math.min(255, Math.max(0, Math.floor(b.rgb[i])));
      raw.set(b.layer, b.rgb.length);
    } else {
      raw = Buffer.alloc(b.rgb.length * Float32Array.BYTES_PER_ELEMENT);
      for (let i = 0; i < b.rgb.length; ++i) raw.writeFloatLE(b.rgb[i], i * 4);
      if (compressedMasks.has(id)) {
        out += array('base_layer_deflate', Array.from(deflateRawSync(b.layer, {level: 9})), 'uint8_t');
      } else {
        out += array('base_layer', Array.from(b.layer), 'uint8_t');
      }
    }
    let encodedPixels = raw;
    let bytes = compressBlock(encodedPixels);
    let layout = 0;
    if (!compact) {
      const pixels = b.layer.length, stride = 3 * Float32Array.BYTES_PER_ELEMENT;
      const planar = Buffer.alloc(raw.length);
      const delta = Buffer.alloc(raw.length);
      for (let channel = 0; channel < stride; ++channel) {
        for (let i = 0; i < pixels; ++i) {
          const value = raw[i * stride + channel];
          const previous = i % mod.namespace.meta.cols ? raw[(i - 1) * stride + channel] : 0;
          planar[channel * pixels + i] = value;
          delta[channel * pixels + i] = value - previous;
        }
      }
      for (const [format, input] of [[1, planar], [2, delta]]) {
        const candidate = compressBlock(input);
        if (candidate.length < bytes.length) {
          bytes = candidate;
          encodedPixels = input;
          layout = format;
        }
      }
      if (fractionalLandscapes.has(id)) {
        const channels = b.rgb.length;
        const rowBytes = mod.namespace.meta.cols * 3;
        const fractions = Buffer.alloc(channels + Math.ceil(channels / 2));
        for (let i = 0; i < channels; ++i) {
          const value = Math.floor(Math.max(0, Math.min(255, b.rgb[i])) * 16);
          fractions[i] = value >> 4;
          fractions[channels + (i >> 1)] |= (value & 15) << (4 * (i & 1));
        }
        const differences = Buffer.from(fractions);
        for (let i = 0; i < channels; ++i) {
          if (i % rowBytes) differences[i] = fractions[i] - fractions[i - 1];
        }
        for (const [format, input] of [[3, fractions], [4, differences]]) {
          const candidate = compressBlock(input);
          if (candidate.length < bytes.length) {
            bytes = candidate;
            encodedPixels = input;
            layout = format;
          }
        }
      }
    }
    // Select lossless predictors only within the chosen pixel precision.
    const deflate = deflateRawSync(encodedPixels, {level: 9});
    let codec = deflate.length < bytes.length ? 1 : 0;
    if (codec) bytes = deflate;
    const width = mod.namespace.meta.cols;
    const pixels = b.layer.length;
    const tryPredictor = (input, layoutCode, codecCode) => {
      const candidate = deflateRawSync(input, {level: 9});
      if (candidate.length + 256 >= bytes.length) return;
      encodedPixels = input;
      bytes = candidate;
      layout = layoutCode;
      codec = codecCode;
    };
    if (compact) {
      const planes = Buffer.alloc(raw.length);
      for (let i = 0; i < pixels; ++i) {
        const green = raw[3 * i + 1];
        planes[i] = green;
        planes[pixels + i] = raw[3 * i] - green;
        planes[2 * pixels + i] = raw[3 * i + 2] - green;
      }
      raw.copy(planes, 3 * pixels, 3 * pixels);
      tryPredictor(planes, 0, 2);
      tryPredictor(verticalPrediction(planes, width, pixels, 3, false), 0, 3);
      tryPredictor(verticalPrediction(planes, width, pixels, 3, true), 0, 4);
    } else if (layout <= 2) {
      const stride = 3 * Float32Array.BYTES_PER_ELEMENT;
      const planes = Buffer.alloc(raw.length);
      for (let channel = 0; channel < stride; ++channel) {
        for (let i = 0; i < pixels; ++i) planes[channel * pixels + i] = raw[i * stride + channel];
      }
      tryPredictor(planes, 1, 1);
      tryPredictor(verticalPrediction(planes, width, pixels, stride, false), 5, 1);
      tryPredictor(verticalPrediction(planes, width, pixels, stride, true), 6, 1);
    }
    if (!compact) out += `static constexpr unsigned base_rgb_layout = ${layout};\n`;
    bytes = Buffer.concat([Buffer.from([codec]), bytes]);
    out += array('base_rgb_asset', Array.from(bytes), 'uint8_t');
    console.log(`${id} static assets: ${encodedPixels.length} → ${bytes.length} bytes (layout ${layout}, ${codec ? 'DEFLATE' : 'LZ4'})`);
    out += array('palette',b.pal.flat());
    out += array('palette_rgb',Object.values(mod.namespace.meta.palette).map(h=>parseInt(h.slice(1),16)),'uint32_t');
    if (id === 'great-wall-sunset') {
      const crest = b.crest.flatMap(row => Array.from(row));
      if (crest.length !== 960) throw new Error('Unexpected Great Wall ridge dimensions');
      out += array('ridge_crest', crest);
    }
  } else if (id === 'chladni-figures') {
    const grains = 2600, modes = 8, scale = 32000;
    if (b.target.length !== modes || b.target.some(pair => pair.length !== 2 || pair.some(axis => axis.length !== grains))) {
      throw new Error('Unexpected Chladni geometry dimensions');
    }
    const packed = Buffer.alloc(modes * grains * 7 / 2);
    let bits = 0, available = 0, offset = 0;
    for (const [x, y] of b.target) {
      for (let i = 0; i < grains; ++i) {
        for (const value of [x[i], y[i]]) {
          const coordinate = Math.round(Math.round(value * scale) / 4);
          if (coordinate < -8192 || coordinate > 8191) throw new Error('Chladni coordinate overflow');
          bits |= (coordinate & 0x3fff) << available;
          available += 14;
          while (available >= 8) {
            packed[offset++] = bits & 255;
            bits >>>= 8;
            available -= 8;
          }
        }
      }
    }
    if (available || offset !== packed.length) throw new Error('Incomplete Chladni packing');
    out += array('chladni_targets_packed', Array.from(packed), 'uint8_t');
    out += `static constexpr float nodal_target_scale = ${scale}.0f;\n`;
    console.log(`${id} nodal geometry: ${packed.length} bytes`);
  } else {
    const planes = ['alb', 'nzs', 'nxs'].map(name => b[name]);
    const pixels = mod.namespace.meta.cols * mod.namespace.meta.rows;
    if (planes.some(plane => plane.length !== pixels)) throw new Error('Unexpected moon surface dimensions');
    const surface = Buffer.alloc(planes.length * pixels * Float32Array.BYTES_PER_ELEMENT);
    for (const [plane, values] of planes.entries()) {
      for (let i = 0; i < pixels; ++i) surface.writeFloatLE(values[i], (plane * pixels + i) * 4);
    }
    out += array('moon_surface_deflate', Array.from(deflateRawSync(surface, {level: 9})), 'uint8_t');
    out += array('stars',b.stars.flat());
    out += array('palette_rgb',b.pal.map(h=>parseInt(h.slice(1),16)),'uint32_t');
  }
  const dest = path.join(here,id+'.inc');
  fs.writeFileSync(dest,out);
  console.log(path.basename(dest), fs.statSync(dest).size);
}
