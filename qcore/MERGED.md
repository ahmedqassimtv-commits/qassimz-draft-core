# qcore: qassimz-core inside Draft Core

This folder is the whole of `qassimz-core` (github.com/ahmedqassimtv-commits/qassimz-core, `main` at the merge
of PR #236, 15 December 2026), brought into Draft Core so the suite has one engine. Same owner, same build:

- `qcore/engine/qcore-*`: its 26 modules (storage, security, IPC + isolated worker, image readers, colour,
  interchange, plugin, livelink, metadata, vector, fonts, text, audio, media, project, doc, ...), unchanged.
- `qcore/apps`: its Windows host, the isolated decode worker, FontDraft and the smoke tools (built on Windows).
- `qcore/docs`: its documentation, including `ENGINE_CHANGE_REGISTER.md`, `THREAT_MODEL.md`, `LICENCE-NOTES.md`.
- `qcore/.github`: its original CI workflows and gate scripts, at the path its build expects (the worker build runs `.github/scripts/stage_worker_ffmpeg.ps1` to pin the codec libraries). GitHub reads workflows only from the repository root, so these do not run as workflows; their gates are being carried into the root CI.

What changed in moving it: every `CMAKE_SOURCE_DIR` / `CMAKE_BINARY_DIR` became `QCORE_SOURCE_DIR` /
`QCORE_BINARY_DIR` (the tree is now a subdirectory), and `cmake/shims/` maps its vcpkg package names onto the
system's libraries where vcpkg is not used (Linux CI). No source file changed.

Tests: every module keeps its Google Test suite; CI runs them with ctest and pins their count
(`.github/expected_counts.json`, `qcore_ctest_linux`), also under ThreadSanitizer.

Next (one PR each): wire these modules into the Draft Core engine and apps — crash-safe project saving and the
recovery journal (qcore-storage), decoding in the isolated worker (qcore-ipc + worker), image readers in import
(qcore-image), After Effects plug-in reading (qcore-plugin), then fold duplicated modules into one.
