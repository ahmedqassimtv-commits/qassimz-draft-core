cmake_minimum_required(VERSION 3.16)
project(vfx_core_lib VERSION 5.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(VFX_ENABLE_D3D12  "Enable native DirectX 12 compute backend" OFF)
option(VFX_ENABLE_CUDA   "Enable native NVIDIA CUDA compute backend" OFF)
option(VFX_ENABLE_OPENCL "Enable native OpenCL compute backend" OFF)
option(VFX_ENABLE_ONNXRUNTIME "Enable ONNX Runtime AI inference (open-source models)" OFF)
option(VFX_ENABLE_DIRECTML    "Enable DirectML GPU execution provider for ONNX Runtime" OFF)

add_library(vfx_core STATIC
    src/encode_callback_bridge.cpp
    src/focus_hunting.cpp
    src/add_grain.cpp
    src/stereo_3d_glasses.cpp
    src/camera_tracker_3d.cpp
    src/color_correction.cpp
    src/blur_sharpen.cpp
    src/keying.cpp
    src/stylize.cpp
    src/distort.cpp
    src/generate_transitions.cpp
    src/compositor.cpp
    src/keyframe_engine.cpp
    src/mfr_scheduler.cpp
    src/color_management.cpp
    src/rotoscope.cpp
    src/planar_tracker.cpp
    src/point_tracker.cpp
    src/inpainting.cpp
    src/stabilizer.cpp
    src/optical_flow.cpp
    src/particle_system.cpp
    src/audio_dsp.cpp
    src/extended_effects.cpp
    src/gpu/gpu_foundation.cpp
    src/gpu/gpu_effects_pipeline.cpp
    src/ai/ai_inference_onnx.cpp
)

target_include_directories(vfx_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

if(VFX_ENABLE_D3D12)
    # DirectX 12 is a Windows API: without the Windows SDK this option would fail on
    # a missing d3d12.h far from the option that asked for it. Refuse it here, and say
    # what the CPU path already does.
    if(NOT WIN32)
        message(FATAL_ERROR
            "VFX_ENABLE_D3D12 needs a Windows host with the Windows SDK: d3d12.h, "
            "dxgi1_6.h and the d3d12/dxgi import libraries are not available on "
            "${CMAKE_SYSTEM_NAME}. Nothing in this library dispatches through D3D12 "
            "anyway - gpu_foundation detects an adapter and reports CpuFallback, and "
            "gpu_effects_pipeline runs every effect on the CPU - so build with "
            "-DVFX_ENABLE_D3D12=OFF (the default) to get that path. On Windows the "
            "option is useful: it compiles the adapter detection and the context names "
            "the DirectX 12 adapter it found.")
    endif()
    target_compile_definitions(vfx_core PUBLIC VFX_ENABLE_D3D12=1)
    target_link_libraries(vfx_core PUBLIC d3d12 dxgi)
endif()

if(VFX_ENABLE_CUDA)
    find_package(CUDAToolkit REQUIRED)
    target_compile_definitions(vfx_core PUBLIC VFX_ENABLE_CUDA=1)
    target_link_libraries(vfx_core PUBLIC CUDA::cudart)
endif()

if(VFX_ENABLE_OPENCL)
    find_package(OpenCL REQUIRED)
    target_compile_definitions(vfx_core PUBLIC VFX_ENABLE_OPENCL=1)
    target_link_libraries(vfx_core PUBLIC OpenCL::OpenCL)
endif()

if(VFX_ENABLE_ONNXRUNTIME)
    target_compile_definitions(vfx_core PUBLIC VFX_ENABLE_ONNXRUNTIME=1)
    if(VFX_ENABLE_DIRECTML)
        # The DirectML execution provider ships with the Windows build of ONNX Runtime
        # and needs dml_provider_factory.h, which the other builds do not have.
        if(NOT WIN32)
            message(FATAL_ERROR
                "VFX_ENABLE_DIRECTML needs a Windows host and a Windows build of ONNX "
                "Runtime (dml_provider_factory.h and DirectML.dll are not part of the "
                "Linux/macOS packages). Build with -DVFX_ENABLE_DIRECTML=OFF (the "
                "default) for the CPU execution provider, which is what this library "
                "uses and tests.")
        endif()
        target_compile_definitions(vfx_core PUBLIC VFX_ENABLE_DIRECTML=1)
    endif()
    # Point ONNXRUNTIME_ROOT at an extracted onnxruntime release directory
    # (the folder that holds include/ and lib/).
    if(ONNXRUNTIME_ROOT)
        target_include_directories(vfx_core PUBLIC ${ONNXRUNTIME_ROOT}/include)
        find_library(ONNXRUNTIME_LIB onnxruntime REQUIRED
                     PATHS ${ONNXRUNTIME_ROOT}/lib NO_DEFAULT_PATH)
    else()
        find_library(ONNXRUNTIME_LIB onnxruntime REQUIRED)
    endif()
    target_link_libraries(vfx_core PUBLIC ${ONNXRUNTIME_LIB})
endif()

if(MSVC)
    target_compile_options(vfx_core PRIVATE /W4 /O2)
else()
    target_compile_options(vfx_core PRIVATE -Wall -Wextra -O2)
endif()

enable_testing()
add_executable(vfx_core_tests tests/test_main.cpp)
target_link_libraries(vfx_core_tests PRIVATE vfx_core)
# The ONNX test loads the model that ships in the repository.
target_compile_definitions(vfx_core_tests PRIVATE VFX_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME vfx_core_tests COMMAND vfx_core_tests)

# The DirectX 12 detection path needs the Windows SDK, which only Windows has. On other
# hosts the same source is compiled against a stub DXGI/D3D12 (tests/d3d12_stub) that
# answers the way the real API does, failure cases included, so the branch is exercised
# rather than only present.
if(NOT WIN32)
    add_executable(vfx_d3d12_stub_tests
        tests/test_d3d12_stub.cpp
        tests/d3d12_stub/fake_dxgi.cpp
        src/gpu/gpu_foundation.cpp
    )
    target_include_directories(vfx_d3d12_stub_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/d3d12_stub
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_compile_definitions(vfx_d3d12_stub_tests PRIVATE VFX_ENABLE_D3D12=1)
    if(MSVC)
        target_compile_options(vfx_d3d12_stub_tests PRIVATE /W4 /O2)
    else()
        target_compile_options(vfx_d3d12_stub_tests PRIVATE -Wall -Wextra -O2)
    endif()
    add_test(NAME vfx_d3d12_stub_tests COMMAND vfx_d3d12_stub_tests)
endif()

