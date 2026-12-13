#pragma once
extern "C" {
#include <libavutil/error.h>
#include <libavutil/pixfmt.h>
#include <libavutil/pixdesc.h>
}
#include <cstdint>
#include <string>

namespace qd {
inline std::string ffErr(int code) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(code, buf, sizeof(buf));
    return buf;
}
// Colour tags as one comparable string; unspecified primaries/transfer/matrix count as BT.709 (what HD
// video means when it says nothing), unspecified range as limited.
inline std::string colorKey(AVColorPrimaries p, AVColorTransferCharacteristic t, AVColorSpace m, AVColorRange r) {
    auto nm = [](const char* n) { return n ? std::string(n) : std::string("?"); };
    if (p == AVCOL_PRI_UNSPECIFIED) p = AVCOL_PRI_BT709;
    if (t == AVCOL_TRC_UNSPECIFIED) t = AVCOL_TRC_BT709;
    if (m == AVCOL_SPC_UNSPECIFIED) m = AVCOL_SPC_BT709;
    if (r == AVCOL_RANGE_UNSPECIFIED) r = AVCOL_RANGE_MPEG;
    return nm(av_color_primaries_name(p)) + "/" + nm(av_color_transfer_name(t)) + "/" + nm(av_color_space_name(m)) + "/" +
           nm(av_color_range_name(r));
}

// DNxHD/HR compression id: big-endian 32-bit at byte 0x28 of every frame.
inline int dnxCid(const uint8_t* d, int size) {
    if (!d || size < 0x2C) return 0;
    return int(uint32_t(d[0x28]) << 24 | uint32_t(d[0x29]) << 16 | uint32_t(d[0x2A]) << 8 | uint32_t(d[0x2B]));
}

} // namespace qd
