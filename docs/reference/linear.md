# Linear (shazeus/linear)

A technical-overlay effect: it finds things in a frame by colour and by motion, then draws boxes, markers, connection
lines, a measuring grid and labels over them. Written in C++17 for After Effects and Premiere. MIT licence, v0.1.0.

**Licence:** MIT. The licence text travels with the code at `engine/third_party/linear/LICENSE`.

**What we took.** Its core, which has no Adobe dependency: colour and motion detection, masks and morphology,
connected components, deterministic tracking, stabilisation, the drawing code, and the seam it declares for text.
Vendored unmodified into `engine/third_party/linear/` and built as its own target, `qd_linear_core`, so a later
upstream release can be diffed against it. `engine/third_party/linear/ATTRIBUTION.md` lists every file and what was
left out.

**What we did not take.** The Adobe glue (the plug-in entry point, the PiPL resource, the Windows label editor), the
code that maps After Effects and Premiere host capabilities onto a render path, its GDI text rasteriser, and its own
build, tests and benchmarks. Our text path replaces the rasteriser: the seam stays, the implementation is `qd::text`.

**How it behaves on real footage.** On two real football frames (1920x1080, 0.1 s apart) motion detection found 56
regions and boxed the players - including the goalkeeper, cleanly - and also boxed the floodlights, the advertising
boards, patches of crowd and segments of the pitch line. On a synthetic moving test pattern it boxed the moving
pattern, which is correct and useless. Colour detection, on a frame of saturated colour bars, boxed whole colour
bands. The effect is therefore working in kind and not yet shippable as an overlay; the options for turning motion
proposals into player regions are written down in [../EFFECT_LINEAR_FILTERS.md](../EFFECT_LINEAR_FILTERS.md), with
the pictures as the evidence.

The football frames are not in this repository: they are frames from a CC0 clip on Wikimedia Commons (Latvia v
Gibraltar), and the durable copy of the two frames used is in the harness archive the effect lane sent to main
(`frames/match-frame-a.png` and `frames/match-frame-b.png`), with the run instructions beside it.
