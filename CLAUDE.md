# FilmDraft Pro 2027 / Draft Core: notes for working in this repo

Closed-source C++20 engine for the 19 Draft programs (FilmDraft Pro 2027, MotionDraft Pro, FotoDraft, AudioDraft
and the rest, listed in README.md) and for Draft Space, the program that installs, updates and launches them. The settled
names, and the old names they replace, are in README.md ("أسماء البرامج"). The owner writes in Egyptian Arabic;
reply in Arabic.

## Build and test
```bash
cmake -S . -B build -G Ninja && cmake --build build
./build/qd-tests              # all tests (must stay at 0 failed)
./build/qd-tests playback     # tests whose name contains "playback"
```
ThreadSanitizer: see README ("الاختبارات"); `tests/tsan.supp` only silences FFmpeg-internal false positives.

## Layout
- `engine/include/qd/*`, `engine/src/*` — the engine (namespace `qd`), built as static `qd_core`.
- `sdk/` — the only public surface: C ABI `qd_*` in `sdk/include/qassimz/draft.h`, shipped as `DraftCore.dll` (hidden symbols).
- `apps/qdraft_cli` — CLI that uses only the C API. `tests/` — custom runner (`tests/test_main.cpp`).
- `engine/shaders/` — GLSL compute → SPIR-V at build time. `ui/` — HTML splash/panels. `website/` — draft.qassimz.com (parked).
- `docs/` — architecture, Adobe compatibility map, roadmap.
- `qcore/` — the 26 modules merged from qassimz-core (namespace `qcore`), each with its Google Test suite
  (`ctest --test-dir build/qcore`); see `qcore/MERGED.md`. Changes under `qcore/engine` add an entry to
  `qcore/docs/ENGINE_CHANGE_REGISTER.md`, as they did in qassimz-core. `qcore/.github` holds its original
  gate scripts (the worker build runs `stage_worker_ffmpeg.ps1` from there); only the root `.github` runs on GitHub.
- Isolated media decoding (`qd::MediaSandbox`, `qd_sandbox_*`, Windows): the qcore worker keeps its full production
  posture (digest-pinned binary, AppContainer, pinned codecs, one-file capabilities). Never relax it to make a test pass.

## C++ practice (owner's standing rule)
Follow the cpp-pro / expert C++ guidance: modern C++20, C++ Core Guidelines, RAII and explicit ownership
(`unique_ptr`/`shared_ptr`/`weak_ptr`), Rule of Zero/Three/Five, const-correctness and `constexpr`, STL algorithms and
ranges over raw loops, RAII locks, move semantics, one error-handling contract (`qd::Result` / `qcore::result`),
tests for every change, ASan/TSan clean, measure before optimizing, clear module boundaries, small safe refactors
with characterization tests for legacy code. Project skills live in `.claude/skills/` (see its README).

## Rules that keep the engine exact
- CPU and GPU paths must match (tests compare them); any new kernel needs a CPU mirror and a test.
- RenderContext width/height = authoring size; images are produced at outWidth()/outHeight();
  every pixel-unit parameter goes through `Node::px` / `pxv`. `test_preview.cpp` enforces this for all nodes.
- Timeline edits go through `Editor` / `UndoStack` (they take `Project::lock` exclusively); renders on
  background threads take it shared.
- Time is exact `Rational`; never accumulate floating-point seconds.
- `qassimz-core` (github.com/ahmedqassimtv-commits/qassimz-core, same owner) is being merged into Draft Core: port
  its modules here with their tests, adapted to this engine's types (`qd::`, `Result`). Draft Core is the one engine;
  `qassimz-core` is a source, not a second engine to keep alive.
- Never copy code from third-party projects whose licence does not allow it; never use Adobe logos/assets.
- Licences: FFmpeg and FriBidi are LGPL → dynamic linking only; libx264 is GPL → not for commercial builds.
- Names: the settled display names are in README.md ("أسماء البرامج"), and the program this repo builds is
  FilmDraft Pro 2027. Display names change; identifiers do not. Folder and file names, CMake targets, app ids,
  ProgIDs, file extensions, executable names and register row ids keep their old spelling even where it contains
  an old product name (for example `apps/filmdraft-2027`, `filmcraft` in the catalog, `md_tokens.json`).

## Workflow
Work on a branch per task, keep `qd-tests` and the qcore suites green, pin test counts in
`.github/expected_counts.json` (the count gate fails on any difference), open a PR (GitHub CI runs only on pull requests and on main).
Merge only when GitHub CI is fully green (read the raw logs of any failure) and the tests pass on the owner's
Windows machine; then report what changed, what is proven and what is not.
