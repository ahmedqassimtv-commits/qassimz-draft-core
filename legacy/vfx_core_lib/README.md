# vfx_core_lib v5.0.0

A standalone C++17 library for video and VFX work: image compositing, keyframing, colour
management, optical flow, 2D tracking, particles and audio DSP. No external dependencies.

62 files: 29 public headers in `include/vfx/`, 27 implementation files in `src/`, 3 shader
sources in `shaders/`, `CMakeLists.txt`, this README, and one test suite in `tests/`.

## Build and test

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

The test suite runs 412 checks in 24 groups. Each check compares a measured pixel, centroid,
flow vector or sample value against a computed expectation.

## What it does

All processing is CPU code and works in the default build: compositing with blend modes and
feathered rectangle and ellipse masks, keyframes (linear, hold, bezier) with expressions, a
parallel multi-frame renderer with an LRU frame cache, colour management (sRGB, Rec709, PQ,
HLG, ACEScg, `.cube` 3D LUTs), blur and sharpen, keying, stylize, distort, transitions,
extended effects, grain, stereo 3D, focus hunting, a particle system, audio DSP (biquad EQ,
delay, reverb, flanger, compressor, tone generator), rotoscoping, inpainting, dense optical
flow, 2D feature tracking, stabilisation, a planar tracker, and a point motion tracker that
follows picked points with position, scale and rotation, exports them as keyframed tracks and
pins a target to a track so it follows the motion.

## What it does not do

- **No GPU dispatch.** `gpu_foundation` detects the machine and reports `CpuFallback`. Every
  effect in `gpu_effects_pipeline` runs on the CPU. The CUDA, OpenCL and HLSL sources in
  `shaders/` are never compiled, loaded or launched by anything here. The `VFX_ENABLE_D3D12`,
  `VFX_ENABLE_CUDA` and `VFX_ENABLE_OPENCL` CMake options exist, but turning one on does not
  add a backend. On Windows, `VFX_ENABLE_D3D12` compiles the adapter detection, which names the
  adapter it found (`DirectX 12: <adapter name>`) and then releases the device, because no
  kernel is dispatched through it. On any other host, `VFX_ENABLE_D3D12` and
  `VFX_ENABLE_DIRECTML` stop the configure step with a message saying what is missing instead of
  failing later on a header. The `GpuBackend` tests assert that a requested backend never leaves
  a device name the context does not hold, and that `dispatch2D` visits every pixel exactly once.
  On hosts without the Windows SDK the detection code is also compiled against a stub DXGI/D3D12
  surface (`tests/d3d12_stub`) and driven through a failing factory, a failed enumeration, a
  software-only adapter and a hardware adapter, so the branch runs here instead of only existing.
  What that proves is the code path, its failure handling and what the context reports, on a stub
  that answers with the same values the real API does. What it does not prove is a DirectX 12
  call on real hardware: nothing here has been run against a Windows GPU, no compute is
  dispatched on one, and `activeBackend` stays `CpuFallback` on every host. Do not read the
  D3D12 option as working GPU compute.
- **AI inference needs ONNX Runtime and a model.** `ai_inference_onnx` is wired to ONNX
  Runtime 1.20.1 (`-DVFX_ENABLE_ONNXRUNTIME=ON -DONNXRUNTIME_ROOT=<extracted release>`), CPU
  execution provider. The repository ships one model, `models/u2netp.onnx` (U^2-Net small, Apache-2.0
  weights, 4.4 MB): input `[1,3,320,320]`, output `[1,1,320,320]`, about 0.9 s per frame on
  CPU. Without the runtime or without a loaded model, segmentation returns an empty matte,
  object detection returns no boxes, and inpainting uses the non-ML fill. Asking for
  `ExecutionProvider::CUDA` or `DirectML` does not relabel the engine: `info()` reports the
  provider the loaded session actually has, so a CUDA request in a build that never attaches it
  reports the CPU with the reason, and a DirectML provider that fails to attach reports the CPU
  with the runtime's error instead of claiming a GPU.
- **The 3D tracker needs a calibrated lens.** `camera_tracker_3d` tracks 2D features, solves a
  relative pose per frame pair (essential matrix for a moving camera, homography for a pan),
  composes the trajectory, triangulates the tracks and refines points and poses against the
  reprojection error. It refuses to run without a focal length (`focalLengthPx` or
  `specifiedHorizontalFovDeg`) instead of guessing one. A monocular solve has no metric scale:
  positions are in units where the first inter-frame baseline is 1.0. A pure pan has no depth
  to recover, so it returns the rotations and no 3D points.
- **The point tracker follows a similarity, not a surface.** Each point is matched against its
  own reference patch for position, scale and rotation; a target pinned to a track can take
  perspective from the four nearest tracks (`TrackerTarget::usePlaneHomography`), but one
  point's own motion is a similarity. When a patch stops correlating with the reference, the
  sample is reported invalid instead of carrying the last position forward, and the frames
  after it stay invalid until the patch matches again.
- **Compositor masks are evaluated in layer space**, so a mask does not follow a transformed
  layer.
- **`add_grain`'s per-channel size parameters are accepted and ignored.**

