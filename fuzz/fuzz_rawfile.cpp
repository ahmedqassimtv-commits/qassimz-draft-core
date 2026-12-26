// Fuzz target: the files of cameras (qd::photo::readCamera and developCamera).
#include <span>
#include <utility>

#include "fuzz_common.h"
#include "qd/photo/RawFile.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    qdfuzz::quiet();
    // Every pixel is a few hundred watched steps here: 266,624 of them take 15 ms in the program and 30 s in this build. What a
    // size can bring out is there in a small one too.
    if (auto p = qd::photo::readCamera(std::span(d, n)); p && p->px.size() < 40000) (void)qd::photo::developCamera(std::move(*p), nullptr);
    return 0;
}
