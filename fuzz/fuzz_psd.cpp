// Fuzz target: Photoshop documents (qd::psd::load: layers, masks, compression).
#include "fuzz_common.h"
#include "qd/interop/Psd.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    qdfuzz::quiet();
    (void)qd::psd::load(qdfuzz::writeTemp(d, n, ".psd"));
    return 0;
}
