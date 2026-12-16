// Draft Core fuzz targets (libFuzzer): every reader of a file someone else made gets bytes it never expected.
// A reader may refuse anything; it may never crash, read out of bounds, leak, hang or hit undefined behaviour.
// Build: cmake -B build-fuzz -DQD_FUZZERS=ON (clang); run: ./build-fuzz/fuzz-<name> -max_total_time=60 <corpus>.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <unistd.h>

#include "qd/core/Log.h"

namespace qdfuzz {
// Readers that take a path get the input through a file in memory-backed /dev/shm, one per process.
inline std::string writeTemp(const uint8_t* data, size_t size, const char* ext) {
    static const std::string base = "/dev/shm/qd-fuzz-" + std::to_string(::getpid());
    const std::string path = base + ext;
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        if (size) std::fwrite(data, 1, size, f);
        std::fclose(f);
    }
    return path;
}
inline void quiet() {
    static bool once = [] { qd::Log::setLevel(qd::LogLevel::Error); return true; }();
    (void)once;
}
} // namespace qdfuzz
