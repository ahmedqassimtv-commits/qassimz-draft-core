# The Linear overlay harness

Two small programs that run the ported Linear effect outside the program, against frames on disk. They exist because
the effect had to be proven on real footage before it could be judged, and proving that inside the app would have
needed a UI, a project and a timeline that did not exist yet.

## What it proves, and what it does not

It proves things about **the effect**: that detection runs over a frame the engine hands over, that the overlay lands
in the rect the effect declared in `preRender`, that the content dependency does not move with the request, that the
label text comes out of `qd::text`, and what the effect does to a real 1920x1080 football frame. It runs the engine's
own sources, so the pixels are the engine's.

It proves nothing about **the program**: no window, no timeline, no project, no decode from a clip. A picture from
here is not a screenshot of FilmDraft Pro and must never be presented as one.

## The two programs

- `real-frame.cpp` - runs the effect over one frame, or over a pair with motion detection, and writes the overlay as
  a PPM. It prints the motion mask's peak, mean and pixel counts, the region count, and how many pixels the render
  changed. Usage: `./real-frame <current.ppm> <previous.ppm|-> <out.ppm>`; `-` means no reference frame, so colour
  detection runs instead.
- `runner.cpp` - the `main()` that runs `tests/test_fx_linear.cpp` without the repo's test runner. `linear-check`
  prints one line per test and `84 checks, 0 failed`, and writes the still-frame picture to
  `test-output/linear-overlay-still.ppm`.
- `shim/qd/core/Log.h` - a stand-in for the engine's `Log` header, which needs `<format>`. GCC 12 on Ubuntu 22.04 does
  not ship `<format>`, and that is the compiler this harness was built with; nothing in the engine depends on the
  shim, it is first on this harness's include path only.

## Building it

The box that ran it had no development packages for the text stack. They were fetched without root with
`apt-get download` and unpacked into `~/sysroot` (or `$SYSROOT`):

    libfreetype-dev libharfbuzz-dev libfribidi-dev libfontconfig-dev liblcms2-dev zlib1g-dev
    g++-12 libstdc++-12-dev gcc-12 cpp-12 libgcc-12-dev

GCC 12 specifically, for `<format>`. Then, from the repository root:

    sh tests/fx/linear-harness/build.sh
    LD_LIBRARY_PATH=$HOME/sysroot/usr/lib/x86_64-linux-gnu ./linear-check

`build.sh` holds the exact flags: `-std=c++20`, the include paths, the engine sources, and linking against the
system's runtime `.so` files rather than the static archives a dev package also ships.

## Regenerating the football frames

The frames are not committed: they are 2.3 MB of binary and they can be regenerated. They come from a CC0 clip on
Wikimedia Commons - Latvia v Gibraltar, the night match with the floodlights and the UEFA Nations League boards. Take
two frames 0.1 s apart, at 10.300 s and 10.400 s, and convert to PPM:

    ffmpeg -ss 10.300 -i <clip> -frames:v 1 -pix_fmt rgb24 match-frame-a.ppm
    ffmpeg -ss 10.400 -i <clip> -frames:v 1 -pix_fmt rgb24 match-frame-b.ppm
    ./real-frame match-frame-b.ppm match-frame-a.ppm match-motion.ppm

Note when reading the result: 0.1 s is two and a half frames at 25 fps, while the effect asks the host for the
previous frame. The pair is therefore harsher than the effect's real input, and the crowd and advertising boards
benefit from that.
