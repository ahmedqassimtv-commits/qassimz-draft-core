# The render path: what paints, what renders, and what CI proves

Three layers, three answers, and it is easy to mix them up in conversation. This page is the state of the tree, so the
next time the question comes up it is answered by reading rather than by remembering.

## The interface is painted with Direct2D

`draftui/src/Canvas_win.cpp` creates a Direct2D factory, a `CreateHwndRenderTarget` for the window
(`D2D1_RENDER_TARGET_TYPE_DEFAULT`, ClearType on, because greyscale antialiasing on a dark background made every label
look blurred) and a WIC-bitmap render target for off-screen canvases (`D2D1_RENDER_TARGET_TYPE_SOFTWARE`, greyscale
because the bitmap has alpha and ClearType cannot be used there). Text is DirectWrite 5. `draftui/CMakeLists.txt` links
`d2d1`, `dwrite`, `windowscodecs`.

Rendered frames reach the interface as bitmaps: the program monitor and the multicam view call `m_c->drawImage(...)`
with the frame's RGBA (`apps/filmdraft-2027/ui/Modes.cpp`, `Multicam.cpp`, `ColorAudio.cpp`).

There is no Direct3D device code in the application. The one D3D11 program in the tree is
`qcore/apps/spike-dcomp-webview`, a DirectComposition webview spike that ships nothing. Direct2D is itself accelerated
over Direct3D by Windows, which is why "we render with Direct3D" sounds right and is not what the code says.

## The engine renders with Vulkan, and with the CPU

`engine/include/qd/render/Renderer.h`:

```
enum class RenderBackend { Auto, Cpu, Gpu };
```

`Auto` means "GPU when a device exists, else CPU". The GPU path is Vulkan on every platform, Windows included:
`engine/src/gpu/VulkanDevice.cpp`, compute shaders in `engine/shaders/*.comp` compiled by `glslangValidator`, and
`GpuStub.cpp` when the build has no Vulkan. `Renderer::renderFrame` (engine/src/render/Renderer.cpp) tries the GPU
first under `Auto`, and on a GPU failure logs `GPU render failed (...), falling back to CPU` and renders that frame on
the CPU instead.

The CPU path is a full renderer and it is the reference the GPU path is measured against, not a stub: background fill,
per-track clip layers decoded and effects applied on the CPU (`engine/src/effects/`), adjustment clips through
`applyAdjustmentCpu`, and `ops::composite` for opacity and blend modes. `tests/test_gpu.cpp` runs every blend mode,
blur, colour adjust, mix and fill on both sides and requires agreement to 1e-4; `test_effects` does the same for every
effect. The choice is also the user's: Preferences > Graphics > Renderer offers Automatic, Software only and GPU
(`apps/filmdraft-2027/ui/PrefsPages.cpp`), which calls `qd_render_set_backend` with 0/1/2
(`sdk/src/draft_api.cpp`).

## Skia is in the tree and is not in this path

Every Skia reference is in qcore, behind `option(QASSIMZ_WITH_SKIA ... OFF)` (`qcore/CMakeLists.txt`), and what it
builds when switched on is a link smoke against pinned prebuilt artifacts. It is a future direction, not something the
editor paints through today.

## How Premiere and Resolve do it

Neither uses Vulkan or Direct3D for effects processing. Both choose one vendor compute API per machine:

- **Premiere** exposes its renderer as "Mercury Playback Engine GPU Acceleration (OpenCL/CUDA/Metal)": CUDA on NVIDIA,
  OpenCL on AMD and Intel, Metal on macOS (Adobe help, "GPU Accelerated Rendering & Hardware Encoding/Decoding", last
  updated 16 May 2023). Adobe's current Mercury page likewise requires CUDA on NVIDIA cards.
- **DaVinci Resolve** makes it a setting: "GPU processing mode: Lets you set DaVinci Resolve to use the OpenCL, CUDA,
  or Metal GPU computing APIs for doing effects processing", with the manual's own recommendation - Metal on macOS,
  OpenCL for AMD on Windows and Linux, CUDA for NVIDIA (Resolve 21 reference manual, chapter 4, System and User
  Preferences).

That shape - an abstraction over three vendor APIs rather than one graphics API - is the older one, and it is where
Resolve's reputation for being quicker on NVIDIA comes from: CUDA is the best-supported of the three and it is the one
NVIDIA gets.

Vulkan compute is the modern replacement for what OpenCL does in that list: one API that reaches AMD, NVIDIA and Intel
alike, which is why this engine has one path and not three. That is a record of the industry shape, not an argument for
a rewrite.

## What CI actually exercises

- **Linux, "GPU on lavapipe"**: builds with `libvulkan-dev` and `mesa-vulkan-drivers`, and gets a real device -
  `GPU: llvmpipe (LLVM 20.1.2, 256 bits) (Software, Vulkan 1.4, 15983 MB, zero-copy memory)`. Lavapipe is a software
  Vulkan implementation, so the Vulkan path executes there and its output is compared with the CPU path pixel by
  pixel.
- **Windows, "Vulkan on"**: installs the Vulkan SDK, fails the job unless configure printed
  `Vulkan GPU backend enabled`, compiles the Vulkan path with MSVC and runs the suite - but a hosted runner has no GPU
  and no Vulkan driver, so the device tests print `(no GPU/driver available - skipped)`. Green there means the path
  **compiles**, not that it runs. The job writes that sentence into its own run summary, so a green tick cannot be read
  as more than it is.
- **The owner's machine** is where the Vulkan path runs against real hardware, with `dxva2` hardware decode beside it.

The honest summary: the Vulkan path is executed in CI on Linux against a software Vulkan implementation, compiled on
Windows without a device, and confirmed on real hardware only by running the program.
