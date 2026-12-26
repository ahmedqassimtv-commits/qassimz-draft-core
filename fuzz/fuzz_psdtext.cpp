// Fuzz target: the type layers of .psd files (qd::photo::textFromPsd: a descriptor, the engine data inside it, a warp).
#include <span>
#include <string>
#include <vector>

#include "../engine/src/photo/TypePsd.h"
#include "fuzz_common.h"

// fontconfig keeps what it read of the machine's fonts to the end, as tests/lsan.supp says for the other tests.
extern "C" const char* __lsan_default_suppressions() { return "leak:libfontconfig.so"; }

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    qdfuzz::quiet();
    qd::photo::TextSpec text;
    qd::photo::Affine at;
    std::vector<std::string> missing;
    (void)qd::photo::textFromPsd(std::span(d, n), 72, text, at, missing);
    return 0;
}
