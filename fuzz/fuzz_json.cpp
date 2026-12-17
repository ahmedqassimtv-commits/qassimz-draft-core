// Fuzz target: the engine's JSON parser (projects, panels, bridge requests, plugin descriptions).
#include <string_view>

#include "fuzz_common.h"
#include "qd/core/Json.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    qdfuzz::quiet();
    auto j = qd::Json::parse(std::string_view(reinterpret_cast<const char*>(d), n));
    if (j) (void)j.value().dump(1);  // what parsed must also print
    return 0;
}
