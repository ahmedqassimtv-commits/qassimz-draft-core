// Fuzz target: Photoshop's brush files (qd::photo::readAbr: tips, patterns, settings, folders), old and new.
#include <span>

#include "fuzz_common.h"
#include "qd/photo/Brush.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    qdfuzz::quiet();
    (void)qd::photo::readAbr(std::span(d, n));
    return 0;
}
