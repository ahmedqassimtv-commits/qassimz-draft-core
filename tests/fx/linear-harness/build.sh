#!/bin/sh
# Builds the Linear overlay harness. Run from the root of this repository: sh tests/fx/linear-harness/build.sh
#
# The harness links the engine's own sources directly instead of the qd-tests target, because it has to run on a
# machine that cannot configure the whole repo (no MSVC, no vcpkg, no full checkout). See README.md.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
S=${SYSROOT:-$HOME/sysroot}
R=$S/usr/include
INC="-I$HERE/shim -I$ROOT/engine/include -I$ROOT/engine/third_party/linear/include -I$R -I$R/freetype2 -I$R/fribidi -I$R/harfbuzz -I$ROOT/tests"
ENGINE="$ROOT/engine/src/fx/Effect.cpp $ROOT/engine/src/fx/LinearOverlay.cpp $ROOT/engine/src/fx/LinearText.cpp \
$ROOT/engine/src/image/Image.cpp $ROOT/engine/src/text/Text.cpp $ROOT/engine/src/text/FontLocatorFontconfig.cpp \
$ROOT/engine/src/core/JobSystem.cpp $ROOT/engine/src/core/Json.cpp \
$ROOT/engine/third_party/linear/src/Color.cpp $ROOT/engine/third_party/linear/src/Pixel.cpp \
$ROOT/engine/third_party/linear/src/Mask.cpp $ROOT/engine/third_party/linear/src/Regions.cpp \
$ROOT/engine/third_party/linear/src/Detection.cpp $ROOT/engine/third_party/linear/src/Tracking.cpp \
$ROOT/engine/third_party/linear/src/Stabilization.cpp $ROOT/engine/third_party/linear/src/PathGeometry.cpp \
$ROOT/engine/third_party/linear/src/Graphics.cpp $ROOT/engine/third_party/linear/src/Labels.cpp"
# The system's runtime libraries, not the static archives a dev package also ships.
LINK="-L/usr/lib/x86_64-linux-gnu -l:libfreetype.so.6 -l:libharfbuzz.so.0 -l:libfribidi.so.0 -l:libfontconfig.so.1 -lpthread"
CXX=${CXX:-$S/usr/bin/g++-12}
cd "$ROOT"
$CXX -std=c++20 -O1 $INC -o linear-check $ENGINE "$ROOT/tests/test_fx_linear.cpp" "$HERE/runner.cpp" $LINK
$CXX -std=c++20 -O2 $INC -o real-frame $ENGINE "$HERE/real-frame.cpp" $LINK
echo "built ./linear-check and ./real-frame (run with LD_LIBRARY_PATH=$S/usr/lib/x86_64-linux-gnu)"
