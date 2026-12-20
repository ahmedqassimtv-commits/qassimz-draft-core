#pragma once
// Draft Core engine (EffectDraft Space) - compact storage for rendered frames (the disk render cache).
//
// A rendered frame is kept as one ProRes 4444 frame (10-bit 4:4:4, plus alpha when it has transparency).
// Pixels are stored sRGB-encoded with straight colour, like video, so the bits are spent where the eye sees
// them, and 4:4:4 keeps colour edges (titles, graphics). About 1-1.5 MB per 1080p frame instead of 33 MB of
// float, and fast to decode.
// Lossy, visually transparent (Premiere's own preview files are ProRes on macOS). Values outside 0..1 (overs
// from grading) are stored clipped, as the program monitor and video export show them; frames holding NaN or
// infinity are refused.
#include <cstdint>
#include <vector>

#include "qd/core/Result.h"
#include "qd/image/Image.h"

namespace qd::framecodec {

bool available();  // false when built without FFmpeg
// The frame as bytes (small header + ProRes packet).
Result<std::vector<uint8_t>> encode(const Image& image);
Result<Image> decode(const uint8_t* data, size_t size);
inline Result<Image> decode(const std::vector<uint8_t>& bytes) { return decode(bytes.data(), bytes.size()); }
// Can this frame be stored (no NaN / infinity)?
bool storable(const Image& image);

} // namespace qd::framecodec
