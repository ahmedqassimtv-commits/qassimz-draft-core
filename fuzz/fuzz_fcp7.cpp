// Fuzz target: FCP7 XML (Premiere XML) import (qd::interchange).
#include "fuzz_common.h"
#include "qd/interop/Interchange.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    qdfuzz::quiet();
    qd::interchange::ImportReport rep;
    (void)qd::interchange::importFcp7Xml(std::string(reinterpret_cast<const char*>(d), n), "/dev/shm", rep);
    return 0;
}
