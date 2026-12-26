// Draft Core engine (EffectDraft Suite) - FFmpeg encoding backend (export).
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "FFmpegCommon.h"
#include "FFmpegHw.h"
#include "qd/media/Palette.h"
#include "qd/color/ColorManagement.h"
#include "qd/core/JobSystem.h"
#include "qd/core/Log.h"
#include "qd/media/Media.h"

namespace qd {

namespace {

// The colour a file declares, in the words the error messages use, and in FFmpeg's own values.
const char* primariesName(EncodePrimaries p) {
    switch (p) {
    case EncodePrimaries::Rec2020: return "Rec.2020";
    case EncodePrimaries::DisplayP3: return "Display P3";
    case EncodePrimaries::Rec709: break;
    }
    return "Rec.709";
}

const char* transferName(EncodeTransfer t) {
    switch (t) {
    case EncodeTransfer::BT1886: return "BT.1886";
    case EncodeTransfer::SRGB: return "sRGB";
    case EncodeTransfer::PQ: return "PQ (ST 2084)";
    case EncodeTransfer::HLG: return "HLG";
    case EncodeTransfer::Linear: return "linear";
    case EncodeTransfer::BT709: break;
    }
    return "BT.709";
}

AVColorPrimaries avPrimaries(EncodePrimaries p) {
    switch (p) {
    case EncodePrimaries::Rec2020: return AVCOL_PRI_BT2020;
    case EncodePrimaries::DisplayP3: return AVCOL_PRI_SMPTE432;
    case EncodePrimaries::Rec709: break;
    }
    return AVCOL_PRI_BT709;
}

AVColorTransferCharacteristic avTransfer(EncodeTransfer t) {
    switch (t) {
    // FFmpeg has no BT.1886 transfer value: the tag for a display-encoded Rec.709 stream is BT.709, and the
    // difference between the two curves is below what a container can say.
    case EncodeTransfer::BT1886: return AVCOL_TRC_BT709;
    case EncodeTransfer::SRGB: return AVCOL_TRC_IEC61966_2_1;
    case EncodeTransfer::PQ: return AVCOL_TRC_SMPTE2084;
    case EncodeTransfer::HLG: return AVCOL_TRC_ARIB_STD_B67;
    case EncodeTransfer::Linear: return AVCOL_TRC_LINEAR;
    case EncodeTransfer::BT709: break;
    }
    return AVCOL_TRC_BT709;
}

AVColorSpace avMatrix(EncodeMatrix m) { return m == EncodeMatrix::BT2020NCL ? AVCOL_SPC_BT2020_NCL : AVCOL_SPC_BT709; }
int swsMatrix(EncodeMatrix m) { return m == EncodeMatrix::BT2020NCL ? SWS_CS_BT2020 : SWS_CS_ITU709; }

// The smallest frame an encoder accepts. Its own error does not say the size is the reason, so the writer does.
struct MinimumSize {
    const char* encoder;
    int width, height;
};
constexpr MinimumSize kMinimumSizes[] = {{"libsvtav1", 64, 64}, {"dnxhd", 256, 120}};

class FFmpegWriter final : public MediaWriter {
public:
    ~FFmpegWriter() override {
        // A writer whose open() failed never wrote a header: there is nothing to flush (its encoder may not even
        // be open), so it is only freed.
        if (!m_finished && m_fmt && m_headerWritten) (void)finish();
        if (m_swr) swr_free(&m_swr);
        if (m_converted) av_audio_fifo_free(m_converted);
        av_frame_free(&m_vframe);
        av_frame_free(&m_aframe);
        av_packet_free(&m_pkt);
        avcodec_free_context(&m_venc);
        avcodec_free_context(&m_aenc);
        if (m_fmt) {
            if (!(m_fmt->oformat->flags & AVFMT_NOFILE)) avio_closep(&m_fmt->pb);
            avformat_free_context(m_fmt);
        }
    }

    Result<void> open(const std::string& path, const EncodeSettings& s) {
        m_settings = s;
        // What the render path can fill, checked before anything is allocated. It hands the encoder 8-bit RGBA in
        // Rec.709, display-encoded; a file that declares anything else is labelled as data it does not hold, and that
        // is the one thing an export must never do quietly.
        if (s.hdr()) {  // from the linear picture, not from the 8-bit one
            if (s.primaries != EncodePrimaries::Rec2020 || s.matrix != EncodeMatrix::BT2020NCL || s.range != EncodeRange::Limited)
                return makeError(std::string("an HDR file in ") + transferName(s.transfer) + " is Rec.2020, in video range");
            if (s.bitDepth < 10) return makeError(std::string("an HDR file in ") + transferName(s.transfer) + " needs 10 bits a channel");
        } else if (s.primaries != EncodePrimaries::Rec709)
            return makeError(std::string("this export cannot fill ") + primariesName(s.primaries) +
                             " primaries: the render path is Rec.709. Convert with the Color Space Transform effect "
                             "and export a Rec.709 file.");
        if (s.transfer == EncodeTransfer::Linear)
            return makeError(
                "this export cannot fill a linear transfer: the render path hands the encoder display-encoded values");
        if (s.bitDepth != 8 && s.bitDepth != 10 && s.bitDepth != 12)
            return makeError("bit depth " + std::to_string(s.bitDepth) + " is not 8, 10 or 12");
        if (s.bitDepth > 8 && !s.hdr())
            QD_WARN("exporting {} bits from the 8-bit render path: the extra bits carry no extra precision", s.bitDepth);
        av_log_set_level(AV_LOG_ERROR);
        // The container the caller named, or the one FFmpeg reads from the file name. Naming it matters where an
        // extension does not mean what a user means by it: .m4v is raw MPEG-4 video to FFmpeg, an Apple .m4v is
        // the ipod muxer.
        const char* container = s.container.empty() ? nullptr : s.container.c_str();
        m_metadata = s.metadata;
        if (int e = avformat_alloc_output_context2(&m_fmt, nullptr, container, path.c_str()); e < 0 || !m_fmt)
            return makeError("output format: " + ffErr(e));
        m_pkt = av_packet_alloc();

        // Audio only: a file with a sound stream and no picture at all.
        if (s.audioOnly) {
            if (auto r = openAudio(s); !r) return r;
            return openFile(path);
        }

        // ---- video: first encoder of the candidate list that opens (GPU encoders fail to open without one)
        const AVCodec* vc = nullptr;
        AVPixelFormat inFmt = AV_PIX_FMT_YUV420P;
        std::string tried;
        for (const auto& cand : ffhw::encoderCandidates(s)) {
            const AVCodec* codec = avcodec_find_encoder_by_name(cand.name.c_str());
            if (!codec) continue;
            AVCodecContext* ctx = avcodec_alloc_context3(codec);
            ctx->width = s.width;
            ctx->height = s.height;
            AVRational fps{static_cast<int>(s.frameRate.fps.num), static_cast<int>(s.frameRate.fps.den)};
            ctx->time_base = av_inv_q(fps);
            ctx->framerate = fps;
            ctx->pix_fmt = ffhw::encoderInputFormat(codec, s);
            if (ctx->pix_fmt == AV_PIX_FMT_NONE) {
                tried += cand.name + " (no " + std::to_string(s.bitDepth) + "-bit input format) ";
                avcodec_free_context(&ctx);
                continue;
            }
            if (s.level > 0 && (ctx->codec_id == AV_CODEC_ID_H264 || ctx->codec_id == AV_CODEC_ID_HEVC)) ctx->level = ctx->codec_id == AV_CODEC_ID_HEVC ? s.level * 3 : s.level;
            ctx->gop_size = s.gop > 0 ? s.gop : 2 * static_cast<int>(s.frameRate.fps.toDouble() + 0.5);
            ctx->color_primaries = avPrimaries(s.primaries);
            ctx->color_trc = avTransfer(s.transfer);
            ctx->colorspace = avMatrix(s.matrix);
            ctx->color_range = s.range == EncodeRange::Full ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
            ffhw::configureEncoder(ctx, codec, s, cand.hardware);
            if (m_fmt->oformat->flags & AVFMT_GLOBALHEADER) ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
            if (int e = avcodec_open2(ctx, codec, nullptr); e < 0) {
                tried += cand.name + " (" + ffErr(e) + ") ";
                avcodec_free_context(&ctx);
                continue;
            }
            vc = codec;
            inFmt = ctx->pix_fmt;
            m_venc = ctx;
            m_encoderName = cand.name;
            m_encoderHw = cand.hardware;
            break;
        }
        if (!vc) {
            // An encoder that refuses the frame size says so in its own log and nowhere else ("Source Height must be
            // at least 64", "Input dimensions too small"): without this, a small sequence reads as a broken project
            // instead of a size the coding cannot take.
            std::string tooSmall;
            for (const auto& cand : ffhw::encoderCandidates(s))
                for (const auto& m : kMinimumSizes)
                    if (cand.name == m.encoder && (s.width < m.width || s.height < m.height))
                        tooSmall += std::string(m.encoder) + " needs at least " + std::to_string(m.width) + "x" +
                                   std::to_string(m.height) + ", this export is " + std::to_string(s.width) + "x" +
                                   std::to_string(s.height) + "; ";
            if (!tooSmall.empty()) return makeError("no video encoder could be opened: " + tooSmall + "tried " + tried);
            if (tried.empty()) {
                // Nothing was tried at all, so the old message ended at its own colon: "no video encoder could be
                // opened: " - which is what the owner read on a machine whose GPU encodes HEVC perfectly well. Name
                // the coding, say what was ruled out and why, and name the encoder that would have done it.
                const std::string& c = s.videoCodec;
                const char* software = (c == "hevc" || c == "h265")   ? "libx265"
                                       : (c == "h264" || c == "avc")  ? "libx264"
                                       : (c == "av1")                 ? "libsvtav1 or libaom-av1"
                                                                      : "the software encoder";
                std::string why = "this build has no " + c + " encoder for this export: ";
                if (s.hardware == HardwareMode::Off)
                    why += "hardware encoding is switched off for it, ";
                else
                    why += "no GPU encoder for it opened on this machine, ";
                if (!s.allowGpl)
                    why += std::string("and the software one (") + software +
                           ") is GPL and lives in the separate encoder program, which this build does not use";
                else
                    why += std::string("and the software one (") + software + ") is not in this build";
                return makeError(why);
            }
            return makeError("no video encoder could be opened: " + tried);
        }
        if (!tried.empty()) QD_INFO("encoders skipped: {}", tried);
        m_vst = avformat_new_stream(m_fmt, nullptr);
        avcodec_parameters_from_context(m_vst->codecpar, m_venc);
        m_vst->time_base = m_venc->time_base;
        m_ditherAlpha = s.ditherAlpha;
        m_keepsAlpha = s.alpha && (inFmt == AV_PIX_FMT_PAL8 || (av_pix_fmt_desc_get(inFmt)->flags & AV_PIX_FMT_FLAG_ALPHA));
        if (inFmt == AV_PIX_FMT_YUVA420P) av_dict_set(&m_vst->metadata, "alpha_mode", "1", 0);  // how WebM says so
        // The frame rate on the stream, not only in the encoder: MXF takes its edit rate from here and refuses the
        // header with "Unsupported frame rate 0/0" without it (seen on MXF + DNxHR).
        m_vst->avg_frame_rate = m_vst->r_frame_rate = m_venc->framerate;
        m_vframe = av_frame_alloc();
        m_vframe->format = inFmt;
        m_vframe->width = s.width;
        m_vframe->height = s.height;
        // On the frame as well as the encoder: ProRes writes the frame's own tags into every picture it codes.
        m_vframe->color_primaries = m_venc->color_primaries;
        m_vframe->color_trc = m_venc->color_trc;
        m_vframe->colorspace = m_venc->colorspace;
        m_vframe->color_range = m_venc->color_range;

        // ---- audio
        if (s.withAudio) {
            if (auto r = openAudio(s); !r) return r;
        }

        if (auto r = openFile(path); !r) return r;
        describeVideo(s);
        QD_INFO("exporting {} [{} {}x{}{}]", path, vc->name, s.width, s.height,
                m_aenc ? " + " + std::string(m_aenc->codec->name) : "");
        return {};
    }

    // The audio stream: the encoder the caller named (AAC when they named none), its own sample format and, when
    // it does not take the sequence's rate, the rate it does take (Opus has no 44.1 kHz mode).
    Result<void> openAudio(const EncodeSettings& s) {
        const std::string name = s.audioCodec.empty() ? std::string("aac") : s.audioCodec;
        const AVCodec* ac = avcodec_find_encoder_by_name(name.c_str());
        if (!ac) return makeError("no audio encoder '" + name + "' in this build");
        const AVSampleFormat fmt = ffhw::audioSampleFormat(ac);
        if (fmt == AV_SAMPLE_FMT_NONE)
            return makeError("audio encoder '" + name + "' accepts no sample format this build can give it");
        int rate = s.audioSampleRate > 0 ? s.audioSampleRate : s.audioFormat.sampleRate;
        const int asked = rate;
        const std::vector<int> rates = ffhw::supportedSampleRates(ac);
        if (!rates.empty() && std::find(rates.begin(), rates.end(), rate) == rates.end()) {
            rate = *std::max_element(rates.begin(), rates.end());
            QD_INFO("{} does not take {} Hz: the sound is resampled to {} Hz", name, asked, rate);
        }
        m_aenc = avcodec_alloc_context3(ac);
        m_aenc->sample_rate = rate;
        av_channel_layout_default(&m_aenc->ch_layout, s.audioChannels > 0 ? s.audioChannels : s.audioFormat.channels);
        m_aenc->sample_fmt = fmt;
        // A bit rate is a target for a lossy encoder; FLAC and PCM carry the samples themselves.
        if (!ffhw::audioEncoderIsLossless(ac) && s.audioBitrate > 0) m_aenc->bit_rate = s.audioBitrate;
        m_aenc->time_base = AVRational{1, rate};
        m_ast = avformat_new_stream(m_fmt, nullptr);
        if (!m_ast) return makeError("cannot add an audio stream");
        if (m_fmt->oformat->flags & AVFMT_GLOBALHEADER) m_aenc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        if (int e = avcodec_open2(m_aenc, ac, nullptr); e < 0) return makeError("open audio encoder: " + ffErr(e));
        avcodec_parameters_from_context(m_ast->codecpar, m_aenc);
        m_ast->time_base = m_aenc->time_base;
        m_aframe = av_frame_alloc();
        m_aframe->format = m_aenc->sample_fmt;
        av_channel_layout_copy(&m_aframe->ch_layout, &m_aenc->ch_layout);
        m_aframe->sample_rate = m_aenc->sample_rate;
        m_aframe->nb_samples = m_aenc->frame_size > 0 ? m_aenc->frame_size : 1024;
        if (av_frame_get_buffer(m_aframe, 0) < 0) return makeError("out of memory");
        AVChannelLayout inLayout;
        av_channel_layout_default(&inLayout, s.audioFormat.channels);
        swr_alloc_set_opts2(&m_swr, &m_aenc->ch_layout, m_aenc->sample_fmt, m_aenc->sample_rate, &inLayout,
                            AV_SAMPLE_FMT_FLT, s.audioFormat.sampleRate, 0, nullptr);
        av_channel_layout_uninit(&inLayout);
        if (!m_swr || swr_init(m_swr) < 0) return makeError("audio resampler init failed");
        m_converted = av_audio_fifo_alloc(m_aenc->sample_fmt, m_aenc->ch_layout.nb_channels, m_aframe->nb_samples * 4);
        if (!m_converted) return makeError("out of memory");
        return {};
    }

    Result<void> openFile(const std::string& path) {
        if (!(m_fmt->oformat->flags & AVFMT_NOFILE)) {
            if (int e = avio_open(&m_fmt->pb, path.c_str(), AVIO_FLAG_WRITE); e < 0)
                return makeError("cannot write '" + path + "': " + ffErr(e));
        }
        for (const auto& [key, value] : m_metadata) av_dict_set(&m_fmt->metadata, key.c_str(), value.c_str(), 0);
        if (int e = avformat_write_header(m_fmt, nullptr); e < 0) return makeError("write header: " + ffErr(e));
        m_headerWritten = true;
        return {};
    }

    struct Picture final : PreparedFrame {
        AVFrame* frame = av_frame_alloc();
        ~Picture() override { av_frame_free(&frame); }
    };

    // Each thread that prepares takes a converter from the pool, or makes one more.
    struct ConverterFree { void operator()(SwsContext* c) const { sws_freeContext(c); } };
    using Converter = std::unique_ptr<SwsContext, ConverterFree>;
    Converter converter() {
        {
            std::lock_guard lock(m_converters);
            if (!m_free.empty()) {
                Converter c = std::move(m_free.back());
                m_free.pop_back();
                return c;
            }
        }
        // RGB -> YUV with the matrix and range the file declares, instead of a fixed BT.709 / limited pair: the tags
        // of the stream and the conversion here have to agree, or the file says one thing and holds another.
        const AVPixelFormat to = AVPixelFormat(m_vframe->format);
        Converter c(sws_getContext(m_settings.width, m_settings.height, m_settings.hdr() ? AV_PIX_FMT_RGBA64LE : AV_PIX_FMT_RGBA, m_settings.width, m_settings.height, to, SWS_BICUBIC, nullptr, nullptr, nullptr));
        if (c)  // the render path's RGB is Rec.709
            sws_setColorspaceDetails(c.get(), sws_getCoefficients(SWS_CS_ITU709), 1, sws_getCoefficients(swsMatrix(m_settings.matrix)),
                                     m_settings.range == EncodeRange::Full ? 1 : 0, 0, 1 << 16, 1 << 16);
        return c;
    }

    Result<std::shared_ptr<PreparedFrame>> prepareVideo(const Image& frame) override {
        if (!m_venc) return makeError("this export has no video stream (audio only)");
        if (frame.width() != m_settings.width || frame.height() != m_settings.height)
            return makeError("frame size does not match export settings");
        if (m_settings.hdr()) return prepareHdr(frame);
        // Flatten onto black (unless the file holds what is see-through) then convert to 8-bit sRGB.
        // Rows padded to 64 bytes plus slack: swscale's SIMD reads whole vectors past a row's last pixel.
        const int stride = ((frame.width() * 4 + 63) / 64) * 64;
        std::vector<uint8_t> rgba(static_cast<size_t>(stride) * frame.height() + 128);
        frame.toRGBA8(rgba.data(), stride);
        for (int y = 0; y < frame.height() && !m_keepsAlpha; ++y) {
            uint8_t* row = rgba.data() + static_cast<size_t>(y) * stride;
            for (int x = 0; x < frame.width(); ++x) {
                // toRGBA8 un-premultiplies; re-apply alpha over black.
                uint8_t* px = row + x * 4;
                if (px[3] == 255) continue;
                const float a = px[3] / 255.0f;
                for (int c = 0; c < 3; ++c) px[c] = static_cast<uint8_t>(px[c] * a);
            }
        }
        auto made = emptyPicture();
        if (!made) return makeError("out of memory");
        AVFrame* to = made->frame;
        if (to->format == AV_PIX_FMT_PAL8) {
            const Indexed few = indexColours(rgba.data(), frame.width(), frame.height(), stride, !m_keepsAlpha ? Cover::Whole : m_ditherAlpha ? Cover::Dithered : Cover::HardEdges);
            for (int y = 0; y < frame.height(); ++y)
                std::memcpy(to->data[0] + std::ptrdiff_t(y) * to->linesize[0], few.pixels.data() + std::size_t(y) * std::size_t(frame.width()), std::size_t(frame.width()));
            std::memcpy(to->data[1], few.palette.data(), sizeof few.palette);
            return std::shared_ptr<PreparedFrame>(std::move(made));
        }
        Converter sws = converter();
        if (!sws) return makeError("colour conversion for the encoder could not be set up");
        const uint8_t* src[4] = {rgba.data(), nullptr, nullptr, nullptr};
        const int srcStride[4] = {stride, 0, 0, 0};
        sws_scale(sws.get(), src, srcStride, 0, frame.height(), to->data, to->linesize);
        std::lock_guard lock(m_converters);
        m_free.push_back(std::move(sws));
        return std::shared_ptr<PreparedFrame>(std::move(made));
    }

    std::shared_ptr<Picture> emptyPicture() const {
        auto made = std::make_shared<Picture>();
        AVFrame* to = made->frame;
        if (!to) return nullptr;
        to->format = m_vframe->format;
        to->width = m_vframe->width;
        to->height = m_vframe->height;
        to->color_primaries = m_vframe->color_primaries;
        to->color_trc = m_vframe->color_trc;
        to->colorspace = m_vframe->colorspace;
        to->color_range = m_vframe->color_range;
        return av_frame_get_buffer(to, 0) < 0 ? nullptr : made;
    }

    // The linear picture over black, in Rec.2020, by the curve the file declares, at 16 bits for the converter.
    Result<std::shared_ptr<PreparedFrame>> prepareHdr(const Image& frame) {
        const color::Mat3x3 m = color::primariesMatrix(color::Primaries::Rec709, color::Primaries::Rec2020);
        const color::Transfer curve = m_settings.transfer == EncodeTransfer::PQ ? color::Transfer::PQ : color::Transfer::HLG;
        const std::size_t w = std::size_t(frame.width()), h = std::size_t(frame.height()), across = (w + 7) / 8 * 8;  // pixels a row takes
        std::vector<uint16_t> px((across * h + 16) * 4);
        const Image& in = frame;
        JobSystem::instance().parallelFor(0, h, 8, [&](std::size_t from, std::size_t to) {
            for (std::size_t y = from; y < to; ++y) {
                const float* s = in.row(int(y));
                uint16_t* d = px.data() + y * across * 4;
                for (std::size_t x = 0; x < w; ++x, s += 4, d += 4) {
                    for (std::size_t c = 0; c < 3; ++c) {
                        const float light = std::max(0.0f, m[c * 3] * s[0] + m[c * 3 + 1] * s[1] + m[c * 3 + 2] * s[2]);
                        d[c] = uint16_t(std::lround(std::clamp(color::encode(curve, light), 0.0f, 1.0f) * 65535.0f));
                    }
                    d[3] = 65535;
                }
            }
        });
        auto made = emptyPicture();
        if (!made) return makeError("out of memory");
        Converter sws = converter();
        if (!sws) return makeError("colour conversion for the encoder could not be set up");
        const uint8_t* src[4] = {reinterpret_cast<const uint8_t*>(px.data()), nullptr, nullptr, nullptr};
        const int srcStride[4] = {int(across * 8), 0, 0, 0};
        sws_scale(sws.get(), src, srcStride, 0, frame.height(), made->frame->data, made->frame->linesize);
        std::lock_guard lock(m_converters);
        m_free.push_back(std::move(sws));
        return std::shared_ptr<PreparedFrame>(std::move(made));
    }

    Result<void> writePrepared(PreparedFrame& prepared) override {
        auto* picture = dynamic_cast<Picture*>(&prepared);
        if (!picture) return makeError("a picture prepared by another writer");
        picture->frame->pts = m_videoPts++;
        return encode(m_venc, m_vst, picture->frame);
    }

    Result<void> writeVideo(const Image& frame) override {
        auto made = prepareVideo(frame);
        if (!made) return made.error();
        return writePrepared(*made.value());
    }

    CompressedFormat videoFormat() const override { return m_format; }
    bool keepsAlpha() const override { return m_keepsAlpha; }

    Result<void> writeVideoPacket(const CompressedFrame& frame) override {
        if (!m_format.intraOnly) return makeError("this export cannot take copied frames");
        // Every frame given to the encoder must be out already, or the copy would land before it.
        if (m_videoOut != m_videoPts) return makeError("encoder still holds frames");
        AVPacket* pkt = av_packet_alloc();
        if (av_new_packet(pkt, int(frame.data.size())) < 0) {
            av_packet_free(&pkt);
            return makeError("out of memory");
        }
        std::memcpy(pkt->data, frame.data.data(), frame.data.size());
        pkt->pts = pkt->dts = m_videoPts++;
        pkt->duration = 1;
        if (frame.keyframe) pkt->flags |= AV_PKT_FLAG_KEY;
        av_packet_rescale_ts(pkt, m_venc->time_base, m_vst->time_base);
        pkt->stream_index = m_vst->index;
        const int e = av_interleaved_write_frame(m_fmt, pkt);
        av_packet_free(&pkt);
        if (e < 0) return makeError("mux: " + ffErr(e));
        ++m_videoOut;
        ++m_copied;
        return {};
    }

    Result<void> writeAudio(const AudioBuffer& samples) override {
        if (!m_aenc) return {};
        m_audioFifo.insert(m_audioFifo.end(), samples.samples().begin(), samples.samples().end());
        return flushAudio(false);
    }

    Result<void> finish() override {
        if (m_finished) return {};
        m_finished = true;
        if (!m_headerWritten) return makeError("the export was never opened");
        if (m_aenc) {
            if (auto r = flushAudio(true); !r) return r;
            if (auto r = encode(m_aenc, m_ast, nullptr); !r) return r;
        }
        if (m_venc) {
            if (auto r = encode(m_venc, m_vst, nullptr); !r) return r;
        }
        av_write_trailer(m_fmt);
        QD_INFO("export finished: {} video frames ({} copied), {} audio samples", m_videoPts, m_copied, m_audioPts);
        return {};
    }

private:
    // The sound in the encoder's rate, channels and format is gathered first and cut into its frames after: a change of
    // rate gives back another number of samples than it was given, and an encoder takes only whole frames until the last.
    Result<void> flushAudio(bool final) {
        const int given = static_cast<int>(m_audioFifo.size() / static_cast<size_t>(m_settings.audioFormat.channels));
        const int most = swr_get_out_samples(m_swr, given);
        if (most > 0 && (given > 0 || final)) {
            uint8_t** planes = nullptr;
            if (av_samples_alloc_array_and_samples(&planes, nullptr, m_aenc->ch_layout.nb_channels, most, m_aenc->sample_fmt, 0) < 0)
                return makeError("out of memory");
            const uint8_t* in = reinterpret_cast<const uint8_t*>(m_audioFifo.data());
            int got = given > 0 ? swr_convert(m_swr, planes, most, &in, given) : 0;
            if (got > 0) got = av_audio_fifo_write(m_converted, reinterpret_cast<void**>(planes), got);
            if (got >= 0 && final)  // what the resampler still holds
                if (const int rest = swr_convert(m_swr, planes, most, nullptr, 0); rest > 0) got = av_audio_fifo_write(m_converted, reinterpret_cast<void**>(planes), rest);
            av_freep(&planes[0]);
            av_freep(&planes);
            if (got < 0) return makeError("audio resampler: " + ffErr(got));
            m_audioFifo.clear();
        }
        const int n = m_aframe->nb_samples;
        while (av_audio_fifo_size(m_converted) >= n || (final && av_audio_fifo_size(m_converted) > 0)) {
            av_frame_make_writable(m_aframe);
            const int got = av_audio_fifo_read(m_converted, reinterpret_cast<void**>(m_aframe->extended_data), n);
            if (got <= 0) return makeError("audio buffer: " + ffErr(got));
            m_aframe->nb_samples = got;
            m_aframe->pts = m_audioPts;
            m_audioPts += got;
            auto r = encode(m_aenc, m_ast, m_aframe);
            m_aframe->nb_samples = n;
            if (!r) return r;
        }
        return {};
    }

    Result<void> encode(AVCodecContext* enc, AVStream* st, AVFrame* frame) {
        if (int e = avcodec_send_frame(enc, frame); e < 0 && e != AVERROR_EOF) return makeError("encode: " + ffErr(e));
        for (;;) {
            int r = avcodec_receive_packet(enc, m_pkt);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) return {};
            if (r < 0) return makeError("encode: " + ffErr(r));
            // Encoders like libx264 leave the duration at 0; the MP4 muxer then guesses the last frame's
            // length as zero and marks that frame as discarded in the edit list (players drop it).
            if (m_pkt->duration <= 0 && enc == m_venc) m_pkt->duration = 1; // one frame (time_base = 1/fps)
            if (enc == m_venc) ++m_videoOut;
            av_packet_rescale_ts(m_pkt, enc->time_base, st->time_base);
            m_pkt->stream_index = st->index;
            if (int e = av_interleaved_write_frame(m_fmt, m_pkt); e < 0) return makeError("mux: " + ffErr(e));
        }
    }

    std::string encoderName() const override { return m_encoderName; }
    bool encoderIsHardware() const override { return m_encoderHw; }

    EncodeSettings m_settings;
    bool m_keepsAlpha = false, m_ditherAlpha = false;
    std::string m_encoderName;
    bool m_encoderHw = false;
    AVFormatContext* m_fmt = nullptr;
    std::map<std::string, std::string> m_metadata;
    AVCodecContext *m_venc = nullptr, *m_aenc = nullptr;
    AVStream *m_vst = nullptr, *m_ast = nullptr;
    AVFrame *m_vframe = nullptr, *m_aframe = nullptr;
    AVPacket* m_pkt = nullptr;
    std::mutex m_converters;
    std::vector<Converter> m_free;
    SwrContext* m_swr = nullptr;
    AVAudioFifo* m_converted = nullptr;  // sound ready for the encoder
    std::vector<float> m_audioFifo;
    int64_t m_videoPts = 0, m_audioPts = 0;
    int64_t m_videoOut = 0, m_copied = 0;  // video packets written; of those, copied from sources
    CompressedFormat m_format;

    // What the video stream is coded as (for smart rendering). DNxHR's profile id is only in the bitstream:
    // a throwaway encoder with the same settings codes one black frame to read it.
    void describeVideo(const EncodeSettings& s) {
        const AVCodecDescriptor* d = avcodec_descriptor_get(m_venc->codec_id);
        m_format.codec = avcodec_get_name(m_venc->codec_id);
        m_format.intraOnly = d && (d->props & AV_CODEC_PROP_INTRA_ONLY) && (m_venc->thread_type & FF_THREAD_FRAME) == 0;
        m_format.tag = m_vst->codecpar->codec_tag ? m_vst->codecpar->codec_tag : m_venc->codec_tag;
        m_format.width = m_venc->width;
        m_format.height = m_venc->height;
        const AVPixFmtDescriptor* pd = av_pix_fmt_desc_get(m_venc->pix_fmt);
        m_format.alpha = pd && (pd->flags & AV_PIX_FMT_FLAG_ALPHA);
        m_format.progressive = true;
        m_format.color = colorKey(m_venc->color_primaries, m_venc->color_trc, m_venc->colorspace, m_venc->color_range);
        if (m_format.codec == "dnxhd") {
            const AVCodec* c = avcodec_find_encoder_by_name(m_encoderName.c_str());
            AVCodecContext* ctx = avcodec_alloc_context3(c);
            ctx->width = m_venc->width;
            ctx->height = m_venc->height;
            ctx->time_base = m_venc->time_base;
            ctx->pix_fmt = m_venc->pix_fmt;
            ffhw::configureEncoder(ctx, c, s, false);
            AVFrame* f = av_frame_alloc();
            AVPacket* pk = av_packet_alloc();
            if (avcodec_open2(ctx, c, nullptr) >= 0) {
                f->format = ctx->pix_fmt;
                f->width = ctx->width;
                f->height = ctx->height;
                if (av_frame_get_buffer(f, 0) >= 0) {
                    av_frame_make_writable(f);
                    for (int i = 0; i < 4 && f->data[i]; ++i)
                        std::memset(f->data[i], 0, size_t(f->linesize[i]) * size_t(i == 0 ? ctx->height : AV_CEIL_RSHIFT(ctx->height, pd ? pd->log2_chroma_h : 0)));
                    f->pts = 0;
                    if (avcodec_send_frame(ctx, f) >= 0 && avcodec_send_frame(ctx, nullptr) >= 0 && avcodec_receive_packet(ctx, pk) >= 0)
                        m_format.dnxCid = dnxCid(pk->data, pk->size);
                }
            }
            av_packet_free(&pk);
            av_frame_free(&f);
            avcodec_free_context(&ctx);
        }
    }
    bool m_finished = false;
    bool m_headerWritten = false;
};

} // namespace

std::unique_ptr<MediaWriter> createFFmpegWriter(const std::string& path, const EncodeSettings& s, Error& err) {
    auto w = std::make_unique<FFmpegWriter>();
    if (auto r = w->open(path, s); !r) {
        err = r.error();
        return nullptr;
    }
    return w;
}

} // namespace qd
