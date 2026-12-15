# x64-windows, release libraries only: halves vcpkg build time (FFmpeg is the big one).
# Used by the windows-release preset; windows-debug keeps the stock x64-windows triplet (debug CRT).
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)
set(VCPKG_BUILD_TYPE release)

# zlib is linked statically (as in qassimz-core's triplet, ORDER 57): the isolated decode worker
# (qcore/apps/qassimz-ipc-worker) loads DLLs from System32 only (/DEPENDENTLOADFLAG:0x800), so a zlib1.dll beside
# it could never be found and the worker would exit with STATUS_DLL_NOT_FOUND (0xC0000135) before its handshake.
if(PORT STREQUAL "zlib")
  set(VCPKG_LIBRARY_LINKAGE static)
endif()
