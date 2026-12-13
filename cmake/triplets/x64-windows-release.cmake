# x64-windows, release libraries only: halves vcpkg build time (FFmpeg is the big one).
# Used by the windows-release preset; windows-debug keeps the stock x64-windows triplet (debug CRT).
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)
set(VCPKG_BUILD_TYPE release)
