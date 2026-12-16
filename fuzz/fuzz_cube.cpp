// Fuzz target: .cube colour LUTs (Apply LUT effect, Lumetri input LUT).
#include "fuzz_common.h"
#include "qd/effects/PixelOps.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    qdfuzz::quiet();
    (void)qd::fx::loadCubeLut(qdfuzz::writeTemp(d, n, ".cube"));
    return 0;
}
