// Fuzz target: the render cache's frame codec (qd::framecodec::decode).
#include "fuzz_common.h"
#include "qd/media/FrameCodec.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    qdfuzz::quiet();
    (void)qd::framecodec::decode(d, n);
    return 0;
}
