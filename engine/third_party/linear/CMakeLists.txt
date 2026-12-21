# Vendored MIT core of shazeus/linear (see ATTRIBUTION.md). Its own target, so the vendored code compiles exactly as
# upstream wrote it and is never mixed with the engine's own sources (the engine globs engine/src/**, this is
# outside it). C++17, upstream's minimum; nothing here uses a C++20 feature.
add_library(qd_linear_core STATIC
  src/Color.cpp
  src/Pixel.cpp
  src/Mask.cpp
  src/Regions.cpp
  src/Detection.cpp
  src/Tracking.cpp
  src/Stabilization.cpp
  src/PathGeometry.cpp
  src/Graphics.cpp
  src/Labels.cpp
)
target_include_directories(qd_linear_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(qd_linear_core PUBLIC cxx_std_17)
if(MSVC)
  # Vendored code is not held to the engine's /W4: upstream's warnings are not ours to fix, and editing the sources
  # to silence one would end the "unmodified" property that makes a future upstream diff readable.
  target_compile_options(qd_linear_core PRIVATE /W3 /utf-8)
else()
  target_compile_options(qd_linear_core PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
