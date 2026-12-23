// Fuzz target: FotoDraft documents (qd::photo::openFile on .ftd): the ZIP, the tree, the packed pixels.
#include "fuzz_common.h"
#include "qd/photo/Commands.h"
#include "qd/photo/Files.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    qdfuzz::quiet();
    (void)qd::photo::openFile(qdfuzz::writeTemp(d, n, ".ftd"));
    (void)qd::photo::unpack({d, n});
    return 0;
}
