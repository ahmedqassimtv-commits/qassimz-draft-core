#pragma once
extern "C" {
#include <libavutil/error.h>
}
#include <string>

namespace qd {
inline std::string ffErr(int code) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(code, buf, sizeof(buf));
    return buf;
}
} // namespace qd
