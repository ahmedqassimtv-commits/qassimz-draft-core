# Linear (shazeus/linear) - vendored core

Upstream: <https://github.com/shazeus/linear> - "Linear", a technical-overlay effect for After Effects and
Premiere Pro. Version 0.1.0. MIT licence, reproduced in `LICENSE` beside this file.

This directory is upstream's dependency-free core, vendored unmodified. The algorithms are upstream's; nothing in
`include/linear/` or `src/` was edited, so a later upstream release can be diffed against it.

## What is here

- `include/linear/*.h` and `src/*.cpp` - upstream `core/`, except the three files listed below.
- `LICENSE` - upstream's MIT licence text, unchanged.

Provenance: the source came from the `linear-main` archive the owner supplied on 21 December 2026
(SHA-256 `a6b8697758154fa9e2cb66b59f2b3b72a7bb82b2eeaaee6e5ee1e3cc89f46787`).

## What is not vendored, and why

| Upstream file | Left out because |
|---|---|
| `plugin/PluginEntry.cpp`, `PluginEntry.h`, `LinearPiPL.r.in`, `LabelEditorWin.cpp/.h` | Adobe SDK glue (PiPL resource, AEGP/PF suites, Windows label editor). This port replaces it with the engine's own effect contract; none of it compiles without Adobe's SDK, and its licence is not ours to carry. |
| `core/src/Host.cpp`, `core/include/linear/Host.h` | `chooseRenderPath` maps After Effects/Premiere host capabilities to a render path. The host here is Draft Core, which declares its needs through `qd::fx::Effect::preRender` instead. |
| `core/src/TextRaster.cpp` | GDI text: the installed-font path measures and draws through `GetTextExtentPoint32`/`TextOut`. The declared seam (`include/linear/TextRaster.h`) is kept and implemented by `engine/src/fx/LinearText.cpp` on the engine's own text stack (`qd::text`, FreeType + HarfBuzz + FriBidi). |
| `tests/`, `benchmarks/`, `CMakeLists.txt`, `config/`, `docs/`, `scripts/` | Upstream's own build and suite. The core is built here by this directory's `CMakeLists.txt` as `qd_linear_core`, and proven by the engine's tests. |

`qd_linear_core` is a static library and is not part of the shipped C API: nothing about it is visible through
`sdk/include/qassimz/draft.h`.
