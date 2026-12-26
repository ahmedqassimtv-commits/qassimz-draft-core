#pragma once
// Draft Core engine - the wire between the engine and qd-8bf-host.exe, the process of its own that runs one filter
// plug-in made for Photoshop (.8bf). A Frame, then `size` bytes; both ways over a pair of pipes. What a picture is made of
// goes as straight 8-bit RGBA, the selection as one byte a pixel.
#include <cstdint>

namespace qd::photo::plugin_wire {
inline constexpr std::uint32_t kMagic = 0x46384451u;
inline constexpr std::uint64_t kMost = 2ull << 30;
enum class Kind : std::uint32_t {
    Start = 1,      // to the host: u32 how long the JSON is, the JSON, RGBA, and the selection where there is one
    Cancel = 2,     // to the host
    Progress = 10,  // from it: u32, of a hundred
    Done = 11,      // RGBA of the same size
    Cancelled = 12,
    Failed = 13,    // UTF-8: why
};
struct Frame {
    std::uint32_t magic = kMagic, kind = 0;
    std::uint64_t size = 0;
};
}  // namespace qd::photo::plugin_wire
