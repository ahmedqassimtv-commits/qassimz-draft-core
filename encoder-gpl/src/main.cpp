// draft-gpl-encoder - the separate process that encodes H.264 and H.265 with x264/x265.
//
// This program is GPL: it links an FFmpeg built with --enable-gpl and the libx264 / libx265 encoders, and those
// encoders are GPL. That is exactly why it is a separate process: the engine (LGPL) renders frames and pipes them
// here, and never links any of this. See README.md.
//
// Protocol (PROTOCOL.md, version 1):
//   stdin : one JSON header line, then raw RGBA8 frames, w*h*4 bytes each, top-down, no padding, until EOF.
//   stdout: one JSON line per event: {"ready":true,...} when the encoder is open, {"frames":N,"bytes":M} at the end.
//   stderr: what went wrong; a non-zero exit code means the file is not usable.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

namespace {

// A flat JSON object of scalars, which is all the header is. No nesting, no arrays: the smaller this is, the less
// there is to get wrong in the one place two processes have to agree.
std::map<std::string, std::string> parseFlatObject(const std::string& line) {
    std::map<std::string, std::string> out;
    size_t i = 0;
    auto skipSpace = [&] { while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) ++i; };
    auto readString = [&]() -> std::string {
        std::string s;
        if (i >= line.size() || line[i] != '"') return s;
        ++i;
        while (i < line.size() && line[i] != '"') {
            if (line[i] == '\\' && i + 1 < line.size()) ++i;
            s += line[i++];
        }
        if (i < line.size()) ++i;  // closing quote
        return s;
    };
    skipSpace();
    if (i >= line.size() || line[i] != '{') return out;
    ++i;
    for (;;) {
        skipSpace();
        if (i >= line.size() || line[i] == '}') break;
        const std::string key = readString();
        skipSpace();
        if (i < line.size() && line[i] == ':') ++i;
        skipSpace();
        std::string value;
        if (i < line.size() && line[i] == '"') {
            value = readString();
        } else {
            while (i < line.size() && line[i] != ',' && line[i] != '}') value += line[i++];
            while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.pop_back();
        }
        out[key] = value;
        skipSpace();
        if (i < line.size() && line[i] == ',') ++i;
    }
    return out;
}

std::string jsonEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out;
}

void say(const std::string& json) {
    std::fwrite(json.data(), 1, json.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

int fail(const std::string& why) {
    say("{\"error\":\"" + jsonEscape(why) + "\"}");
    std::fprintf(stderr, "draft-gpl-encoder: %s\n", why.c_str());
    return 1;
}

std::string ffErr(int e) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(e, buf, sizeof buf);
    return buf;
}

}  // namespace

int main(int argc, char** argv) {
    // --probe: say which encoders this build has, and exit. The engine asks this before offering software H.264/H.265.
    if (argc > 1 && std::strcmp(argv[1], "--probe") == 0) {
        std::string list;
        for (const char* name : {"libx264", "libx265"}) {
            const bool found = avcodec_find_encoder_by_name(name) != nullptr;
            if (!list.empty()) list += ",";
            list += std::string("\"") + name + "\":" + (found ? "true" : "false");
        }
        say("{\"version\":1,\"encoders\":{" + list + "}}");
        return 0;
    }

    // Header line from stdin.
    std::string header;
    for (;;) {
        const int c = std::fgetc(stdin);
        if (c == EOF) return fail("no header line on stdin");
        if (c == '\n') break;
        header += static_cast<char>(c);
    }
    const auto h = parseFlatObject(header);
    auto get = [&](const char* key, const std::string& fallback) {
        const auto it = h.find(key);
        return it == h.end() ? fallback : it->second;
    };
    const std::string version = get("version", "1");
    if (version != "1") return fail("unknown protocol version " + version);
    const std::string path = get("path", "");
    if (path.empty()) return fail("the header has no path");
    const std::string container = get("container", "mp4");
    const std::string codec = get("codec", "h264");
    const int width = std::atoi(get("width", "0").c_str());
    const int height = std::atoi(get("height", "0").c_str());
    const int fpsNum = std::atoi(get("fpsNum", "25").c_str());
    const int fpsDen = std::atoi(get("fpsDen", "1").c_str());
    const int crf = std::atoi(get("crf", "20").c_str());
    const std::string preset = get("preset", "medium");
    if (width <= 0 || height <= 0) return fail("the header has no frame size");
    if (fpsNum <= 0 || fpsDen <= 0) return fail("the header has no frame rate");

    const char* encoderName = codec == "hevc" ? "libx265" : "libx264";
    const AVCodec* enc = avcodec_find_encoder_by_name(encoderName);
    if (!enc) return fail(std::string("this build has no ") + encoderName + " (it needs FFmpeg configured with --enable-gpl)");

    AVFormatContext* fmt = nullptr;
    if (int e = avformat_alloc_output_context2(&fmt, nullptr, container.c_str(), path.c_str()); e < 0 || !fmt)
        return fail("no " + container + " writer: " + ffErr(e));

    AVStream* st = avformat_new_stream(fmt, nullptr);
    if (!st) return fail("could not add a video stream");
    AVCodecContext* ctx = avcodec_alloc_context3(enc);
    if (!ctx) return fail("could not allocate the encoder");
    ctx->width = width;
    ctx->height = height;
    ctx->time_base = AVRational{fpsDen, fpsNum};
    ctx->framerate = AVRational{fpsNum, fpsDen};
    ctx->pix_fmt = AV_PIX_FMT_YUV420P;
    // What the frames hold: Rec.709, the engine's own colour, in video range. Said in the file, and used below for the
    // conversion itself, or a player has to guess and an HD file shows the wrong greens and reds.
    ctx->color_primaries = AVCOL_PRI_BT709;
    ctx->color_trc = AVCOL_TRC_BT709;
    ctx->colorspace = AVCOL_SPC_BT709;
    ctx->color_range = AVCOL_RANGE_MPEG;
    ctx->gop_size = 2 * fpsNum / fpsDen;
    av_opt_set(ctx->priv_data, "preset", preset.c_str(), 0);
    av_opt_set_int(ctx->priv_data, "crf", crf, 0);
    if (fmt->oformat->flags & AVFMT_GLOBALHEADER) ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    if (int e = avcodec_open2(ctx, enc, nullptr); e < 0) return fail(std::string("could not open ") + encoderName + ": " + ffErr(e));
    if (int e = avcodec_parameters_from_context(st->codecpar, ctx); e < 0) return fail("could not copy the stream parameters");
    st->time_base = ctx->time_base;
    if (int e = avio_open(&fmt->pb, path.c_str(), AVIO_FLAG_WRITE); e < 0) return fail("could not open the output file: " + ffErr(e));
    if (int e = avformat_write_header(fmt, nullptr); e < 0) return fail("could not write the header: " + ffErr(e));

    SwsContext* sws = sws_getContext(width, height, AV_PIX_FMT_RGBA, width, height, AV_PIX_FMT_YUV420P, SWS_BICUBIC,
                                     nullptr, nullptr, nullptr);
    if (!sws) return fail("could not set up the colour conversion");
    // swscale converts with BT.601 unless it is told otherwise.
    const int* bt709 = sws_getCoefficients(SWS_CS_ITU709);
    sws_setColorspaceDetails(sws, bt709, 1, bt709, 0, 0, 1 << 16, 1 << 16);
    AVFrame* frame = av_frame_alloc();
    frame->format = AV_PIX_FMT_YUV420P;
    frame->width = width;
    frame->height = height;
    if (int e = av_frame_get_buffer(frame, 0); e < 0) return fail("could not allocate a frame: " + ffErr(e));
    AVPacket* pkt = av_packet_alloc();
    std::vector<uint8_t> rgba(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);

    say(std::string("{\"ready\":true,\"encoder\":\"") + encoderName + "\",\"version\":1}");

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
        if (got != rgba.size()) return fail("a frame arrived short: the stream and the engine disagree about the size");
        if (int e = av_frame_make_writable(frame); e < 0) return fail("could not make the frame writable");
        const uint8_t* src[4] = {rgba.data(), nullptr, nullptr, nullptr};
        int srcStride[4] = {width * 4, 0, 0, 0};
        sws_scale(sws, src, srcStride, 0, height, frame->data, frame->linesize);
        frame->pts = frames++;
        if (int e = avcodec_send_frame(ctx, frame); e < 0) return fail(std::string("could not send a frame: ") + ffErr(e));
        if (!drain()) return 1;
    }
    avcodec_send_frame(ctx, nullptr);  // flush
    if (!drain()) return 1;
    if (int e = av_write_trailer(fmt); e < 0) return fail("could not write the trailer: " + ffErr(e));

    const long long bytes = static_cast<long long>(avio_size(fmt->pb));
    avio_closep(&fmt->pb);
    say("{\"frames\":" + std::to_string(frames) + ",\"bytes\":" + std::to_string(bytes) + "}");
    return 0;
}
