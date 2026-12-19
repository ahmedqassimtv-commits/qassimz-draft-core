cmake_minimum_required(VERSION 3.20)
# A separate project on purpose: the engine's build never adds this folder, and this project never includes anything
# from the engine. tools/ci/check_encoder_boundary.py proves both directions from the build graph.
project(draft_gpl_encoder LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# An FFmpeg built with --enable-gpl --enable-libx264 --enable-libx265. That is the whole point of the process: the
# GPL encoders live here, and the LGPL engine pipes frames to it over stdin.
find_package(PkgConfig REQUIRED)
pkg_check_modules(AVFORMAT REQUIRED IMPORTED_TARGET libavformat)
pkg_check_modules(AVCODEC REQUIRED IMPORTED_TARGET libavcodec)
pkg_check_modules(AVUTIL REQUIRED IMPORTED_TARGET libavutil)
pkg_check_modules(SWSCALE REQUIRED IMPORTED_TARGET libswscale)

add_executable(draft-gpl-encoder src/main.cpp)
target_link_libraries(draft-gpl-encoder PRIVATE
    PkgConfig::AVFORMAT PkgConfig::AVCODEC PkgConfig::AVUTIL PkgConfig::SWSCALE)

install(TARGETS draft-gpl-encoder RUNTIME DESTINATION bin)
