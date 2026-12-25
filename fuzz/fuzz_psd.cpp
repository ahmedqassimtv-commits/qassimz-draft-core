// Fuzz target: Photoshop documents (qd::psd::load: layers, masks, compression), and as FotoDraft opens them, by rows into tiles.
#include "fuzz_common.h"
#include "qd/interop/Psd.h"
#include "qd/photo/Files.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    qdfuzz::quiet();
    const auto path = qdfuzz::writeTemp(d, n, ".psd");
    (void)qd::psd::load(path);
    (void)qd::photo::openFile(path);
    return 0;
}
