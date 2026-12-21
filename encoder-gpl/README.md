# encoder-gpl - the separate process that encodes H.264 and H.265

This folder is a **separate program**, not part of the engine.

- **What it is**: `draft-gpl-encoder`, a small command-line process that reads raw frames on stdin and writes one
  video file. The engine renders frames and pipes them here.
- **Why it is GPL**: it encodes H.264 with **libx264** and H.265 with **libx265**. Those two are GPL-2.0-or-later, and
  linking them makes this program GPL. It links an FFmpeg built with `--enable-gpl --enable-libx264 --enable-libx265`.
- **Why it is a separate process**: the engine ships under the LGPL. The owner's decision of 2026-12-12
  (`docs/adr/ADR-001-codec-boundary.md`) keeps every GPL component out of the engine's link graph, so the GPL encoders
  live here and talk to the engine over a pipe. The engine's build never adds this folder, and
  `tools/ci/check_encoder_boundary.py` proves that from the build graph instead of trusting it. Where this process is
  absent, the engine still exports H.264 through OpenH264 and says in the interface that the quality control cannot
  do anything with that encoder.
- **Hidden in the interface**: the process is an implementation detail. A person picks "H.264" or "H.265"; whether the
  frame goes to OpenH264 or to this process is the program's business.

## The obligation this folder carries

This repository is **public today**, so the GPL source of this program is published simply by being here. That
satisfies the licence while the repository stays public.

The owner plans to make the repository **private before shipping**. If that happens, the source in this folder must
live somewhere **public** - a separate public repository, a published source archive, or an offer of source alongside
the binary, as GPL-2.0 section 3 requires - or the GPL obligation is broken.

Recorded here on **2026-12-19** so it cannot be lost: the day this repository becomes private is the day this folder
has to be published somewhere else, and that is a release step, not a detail.

## Build

    cmake -S encoder-gpl -B build/encoder-gpl
    cmake --build build/encoder-gpl

It needs an FFmpeg development install configured with the two GPL encoders (`pkg-config libavformat libavcodec
libavutil libswscale`). Check what a build can do with:

    build/encoder-gpl/draft-gpl-encoder --probe
    # {"version":1,"encoders":{"libx264":true,"libx265":true}}

## How this is tested

Two different jobs, on purpose:

- **Every pull request** runs `tools/ci/check_encoder_boundary.py` in the Gates job. It proves from the build files
  that the engine never builds, links, depends on or includes this folder, and that no build file links x264/x265 or
  asks FFmpeg for `--enable-gpl`. That is what protects `main`, and it needs no GPL FFmpeg.
- **Weekly, and on demand**, `.github/workflows/encoder-gpl.yml` builds this process against a GPL FFmpeg and runs
  `encoder-gpl/tests/prove-quality.py`: the same clip at CRF 16 and CRF 26 for both H.264 and H.265, each read back by
  ffprobe and decoded, failing if a quality stops changing the file or the better quality stops writing more. It is
  deliberately **not** a required check and does not run on pull requests: building a GPL FFmpeg on every push costs
  minutes and bandwidth for a folder that changes a few times a year, and a green boundary gate is what a merge needs.

## The pipe

`PROTOCOL.md` has the details; the shape is: one JSON header line on stdin, then raw RGBA8 frames until the pipe
closes. The process writes the whole file itself, so no GPL code is needed on the engine's side of the pipe, and it
reports one JSON line per event on stdout.

## Licence

GPL-2.0-or-later, because of libx264 and libx265. The full text is in `LICENSE` next to this file. Everything in this
folder is covered by it; nothing outside this folder is.
