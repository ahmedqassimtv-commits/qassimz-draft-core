// Draft Core engine (EffectDraft Space) - frame codec when built without FFmpeg: nothing is stored.
#include "qd/media/FrameCodec.h"

#include <cmath>

namespace qd::framecodec {

bool storable(const Image& image) {
    const float* p = image.data();
    const size_t n = image.pixelCount() * 4;
    for (size_t i = 0; i < n; ++i)
        if (!std::isfinite(p[i])) return false;
    return true;
}

#ifndef QD_HAS_FFMPEG
bool available() { return false; }
Result<std::vector<uint8_t>> encode(const Image&) { return makeError("built without FFmpeg: no frame codec"); }
Result<Image> decode(const uint8_t*, size_t) { return makeError("built without FFmpeg: no frame codec"); }
#endif

} // namespace qd::framecodec
