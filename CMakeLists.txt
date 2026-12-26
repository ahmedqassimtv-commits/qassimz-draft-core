cmake_minimum_required(VERSION 3.20)
project(QassimzDraft VERSION 0.4.0 LANGUAGES C CXX)

# =====================================================================
#  EffectDraft Suite - Draft Core engine
#
#  qd_core          static, internal (C++ API)  -> never shipped
#  EffectDraftCore  SHARED, closed binary       -> shipped in the app folder
#                   exports ONLY the C API in sdk/include/qassimz/draft.h
#  apps         link the shared library through the C API (like Adobe's
#                 apps link their shared engine libraries)
# =====================================================================

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
# Hide every symbol by default: internals are not visible in the shipped binary.
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(QD_WITH_FFMPEG "Build FFmpeg media backend (decode/encode video & audio)" ON)
option(QD_BUILD_TESTS "Build unit tests" ON)
option(QD_BUILD_APPS  "Build command-line tools" ON)
option(QD_QCORE_TESTS "Build the Google Test suites of the qcore modules (merged from qassimz-core)" ON)
option(QD_WITH_GPU    "Build the Vulkan GPU backend (all vendors; MoltenVK on macOS)" ON)
# Development only: lets exports pick libx264/libx265 (GPL) by default. For Linux test builds that link the
# distribution's FFmpeg, which is GPL already and has no LGPL H.264 encoder. Never on for a build that ships.
option(QD_DEVELOPMENT_GPL_ENCODERS "Allow GPL encoders by default (development builds only, never shipped)" OFF)

find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)

# ---------------------------------------------------------------- internal engine (static)
file(GLOB_RECURSE QD_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/engine/src/*.cpp)
list(FILTER QD_SOURCES EXCLUDE REGEX ".*/media/ffmpeg/.*")
list(FILTER QD_SOURCES EXCLUDE REGEX ".*/gpu/(VulkanDevice|GpuStub)\\.cpp")
# OS font lookup: DirectWrite on Windows, fontconfig elsewhere.
if(WIN32)
  list(FILTER QD_SOURCES EXCLUDE REGEX ".*/text/FontLocatorFontconfig\\.cpp")
else()
  list(FILTER QD_SOURCES EXCLUDE REGEX ".*/text/FontLocatorDirectWrite\\.cpp")
endif()

add_library(qd_core STATIC ${QD_SOURCES})

# Design tokens (ui/tokens/md_tokens.json) are compiled into the engine: every app's colours and sizes come from
# them (qd::ui::resolvedTokens, qd_ui_tokens_json). Regenerated whenever the file changes.
set(QD_TOKENS_JSON ${CMAKE_CURRENT_SOURCE_DIR}/ui/tokens/md_tokens.json)
set(QD_TOKENS_CPP ${CMAKE_CURRENT_BINARY_DIR}/gen/DesignTokensData.cpp)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${QD_TOKENS_JSON})
file(READ ${QD_TOKENS_JSON} QD_TOKENS_HEX HEX)
string(LENGTH "${QD_TOKENS_HEX}" QD_TOKENS_HEXLEN)
math(EXPR QD_TOKENS_SIZE "${QD_TOKENS_HEXLEN} / 2")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," QD_TOKENS_BYTES "${QD_TOKENS_HEX}")
file(WRITE ${QD_TOKENS_CPP}.new "// Generated from ui/tokens/md_tokens.json - do not edit.\nnamespace qd::ui {\nextern const unsigned char kDesignTokensData[] = {${QD_TOKENS_BYTES}0};\nextern const unsigned long kDesignTokensSize = ${QD_TOKENS_SIZE}ul;\n}\n")
file(COPY_FILE ${QD_TOKENS_CPP}.new ${QD_TOKENS_CPP} ONLY_IF_DIFFERENT)
target_sources(qd_core PRIVATE ${QD_TOKENS_CPP})
target_include_directories(qd_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/engine/include)
target_link_libraries(qd_core PUBLIC Threads::Threads ZLIB::ZLIB)

# Vendored third-party effect cores, each its own target so vendored code is compiled exactly as upstream wrote it
# and never mixed into the engine's own sources. First: shazeus/linear's MIT core (engine/third_party/linear).
#
# The vendored objects are added to qd_core instead of being linked as a second static archive. The engine's adapter
# (engine/src/fx) calls into the vendored core, and the vendored core calls back into the engine for its text seam
# (linear::measureBitmapText / rasterizeBitmapText, implemented in engine/src/fx/LinearText.cpp on qd::text), so as
# two archives each needs symbols from the other. GNU ld resolves archives left to right and never goes back, so
# Graphics.cpp.o was pulled from the linear archive after qd_core.a had already been searched and the seam came out
# undefined; MSVC resolves across archives in any order, which is why Windows stayed green. Repeating the archive or
# a link group would fix the link lines that exist today and break again the first time a third archive joins the
# cycle; adding the objects to qd_core removes the boundary, so there is no order left to get wrong. The vendored
# code still compiles as its own target, with its own flags.
add_subdirectory(engine/third_party/linear)
target_sources(qd_core PRIVATE $<TARGET_OBJECTS:qd_linear_core>)
target_include_directories(qd_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/engine/third_party/linear/include)

# On Windows the libraries come from vcpkg (vcpkg.json), which also provides pkgconf as a host tool.
# pkgconf is a host tool: it sits under the host triplet, which may differ from the target triplet
# (x64-windows-release builds), so look in every installed triplet.
if(WIN32 AND DEFINED VCPKG_INSTALLED_DIR AND NOT PKG_CONFIG_EXECUTABLE)
  file(GLOB QD_PKGCONF_DIRS LIST_DIRECTORIES true "${VCPKG_INSTALLED_DIR}/*/tools/pkgconf")
  find_program(PKG_CONFIG_EXECUTABLE NAMES pkgconf pkg-config
    HINTS "${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools/pkgconf" ${QD_PKGCONF_DIRS} NO_DEFAULT_PATH)
endif()

# Text (Arabic shaping + bidi) and colour management.
find_package(PkgConfig REQUIRED)
if(WIN32)
  pkg_check_modules(QD_TEXT REQUIRED IMPORTED_TARGET freetype2 harfbuzz fribidi)
  # dwrite: text; ole32: COM (WASAPI audio, known folders); shell32: plugin folders; winhttp: HTTPS model downloads.
  target_link_libraries(qd_core PUBLIC dwrite ole32 shell32 winhttp avrt)
else()
  pkg_check_modules(QD_TEXT REQUIRED IMPORTED_TARGET freetype2 harfbuzz fribidi fontconfig)
endif()
pkg_check_modules(QD_LCMS REQUIRED IMPORTED_TARGET lcms2)
target_link_libraries(qd_core PUBLIC PkgConfig::QD_TEXT PkgConfig::QD_LCMS)

if(MSVC)
  target_compile_options(qd_core PRIVATE /W4 /permissive- /utf-8 /bigobj)
  target_compile_definitions(qd_core PUBLIC NOMINMAX _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(qd_core PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

if(QD_WITH_FFMPEG)
  # Prefix QD_LIBAV, not FFMPEG: the qcore modules call find_package(FFMPEG) (vcpkg's module, full library
  # paths). A pkg-config result under the same FFMPEG_* names would be taken for theirs, and on Windows its bare
  # library names (avformat;avcodec;...) then fail to link (LNK1181 cannot open avformat.lib).
  find_package(PkgConfig)
  if(PkgConfig_FOUND)
    pkg_check_modules(QD_LIBAV IMPORTED_TARGET libavformat libavcodec libavutil libswscale libswresample)
  endif()
  if(QD_LIBAV_FOUND)
    file(GLOB QD_FFMPEG_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/engine/src/media/ffmpeg/*.cpp)
    target_sources(qd_core PRIVATE ${QD_FFMPEG_SOURCES})
    target_link_libraries(qd_core PUBLIC PkgConfig::QD_LIBAV)
    target_compile_definitions(qd_core PUBLIC QD_HAS_FFMPEG=1)
    if(QD_DEVELOPMENT_GPL_ENCODERS)
      target_compile_definitions(qd_core PUBLIC QD_DEVELOPMENT_GPL_ENCODERS=1)
      message(WARNING "FilmDraft Pro: GPL encoders allowed by default (QD_DEVELOPMENT_GPL_ENCODERS) - development build, not for release")
    endif()
    message(STATUS "EffectDraft Suite: FFmpeg backend enabled (libavcodec ${QD_LIBAV_libavcodec_VERSION})")
  else()
    message(WARNING "EffectDraft Suite: FFmpeg not found - building without video decode/encode")
  endif()
endif()

# ---------------------------------------------------------------- GPU (Vulkan compute)
set(QD_GPU_ENABLED OFF)
if(QD_WITH_GPU)
  find_package(Vulkan QUIET)
  find_program(GLSLANG_VALIDATOR glslangValidator HINTS $ENV{VULKAN_SDK}/bin $ENV{VULKAN_SDK}/Bin)
  if(Vulkan_FOUND AND GLSLANG_VALIDATOR)
    set(QD_GPU_ENABLED ON)
  else()
    message(WARNING "EffectDraft Suite: Vulkan SDK/glslangValidator not found - GPU backend disabled")
  endif()
endif()

if(QD_GPU_ENABLED)
  # Compile every compute shader to SPIR-V and embed it in the engine binary
  # (no loose shader files are shipped -> nothing to tamper with).
  file(GLOB QD_SHADERS ${CMAKE_CURRENT_SOURCE_DIR}/engine/shaders/*.comp)
  file(GLOB QD_SHADER_SHARED ${CMAKE_CURRENT_SOURCE_DIR}/engine/shaders/*.glsl)
  set(QD_SHADER_HEADERS "")
  set(QD_SHADER_INCLUDES "")
  set(QD_SHADER_TABLE "")
  set(SHADER_OUT ${CMAKE_CURRENT_BINARY_DIR}/shaders)
  file(MAKE_DIRECTORY ${SHADER_OUT})
  foreach(SH ${QD_SHADERS})
    get_filename_component(NAME ${SH} NAME_WE)
    set(OUT ${SHADER_OUT}/spv_${NAME}.h)
    add_custom_command(OUTPUT ${OUT}
      COMMAND ${GLSLANG_VALIDATOR} -V --target-env vulkan1.1 -I${CMAKE_CURRENT_SOURCE_DIR}/engine/shaders
              --vn spv_${NAME} ${SH} -o ${OUT}
      DEPENDS ${SH} ${QD_SHADER_SHARED}
      COMMENT "SPIR-V: ${NAME}.comp")
    list(APPEND QD_SHADER_HEADERS ${OUT})
    string(APPEND QD_SHADER_INCLUDES "#include \"spv_${NAME}.h\"\n")
    string(APPEND QD_SHADER_TABLE "    {\"${NAME}\", spv_${NAME}, sizeof(spv_${NAME}) / 4},\n")
  endforeach()
  file(WRITE ${SHADER_OUT}/qd_shaders.h.in
"#pragma once\n#include <cstdint>\n#include <cstring>\n${QD_SHADER_INCLUDES}\nnamespace qd::gpu {\nstruct ShaderBlob { const char* name; const uint32_t* code; size_t size; };\ninline const ShaderBlob kShaders[] = {\n${QD_SHADER_TABLE}};\ninline const ShaderBlob* findShader(const std::string& n) {\n    for (const auto& s : kShaders) if (n == s.name) return &s;\n    return nullptr;\n}\n}\n")
  configure_file(${SHADER_OUT}/qd_shaders.h.in ${SHADER_OUT}/qd_shaders.h COPYONLY)
  add_custom_target(qd_shaders DEPENDS ${QD_SHADER_HEADERS})
  target_sources(qd_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/engine/src/gpu/VulkanDevice.cpp)
  target_include_directories(qd_core PRIVATE ${SHADER_OUT})
  add_dependencies(qd_core qd_shaders)
  target_link_libraries(qd_core PUBLIC Vulkan::Vulkan)
  if(WIN32)  # finished pictures shared with the window (VulkanDevice.cpp)
    target_link_libraries(qd_core PUBLIC d3d11 dxgi)
  endif()
  target_compile_definitions(qd_core PUBLIC QD_HAS_GPU=1)
  message(STATUS "EffectDraft Suite: Vulkan GPU backend enabled")
else()
  target_sources(qd_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/engine/src/gpu/GpuStub.cpp)
endif()

# ---------------------------------------------------------------- speech-to-text (whisper.cpp v1.9.6, MIT)
# Model weights are NEVER bundled in the repo, build, or installer; they are downloaded on demand with explicit
# user consent and verified against pinned SHA-256 hashes at runtime (engine/src/audio/Transcriber.cpp).
option(QD_WITH_WHISPER "Build whisper.cpp speech-to-text backend (MIT)" ON)
set(QD_WHISPER_SOURCE_DIR "" CACHE PATH "Optional local path to whisper.cpp v1.9.6 source tree (offline builds)")
set(QD_WHISPER_TEST_MODEL "")
set(QD_WHISPER_LICENSE_FILE "")
if(QD_WITH_WHISPER)
  include(FetchContent)
  set(_qd_had_shared OFF)
  if(DEFINED BUILD_SHARED_LIBS)
    set(_qd_had_shared ON)
    set(_qd_saved_shared "${BUILD_SHARED_LIBS}")
  endif()
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  set(GGML_STATIC ON CACHE BOOL "" FORCE)
  set(GGML_BACKEND_DL OFF CACHE BOOL "" FORCE)
  set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
  set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
  set(GGML_CCACHE OFF CACHE BOOL "" FORCE)
  set(GGML_LLAMAFILE OFF CACHE BOOL "" FORCE)
  set(GGML_CUDA OFF CACHE BOOL "" FORCE)
  set(GGML_METAL OFF CACHE BOOL "" FORCE)
  set(GGML_RPC OFF CACHE BOOL "" FORCE)
  set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
  set(WHISPER_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
  set(_qd_whisper_vulkan OFF)
  if(QD_GPU_ENABLED)
    find_package(Vulkan COMPONENTS glslc QUIET)
    find_package(SPIRV-Headers CONFIG QUIET)
    if(Vulkan_glslc_FOUND AND SPIRV-Headers_FOUND)
      set(_qd_whisper_vulkan ON)
    endif()
  endif()
  set(GGML_VULKAN ${_qd_whisper_vulkan} CACHE BOOL "" FORCE)
  if(QD_WHISPER_SOURCE_DIR AND EXISTS "${QD_WHISPER_SOURCE_DIR}/CMakeLists.txt")
    set(FETCHCONTENT_SOURCE_DIR_WHISPER_CPP "${QD_WHISPER_SOURCE_DIR}" CACHE PATH "" FORCE)
  endif()
  set(_qd_fc_extra "")
  if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.24")
    list(APPEND _qd_fc_extra DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  endif()
  if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.28")
    list(APPEND _qd_fc_extra EXCLUDE_FROM_ALL)
  endif()
  FetchContent_Declare(
    whisper_cpp
    URL https://github.com/ggml-org/whisper.cpp/archive/refs/tags/v1.9.6.tar.gz
    URL_HASH SHA256=7ab15dc88022d2425ad94dcffd8abbf1b6d7018089b4e48d6b40780738e0b445
    ${_qd_fc_extra}
  )
  FetchContent_MakeAvailable(whisper_cpp)
  if(_qd_had_shared)
    set(BUILD_SHARED_LIBS "${_qd_saved_shared}" CACHE BOOL "" FORCE)
  else()
    unset(BUILD_SHARED_LIBS CACHE)
  endif()
  target_link_libraries(qd_core PRIVATE whisper)
  target_compile_definitions(qd_core PUBLIC QD_HAS_WHISPER=1)
  if(_qd_whisper_vulkan)
    target_compile_definitions(qd_core PUBLIC QD_WHISPER_HAS_GPU=1)
    message(STATUS "Qassimz Draft: whisper.cpp v1.9.6 enabled (CPU + Vulkan GPU)")
  else()
    message(STATUS "Qassimz Draft: whisper.cpp v1.9.6 enabled (CPU)")
  endif()
  if(EXISTS "${whisper_cpp_SOURCE_DIR}/models/for-tests-ggml-tiny.bin")
    set(QD_WHISPER_TEST_MODEL "${whisper_cpp_SOURCE_DIR}/models/for-tests-ggml-tiny.bin")
  endif()
  if(EXISTS "${whisper_cpp_SOURCE_DIR}/LICENSE")
    set(QD_WHISPER_LICENSE_FILE "${whisper_cpp_SOURCE_DIR}/LICENSE")
  endif()
endif()

# ---------------------------------------------------------------- shipped closed binary (C ABI)
add_library(EffectDraftCore SHARED sdk/src/draft_api.cpp sdk/src/photo_api.cpp sdk/src/photo_files_api.cpp sdk/src/waveform_api.cpp sdk/src/stills_api.cpp)
target_include_directories(EffectDraftCore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/sdk/include)
target_link_libraries(EffectDraftCore PRIVATE qd_core)
target_link_libraries(EffectDraftCore PRIVATE qcore-diagnostics)  # qd_crash_reports_*
target_compile_definitions(EffectDraftCore PRIVATE QD_BUILDING_DLL=1)
if(MSVC)
  target_compile_options(EffectDraftCore PRIVATE /utf-8)
endif()
set_target_properties(EffectDraftCore PROPERTIES OUTPUT_NAME EffectDraftCore VERSION ${PROJECT_VERSION} SOVERSION 0)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT APPLE)
  # Strip symbol tables and keep the static C++ internals private.
  target_link_options(EffectDraftCore PRIVATE -s -Wl,--exclude-libs,ALL)
endif()

# ---------------------------------------------------------------- apps
if(QD_BUILD_APPS)
  add_executable(qdraft-cli apps/qdraft_cli/main.cpp)
  target_link_libraries(qdraft-cli PRIVATE EffectDraftCore)
  if(MSVC)
    target_compile_options(qdraft-cli PRIVATE /utf-8)
    # UTF-8 as the process code page, so Arabic file names work through narrow (char) paths.
    target_sources(qdraft-cli PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/utf8.manifest)
  endif()
  # Internal benchmark (links the engine directly, never shipped).
  add_executable(qd-bench tools/qd_bench/main.cpp)
  target_link_libraries(qd-bench PRIVATE qd_core)
  if(MSVC)
    target_compile_options(qd-bench PRIVATE /utf-8)
    target_sources(qd-bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/utf8.manifest)
  endif()
endif()

# qcore: the modules merged from qassimz-core (storage, security, IPC/worker, image readers, colour, interchange,
# plugins, ...), with their own Google Test suites. Same build, same engine; see qcore/README.md.
# The engine itself uses qcore (crash-safe saving and the recovery journal come from qcore-storage), so the
# modules are always built; QD_QCORE_TESTS only decides whether their test suites are.
set(QASSIMZ_BUILD_TESTS ${QD_QCORE_TESTS})
add_subdirectory(draftui)
add_subdirectory(qcore)
target_link_libraries(qd_core PUBLIC qcore-storage)
# Still images (qd/media/StillImage.h): qcore's hardened image readers and its XMP metadata packet.
target_link_libraries(qd_core PRIVATE qcore-image qcore-metadata)
# Premiere projects (.prproj) are read and written through qcore-interchange.
target_link_libraries(qd_core PRIVATE qcore-interchange)
# Third-party effect plugins (qcore plugin ABI) and static reading of Adobe effect modules.
target_link_libraries(qd_core PRIVATE qcore-plugin)
# The suite's app registry (hub/SuiteManifest.cpp) is parsed and validated by qcore-app.
target_link_libraries(qd_core PRIVATE qcore-app)
# Sign-in (engine/src/account): the account server's signed sessions are checked with qcore-security (Ed25519).
target_link_libraries(qd_core PRIVATE qcore-security)
if(WIN32)
  # Isolated media decoding (qd::MediaSandbox): qcore's worker supervisor, IPC and security, Windows only.
  target_link_libraries(qd_core PRIVATE qcore-host qcore-ipc qcore-security)
endif()
# Adobe After Effects effect plugins (the owner's personal-use experiment). qd-aex-host.exe runs one .aex per
# process; it includes the After Effects SDK's headers at build time, so it is built only where the SDK is unpacked
# (QD_AE_SDK_DIR = the SDK's "Examples" folder, outside this repository; build-windows.ps1 sets it). No SDK file is
# ever part of this repository. The SDK's Skeleton sample is built as a test plugin for tests/test_aex.cpp.
set(QD_AE_SDK_DIR "" CACHE PATH "After Effects SDK 'Examples' folder, outside the repository")
set(QD_HAS_AEX_HOST OFF)
if(WIN32 AND QD_AE_SDK_DIR AND EXISTS "${QD_AE_SDK_DIR}/Headers/AE_Effect.h")
  set(QD_AE_INCLUDES ${QD_AE_SDK_DIR}/Headers ${QD_AE_SDK_DIR}/Headers/SP ${QD_AE_SDK_DIR}/Headers/Win
                     ${QD_AE_SDK_DIR}/Headers/adobesdk ${QD_AE_SDK_DIR}/Util ${QD_AE_SDK_DIR}/Resources)
  add_executable(qd-aex-host apps/qd-aex-host/main.cpp)
  target_include_directories(qd-aex-host PRIVATE ${QD_AE_INCLUDES})
  target_compile_definitions(qd-aex-host PRIVATE _WINDOWS MSWindows WIN32 UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS NOMINMAX)
  set_target_properties(qd-aex-host PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
  add_library(qd-aex-test-skeleton MODULE
    ${QD_AE_SDK_DIR}/Template/Skeleton/Skeleton.cpp ${QD_AE_SDK_DIR}/Template/Skeleton/Skeleton_Strings.cpp
    ${QD_AE_SDK_DIR}/Util/AEGP_SuiteHandler.cpp ${QD_AE_SDK_DIR}/Util/MissingSuiteError.cpp)
  target_include_directories(qd-aex-test-skeleton PRIVATE ${QD_AE_INCLUDES})
  target_compile_definitions(qd-aex-test-skeleton PRIVATE _WINDOWS MSWindows WIN32 _CRT_SECURE_NO_WARNINGS)
  set_target_properties(qd-aex-test-skeleton PROPERTIES PREFIX "" OUTPUT_NAME "Skeleton" SUFFIX ".aex"
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/aex-test-plugins RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/aex-test-plugins)
  # SDK_Noise: a SmartFX effect that works in 8, 16 and 32-bit float.
  add_library(qd-aex-test-noise MODULE
    ${QD_AE_SDK_DIR}/Effect/SDK_Noise/SDK_Noise.cpp ${QD_AE_SDK_DIR}/Util/Smart_Utils.cpp
    ${QD_AE_SDK_DIR}/Util/AEGP_SuiteHandler.cpp ${QD_AE_SDK_DIR}/Util/MissingSuiteError.cpp)
  target_include_directories(qd-aex-test-noise PRIVATE ${QD_AE_INCLUDES})
  target_compile_definitions(qd-aex-test-noise PRIVATE _WINDOWS MSWindows WIN32 _CRT_SECURE_NO_WARNINGS)
  set_target_properties(qd-aex-test-noise PROPERTIES PREFIX "" OUTPUT_NAME "SDK_Noise" SUFFIX ".aex"
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/aex-test-plugins RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/aex-test-plugins)
  # Resizer: a classic effect that expands its buffer (PF_OutFlag_I_EXPAND_BUFFER) to draw a border past the frame.
  add_library(qd-aex-test-resizer MODULE
    ${QD_AE_SDK_DIR}/Effect/Resizer/Resizer.cpp ${QD_AE_SDK_DIR}/Effect/Resizer/Resizer_Strings.cpp
    ${QD_AE_SDK_DIR}/Util/AEGP_SuiteHandler.cpp ${QD_AE_SDK_DIR}/Util/MissingSuiteError.cpp)
  target_include_directories(qd-aex-test-resizer PRIVATE ${QD_AE_INCLUDES})
  target_compile_definitions(qd-aex-test-resizer PRIVATE _WINDOWS MSWindows WIN32 _CRT_SECURE_NO_WARNINGS)
  set_target_properties(qd-aex-test-resizer PROPERTIES PREFIX "" OUTPUT_NAME "Resizer" SUFFIX ".aex"
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/aex-test-plugins RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/aex-test-plugins)
  set(QD_HAS_AEX_HOST ON)
  message(STATUS "FilmDraft Pro: Adobe effect host built against ${QD_AE_SDK_DIR}")
endif()

# The isolated worker and its pinned codec runtime are staged beside the programs that start it (the
# supervisor's default worker path is "beside the running program"). Re-staged whenever the worker is rebuilt.
if(WIN32 AND TARGET qassimz-ipc-worker)
  find_program(QD_POWERSHELL NAMES pwsh powershell REQUIRED)
  set(QD_WORKER_STAMP ${CMAKE_BINARY_DIR}/worker-codecs.sha256)
  add_custom_command(OUTPUT ${QD_WORKER_STAMP}
    COMMAND ${QD_POWERSHELL} -NoProfile -ExecutionPolicy Bypass
            -File ${CMAKE_CURRENT_SOURCE_DIR}/tools/windows/stage_worker.ps1
            -Worker $<TARGET_FILE:qassimz-ipc-worker>
            -VcpkgBin ${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin
            -StageDir ${CMAKE_BINARY_DIR}
    DEPENDS qassimz-ipc-worker ${CMAKE_CURRENT_SOURCE_DIR}/tools/windows/stage_worker.ps1
            ${CMAKE_CURRENT_SOURCE_DIR}/qcore/.github/scripts/stage_worker_ffmpeg.ps1
    COMMENT "Staging the isolated decode worker and its pinned codec runtime"
    VERBATIM)
  add_custom_target(qd_worker_package ALL DEPENDS ${QD_WORKER_STAMP})
endif()

# ---------------------------------------------------------------- fuzz targets (order step 9): clang + libFuzzer
# Configure a separate build with QD_FUZZERS=ON and CMAKE_CXX_FLAGS="-fsanitize=fuzzer-no-link,address,undefined"
# so the engine itself is instrumented; each fuzz/fuzz_<reader>.cpp becomes fuzz-<reader>.
option(QD_FUZZERS "Build the libFuzzer targets in fuzz/ (clang only)" OFF)
if(QD_FUZZERS)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "QD_FUZZERS needs clang (libFuzzer)")
  endif()
  file(GLOB QD_FUZZ_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/fuzz/fuzz_*.cpp)
  foreach(src ${QD_FUZZ_SOURCES})
    get_filename_component(name ${src} NAME_WE)
    string(REPLACE "fuzz_" "fuzz-" target ${name})
    add_executable(${target} ${src})
    target_link_libraries(${target} PRIVATE qd_core)
    target_link_options(${target} PRIVATE -fsanitize=fuzzer,address,undefined)
  endforeach()
  # The frame codec's seeds are written by the codec itself (fuzz/make_seeds.cpp): a hand-written ProRes packet is
  # noise the decoder rejects, and a target started from an empty corpus proves nothing.
  add_executable(qd-fuzz-seed ${CMAKE_CURRENT_SOURCE_DIR}/fuzz/make_seeds.cpp)
  target_link_libraries(qd-fuzz-seed PRIVATE qd_core)
endif()

# ---------------------------------------------------------------- install: cmake --install <build> --prefix dist
# The layout installer/QassimzDraft.iss packs. The install prefix is the program's own folder, so everything the
# program loads when it starts sits beside it (Windows looks for DLLs beside the program first): the engine
# (EffectDraftCore), the third-party DLLs vcpkg put beside the programs (FFmpeg and its LGPL codecs, FreeType,
# HarfBuzz...), the isolated decode worker with its pinned codecs, and the Adobe effect host when it was built.
# The program is installed into C:\Program Files\FilmDraft Pro 2027\, not into a folder inside it. Common\ holds
# what every app only reads: the design tokens and the licences of every third-party component.
set(QD_INSTALL_APP_DIR "." CACHE STRING "Folder the engine is installed into, relative to the install prefix")
install(TARGETS EffectDraftCore RUNTIME DESTINATION "${QD_INSTALL_APP_DIR}" LIBRARY DESTINATION "${QD_INSTALL_APP_DIR}")
install(DIRECTORY ui/tokens DESTINATION Common/ui)
if(QD_WHISPER_LICENSE_FILE)
  install(FILES "${QD_WHISPER_LICENSE_FILE}" DESTINATION Common/licenses RENAME whisper-cpp.txt)
endif()
if(WIN32)
  # Runtime DLLs beside the programs, except the test frameworks (never shipped).
  install(CODE "
    file(GLOB _dlls \"${CMAKE_BINARY_DIR}/*.dll\")
    list(FILTER _dlls EXCLUDE REGEX \"/(gtest|gmock)[^/]*\\\\.dll$\")
    file(INSTALL \${_dlls} DESTINATION \"\${CMAKE_INSTALL_PREFIX}/${QD_INSTALL_APP_DIR}\")")
  if(TARGET qassimz-ipc-worker)
    install(PROGRAMS ${CMAKE_BINARY_DIR}/qassimz-ipc-worker.exe DESTINATION "${QD_INSTALL_APP_DIR}")
    install(DIRECTORY ${CMAKE_BINARY_DIR}/worker-codecs DESTINATION "${QD_INSTALL_APP_DIR}")
    install(FILES ${CMAKE_BINARY_DIR}/worker-codecs.sha256 DESTINATION "${QD_INSTALL_APP_DIR}")
  endif()
  if(TARGET qd-aex-host)
    install(TARGETS qd-aex-host RUNTIME DESTINATION "${QD_INSTALL_APP_DIR}")
  endif()
  # The design data DraftUI's sizes and motion come from (Apache-2.0: the licence and the notice go with every copy).
  install(FILES design/spectrum-design-data/LICENSE DESTINATION Common/licenses RENAME spectrum-design-data.txt)
  install(FILES design/spectrum-design-data/COPYRIGHT DESTINATION Common/licenses RENAME spectrum-design-data-copyright.txt)
  # Licences: vcpkg's copyright file of every port in this build, as Common\licenses\<port>.txt.
  if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
    install(CODE "
      file(GLOB _ports LIST_DIRECTORIES true \"${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/*\")
      foreach(_p \${_ports})
        if(EXISTS \"\${_p}/copyright\")
          get_filename_component(_n \"\${_p}\" NAME)
          file(INSTALL \"\${_p}/copyright\" DESTINATION \"\${CMAKE_INSTALL_PREFIX}/Common/licenses\" RENAME \"\${_n}.txt\")
        endif()
      endforeach()")
  endif()
endif()

# FilmDraft Pro 2027 on DraftUI: its interface (a library, built and tested on every platform) and, on Windows,
# the program around it.
if(QD_BUILD_APPS OR QD_BUILD_TESTS)
  add_subdirectory(apps/filmdraft-2027)
  # FotoDraft 2027, the same way: the interface everywhere, the program on Windows.
  add_subdirectory(apps/fotodraft-2027)
  # The engine holds the digest of the worker it was built with. A build of one program alone has to put that worker
  # beside it too, or the program finds an older one, does not trust it, and reads files without it.
  if(TARGET qd_worker_package)
    foreach(_program FilmDraftPro2027 FotoDraft2027)
      if(TARGET ${_program})
        add_dependencies(${_program} qd_worker_package)
      endif()
    endforeach()
  endif()
endif()

# ---------------------------------------------------------------- tests (link internals)
if(QD_BUILD_TESTS)
  enable_testing()
  file(GLOB QD_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp)
  add_executable(qd-tests ${QD_TEST_SOURCES})
  # EffectDraftCore: the C API tests call the shipped library, exactly as the apps do.
  target_link_libraries(qd-tests PRIVATE qd_core EffectDraftCore draftui filmdraft2027_ui fotodraft2027_ui)
  # The input limits header (qcore/base/input_limits.hpp) is part of what the tests prove; qd_core links its qcore
  # modules privately, so the include folder is named here rather than arriving through the link.
  target_include_directories(qd-tests PRIVATE ${PROJECT_SOURCE_DIR}/qcore/engine/qcore-base/include)
  # A stand-in for the separate GPL encoder process, built only for the tests. CI has no GPL FFmpeg, so encoder-gpl/
  # cannot be built there; this program speaks the same protocol with whatever x264/x265 the test build has, so the
  # engine's side of the pipe is proven end to end. It is written in tests/tools/stand_in_encoder.cpp, not copied
  # from encoder-gpl/ - that folder is GPL and nothing from it may be compiled into this build.
  set(QD_STAND_IN_ENCODER "")
  if(QD_HAS_FFMPEG AND QD_DEVELOPMENT_GPL_ENCODERS)
    add_executable(qd-stand-in-encoder ${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/stand_in_encoder.cpp)
    target_link_libraries(qd-stand-in-encoder PRIVATE qd_core)
    set(QD_STAND_IN_ENCODER "$<TARGET_FILE:qd-stand-in-encoder>")
  endif()
  target_compile_definitions(qd-tests PRIVATE QD_STAND_IN_ENCODER="${QD_STAND_IN_ENCODER}")
  target_compile_definitions(qd-tests PRIVATE QD_FILMDRAFT2027_MENUS="${CMAKE_CURRENT_SOURCE_DIR}/draftui/menus/menus.json"
    QD_FILMDRAFT2027_TOKENS="${CMAKE_CURRENT_SOURCE_DIR}/draftui/tokens/md_tokens.json")
  target_compile_definitions(qd-tests PRIVATE QD_DRAFTUI_FONTS="${DRAFTUI_FONTS_DIR}")
  if(MSVC)
    target_compile_options(qd-tests PRIVATE /utf-8 /bigobj)
    target_sources(qd-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/utf8.manifest)
    # A crash is reported as module and offset (tests/test_main.cpp); the maps say which function that is. Not installed.
    target_link_options(qd-tests PRIVATE /MAP)
    target_link_options(EffectDraftCore PRIVATE /MAP)
  endif()
  # Fixtures that live in the source tree (e.g. qcore's first-frame clip for the isolated worker tests).
  target_compile_definitions(qd-tests PRIVATE QD_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    QD_WHISPER_TEST_MODEL="${QD_WHISPER_TEST_MODEL}")
  # qcore's sample plugins (one good effect, one deliberately broken plugin per refusal case) for tests/test_plugins.cpp.
  add_dependencies(qd-tests qcore-plugin-sample-exposure qcore-plugin-halation)
  if(QD_HAS_AEX_HOST)
    add_dependencies(qd-tests qd-aex-host qd-aex-test-skeleton qd-aex-test-noise qd-aex-test-resizer)
    target_compile_definitions(qd-tests PRIVATE QD_TEST_AEX_HOST="$<TARGET_FILE:qd-aex-host>"
      QD_TEST_AEX_DIR="${CMAKE_BINARY_DIR}/aex-test-plugins")
  endif()
  foreach(variant no_metadata abi2 small_struct empty_id no_class missing_entry error_render)
    add_dependencies(qd-tests qcore-plugin-bad-${variant})
  endforeach()
  target_compile_definitions(qd-tests PRIVATE QD_TEST_PLUGIN_DIR="$<TARGET_FILE_DIR:qcore-plugin-sample-exposure>")
  if(TARGET qd-8bf-test)  # plug-ins made for Photoshop, in the host that ships (tests/test_photo_plugins.cpp)
    add_dependencies(qd-tests qd-8bf-host qd-8bf-test)
    target_compile_definitions(qd-tests PRIVATE QD_TEST_8BF_HOST="$<TARGET_FILE:qd-8bf-host>" QD_TEST_8BF_DIR="${CMAKE_BINARY_DIR}/8bf-test" QD_TEST_8BF_WHOLE=1)
  endif()
  add_test(NAME qd-tests COMMAND qd-tests)
endif()

# ---------------------------------------------------------------- one program at a time
# FilmDraft Pro and what it runs with, and nothing of the other programs or the tests:
#   cmake --build --preset windows-release --target filmdraft
set(_filmdraft_parts "")
foreach(_part FilmDraftPro2027 EffectDraftCore qassimz-ipc-worker qd-aex-host qd-bench)
  if(TARGET ${_part})
    list(APPEND _filmdraft_parts ${_part})
  endif()
endforeach()
add_custom_target(filmdraft DEPENDS ${_filmdraft_parts})
