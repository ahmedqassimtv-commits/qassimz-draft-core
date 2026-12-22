// Runs the scene of web/test_native.cpp in photo.wasm and compares every byte with the desktop build's.
//   python3 web/build.py --native && node web/test.mjs
import { execFileSync } from 'node:child_process';
import { readFileSync } from 'node:fs';
const dist = new URL('./dist/', import.meta.url), W = 96, H = 64, MODES = 28, N = W * H * 4;
const desktop = execFileSync(new URL('photo-native', dist).pathname, { maxBuffer: 1 << 28 });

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
if (most > 0) process.exit(1);
