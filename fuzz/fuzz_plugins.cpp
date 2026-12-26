// Fuzz target: what a plug-in file made for Photoshop says of itself (qd::photo::readFilterPlugins: the resources of a
// Windows program file and the lists in them). Nothing of the file is run.
#include <span>

#include "fuzz_common.h"
#include "qd/photo/Plugins.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    qdfuzz::quiet();
    if (const auto r = qd::photo::readFilterPlugins(std::span(d, n), "a.8bf")) for (const auto& p : r.value()) (void)qd::photo::pluginCase(p, true, true);
    return 0;
}
