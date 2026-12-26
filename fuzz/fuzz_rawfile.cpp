// Fuzz target: the files of cameras (qd::photo::readCamera and developCamera).
#include <span>
#include <utility>

#include "fuzz_common.h"
#include "qd/photo/RawFile.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    qdfuzz::quiet();
    if (auto p = qd::photo::readCamera(std::span(d, n)); p && p->px.size() < 400000) (void)qd::photo::developCamera(std::move(*p), nullptr);
    return 0;
}
