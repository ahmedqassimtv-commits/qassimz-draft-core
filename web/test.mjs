// Runs the scenes of web/test_native.cpp in photo.wasm and compares every byte with the desktop build's.
//   python3 web/build.py --native && node web/test.mjs
import { execFileSync } from 'node:child_process';
import { readFileSync } from 'node:fs';
const dist = new URL('./dist/', import.meta.url), W = 96, H = 64, MODES = 28, N = W * H * 4;
const desktop = execFileSync(new URL('photo-native', dist).pathname, [new URL('scene.json', import.meta.url).pathname], { maxBuffer: 1 << 28 });

const module = await WebAssembly.compile(readFileSync(new URL('photo.wasm', dist))), imports = {};
for (const i of WebAssembly.Module.imports(module)) (imports[i.module] ??= {})[i.name] = () => { throw new Error('unexpected call out of the module: ' + i.name); };
const { exports: x } = await WebAssembly.instantiate(module, imports);
x._initialize?.();

let seed = 12345;
const put = n => { const p = x.qdp_alloc(n), v = new Uint8Array(x.memory.buffer, p, n); for (let i = 0; i < n; i++) { seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0; v[i] = seed >>> 24; } return p; };
const a = put(N), b = put(N), c = put(40 * 40 * 4), m = put(W * H), out = x.qdp_alloc(N);
let different = 0, most = 0, ms = 0;
for (let mode = 0; mode < MODES; mode++) {
  const p = x.qdp_new();
  x.qdp_layer(p, -1, 0, a, 0, 0, W, H, 1, 0, 1, 1, 0);
  const g = x.qdp_layer(p, -1, 1, 0, 0, 0, 0, 0, 1, 0, .8, 1, mode);
  const l = x.qdp_layer(p, g, 0, b, 0, 0, W, H, 1, 0, .9, .6, mode === 27 ? 0 : mode);
  x.qdp_mask(p, l, 0, m, 0, 0, W, H, 255, .75);
  x.qdp_layer(p, g, 0, c, 20, 10, 40, 40, 1, 1, .7, 1, 3);
  const t = performance.now(); x.qdp_flatten(p, 0, 0, W, H, out); ms += performance.now() - t;
  const got = new Uint8Array(x.memory.buffer, out, N);
  for (let i = 0; i < N; i++) { const d = Math.abs(got[i] - desktop[mode * N + i]); if (d) { different++; most = Math.max(most, d); } }
  x.qdp_delete(p);
}
console.log(`${MODES} modes, ${MODES * N} bytes: ${different} differ from the desktop build, by at most ${most}; ${ms.toFixed(0)} ms`);

// The document: the same commands. The adjustments go through pow and exp, which the two C libraries round differently
// in the last bit, so a few bytes may be one apart; never more.
const text = s => { const b = new TextEncoder().encode(s + '\0'), p = x.qdp_alloc(b.length); new Uint8Array(x.memory.buffer, p, b.length).set(b); return p; };
const read = p => { const m = new Uint8Array(x.memory.buffer); let e = p; while (m[e]) e++; return new TextDecoder().decode(m.slice(p, e)); };
const run = (name, args) => { const n = text(name), a = text(JSON.stringify(args)); if (!x.qd_photo_do(doc, n, a)) throw new Error(name + ': ' + read(x.qd_photo_last_error())); x.qdp_free(n); x.qdp_free(a); };
const VW = 160, VH = 110, VN = VW * VH * 4, colour = text('#F4F0E8'), doc = x.qd_photo_new(150, 100, colour), view = x.qdp_alloc(56), px = x.qdp_alloc(VN);
{ const v = new DataView(x.memory.buffer, view); [.7, 6, 5].forEach((n, i) => v.setFloat64(i * 8, n, true)); [VW, VH, 2].forEach((n, i) => v.setInt32(24 + i * 4, n, true)); v.setFloat32(36, 1, true); }
let at = MODES * N, steps = 0, off = 0, worst = 0;
const compare = name => { x.qd_photo_draw(doc, view, px); const got = new Uint8Array(x.memory.buffer, px, VN); let here = 0; for (let i = 0; i < VN; i++) { const d = Math.abs(got[i] - desktop[at + i]); if (d) { off++; here = Math.max(here, d); } } if (here > 1) console.log(`  ${name}: ${here} apart`); worst = Math.max(worst, here); at += VN; steps++; };
run('layer.new', {});
const brush = x.qdp_alloc(28); { const v = new DataView(x.memory.buffer, brush); [24, .4, .8, .6, 0].forEach((n, i) => v.setFloat32(i * 4, n, true)); v.setInt32(20, 1, true); v.setInt32(24, 0, true); }
const ink = text('#C02050'), label = text('Brush');
x.qd_photo_stroke_begin(doc, 0, brush, ink, 20, 80, .4, 0, 0); x.qd_photo_stroke_to(doc, 90, 20, 1); x.qd_photo_stroke_to(doc, 140, 85, .7); x.qd_photo_stroke_end(doc, label); compare('stroke');
for (const [name, args] of JSON.parse(readFileSync(new URL('scene.json', import.meta.url)))) { run(name, args); compare(name); }
console.log(`${steps} document steps, ${steps * VN} bytes: ${off} differ from the desktop build, by at most ${worst}`);
if (at !== desktop.length) { console.log('the desktop build drew a different number of steps'); process.exit(1); }
if (most > 0 || worst > 1) process.exit(1);
