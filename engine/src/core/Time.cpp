#include "qd/core/Time.h"

#include <cmath>
#include <cstdio>

namespace qd {

std::string toTimecode(Time t, FrameRate rate) {
    int64_t frame = rate.frameAt(t);
    int64_t fpsRounded = static_cast<int64_t>(std::llround(rate.fps.toDouble()));
    if (fpsRounded <= 0) fpsRounded = 1;
    bool negative = frame < 0;
    if (negative) frame = -frame;
    int64_t ff = frame % fpsRounded;
    int64_t totalSec = frame / fpsRounded;
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%s%02lld:%02lld:%02lld:%02lld", negative ? "-" : "",
                  static_cast<long long>(totalSec / 3600), static_cast<long long>((totalSec / 60) % 60),
                  static_cast<long long>(totalSec % 60), static_cast<long long>(ff));
    return buf;
}

} // namespace qd
