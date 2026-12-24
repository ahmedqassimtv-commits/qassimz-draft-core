# qcore duplication inventory

**Read-only inventory, 20 December 2026.** Nothing in this document deletes or moves anything. It answers one
question for each of the 26 sections under `qcore/engine/`: is it used by the program, duplicated somewhere else in
the tree, or dead? Deletion is a separate pull request, approved after this one is read.

The question matters because `qcore/` arrived whole from `qassimz-core` on 15 December 2026 (`qcore/MERGED.md`) and
the engine it was merged into already had its own implementations of several of the same things: text shaping, audio
mixing, rendering, frame handling, project documents, and interchange formats. Both sides build and both sides are
tested, so a green CI run says nothing about which copy the program actually uses.

## How each verdict was reached

Three checks, per section, from the tree at `main` (`37f958e`):

1. **Who links it.** Every `target_link_libraries` in every `CMakeLists.txt`, to see whether anything other than the
   section's own test binary names it.
2. **Who calls it.** Every `.cpp`/`.h` outside `qcore/engine/<section>/` searched for the section's namespace
   (`qcore::storage::`, or an alias such as `namespace st = qcore::storage;`), and the symbols found recorded below.
3. **What the engine already has.** The `engine/src/` directory that does the same job, with its size, to separate
   "duplicated" from "dead but unique".

Reproduce with:

```bash
grep -rn 'qcore-storage' --include=CMakeLists.txt .                  # who links it
grep -rn 'qcore::storage\|= qcore::storage' --include=*.cpp --include=*.h engine apps sdk tests
find engine/src/audio -name '*.cpp' | xargs wc -l                    # the engine's own copy
```

"Lines" is the section's sources plus its public headers, measured with `find … | xargs wc -l`; the engine counterpart figures are `engine/src/<dir>` only. Tests are counted separately because
every section has a Google Test suite and those numbers say nothing about whether the program uses the section.

## The table

| # | Section | Lines | Called from outside `qcore/` | Engine counterpart | Verdict |
|---|---|---|---|---|---|
| 1 | `qcore-app` | 435 | `engine/src/hub/Hub.cpp` (`app_registry`, `app_status`, `resolve_app_paths`), `engine/src/hub/SuiteManifest.cpp` | none: `engine/src/hub` is the caller, not a copy | **in use** |
| 2 | `qcore-audio` | 712 | nothing | `engine/src/audio/` — `AudioBuffer.cpp`, `AudioEffects.cpp`, `Loudness.cpp`, `TimeRemap.cpp` (1,182) | **dead, duplicated** |
| 3 | `qcore-base` | 1,189 | every qcore module; `engine/src/account/Account.cpp` (`qcore::result`, `qcore::error`) | `engine/include/qd/core/` has its own `Result`/`Error`; the two types coexist and the engine uses both | **in use, two competing result types** |
| 4 | `qcore-codec` | 255 | nothing | `engine/src/media/ffmpeg/` — `FFmpegReader.cpp`, `FFmpegWriter.cpp`, `FFmpegHw.cpp` | **dead, duplicated** |
| 5 | `qcore-color` | 1,929 | `qcore-image` (`evaluator`, `encode`) and `qcore-plugin` (`builtins.cpp`, 11 references); the engine reaches it through `qcore-plugin` | `engine/src/color/ColorManagement.cpp` (267) | **in use through another section, duplicated** |
| 6 | `qcore-diagnostics` | 1,055 | `sdk/src/draft_api.cpp` (`crash_handler_options`, `install_crash_handler`, `uninstall_crash_handler`) | none | **in use** |
| 7 | `qcore-doc` | 1,423 | nothing | `engine/src/timeline/` undo stack (`Timeline`, `EditOps`) | **dead, duplicated** |
| 8 | `qcore-fonts` | 1,106 | `qcore/apps/fontdraft` only (`fonts_activation.cpp`, `fonts_bridge.cpp`, `main.cpp`) — FontDraft is a Windows-only side app, not the editing program | `engine/src/text/` uses fontconfig/DirectWrite (`FontLocator*`) | **used by a side app, duplicated** |
| 9 | `qcore-gpu` | 235 | nothing | `engine/src/gpu/` — `VulkanDevice.cpp`, `GpuOps.cpp` (883) | **dead, duplicated** |
| 10 | `qcore-host` | 15,159 | `engine/src/media/MediaSandbox.cpp` (`worker_supervisor`, `worker_supervisor_options`, `worker_state`) | none | **in use (Windows)** |
| 11 | `qcore-image` | 14,549 | `engine/src/media/StillImage.cpp` and `engine/include/qd/media/StillImage.h` (`decode`, `identify_format`, `decoded_image`, `pixel_buffer`) | `engine/src/image/` is image *operations* (`Image.cpp`, `ImageOps.cpp`), not readers | **in use** |
| 12 | `qcore-interchange` | 7,881 | `engine/src/interop/Interchange.cpp` — but only `read_prproj`, `kTicksPerSecond`, `kMaxPrprojUncompressedBytes` | `engine/src/interop/Interchange.cpp` implements FCP7 XML, FCPXML, EDL, OTIO and `.qdproj` itself (3,420), while `qcore-interchange/src` has `xmeml_fcpxml.cpp`, `otio_edl_fcproj.cpp`, `qdproj.cpp`, `timeline_edits.cpp` for the same formats | **in use for `.prproj` only; the other formats are implemented twice** |
| 13 | `qcore-ipc` | 4,826 | `engine/src/media/MediaSandbox.cpp` (`parse_first_frame_reply`, `kFirstFrameMaxInput`, `errors`) and `qcore-host` | none | **in use (Windows)** |
| 14 | `qcore-json` | 903 | `qcore-metadata`, `qcore-interchange`, `qcore-storage`, `qcore-host` | `engine/src/core/Json.cpp` is the engine's own JSON | **in use through other sections, duplicated** |
| 15 | `qcore-livelink` | 209 | nothing | `engine/include/qd/project/Project.h:234` and `engine/src/render/Renderer.cpp` (Draft Link) | **dead, duplicated** |
| 16 | `qcore-logging` | 1,220 | `qcore-host`, `qcore-storage`, `qcore-security`, `qcore-image`, `qcore-plugin`, `qcore-doc` | `engine/src/core/Log.cpp` is the engine's own logger | **in use through other sections, duplicated** |
| 17 | `qcore-media` | 1,431 | `qcore-interchange` (`model.hpp`) and `qcore-video` — frame and time types | `engine/include/qd/media/Media.h`, `engine/src/media/` (4,051) | **in use as shared types, duplicated** |
| 18 | `qcore-metadata` | 352 | `engine/src/media/StillImage.cpp` (`xmp_packet`, `is_valid_xmp_key`, `parse_color_label`), `engine/include/qd/media/Media.h` | none | **in use** |
| 19 | `qcore-plugin` | 2,750 | `engine/src/plugins/Plugins.cpp` (`plugin_registry`, `load_record`, `aex`) | `engine/src/plugins/` is the host side (`Plugins.cpp`, `Aex.cpp`), not a copy of the ABI | **in use** |
| 20 | `qcore-project` | 848 | `qcore-interchange` (`prproj_model.hpp`, `prproj.cpp`) — property and class-id types | `engine/src/project/` (2,567) — `Project.cpp`, `Package.cpp`, `Recovery.cpp` | **in use as shared types, duplicated** |
| 21 | `qcore-render` | 262 | nothing | `engine/src/render/` — `Renderer.cpp`, `RenderCache.cpp`, `Analysis.cpp` (1,701) | **dead, duplicated** |
| 22 | `qcore-security` | 5,303 | `engine/src/account/Account.cpp` (`verify_session_payload`, `sha256`, `rollback_guard`), `engine/src/media/MediaSandbox.cpp` (`open_file_no_reparse`, `secure_data_directory`) | none | **in use** |
| 23 | `qcore-storage` | 5,530 | `engine/src/core/SafeFile.cpp` (`write_file_atomic`, `cleanup_orphan_temps`), `engine/src/project/Recovery.cpp` (`recovery_journal`), `engine/src/media/MediaSandbox.cpp` (`persistent_rollback_guard`) | none: `engine/src/project/Package.cpp` writes the `.qd*` format, which is a different job | **in use** |
| 24 | `qcore-text` | 414 | nothing | `engine/src/text/Text.cpp` — HarfBuzz shaping, FreeType, bidi (706) | **dead, duplicated** |
| 25 | `qcore-vector` | 283 | nothing | none found: the engine has no path geometry module | **dead, no duplicate** |
| 26 | `qcore-video` | 2,102 | nothing | `engine/src/media/` and `engine/src/gpu/` hold frames, pools and the decode seam | **dead, duplicated** |

## What the table says

- **11 sections are in use** by the program: `qcore-app`, `qcore-base`, `qcore-diagnostics`, `qcore-host`,
  `qcore-image`, `qcore-interchange` (for `.prproj`), `qcore-ipc`, `qcore-metadata`, `qcore-plugin`,
  `qcore-security`, `qcore-storage`. Deleting any of them breaks the build or the product.
- **6 more are used only through another section**: `qcore-color`, `qcore-json`, `qcore-logging`, `qcore-media`,
  `qcore-project`, and `qcore-fonts` (through FontDraft). They cannot be removed on their own either; what can be
  removed is the duplicate on the engine side, or the dependency, and that is a design decision per section.
- **9 sections are dead**: `qcore-audio`, `qcore-codec`, `qcore-doc`, `qcore-gpu`, `qcore-livelink`,
  `qcore-render`, `qcore-text`, `qcore-vector`, `qcore-video`. Nothing outside their own tests names them. Eight of
  the nine are duplicated by an engine subsystem that does the same job and is what the program actually runs;
  `qcore-vector` is the exception — it has no engine counterpart, it simply has no caller.
- **The largest single duplication is the interchange formats.** `qcore-interchange` is 7,881 lines and the engine
  uses one function out of it (`read_prproj`), while the engine's own `Interchange.cpp` writes and reads FCP7 XML,
  FCPXML, EDL and OTIO itself. Two implementations of the same four formats, both tested, is the most expensive
  place to be wrong: an export that disagrees between them is a file that opens differently depending on which path
  produced it.
- **Two JSON implementations and two loggers** (`engine/src/core/Json.cpp` and `Log.cpp` against `qcore-json` and
  `qcore-logging`) is the cheapest duplication to leave alone and the easiest to make permanent by accident.

## The deferred merges

`README.md` calls stage 6 of the qassimz-core merge "deferred: the qcore sections here are foundation pieces, and the
engine has the full version". The table says what that means in practice: audio, text and fonts are exactly the three
sections with no caller in the program, and their engine counterparts are the ones in use. Nothing about that has
changed since the README was written, and the README now says so with the file names attached.

`qcore/MERGED.md` ends with "then fold duplicated modules into one". This inventory is the list that sentence needs.
It is not a plan: the order, and whether a duplicate should be deleted or kept, is a decision for the owner.

## If a deletion pull request follows

Not proposed here, and not started. The shape it would have to take, from the table:

1. **The nine dead sections** are the only ones that can go without touching a call site. Eight of them are a
   library plus its test suite; removing them removes their counts from `.github/expected_counts.json`, which is a
   main-only edit (`docs/CI.md`) and therefore a drop the count gate has to be told about with a `reason`.
2. **`qcore-vector` needs a decision first**: nothing calls it, but nothing replaces it either, and it is the only
   copy of path geometry in the tree.
3. **The interchange duplication is not a deletion.** Collapsing the two implementations is a change to the export
   path of every format the program writes, and it belongs to whoever owns that lane, with the tests moved rather
   than dropped.

## Method notes

- "Called from outside `qcore/`" means `engine/`, `apps/`, `draftui/`, `sdk/`, `tests/`, `tools/` and `fuzz/`.
  Calls from one qcore section into another are recorded in the same column when they are what makes the section
  reachable at all (for example `qcore-color` through `qcore-plugin`).
- All 26 sections build on every platform, including the dead ones: `qcore/CMakeLists.txt` adds every
  `engine/qcore-*` directory unconditionally, and each section's Google Test suite runs under `ctest` on Linux,
  Windows and ThreadSanitizer. Dead therefore means "no product caller", not "not compiled" — a green run does not
  contradict any verdict here.
- The Windows-only pieces (`qcore-host`, `qcore-ipc`, `qcore/apps/*`) are called from `engine/src/media/MediaSandbox.cpp`,
  which the engine links only on Windows (`CMakeLists.txt`, the `if(WIN32)` block). On Linux those sections are
  built and tested and never reached.
