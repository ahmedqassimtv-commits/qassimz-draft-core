// A stand-in for the separate GPL encoder process, built only for the engine's tests.
//
// Why it exists: CI has no GPL FFmpeg, so encoder-gpl/ cannot be built there, and the engine's side of the pipe
// (spawn, header, frames, mux with sound) would otherwise be untested. This program speaks the same protocol
// (encoder-gpl/PROTOCOL.md, version 1) and encodes with whichever x264/x265 the build's own FFmpeg has - the
// development test builds set QD_DEVELOPMENT_GPL_ENCODERS, which is the configuration that has them.
//
// It is written here, independently, and it is not a copy of encoder-gpl/src/main.cpp: that folder is GPL, and
// nothing from it may be compiled into the engine's build. What this file proves is the engine's half of the
// contract. What the real program proves is its own half, in .github/workflows/encoder-gpl.yml.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

namespace {

void say(const std::string& line) {
    std::fputs(line.c_str(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

int fail(const std::string& why) {
    say("{\"error\":\"" + why + "\"}");
    std::fputs(why.c_str(), stderr);
    std::fputc('\n', stderr);
    return 1;
}

std::string ffErr(int e) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(e, buf, sizeof buf);
    return buf;
}

// The header is a flat object of scalars; this reads exactly that, and nothing else.
std::map<std::string, std::string> parseFlat(const std::string& line) {
    std::map<std::string, std::string> out;
    size_t i = 0;
    auto skip = [&] { while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) ++i; };
    auto str = [&]() -> std::string {
        std::string s;
        if (i >= line.size() || line[i] != '"') return s;
        ++i;
        while (i < line.size() && line[i] != '"') {
            if (line[i] == '\\' && i + 1 < line.size()) ++i;
            s += line[i++];
        }
        if (i < line.size()) ++i;
        return s;
    };
    skip();
    if (i >= line.size() || line[i] != '{') return out;
    ++i;
    for (;;) {
        skip();
        if (i >= line.size() || line[i] == '}') break;
        const std::string key = str();
        skip();
        if (i < line.size() && line[i] == ':') ++i;
        skip();
        if (i < line.size() && line[i] == '"') {
            out[key] = str();
        } else {
            std::string v;
            while (i < line.size() && line[i] != ',' && line[i] != '}') v += line[i++];
            while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.pop_back();
            out[key] = v;
        }
        skip();
        if (i < line.size() && line[i] == ',') ++i;
    }
    return out;
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--probe") == 0) {
        const bool h264 = avcodec_find_encoder_by_name("libx264") != nullptr;
        const bool hevc = avcodec_find_encoder_by_name("libx265") != nullptr;
        say(std::string("{\"version\":1,\"encoders\":{\"libx264\":") + (h264 ? "true" : "false") + ",\"libx265\":" +
            (hevc ? "true" : "false") + "}}");
        return 0;
    }

    std::string header;
    for (int c = std::fgetc(stdin); c != EOF && c != '\n'; c = std::fgetc(stdin)) header += static_cast<char>(c);
    if (header.empty()) return fail("no header line on stdin");
    const auto h = parseFlat(header);
    auto get = [&](const char* key, const std::string& fallback) {
        const auto it = h.find(key);
        return it == h.end() ? fallback : it->second;
    };
    if (get("version", "") != "1") return fail("unknown protocol version");
    const std::string path = get("path", "");
    const std::string container = get("container", "matroska");
    const std::string codec = get("codec", "h264");
    const int width = std::atoi(get("width", "0").c_str());
    const int height = std::atoi(get("height", "0").c_str());
    const int fpsNum = std::atoi(get("fpsNum", "25").c_str());
    const int fpsDen = std::atoi(get("fpsDen", "1").c_str());
    const int crf = std::atoi(get("crf", "20").c_str());
    const std::string preset = get("preset", "medium");
    if (path.empty()) return fail("the header has no path");
    if (width <= 0 || height <= 0) return fail("the header has no frame size");

    const char* name = codec == "hevc" ? "libx265" : "libx264";
    const AVCodec* enc = avcodec_find_encoder_by_name(name);
    if (!enc) return fail(std::string("this build has no ") + name);

    AVFormatContext* fmt = nullptr;
    if (avformat_alloc_output_context2(&fmt, nullptr, container.c_str(), path.c_str()) < 0 || !fmt)
        return fail("no " + container + " writer");
    AVStream* st = avformat_new_stream(fmt, nullptr);
    AVCodecContext* ctx = avcodec_alloc_context3(enc);
    ctx->width = width;
    ctx->height = height;
    ctx->time_base = AVRational{fpsDen, fpsNum};
    ctx->framerate = AVRational{fpsNum, fpsDen};
    ctx->pix_fmt = AV_PIX_FMT_YUV420P;
    ctx->gop_size = 2 * fpsNum / (fpsDen > 0 ? fpsDen : 1);
    av_opt_set(ctx->priv_data, "preset", preset.c_str(), 0);
    av_opt_set_int(ctx->priv_data, "crf", crf, 0);
    // The colour the real program declares and converts with (encoder-gpl/src/main.cpp).
    ctx->color_primaries = AVCOL_PRI_BT709;
    ctx->color_trc = AVCOL_TRC_BT709;
    ctx->colorspace = AVCOL_SPC_BT709;
    ctx->color_range = AVCOL_RANGE_MPEG;
    if (fmt->oformat->flags & AVFMT_GLOBALHEADER) ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    if (avcodec_open2(ctx, enc, nullptr) < 0) return fail(std::string("could not open ") + name);
    avcodec_parameters_from_context(st->codecpar, ctx);
    st->time_base = ctx->time_base;
    if (avio_open(&fmt->pb, path.c_str(), AVIO_FLAG_WRITE) < 0) return fail("could not open the output file");
    if (avformat_write_header(fmt, nullptr) < 0) return fail("could not write the header");

    SwsContext* sws = sws_getContext(width, height, AV_PIX_FMT_RGBA, width, height, AV_PIX_FMT_YUV420P, SWS_BICUBIC,
                                     nullptr, nullptr, nullptr);
    const int* bt709 = sws_getCoefficients(SWS_CS_ITU709);
    sws_setColorspaceDetails(sws, bt709, 1, bt709, 0, 0, 1 << 16, 1 << 16);
    AVFrame* frame = av_frame_alloc();
    frame->format = AV_PIX_FMT_YUV420P;
    frame->width = width;
    frame->height = height;
    av_frame_get_buffer(frame, 0);
    AVPacket* pkt = av_packet_alloc();
    std::vector<uint8_t> rgba(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);

    say(std::string("{\"ready\":true,\"encoder\":\"") + name + "\",\"version\":1}");

    long long frames = 0;
    auto drain = [&]() -> bool {
        for (;;) {
            const int e = avcodec_receive_packet(ctx, pkt);
            if (e == AVERROR(EAGAIN) || e == AVERROR_EOF) return true;
            if (e < 0) { fail(std::string("encoding failed: ") + ffErr(e)); return false; }
            av_packet_rescale_ts(pkt, ctx->time_base, st->time_base);
            pkt->stream_index = st->index;
            if (av_interleaved_write_frame(fmt, pkt) < 0) { fail("could not write a packet"); return false; }
        }
    };
    for (;;) {
        const size_t got = std::fread(rgba.data(), 1, rgba.size(), stdin);
        if (got == 0) break;
        if (got != rgba.size()) return fail("a frame arrived short");
        av_frame_make_writable(frame);
        const uint8_t* src[4] = {rgba.data(), nullptr, nullptr, nullptr};
        int srcStride[4] = {width * 4, 0, 0, 0};
        sws_scale(sws, src, srcStride, 0, height, frame->data, frame->linesize);
        frame->pts = frames++;
        if (avcodec_send_frame(ctx, frame) < 0) return fail("could not send a frame");
        if (!drain()) return 1;
    }
    avcodec_send_frame(ctx, nullptr);
    if (!drain()) return 1;
    if (av_write_trailer(fmt) < 0) return fail("could not write the trailer");
    const long long bytes = static_cast<long long>(avio_size(fmt->pb));
    avio_closep(&fmt->pb);
    say("{\"frames\":" + std::to_string(frames) + ",\"bytes\":" + std::to_string(bytes) + "}");
    return 0;
}
