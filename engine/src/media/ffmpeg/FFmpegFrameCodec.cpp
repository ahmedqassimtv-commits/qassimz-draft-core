// Draft Core engine (EffectDraft Suite) - rendered frames as single ProRes frames (see FrameCodec.h).
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
}

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "FFmpegCommon.h"
#include "qd/core/JobSystem.h"
#include "qd/media/FrameCodec.h"

namespace qd::framecodec {

namespace {

constexpr uint32_t kMagic = 0x31464451;  // "QDF1"
struct Header {
    uint32_t magic;
    int32_t width, height;
    int32_t alpha;  // 1 = ProRes 4444 with alpha
};

const std::array<float, 65536>& decodeLut() {  // 16-bit sRGB code -> linear
    static const auto lut = [] {
        std::array<float, 65536> t{};
        for (int i = 0; i < 65536; ++i) t[i] = srgbToLinear(float(i) / 65535.0f);
        return t;
    }();
    return lut;
}

// Linear -> sRGB-encoded, through a table over the linear value in 1/65535 steps (error far below the
// 10-bit step of the stored frame; a pow() per channel cost more than the ProRes encode itself).
const std::array<float, 65537>& encodeLut() {
    static const auto lut = [] {
        std::array<float, 65537> t{};
        for (int i = 0; i <= 65536; ++i) t[i] = linearToSrgb(std::min(1.0f, float(i) / 65535.0f));
        return t;
    }();
    return lut;
}
float toSrgb(float v) {
    const float x = std::clamp(v, 0.0f, 1.0f) * 65535.0f;
    const int i = int(x);
    const auto& t = encodeLut();
    return t[i] + (t[i + 1] - t[i]) * (x - float(i));
}

bool hasAlpha(const Image& img) {
    const float* p = img.data();
    for (size_t i = 0, n = img.pixelCount(); i < n; ++i)
        if (p[i * 4 + 3] < 1.0f - 1.0f / 8192.0f) return true;
    return false;
}

struct FrameDel { void operator()(AVFrame* f) const { av_frame_free(&f); } };
struct CtxDel { void operator()(AVCodecContext* c) const { avcodec_free_context(&c); } };
struct PktDel { void operator()(AVPacket* p) const { av_packet_free(&p); } };

} // namespace

bool available() {
    return avcodec_find_encoder_by_name("prores_ks") != nullptr && avcodec_find_decoder(AV_CODEC_ID_PRORES) != nullptr;
}

// Straight sRGB-encoded R'G'B' <-> full-range BT.709 Y'CbCr, computed here (exactly the same both ways)
// rather than through swscale: 4:4:4, no chroma loss, so stored titles and graphics keep their colour edges.
constexpr float kr = 0.2126f, kb = 0.0722f, kg = 1.0f - kr - kb;

Result<std::vector<uint8_t>> encode(const Image& image) {
    if (!available()) return makeError("no ProRes encoder");
    if (!storable(image)) return makeError("frame holds NaN or infinity (not stored)");
    const int w = image.width(), h = image.height();
    if (w < 2 || h < 2) return makeError("frame too small");
    const bool alpha = hasAlpha(image);

    const AVCodec* codec = avcodec_find_encoder_by_name("prores_ks");
    std::unique_ptr<AVCodecContext, CtxDel> ctx(avcodec_alloc_context3(codec));
    ctx->width = w;
    ctx->height = h;
    ctx->time_base = AVRational{1, 25};
    ctx->pix_fmt = alpha ? AV_PIX_FMT_YUVA444P10LE : AV_PIX_FMT_YUV444P10LE;
    ctx->color_range = AVCOL_RANGE_JPEG;
    ctx->colorspace = AVCOL_SPC_BT709;
    ctx->thread_count = 1;  // callers render several frames at once
    // Fixed fine quantiser: no per-slice rate search (4x faster), quality set by the quantiser, not a bitrate.
    ctx->flags |= AV_CODEC_FLAG_QSCALE;
    ctx->global_quality = FF_QP2LAMBDA * 4;
    av_opt_set(ctx->priv_data, "profile", "4444", 0);
    if (alpha) av_opt_set_int(ctx->priv_data, "alpha_bits", 16, 0);
    if (int e = avcodec_open2(ctx.get(), codec, nullptr); e < 0) return makeError("prores encoder: " + ffErr(e));

    std::unique_ptr<AVFrame, FrameDel> frame(av_frame_alloc());
    frame->format = ctx->pix_fmt;
    frame->width = w;
    frame->height = h;
    frame->color_range = AVCOL_RANGE_JPEG;
    frame->colorspace = AVCOL_SPC_BT709;
    if (int e = av_frame_get_buffer(frame.get(), 0); e < 0) return makeError("frame buffer: " + ffErr(e));
    auto q10 = [](float v) { return static_cast<uint16_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 1023.0f)); };
    JobSystem::instance().parallelFor(0, size_t(h), 8, [&](size_t y0, size_t y1) {
        for (size_t y = y0; y < y1; ++y) {
            const float* s = image.row(int(y));
            auto* Y = reinterpret_cast<uint16_t*>(frame->data[0] + y * frame->linesize[0]);
            auto* U = reinterpret_cast<uint16_t*>(frame->data[1] + y * frame->linesize[1]);
            auto* V = reinterpret_cast<uint16_t*>(frame->data[2] + y * frame->linesize[2]);
            auto* A = alpha ? reinterpret_cast<uint16_t*>(frame->data[3] + y * frame->linesize[3]) : nullptr;
            for (int x = 0; x < w; ++x, s += 4) {
                const float a = s[3];
                const float inv = a > 1e-6f ? 1.0f / a : 0.0f;
                const float r = toSrgb(s[0] * inv);
                const float g = toSrgb(s[1] * inv);
                const float b = toSrgb(s[2] * inv);
                const float yy = kr * r + kg * g + kb * b;
                Y[x] = q10(yy);
                U[x] = q10((b - yy) / (2.0f * (1.0f - kb)) + 0.5f);
                V[x] = q10((r - yy) / (2.0f * (1.0f - kr)) + 0.5f);
                if (A) A[x] = q10(a);
            }
        }
    });
    frame->pts = 0;

    std::unique_ptr<AVPacket, PktDel> pkt(av_packet_alloc());
    if (int e = avcodec_send_frame(ctx.get(), frame.get()); e < 0) return makeError("prores encode: " + ffErr(e));
    avcodec_send_frame(ctx.get(), nullptr);
    if (int e = avcodec_receive_packet(ctx.get(), pkt.get()); e < 0) return makeError("prores encode: " + ffErr(e));

    std::vector<uint8_t> out(sizeof(Header) + size_t(pkt->size));
    const Header hd{kMagic, w, h, alpha ? 1 : 0};
    std::memcpy(out.data(), &hd, sizeof hd);
    std::memcpy(out.data() + sizeof hd, pkt->data, size_t(pkt->size));
    return out;
}

Result<Image> decode(const uint8_t* data, size_t size) {
    Header hd{};
    if (size <= sizeof hd) return makeError("frame file too short");
    std::memcpy(&hd, data, sizeof hd);
    if (hd.magic != kMagic || hd.width < 2 || hd.height < 2 || hd.width > 32768 || hd.height > 32768)
        return makeError("not a Draft frame file");
    const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_PRORES);
    if (!codec) return makeError("no ProRes decoder");
    std::unique_ptr<AVCodecContext, CtxDel> ctx(avcodec_alloc_context3(codec));
    ctx->width = hd.width;
    ctx->height = hd.height;
    ctx->codec_tag = MKTAG('a', 'p', '4', 'h');  // ProRes 4444 (the container's tag; there is no container)
    ctx->thread_count = 0;  // slice threads: playback decodes one frame at a time
    ctx->thread_type = FF_THREAD_SLICE;
    if (int e = avcodec_open2(ctx.get(), codec, nullptr); e < 0) return makeError("prores decoder: " + ffErr(e));

    std::unique_ptr<AVPacket, PktDel> pkt(av_packet_alloc());
    if (av_new_packet(pkt.get(), int(size - sizeof hd)) < 0) return makeError("out of memory");
    std::memcpy(pkt->data, data + sizeof hd, size - sizeof hd);
    pkt->flags |= AV_PKT_FLAG_KEY;
    std::unique_ptr<AVFrame, FrameDel> frame(av_frame_alloc());
    if (int e = avcodec_send_packet(ctx.get(), pkt.get()); e < 0) return makeError("prores decode: " + ffErr(e));
    avcodec_send_packet(ctx.get(), nullptr);
    if (int e = avcodec_receive_frame(ctx.get(), frame.get()); e < 0) return makeError("prores decode: " + ffErr(e));
    if (frame->width != hd.width || frame->height != hd.height) return makeError("frame size mismatch");
    // The decoder picks its own layout (10 or 12 bits, alpha plane or not): read whatever it gives.
    const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get(AVPixelFormat(frame->format));
    if (!desc || desc->nb_components < 3 || (desc->flags & AV_PIX_FMT_FLAG_RGB) || desc->comp[0].depth <= 8)
        return makeError("unexpected decoded format");
    const float scale = 1.0f / float((1 << desc->comp[0].depth) - 1);
    const int cw = desc->log2_chroma_w, ch = desc->log2_chroma_h;
    const bool alpha = hd.alpha != 0 && desc->nb_components == 4;

    const int w = hd.width, h = hd.height;
    const auto& lut = decodeLut();
    auto lin = [&](float v) { return lut[size_t(std::lround(std::clamp(v, 0.0f, 1.0f) * 65535.0f))]; };
    Image img = Image::uninitialized(w, h);
    JobSystem::instance().parallelFor(0, size_t(h), 8, [&](size_t y0, size_t y1) {
        for (size_t y = y0; y < y1; ++y) {
            const auto* Y = reinterpret_cast<const uint16_t*>(frame->data[0] + y * frame->linesize[0]);
            const auto* U = reinterpret_cast<const uint16_t*>(frame->data[1] + (y >> ch) * frame->linesize[1]);
            const auto* V = reinterpret_cast<const uint16_t*>(frame->data[2] + (y >> ch) * frame->linesize[2]);
            const auto* A = alpha ? reinterpret_cast<const uint16_t*>(frame->data[3] + y * frame->linesize[3]) : nullptr;
            float* d = img.row(int(y));
            for (int x = 0; x < w; ++x, d += 4) {
                const float yy = Y[x] * scale, cb = U[x >> cw] * scale - 0.5f, cr = V[x >> cw] * scale - 0.5f;
                const float r = yy + 2.0f * (1.0f - kr) * cr;
                const float b = yy + 2.0f * (1.0f - kb) * cb;
                const float g = (yy - kr * r - kb * b) / kg;
                const float a = A ? std::clamp(A[x] * scale, 0.0f, 1.0f) : 1.0f;
                d[0] = lin(r) * a;
                d[1] = lin(g) * a;
                d[2] = lin(b) * a;
                d[3] = a;
            }
        }
    });
    return img;
}

} // namespace qd::framecodec
