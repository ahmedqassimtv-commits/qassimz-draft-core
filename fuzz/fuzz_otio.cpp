// Fuzz target: OpenTimelineIO JSON import (qd::interchange).
#include "fuzz_common.h"
#include "qd/interop/Interchange.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    qdfuzz::quiet();
    qd::interchange::ImportReport rep;
    (void)qd::interchange::importOtio(std::string(reinterpret_cast<const char*>(d), n), rep);
    return 0;
}
