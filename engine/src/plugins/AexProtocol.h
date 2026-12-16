#pragma once
// Draft Core engine - the wire between the engine and qd-aex-host.exe, the separate process that runs one Adobe
// After Effects effect plugin (.aex). Plain data only: no Adobe type crosses this boundary, so the engine builds
// without the Adobe SDK and only the host is compiled against it (on the owner's machine).
//
// Every message is a Header followed by `size` payload bytes, over the host's stdin (requests) and stdout
// (replies). A reply's `op` is 0 for success; otherwise the payload is a UTF-8 message.
#include <cstdint>

namespace qd::aexproto {

inline constexpr std::uint32_t kMagic = 0x58454151u;  // "QAEX"
inline constexpr std::uint64_t kMaxPayload = 512ull << 20;
inline constexpr std::uint32_t kMaxSide = 16384;
inline constexpr std::uint32_t kMaxParams = 512;

enum class Op : std::uint32_t {
    Describe = 1,  // reply: JSON {"name","category","deep","smartRender","float","outFlags","outFlags2","params":[...]}
    Render = 2,    // payload: RenderRequest, double values[paramCount * 4], float pixels[width * height * 4]
    Quit = 3,
};

struct Header {
    std::uint32_t magic = kMagic;
    std::uint32_t op = 0;    // Op for a request; 0 or an error code for a reply
    std::uint64_t size = 0;  // payload bytes that follow
};

// Pixels both ways: 32-bit float ARGB, straight alpha, sRGB-encoded (1.0 = white; brighter values pass through).
// The host converts to the depth the plugin works in (8, 16 or 32 bits per channel).
struct RenderRequest {
    std::uint32_t width = 0, height = 0;
    std::int64_t timeNum = 0, timeDen = 1;        // time of the frame, seconds as a fraction
    std::int64_t frameNum = 1, frameDen = 25;     // duration of one frame, seconds as a fraction
    std::uint32_t paramCount = 0;                 // parameters after the input layer, in Describe order
    std::uint32_t reserved = 0;
};

} // namespace qd::aexproto
