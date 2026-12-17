// Fuzz target: EDL (CMX 3600) import (qd::interchange).
#include "fuzz_common.h"
#include "qd/interop/Interchange.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    qdfuzz::quiet();
    qd::interchange::ImportReport rep;
    (void)qd::interchange::importEdl(std::string(reinterpret_cast<const char*>(d), n), qd::FrameRate{qd::Rational(25)}, rep);
    return 0;
}
