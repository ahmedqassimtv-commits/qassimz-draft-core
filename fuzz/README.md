# Fuzz targets

Each `fuzz_<reader>.cpp` gives one reader of files made by someone else bytes it never expected. A reader may
refuse anything; it may never crash, read or write out of bounds, hit undefined behaviour, leak, hang or ask for
absurd memory.

| Target | Reader |
| --- | --- |
| `fuzz-fcp7` | Premiere / Final Cut 7 XML |
| `fuzz-fcpxml` | Final Cut Pro X FCPXML |
| `fuzz-edl` | CMX 3600 EDL |
| `fuzz-otio` | OpenTimelineIO JSON |
| `fuzz-prproj` | Premiere project XML |
| `fuzz-package` | Draft packages (.qdmovie and the other documents) |
| `fuzz-psd` | Photoshop documents |
| `fuzz-cube` | .cube colour LUTs |
| `fuzz-abr` | Photoshop brush files |
| `fuzz-psdtext` | the type layers of Photoshop documents |
| `fuzz-plugins` | what a Photoshop filter plug-in file (.8bf) says of itself |
| `fuzz-json` | the engine's JSON parser |
| `fuzz-framecodec` | the render cache's frame codec |

## Build and run (clang)

```bash
CC=clang CXX=clang++ cmake -S . -B build-fuzz -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DQD_FUZZERS=ON \
  -DQD_WITH_GPU=OFF -DQD_QCORE_TESTS=OFF -DQD_BUILD_TESTS=OFF -DQD_BUILD_APPS=OFF \
  "-DCMAKE_CXX_FLAGS=-fsanitize=fuzzer-no-link,address,undefined" "-DCMAKE_C_FLAGS=-fsanitize=fuzzer-no-link,address,undefined"
cmake --build build-fuzz
tools/ci/run_fuzzers.sh build-fuzz 600        # every target, 10 minutes each
```

`corpus/<name>/` holds one small valid seed per reader. Runs grow their own corpus in a temporary folder; it is not
kept in the repository. CI runs every target for 60 s on each pull request.

## When a target finds something

The input is saved as `fuzz-out/<name>-crash-…` (or `-oom-`, `-timeout-`). Fix the reader, then add the input byte
for byte to `tests/test_fuzz_regressions.cpp` with one line saying what it did, so `qd-tests` keeps it fixed.
