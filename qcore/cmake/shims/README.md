# System-package shims

qcore's CMake files ask for packages by their vcpkg names (`unofficial-sqlite3`, `Freetype CONFIG`, ...).
On Linux CI and developer machines that use the system's packages instead of vcpkg, these small config files
make the same targets from the installed libraries. With vcpkg (Windows), they are not on the search path.
