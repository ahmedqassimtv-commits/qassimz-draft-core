// Draft Core engine (EffectDraft Space) - still-image export through FFmpeg's image encoders.
// The encoders emit complete files (PNG, JPEG, TIFF, WebP, OpenEXR), so one packet = one file.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

#include "FFmpegCommon.h"
#include "qd/media/Media.h"

namespace qd {

namespace {

struct Codec {
    const char* encoder;
    AVPixelFormat srcFmt;  // what we hand to sws (or fill directly)
    AVPixelFormat encFmt;  // what the encoder takes
};

Result<Codec> pickCodec(const std::string& ext, int depth) {
    const bool deep = depth > 8;
    if (ext == ".png") return Codec{"png", deep ? AV_PIX_FMT_RGBA64BE : AV_PIX_FMT_RGBA, deep ? AV_PIX_FMT_RGBA64BE : AV_PIX_FMT_RGBA};
    if (ext == ".tif" || ext == ".tiff")
        return Codec{"tiff", deep ? AV_PIX_FMT_RGBA64LE : AV_PIX_FMT_RGBA, deep ? AV_PIX_FMT_RGBA64LE : AV_PIX_FMT_RGBA};
    if (ext == ".jpg" || ext == ".jpeg") return Codec{"mjpeg", AV_PIX_FMT_RGBA, AV_PIX_FMT_YUVJ444P};
    if (ext == ".webp") return Codec{"libwebp", AV_PIX_FMT_RGBA, AV_PIX_FMT_BGRA};
    if (ext == ".exr") return Codec{"exr", AV_PIX_FMT_GBRAPF32LE, AV_PIX_FMT_GBRAPF32LE};
    return makeError("unsupported image format '" + ext + "' (png, jpg, tif, webp, exr, psd)");
}

} // namespace

Result<void> writeImageFFmpeg(const Image& img, const std::string& path, const std::string& ext, const ImageWriteOptions& o) {
    auto pc = pickCodec(ext, o.bitDepth);
    if (!pc) return pc.error();
    const Codec c = *pc;
    const AVCodec* codec = avcodec_find_encoder_by_name(c.encoder);
    if (!codec) return makeError(std::string("image encoder not available: ") + c.encoder);

    const int w = img.width(), h = img.height();
    AVCodecContext* ctx = avcodec_alloc_context3(codec);
    AVFrame* src = av_frame_alloc();
    AVFrame* enc = av_frame_alloc();
    AVPacket* pkt = av_packet_alloc();
    SwsContext* sws = nullptr;
    auto cleanup = [&] {
        sws_freeContext(sws);
        av_packet_free(&pkt);
        av_frame_free(&enc);
        av_frame_free(&src);
        avcodec_free_context(&ctx);
    };

    ctx->width = w;
    ctx->height = h;
    ctx->pix_fmt = c.encFmt;
    ctx->time_base = AVRational{1, 25};
    const int q = std::clamp(o.quality, 1, 100);
    if (std::string(c.encoder) == "mjpeg") {
        ctx->flags |= AV_CODEC_FLAG_QSCALE;
        ctx->global_quality = FF_QP2LAMBDA * std::clamp(int(std::lround(31 - (q - 1) * 29.0 / 99.0)), 2, 31);
        ctx->color_range = AVCOL_RANGE_JPEG;
    } else if (std::string(c.encoder) == "libwebp") {
        av_opt_set_double(ctx->priv_data, "quality", q, 0);
        if (q >= 100) av_opt_set_int(ctx->priv_data, "lossless", 1, 0);
    } else if (std::string(c.encoder) == "exr") {
        av_opt_set(ctx->priv_data, "compression", "zip16", 0);
    } else if (std::string(c.encoder) == "tiff") {
        av_opt_set(ctx->priv_data, "compression_algo", "deflate", 0);
    }
    if (int e = avcodec_open2(ctx, codec, nullptr); e < 0) {
        cleanup();
        return makeError("open image encoder: " + ffErr(e));
    }

    enc->format = c.encFmt;
    enc->width = w;
    enc->height = h;
    if (av_frame_get_buffer(enc, 0) < 0) { cleanup(); return makeError("out of memory"); }

    if (c.srcFmt == AV_PIX_FMT_GBRAPF32LE) {
        // Scene-linear float, premultiplied (OpenEXR convention): no transfer curve.
        for (int y = 0; y < h; ++y) {
            const float* s = img.row(y);
            auto* g = reinterpret_cast<float*>(enc->data[0] + y * enc->linesize[0]);
            auto* b = reinterpret_cast<float*>(enc->data[1] + y * enc->linesize[1]);
            auto* r = reinterpret_cast<float*>(enc->data[2] + y * enc->linesize[2]);
            auto* a = reinterpret_cast<float*>(enc->data[3] + y * enc->linesize[3]);
            for (int x = 0; x < w; ++x, s += 4) { r[x] = s[0]; g[x] = s[1]; b[x] = s[2]; a[x] = s[3]; }
        }
    } else {
        // Straight-alpha, sRGB-encoded, 8 or 16 bit.
        src->format = c.srcFmt;
        src->width = w;
        src->height = h;
        if (av_frame_get_buffer(src, 0) < 0) { cleanup(); return makeError("out of memory"); }
        const bool deep = c.srcFmt == AV_PIX_FMT_RGBA64BE || c.srcFmt == AV_PIX_FMT_RGBA64LE;
        const bool be = c.srcFmt == AV_PIX_FMT_RGBA64BE;
        for (int y = 0; y < h; ++y) {
            const float* s = img.row(y);
            uint8_t* d = src->data[0] + y * src->linesize[0];
            for (int x = 0; x < w; ++x, s += 4) {
                const float a = std::clamp(s[3], 0.0f, 1.0f);
                float v[4];
                for (int k = 0; k < 3; ++k) v[k] = a > 1e-6f ? linearToSrgb(std::clamp(s[k] / a, 0.0f, 1.0f)) : 0.0f;
                v[3] = a;
                for (int k = 0; k < 4; ++k) {
                    if (deep) {
                        const uint16_t u = uint16_t(std::lround(v[k] * 65535.0f));
                        d[x * 8 + k * 2 + (be ? 0 : 1)] = uint8_t(u >> 8);
                        d[x * 8 + k * 2 + (be ? 1 : 0)] = uint8_t(u & 0xFF);
                    } else {
                        d[x * 4 + k] = uint8_t(std::lround(v[k] * 255.0f));
                    }
                }
            }
        }
        if (c.srcFmt == c.encFmt) {
            av_frame_copy(enc, src);
        } else {
            sws = sws_getContext(w, h, c.srcFmt, w, h, c.encFmt, SWS_BICUBIC | SWS_ACCURATE_RND | SWS_FULL_CHR_H_INT,
                                 nullptr, nullptr, nullptr);
            if (!sws) { cleanup(); return makeError("pixel conversion unavailable"); }
            if (c.encFmt == AV_PIX_FMT_YUVJ444P) {
                // Full-range BT.601 as JFIF expects.
                const int* coef = sws_getCoefficients(SWS_CS_ITU601);
                sws_setColorspaceDetails(sws, coef, 1, coef, 1, 0, 1 << 16, 1 << 16);
            }
            sws_scale(sws, src->data, src->linesize, 0, h, enc->data, enc->linesize);
        }
    }
    enc->pts = 0;

    std::vector<uint8_t> bytes;
    int e = avcodec_send_frame(ctx, enc);
    if (e >= 0) e = avcodec_send_frame(ctx, nullptr);
    while (e >= 0) {
        e = avcodec_receive_packet(ctx, pkt);
        if (e < 0) break;
        bytes.insert(bytes.end(), pkt->data, pkt->data + pkt->size);
        av_packet_unref(pkt);
    }
    cleanup();
    if (bytes.empty()) return makeError("image encoder produced no data");

    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary);
        if (!f) return makeError("cannot write " + path);
        f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        if (!f) return makeError("write failed " + path);
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) return makeError(ec.message());
    return {};
}

} // namespace qd
