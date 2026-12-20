cmake_minimum_required(VERSION 3.20)
project(fotodraft VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(PS_ENABLE_D3D12 "Enable Direct3D 12 GPU compute backend" OFF)
option(PS_ENABLE_QT6   "Enable Qt 6 desktop UI frontend" OFF)

add_library(ps_engine STATIC
    src/cache/tile_cache.cpp
    src/color/color_engine.cpp
    src/canvas/tiled_canvas.cpp
    src/document/document.cpp
    src/layers/layer_engine.cpp
    src/selection/selection_engine.cpp
    src/brush/brush_engine.cpp
    src/filters/filter_engine.cpp
    src/compositing/compositor.cpp
    src/typography/typography_engine.cpp
    src/history/history_engine.cpp
    src/formats/psd_codec.cpp
    src/import/image_import.cpp
    src/export/image_export.cpp
    src/plugins/plugin_api.cpp
    src/gpu/gpu_backend.cpp
    src/ui/ui_state.cpp
    src/application/app_engine.cpp
)

target_include_directories(ps_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)

if(PS_ENABLE_D3D12)
    target_compile_definitions(ps_engine PUBLIC PS_ENABLE_D3D12=1)
    target_link_libraries(ps_engine PUBLIC d3d12 dxgi)
endif()

if(MSVC)
    target_compile_options(ps_engine PRIVATE /W4 /O2)
else()
    target_compile_options(ps_engine PRIVATE -Wall -Wextra -O2)
endif()

enable_testing()
add_executable(ps_test_suite src/tests/test_suite.cpp)
target_link_libraries(ps_test_suite PRIVATE ps_engine)
add_test(NAME ps_test_suite COMMAND ps_test_suite)
