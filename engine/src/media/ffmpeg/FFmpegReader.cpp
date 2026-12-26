// Draft Core engine (EffectDraft Suite) - FFmpeg decoding backend.
// Each stream (video / audio) owns its own demuxer so they can seek independently,
// which is how professional NLEs keep scrubbing and audio playback decoupled.
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "FFmpegCommon.h"
#include "FFmpegHw.h"
#include "qd/core/JobSystem.h"
#include "qd/core/Log.h"
#include "qd/core/MemoryBudget.h"
#include "qd/core/SystemInfo.h"
#include "qd/media/Media.h"
#include "qd/color/ColorManagement.h"
extern "C" {
#include <libavutil/pixdesc.h>
}
#include "qd/perf/Stages.h"
#include "qcore/base/input_limits.hpp"

namespace qd {

namespace {

// Every open in this file goes through here: only a file on this machine, and a bounded probe. A clip path that
// carries a scheme is what ffmpeg would read as a URL, so a project written by another program could make this one
// fetch the network; and a demuxer left to itself reads as much of a file as it likes looking for stream info.
Result<void> openInput(AVFormatContext** ctx, const std::string& path, const std::string& label) {
    if (!qcore::base::is_local_path(path))
        return makeError(label + ": '" + path + "' is not a file on this machine");
    AVDictionary* options = nullptr;
    av_dict_set(&options, "protocol_whitelist", "file", 0);
    av_dict_set_int(&options, "probesize", qcore::base::kMaxMediaProbeBytes, 0);
    av_dict_set_int(&options, "analyzeduration", qcore::base::kMaxMediaAnalyzeMicroseconds, 0);
    const int e = avformat_open_input(ctx, path.c_str(), nullptr, &options);
    av_dict_free(&options);
    if (e < 0) return makeError(label + ": " + ffErr(e));
    return {};
}

struct Demux {
    AVFormatContext* fmt = nullptr;
    AVCodecContext* dec = nullptr;
    AVStream* stream = nullptr;
    int index = -1;
    AVPacket* pkt = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    AVFrame* hwFrame = nullptr;               // GPU decoding: frame as decoded, before the copy to memory
    AVPixelFormat hwFormat = AV_PIX_FMT_NONE; // GPU surface format when decoding on the GPU
    std::string hwDevice;                     // "d3d11va", "cuda"... (empty = CPU)
    bool eof = false;
    // Where this stream's time 0 is, in the file's own seconds, when that is not its first packet: see openAudio().
    std::optional<double> origin;
    bool timed = false;  // count decode time in the stage timing (the video stream)
    // Frames before this time are only on the way to the one that is wanted. Those that no other frame is made from need
    // not be decoded at all: every frame after them is the same to the bit.
    double passUntil = -1e18, passTo = -1e18;  // passTo: the time that is wanted
    bool canPass = false;          // the coding says which frames those are, and the decoder leaves them out
    std::optional<double> began;   // the first packet read since the last jump
    // How long a frame is shown is told by when the next one begins, and in a file whose frames come unevenly (a telephone,
    // a screen recorder) by nothing else. So the packets of a video stream are read a little ahead of the decoder, which
    // costs next to nothing, and the next frame's time is known without decoding it.
    struct FreePacket { void operator()(AVPacket* p) const { av_packet_free(&p); } };
    std::deque<std::unique_ptr<AVPacket, FreePacket>> ahead;  // read, not yet given to the decoder
    std::vector<double> times;     // of the packets read whose frames have not come out
    bool allRead = false;          // there are no more packets
    bool timesKnown = false;       // every packet so far says when its frame is shown

    ~Demux() {
        av_packet_free(&pkt);
        av_frame_free(&frame);
        av_frame_free(&hwFrame);
        avcodec_free_context(&dec);
        if (fmt) avformat_close_input(&fmt);
    }

    // allowHardware: attach a GPU decoder when one opens for this stream (the reader decides when to ask).
    // same: this stream of this file as it was opened before. alone: for one frame at a time, which frames decoded side by
    // side would only hold back.
    Result<void> open(const std::string& path, AVMediaType type, bool allowHardware = false, const Demux* same = nullptr, bool alone = false) {
        if (auto opened = openInput(&fmt, path, "open '" + path + "'"); !opened) return opened;
        const AVCodec* codec = nullptr;
        if (same && alreadyKnown(*same)) {
            index = same->index;
            codec = same->dec->codec;
            stream = fmt->streams[index];
            if (int e = avcodec_parameters_copy(stream->codecpar, same->stream->codecpar); e < 0) return makeError("stream info: " + ffErr(e));
            stream->start_time = same->stream->start_time;
        } else {
            if (int e = avformat_find_stream_info(fmt, nullptr); e < 0) return makeError("stream info: " + ffErr(e));
            index = av_find_best_stream(fmt, type, -1, -1, &codec, 0);
            if (index < 0 || !codec) return makeError("no stream of requested type");
            stream = fmt->streams[index];
        }
        // Discard other streams so the demuxer doesn't waste time on them.
        for (unsigned i = 0; i < fmt->nb_streams; ++i)
            if (static_cast<int>(i) != index) fmt->streams[i]->discard = AVDISCARD_ALL;
        dec = avcodec_alloc_context3(codec);
        avcodec_parameters_to_context(dec, stream->codecpar);
        dec->thread_count = 0; // auto: frame/slice threading
        if (alone) dec->thread_type = FF_THREAD_SLICE;
        if (allowHardware && type == AVMEDIA_TYPE_VIDEO) {
            hwFormat = ffhw::attachDecoder(dec, codec, &hwDevice);
            if (hwFormat != AV_PIX_FMT_NONE) {
                dec->thread_count = 1; // the GPU does the work; frame threads only add latency
                hwFrame = av_frame_alloc();
            }
        }
        if (int e = avcodec_open2(dec, codec, nullptr); e < 0) return makeError("codec open: " + ffErr(e));
        timesKnown = type == AVMEDIA_TYPE_VIDEO;
        canPass = type == AVMEDIA_TYPE_VIDEO && hwFormat == AV_PIX_FMT_NONE && saysWhatIsPassedOver();
        return {};
    }

    // Codings whose frames say of themselves that no other frame needs them. In HEVC that holds only among frames of one
    // temporal layer, and the header of an MP4 or MKV (hvcC, ISO/IEC 14496-15) says how many layers there are.
    bool saysWhatIsPassedOver() const {
        const AVCodecParameters& par = *stream->codecpar;
        if (par.codec_id == AV_CODEC_ID_H264 || par.codec_id == AV_CODEC_ID_MPEG2VIDEO) return true;
        return par.codec_id == AV_CODEC_ID_HEVC && par.extradata_size >= 23 && par.extradata[0] == 1 && ((par.extradata[21] >> 3) & 7) == 1;
    }

    // Where a jump to `seconds` starts from, when the file says beforehand where all its key frames are: an MP4 or MOV does.
    // Looked for a little before it, because a frame shown just before a key frame can be coded after it.
    std::optional<double> keyBefore(double seconds) const {
        if (!fmt || std::strncmp(fmt->iformat->name, "mov", 3) != 0) return std::nullopt;
        const double tb = av_q2d(stream->time_base), rate = av_q2d(stream->avg_frame_rate);
        const int count = avformat_index_get_entries_count(stream);
        if (count < 1 || rate <= 0) return std::nullopt;
        const auto ts = static_cast<int64_t>((seconds + startSeconds() - dec->has_b_frames / rate) / tb);
        const AVIndexEntry* last = avformat_index_get_entry(stream, count - 1);
        if (!last || double(ts - last->timestamp) * tb > 2.0) return std::nullopt;  // a file in fragments that is not known this far
        const int at = av_index_search_timestamp(stream, ts, AVSEEK_FLAG_BACKWARD);
        const AVIndexEntry* key = at < 0 ? nullptr : avformat_index_get_entry(stream, at);
        if (!key) return std::nullopt;
        return double(key->timestamp) * tb - startSeconds();
    }

    // The key frame a jump to `seconds` starts from, by itself, into `frame`; its time, or nothing when there is none to be
    // had. `have`: that one is here already, and need not be decoded.
    std::optional<double> keyFrame(double seconds, const std::function<bool(double)>& have) {
        seek(seconds);
        for (int i = 0; i < 256 && av_read_frame(fmt, pkt) >= 0; ++i) {
            const int64_t ts = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
            if (pkt->stream_index != index || !(pkt->flags & AV_PKT_FLAG_KEY) || ts == AV_NOPTS_VALUE) {
                av_packet_unref(pkt);
                continue;
            }
            const double at = double(ts) * av_q2d(stream->time_base) - startSeconds();
            bool got = have(at);
            if (!got) {
                perf::ScopedStage stage(timed ? perf::Stage::Decode : perf::Stage::Count);
                avcodec_send_packet(dec, pkt);
                avcodec_send_packet(dec, nullptr);
                got = avcodec_receive_frame(dec, frame) == 0;
                if (got) perf::addWork(perf::Work::Glimpsed);
                avcodec_flush_buffers(dec);
            }
            av_packet_unref(pkt);
            return got ? std::optional<double>(at) : std::nullopt;
        }
        return std::nullopt;
    }

    // Finding out what a file holds decodes the first pictures of it, which for a 4K file takes longer than the sound
    // that is waiting lasts. MP4 and MOV say in their header where every packet is, so a second opening has nothing to
    // find out; other containers are probed each time.
    bool alreadyKnown(const Demux& same) const {
        return same.fmt && same.stream && same.dec && std::strncmp(fmt->iformat->name, "mov", 3) == 0 &&
               same.fmt->nb_streams == fmt->nb_streams &&
               fmt->streams[same.index]->codecpar->codec_id == same.stream->codecpar->codec_id &&
               fmt->streams[same.index]->id == same.stream->id;
    }

    double startSeconds() const {
        return origin ? *origin : ownStart();
    }
    double ownStart() const {
        return stream->start_time != AV_NOPTS_VALUE ? stream->start_time * av_q2d(stream->time_base) : 0.0;
    }

    // Seconds (relative to startSeconds()) of the current decoded frame.
    double framePts() const {
        int64_t ts = frame->best_effort_timestamp;
        if (ts == AV_NOPTS_VALUE) ts = frame->pts;
        if (ts == AV_NOPTS_VALUE) return 0.0;
        return ts * av_q2d(stream->time_base) - startSeconds();
    }

    void seek(double seconds) {
        if (timed) perf::addWork(perf::Work::Sought);
        int64_t ts = static_cast<int64_t>((seconds + startSeconds()) / av_q2d(stream->time_base));
        av_seek_frame(fmt, index, ts, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(dec);
        startAnew();
    }

    void startAnew() {
        eof = allRead = false;
        began.reset();
        ahead.clear();
        times.clear();
    }

    // Back to the first packet, whatever the file's timestamps start at. A short MPEG-TS cannot seek to its own
    // start: the byte position the index picks is past the last packet, so the demuxer reports end of file at once.
    void rewind() {
        av_seek_frame(fmt, -1, 0, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(dec);
        startAnew();
    }

    // Decode next frame into `frame`. Returns false at end of stream.
    bool next() {
        perf::ScopedStage stage(timed ? perf::Stage::Decode : perf::Stage::Count);
        for (;;) {
            int r = avcodec_receive_frame(dec, hwFrame ? hwFrame : frame);
            if (r == 0) {
                if (timed) perf::addWork(perf::Work::Decoded);
                if (!hwFrame) return true;
                av_frame_unref(frame);
                if (hwFrame->format == hwFormat) {
                    // GPU surface -> system memory (NV12 / P010), keeping timestamps and colour metadata.
                    if (av_hwframe_transfer_data(frame, hwFrame, 0) < 0) { av_frame_unref(hwFrame); return false; }
                    av_frame_copy_props(frame, hwFrame);
                    av_frame_unref(hwFrame);
                } else {
                    av_frame_move_ref(frame, hwFrame); // decoder fell back to software for this stream
                }
                return true;
            }
            if (r == AVERROR_EOF) return false;
            if (r != AVERROR(EAGAIN)) return false;
            if (eof) return false;
            if (ahead.empty()) readOne();
            if (ahead.empty()) {
                eof = true;
                avcodec_send_packet(dec, nullptr); // drain
                continue;
            }
            const auto packet = std::move(ahead.front());
            ahead.pop_front();
            if (canPass) dec->skip_frame = isPassedOver(*packet) ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
            avcodec_send_packet(dec, packet.get());
        }
    }

    // One more packet of this stream into `ahead`.
    void readOne() {
        while (!allRead) {
            if (av_read_frame(fmt, pkt) < 0) {
                allRead = true;
                return;
            }
            if (pkt->stream_index != index) {
                av_packet_unref(pkt);
                continue;
            }
            if (timed) {
                timesKnown = timesKnown && pkt->pts != AV_NOPTS_VALUE;
                const int64_t ts = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
                if (ts != AV_NOPTS_VALUE) {
                    const double at = secondsOf(ts);
                    if (!began) began = at;
                    if (timesKnown) times.push_back(at);
                }
            }
            ahead.emplace_back(av_packet_alloc());
            av_packet_move_ref(ahead.back().get(), pkt);
            return;
        }
    }
    double secondsOf(int64_t ts) const { return double(ts) * av_q2d(stream->time_base) - startSeconds(); }

    // On the way only, and not the frame that is still shown at the time that is wanted because the next begins after it.
    bool isPassedOver(const AVPacket& packet) {
        if (!timesKnown || packet.pts == AV_NOPTS_VALUE) return false;
        const double at = secondsOf(packet.pts);
        if (at >= passUntil) return false;
        if (ahead.empty()) readOne();
        return std::ranges::any_of(times, [&](double t) { return t > at + 1e-6 && t <= passTo; });
    }

    // Times in a file are rounded to its ticks: that much either way is no unevenness.
    double slack(double length) const { return std::min(1.01 * av_q2d(stream->time_base), 0.25 * length); }

    // Until when the frame that has just come out, of time `pts`, is shown. `length`: of a frame at the file's rate, which
    // it is when the next one comes about then.
    double endOf(double pts, double length) {
        if (!timesKnown) return pts + length;
        std::erase_if(times, [pts](double t) { return t <= pts + 1e-6; });
        // A frame can be coded after as many that are shown after it as the decoder holds back, and no more: past those,
        // the earliest time read is the next frame's.
        // (Four at least where frames can change places: a stream that does not say how many is found out on the way.)
        const AVCodecDescriptor* coding = avcodec_descriptor_get(dec->codec_id);
        const bool mixed = !coding || (coding->props & AV_CODEC_PROP_REORDER);
        const auto enough = std::size_t(std::max(dec->has_b_frames, mixed ? 4 : 0)) + 1;
        while (times.size() < enough && !allRead && timesKnown) readOne();
        if (!timesKnown) return pts + length;
        if (times.empty()) return 1e18;  // the last one
        const double next = std::ranges::min(times);
        return std::abs(next - (pts + length)) <= slack(length) ? pts + length : next;
    }
};

namespace {

DecodeCase decodeCaseOf(const Demux& d) {
    DecodeCase c;
    c.codec = d.dec->codec->name;
    c.width = d.dec->width;
    c.height = d.dec->height;
    if (const AVPixFmtDescriptor* p = av_pix_fmt_desc_get(d.dec->pix_fmt)) {
        c.bitDepth = p->comp[0].depth;
        c.chromaFull = p->nb_components >= 3 && p->log2_chroma_h == 0;
    }
    return c;
}

// Frames per second decoding the first `frames` frames, timed from the first one (GPU path includes the copy
// back). Timing from the start matters: frame-threaded CPU decoders work several frames ahead, so a clock
// started after a warm-up only sees frames that were already decoded.
double decodeFps(Demux& d, int frames) {
    const auto t0 = std::chrono::steady_clock::now();
    int n = 0;
    while (n < frames && d.next()) ++n;
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return n >= frames / 2 && s > 0 ? n / s : 0;
}

// Auto: decode on the GPU for this file? Uses this machine's stored choice for the kind of stream, or
// measures both decoders on this file once and stores the result.
bool autoChoosesGpu(const std::string& path, const Demux& cpu) {
    const DecodeCase c = decodeCaseOf(cpu);
    static const unsigned cores = sys::systemInfo().physicalCores;
    const std::string fmtName = cpu.fmt->iformat->name;
    const bool still = fmtName == "image2" || fmtName == "png" || (fmtName.size() > 5 && fmtName.ends_with("_pipe")) ||
                       cpu.stream->nb_frames == 1 || (cpu.stream->disposition & AV_DISPOSITION_ATTACHED_PIC);
    if (still) return false;
    auto gpu = std::make_unique<Demux>();
    if (!gpu->open(path, AVMEDIA_TYPE_VIDEO, true) || gpu->hwFormat == AV_PIX_FMT_NONE) return false;  // no GPU decoder
    const std::string key = decodeCalibrationKey(c, gpu->hwDevice);
    if (auto choice = findDecodeChoice(key)) return choice->gpu;

    constexpr int kFrames = 24;
    auto cpuMeasure = std::make_unique<Demux>();
    if (!cpuMeasure->open(path, AVMEDIA_TYPE_VIDEO, false)) return autoPrefersGpuDecode(c, cores);
    const double cpuFps = decodeFps(*cpuMeasure, kFrames);
    const double gpuFps = decodeFps(*gpu, kFrames);
    if (cpuFps <= 0 || gpuFps <= 0) return autoPrefersGpuDecode(c, cores);  // too short to tell: the rule decides
    DecodeChoice d;
    d.key = key;
    d.cpuFps = cpuFps;
    d.gpuFps = gpuFps;
    d.gpu = gpuFps > cpuFps * 1.1;  // the GPU has to be clearly faster: it also holds VRAM and a device context
    recordDecodeChoice(d);
    QD_INFO("decode calibration: {} -> {} (CPU {:.0f} fps, GPU {:.0f} fps)", key, d.gpu ? "GPU" : "CPU", cpuFps, gpuFps);
    return d.gpu;
}

} // namespace

// Decoded frame -> RGB with the matrix and range the frame was coded with.
//
// swscale converts with BT.601 unless it is told otherwise, whatever the frame says about itself, so HD video (BT.709)
// and UHD HDR (BT.2020) came out with the wrong greens and reds, and an export of an untouched clip did not match its
// source: the writer converts back with the matrix it declares.
class FrameToRgb {
public:
    // The converter for this frame, rebuilt only when the frame's shape or coding changes. nullptr when swscale has
    // no conversion for the format.
    // `outWidth` x `outHeight` is the size it comes out at: the frame's own, or that with its pixels made square.
    // Some decoders leave the frame's own tags empty where the file has them, so `file` is asked second.
    SwsContext* prepare(const AVFrame& f, const AVCodecParameters& file, const MediaInfo& info, AVPixelFormat dst,
                        int outWidth, int outHeight) {
        Key key{f.width, f.height, outWidth, outHeight, f.format, dst, SWS_CS_DEFAULT, false};
        const AVPixFmtDescriptor* d = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(f.format));
        // RGB has no matrix, a palette holds RGB, and grey has no colour difference to convert: swscale's own handling
        // of those stays as it is.
        const bool yuv = d && d->nb_components >= 3 && !(d->flags & (AV_PIX_FMT_FLAG_RGB | AV_PIX_FMT_FLAG_PAL)) &&
                         f.format != AV_PIX_FMT_XYZ12LE && f.format != AV_PIX_FMT_XYZ12BE;
        if (yuv) {
            const AVColorRange range = f.color_range != AVCOL_RANGE_UNSPECIFIED ? f.color_range : file.color_range;
            key.matrix = matrixOf(f, file, info);
            key.fullRange = range == AVCOL_RANGE_JPEG || isJpegRangeFormat(f.format);
        }
        if (m_ctx && key == m_key) return m_ctx.get();
        m_ctx.reset(sws_getContext(f.width, f.height, static_cast<AVPixelFormat>(f.format), outWidth, outHeight, dst,
                                   outWidth < f.width ? SWS_AREA : SWS_BICUBIC, nullptr, nullptr, nullptr));
        m_key = key;
        if (m_ctx && yuv)
            sws_setColorspaceDetails(m_ctx.get(), sws_getCoefficients(key.matrix), key.fullRange ? 1 : 0,
                                     sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);
        return m_ctx.get();
    }

private:
    struct Key {
        int width = 0, height = 0, outWidth = 0, outHeight = 0, src = 0, dst = 0, matrix = 0;
        bool fullRange = false;
        bool operator==(const Key&) const = default;
    };
    struct Free { void operator()(SwsContext* c) const { sws_freeContext(c); } };

    static bool isJpegRangeFormat(int fmt) {
        return fmt == AV_PIX_FMT_YUVJ420P || fmt == AV_PIX_FMT_YUVJ422P || fmt == AV_PIX_FMT_YUVJ444P ||
               fmt == AV_PIX_FMT_YUVJ440P || fmt == AV_PIX_FMT_YUVJ411P;
    }

    static int matrixOf(const AVFrame& f, const AVCodecParameters& file, const MediaInfo& info) {
        switch (f.colorspace != AVCOL_SPC_UNSPECIFIED ? f.colorspace : file.color_space) {
            case AVCOL_SPC_BT709: return SWS_CS_ITU709;
            case AVCOL_SPC_BT470BG:
            case AVCOL_SPC_SMPTE170M: return SWS_CS_ITU601;
            case AVCOL_SPC_SMPTE240M: return SWS_CS_SMPTE240M;
            case AVCOL_SPC_FCC: return SWS_CS_FCC;
            case AVCOL_SPC_BT2020_NCL:
            case AVCOL_SPC_BT2020_CL: return SWS_CS_BT2020;
            default: break;
        }
        // Not said. HDR and wide-gamut material is BT.2020; the rest goes by size, the way players and editors read
        // it: high definition is BT.709, standard definition is BT.601.
        if (info.colorPrimaries == "bt2020" || info.colorTransfer == "smpte2084" || info.colorTransfer == "arib-std-b67")
            return SWS_CS_BT2020;
        return f.width >= 1280 || f.height > 576 ? SWS_CS_ITU709 : SWS_CS_ITU601;
    }

    std::unique_ptr<SwsContext, Free> m_ctx;
    Key m_key;

public:
    // What prepare() would set the converter to, for a frame that goes to the graphics card as it is.
    static void colours(const AVFrame& f, const AVCodecParameters& file, const MediaInfo& info, Image::Planes& to) {
        const AVColorRange range = f.color_range != AVCOL_RANGE_UNSPECIFIED ? f.color_range : file.color_range;
        const bool full = range == AVCOL_RANGE_JPEG || isJpegRangeFormat(f.format);
        double kr = 0.299, kb = 0.114;
        switch (matrixOf(f, file, info)) {
            case SWS_CS_ITU709: kr = 0.2126, kb = 0.0722; break;
            case SWS_CS_SMPTE240M: kr = 0.212, kb = 0.087; break;
            case SWS_CS_FCC: kr = 0.30, kb = 0.11; break;
            case SWS_CS_BT2020: kr = 0.2627, kb = 0.0593; break;
            default: break;
        }
        const double kg = 1 - kr - kb, c = full ? 1.0 : 255.0 / 224.0;
        to.yFrom = full ? 0.0f : 16.0f;
        to.yScale = full ? 1.0f : float(255.0 / 219.0);
        to.rv = float(2 * (1 - kr) * c);
        to.bu = float(2 * (1 - kb) * c);
        to.gu = float(-2 * kb * (1 - kb) / kg * c);
        to.gv = float(-2 * kr * (1 - kr) / kg * c);
    }
};

// A decoded frame on its way to the card. Whoever wants its pixels here after all gets the card's own sums
// (yuv_expand.comp), rounding included, so that a frame is one picture wherever it was turned into colour.
class FramePlanes final : public Image::Planes {
public:
    FramePlanes(std::shared_ptr<AVFrame> frame, const AVCodecParameters& file, const MediaInfo& info) : m_frame(std::move(frame)) {
        const bool together = m_frame->format == AV_PIX_FMT_NV12;
        for (std::size_t i = 0; i < (together ? 2u : 3u); ++i) data[i] = m_frame->data[i], stride[i] = m_frame->linesize[i];
        FrameToRgb::colours(*m_frame, file, info, *this);
    }
    std::vector<uint8_t> pixels() const override {
        perf::ScopedStage stage(perf::Stage::Convert);
        const std::size_t w = std::size_t(m_frame->width), h = std::size_t(m_frame->height), half = (w + 1) / 2;
        const std::size_t step = data[2] ? 1 : 2;  // U and V apart, or side by side
        std::vector<uint8_t> px(w * h * 4);
        // Every loop here is one the compiler turns into vectors (8 times the speed of a pixel at a time), and the picture
        // is shared out between the cores in pairs of lines, which is what one line of colour covers.
        JobSystem::instance().parallelFor(0, (h + 1) / 2, 32, [&](std::size_t from, std::size_t end) {
            std::vector<float> colour(half * 2 * 3);  // what a block's colour adds to its pixels, once per pixel
            std::vector<uint32_t> line(w);
            float* const red = colour.data();
            float* const green = red + half * 2;
            float* const blue = green + half * 2;
            uint32_t* const to = line.data();
            const float rv = this->rv, gu = this->gu, gv = this->gv, bu = this->bu, black = yFrom, scale = yScale;
            const auto code = [](float v) {
                v += 0.5f;
                v = v > 0.0f ? v : 0.0f;
                return uint32_t(int32_t(v < 255.0f ? v : 255.0f));
            };
            for (std::size_t pair = from; pair < end; ++pair) {
                const uint8_t* u = data[1] + pair * std::size_t(stride[1]);
                const uint8_t* v = data[2] ? data[2] + pair * std::size_t(stride[2]) : u + 1;
                for (std::size_t x = 0; x < half; ++x) {
                    const float cu = float(u[x * step]) - 128.0f, cv = float(v[x * step]) - 128.0f;
                    red[2 * x] = red[2 * x + 1] = rv * cv;
                    green[2 * x] = green[2 * x + 1] = gu * cu + gv * cv;
                    blue[2 * x] = blue[2 * x + 1] = bu * cu;
                }
                for (std::size_t y = pair * 2; y < std::min(h, pair * 2 + 2); ++y) {
                    const uint8_t* l = data[0] + y * std::size_t(stride[0]);
                    for (std::size_t x = 0; x < w; ++x) {
                        const float light = (float(l[x]) - black) * scale;
                        to[x] = code(light + red[x]) | code(light + green[x]) << 8 | code(light + blue[x]) << 16 | 0xFF000000u;
                    }
                    std::memcpy(px.data() + y * w * 4, to, w * 4);
                }
            }
        });
        return px;
    }

private:
    std::shared_ptr<AVFrame> m_frame;
};

// How a file asks to be shown: turned or mirrored (a phone held upright records a sideways picture and says so), and
// with pixels that are not square (DV, HDV, anamorphic). The reader hands out frames that are already upright with
// square pixels, and MediaInfo gives that size, so nothing after it has to know.
struct Presentation {
    // Where a coded pixel goes: x' = a x + c y, y' = b x + d y, moved back to start at 0. Each is -1, 0 or 1.
    int a = 1, b = 0, c = 0, d = 1;
    AVRational pixelAspect{1, 1};

    bool turned() const { return a != 1 || d != 1; }
    bool squarePixels() const { return pixelAspect.num == pixelAspect.den; }
    bool asCoded() const { return !turned() && squarePixels(); }

    // The coded picture with its pixels made square. The short axis is stretched, so no detail is thrown away.
    std::pair<int, int> squared(int w, int h) const {
        if (pixelAspect.num > pixelAspect.den) w = static_cast<int>(av_rescale(w, pixelAspect.num, pixelAspect.den));
        else if (pixelAspect.num < pixelAspect.den) h = static_cast<int>(av_rescale(h, pixelAspect.den, pixelAspect.num));
        return {w, h};
    }
    std::pair<int, int> shown(int w, int h) const {
        const auto [sw, sh] = squared(w, h);
        return a == 0 ? std::pair{sh, sw} : std::pair{sw, sh};
    }

    // The EXIF number for the same turn (1..8), which is how a photo says it.
    int exifOrientation() const {
        if (a != 0) return a > 0 ? (d > 0 ? 1 : 4) : (d > 0 ? 2 : 3);
        return b > 0 ? (c > 0 ? 5 : 6) : (c > 0 ? 8 : 7);
    }
};

Presentation presentationOf(AVFormatContext* fmt, AVStream* stream) {
    Presentation p;
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(60, 31, 102)
    const AVPacketSideData* sd = av_packet_side_data_get(stream->codecpar->coded_side_data, stream->codecpar->nb_coded_side_data,
                                                         AV_PKT_DATA_DISPLAYMATRIX);
    const uint8_t* bytes = sd ? sd->data : nullptr;
    const size_t size = sd ? sd->size : 0;
#else
    size_t size = 0;
    const uint8_t* bytes = av_stream_get_side_data(stream, AV_PKT_DATA_DISPLAYMATRIX, &size);
#endif
    if (bytes && size >= 9 * sizeof(int32_t)) {
        std::array<int32_t, 9> m{};
        std::memcpy(m.data(), bytes, sizeof m);
        const double scale = std::max({std::abs(double(m[0])), std::abs(double(m[1])), std::abs(double(m[3])), std::abs(double(m[4]))});
        auto unit = [&](int32_t v) { return scale > 0 ? static_cast<int>(std::lround(v / scale)) : 0; };
        const int a = unit(m[0]), b = unit(m[1]), c = unit(m[3]), d = unit(m[4]);
        // Quarter turns and mirrors, which is what cameras write. Any other angle leaves the picture as it was coded.
        const bool upright = a != 0 && d != 0 && b == 0 && c == 0, sideways = a == 0 && d == 0 && b != 0 && c != 0;
        if (upright || sideways) { p.a = a; p.b = b; p.c = c; p.d = d; }
    }
    const AVRational sar = av_guess_sample_aspect_ratio(fmt, stream, nullptr);
    if (sar.num > 0 && sar.den > 0) {
        // Within one per cent is rounding in the tag, not a shape; past four to one, or to a picture larger than video
        // comes, is a broken tag - and one that would ask for that much memory.
        constexpr int kLargestSide = 16384;
        const double r = av_q2d(sar);
        if (r > 0.25 && r < 4.0 && std::abs(r - 1.0) > 0.01) {
            p.pixelAspect = sar;
            const auto [w, h] = p.squared(stream->codecpar->width, stream->codecpar->height);
            if (std::max(w, h) > kLargestSide) p.pixelAspect = {1, 1};
        }
    }
    return p;
}

// Turns a picture of w x h pixels, `stride` pixels a row, into its shown position (rows of the result are packed).
// In tiles, because a quarter turn reads down the columns.
template <typename Pixel>
std::vector<Pixel> turn(const std::vector<Pixel>& src, int w, int h, size_t stride, const Presentation& p) {
    const int outW = p.a == 0 ? h : w, outH = p.a == 0 ? w : h;
    std::vector<Pixel> out(static_cast<size_t>(outW) * static_cast<size_t>(outH));
    const int x0 = (p.a < 0 ? w - 1 : 0) + (p.c < 0 ? h - 1 : 0), y0 = (p.b < 0 ? w - 1 : 0) + (p.d < 0 ? h - 1 : 0);
    constexpr int kTile = 64;
    for (int ty = 0; ty < h; ty += kTile)
        for (int tx = 0; tx < w; tx += kTile)
            for (int y = ty; y < std::min(h, ty + kTile); ++y)
                for (int x = tx; x < std::min(w, tx + kTile); ++x)
                    out[static_cast<size_t>(y0 + p.b * x + p.d * y) * static_cast<size_t>(outW) + static_cast<size_t>(x0 + p.a * x + p.c * y)] =
                        src[static_cast<size_t>(y) * stride + static_cast<size_t>(x)];
    return out;
}

class FFmpegReader final : public MediaReader {
public:
    Result<void> open(const std::string& path) {
        static const bool quiet = [] { av_log_set_level(AV_LOG_ERROR); return true; }();
        (void)quiet;
        m_info.path = path;
        // Probe container-level info.
        AVFormatContext* probe = nullptr;
        if (auto opened = openInput(&probe, path, "cannot open '" + path + "'"); !opened) return opened;
        avformat_find_stream_info(probe, nullptr);
        if (probe->duration != AV_NOPTS_VALUE) m_info.duration = Rational(probe->duration, AV_TIME_BASE);
        avformat_close_input(&probe);

        const HardwareMode mode = hardwareDecoding();
        auto v = std::make_unique<Demux>();
        bool videoOk = static_cast<bool>(v->open(path, AVMEDIA_TYPE_VIDEO, mode == HardwareMode::On));
        if (videoOk && mode == HardwareMode::Auto && autoChoosesGpu(path, *v)) {
            auto g = std::make_unique<Demux>();
            if (g->open(path, AVMEDIA_TYPE_VIDEO, true) && g->hwFormat != AV_PIX_FMT_NONE) v = std::move(g);
        }
        if (videoOk && v->hwFormat != AV_PIX_FMT_NONE) {
            // Prove the GPU path on this file (driver/profile support) with one frame; else decode on the CPU.
            const bool works = v->next() && v->frame->width > 0;
            if (works) {
                v->seek(0);
            } else {
                QD_INFO("{}: GPU decoding ({}) not possible, using the CPU", path, v->hwDevice);
                v = std::make_unique<Demux>();
                videoOk = static_cast<bool>(v->open(path, AVMEDIA_TYPE_VIDEO, false));
            }
        }
        if (videoOk) {
            m_info.hasVideo = true;
            m_info.width = v->dec->width;
            m_info.height = v->dec->height;
            AVRational fr = v->stream->avg_frame_rate.num ? v->stream->avg_frame_rate : v->stream->r_frame_rate;
            if (fr.num > 0 && fr.den > 0) m_info.frameRate = FrameRate{Rational(fr.num, fr.den)};
            m_info.videoCodec = v->dec->codec->name;
            m_info.videoDecoder = m_info.videoCodec + (v->hwDevice.empty() ? "" : " (" + v->hwDevice + ")");
            const std::string fmtName = v->fmt->iformat->name;
            const bool pipe = fmtName.size() > 5 && fmtName.compare(fmtName.size() - 5, 5, "_pipe") == 0;
            // Photos have their own reader, which has already dealt with this; a JPEG's density is not a pixel shape.
            const bool picture = pipe || fmtName == "image2" || fmtName == "png" || (v->stream->disposition & AV_DISPOSITION_ATTACHED_PIC);
            if (!picture) {
                m_presentation = presentationOf(v->fmt, v->stream);
                std::tie(m_info.width, m_info.height) = m_presentation.shown(v->dec->width, v->dec->height);
                m_info.orientation = m_presentation.exifOrientation();
            }
            m_info.isStill = pipe || fmtName == "image2" || fmtName == "png" || v->stream->nb_frames == 1 ||
                             (v->stream->disposition & AV_DISPOSITION_ATTACHED_PIC);
            if (m_info.isStill) m_info.duration = Time{};
            const AVPixelFormat srcFmt = v->hwFormat != AV_PIX_FMT_NONE ? v->dec->sw_pix_fmt : v->dec->pix_fmt;
            if (const AVPixFmtDescriptor* d = av_pix_fmt_desc_get(srcFmt)) {
                m_info.bitDepth = d->comp[0].depth;
                m_info.sceneLinear = (d->flags & AV_PIX_FMT_FLAG_FLOAT) != 0;
            }
            if (const char* n = av_color_primaries_name(v->dec->color_primaries)) m_info.colorPrimaries = n;
            if (const char* n = av_color_transfer_name(v->dec->color_trc)) m_info.colorTransfer = n;
            v->timed = true;
            m_places.push_back(std::make_unique<Place>());
            m_places.front()->file = std::move(v);
            m_video = m_places.front()->file.get();
        }
        // The sound is timed from the picture's first frame, which is time 0 of the media. The two streams of a file
        // need not start together - a transport stream, a screen recording, a file cut without coding it again - and
        // timing each one from its own first packet moved the sound by the difference. Cover art is not a picture the
        // sound goes with.
        if (m_video && !m_info.isStill) m_audioOrigin = m_video->ownStart();
        m_audioPath = path;
        if (auto a = openAudio()) {
            m_info.hasAudio = true;
            m_info.sampleRate = a.value()->dec->sample_rate;
            m_info.channels = a.value()->dec->ch_layout.nb_channels;
            m_info.audioCodec = a.value()->dec->codec->name;
            m_audio = std::move(a.value());
        }
        if (!m_info.hasVideo && !m_info.hasAudio) return makeError("no audio or video streams in " + path);
        QD_INFO("opened {} ({}x{} {:.3f}fps {}, audio {}Hz x{}) duration {:.2f}s", path, m_info.width,
                m_info.height, m_info.frameRate.fps.toDouble(), m_info.videoDecoder, m_info.sampleRate,
                m_info.channels, m_info.duration.toDouble());
        return {};
    }

    ~FFmpegReader() override {
        if (m_swr) swr_free(&m_swr);
        av_packet_free(&m_rawPkt);
        if (m_raw) avformat_close_input(&m_raw);
    }

    // ---- smart rendering: compressed frames, from a demuxer of their own (decoding is not disturbed)
    Result<CompressedFormat> compressedFormat() override {
        if (!m_presentation.asCoded()) return makeError("the frames are shown turned or with other pixels than they are coded");
        std::lock_guard lk(m_rawMutex);
        if (auto r = openRaw(); !r) return r.error();
        return m_rawFormat;
    }

    Result<CompressedFrame> compressedVideo(Time t) override {
        if (!m_presentation.asCoded()) return makeError("the frames are shown turned or with other pixels than they are coded");
        std::lock_guard lk(m_rawMutex);
        if (auto r = openRaw(); !r) return r.error();
        const double fps = m_info.frameRate.fps.toDouble();
        const double x = t.toDouble() * fps;
        const int64_t idx = std::llround(x);
        if (std::abs(x - double(idx)) > 1e-6 || idx < 0) return makeError("time is not on a frame of the source");
        if (idx != m_rawNext) {
            AVStream* st = m_raw->streams[m_rawIndex];
            const int64_t ts = rawStart() + int64_t(std::llround(double(idx) / fps / av_q2d(st->time_base)));
            if (av_seek_frame(m_raw, m_rawIndex, ts, AVSEEK_FLAG_BACKWARD) < 0) return makeError("seek failed");
            m_rawNext = -1;
        }
        for (int guard = 0; guard < 100000; ++guard) {
            av_packet_unref(m_rawPkt);
            if (av_read_frame(m_raw, m_rawPkt) < 0) return makeError("end of stream");
            if (m_rawPkt->stream_index != m_rawIndex) continue;
            const int64_t i = packetIndex(*m_rawPkt);
            if (i < idx) continue;
            m_rawNext = i + 1;
            if (i > idx) return makeError("frame not found in the source");
            CompressedFrame f;
            f.data.assign(m_rawPkt->data, m_rawPkt->data + m_rawPkt->size);
            f.keyframe = (m_rawPkt->flags & AV_PKT_FLAG_KEY) != 0;
            return f;
        }
        return makeError("frame not found in the source");
    }

    const MediaInfo& info() const override { return m_info; }

    // Decoding goes in order and one frame at a time; turning a decoded frame into a picture does not, and for 4K it is
    // the longer half. So only the decoder is behind the lock: playback's workers convert side by side, and the frames a
    // jump passes over are kept as they were decoded and never converted unless someone asks for them.
    Result<ConstImagePtr> videoFrame(Time t) override { return frameAt(t, 0, 0); }
    void prepare(Time t) override {
        std::unique_lock lock(m_videoMutex);
        if (m_video && !m_info.isStill) (void)decoded(t.toDouble(), lock);
    }
    Result<ConstImagePtr> videoFrameAt(Time t, int width, int height) override {
        const bool smaller = width > 0 && height > 0 && width < m_info.width && height < m_info.height && !m_info.isStill;
        return smaller ? frameAt(t, width, height) : frameAt(t, 0, 0);
    }

    // width 0: the frame's own size.
    Result<ConstImagePtr> frameAt(Time t, int width, int height) {
        std::unique_lock lock(m_videoMutex);
        if (!m_video) return makeError("no video stream");
        DecodedPtr d;
        if (FrameWish* wish = FrameWish::now(); wish && wish->glimpse && !m_info.isStill) {
            auto glance = glimpsed(t.toDouble(), *wish, lock);
            if (!glance) return glance.error();
            d = glance.value();
        }
        if (!d) {
            auto found = decoded(t.toDouble(), lock);
            if (!found) return found.error();
            d = found.value();
        }
        if (d->image) return d->image;
        if (width && d->small && d->small->width() == width && d->small->height() == height) return d->small;
        const std::shared_ptr<AVFrame> frame = d->frame;  // held: whoever converts it first lets go of it
        lock.unlock();
        std::unique_ptr<FrameToRgb> toRgb;
        {
            std::lock_guard lk(m_convertMutex);
            if (!m_converters.empty()) {
                toRgb = std::move(m_converters.back());
                m_converters.pop_back();
            }
        }
        if (!toRgb) toRgb = std::make_unique<FrameToRgb>();
        ConstImagePtr img = asCoded(frame, width);
        if (!img) img = convert(frame.get(), *toRgb, width, height);
        {
            std::lock_guard lk(m_convertMutex);
            m_converters.push_back(std::move(toRgb));
        }
        if (!img) return makeError("no colour conversion for " + m_info.path);
        lock.lock();
        if (width) {
            d->small = img;
            return img;
        }
        if (!d->image) {
            d->image = std::move(img);  // the frame stays: remember() lets go of the picture first
            d->small.reset();
        }
        return d->image;
    }

    struct FreeFrame { void operator()(AVFrame* f) const { av_frame_free(&f); } };
    struct Decoded {
        double pts = 0, end = 0;         // shown from the one until the other
        std::shared_ptr<AVFrame> frame;  // as it was decoded
        ConstImagePtr image, small;      // converted: whole, and at the size a window last asked for
        int64_t bytes = 0;               // of the frame
        Decoded() = default;
        Decoded(const Decoded&) = delete;
        Decoded& operator=(const Decoded&) = delete;
        ~Decoded() { s_kept -= bytes; }
        bool covers(double t) const { return t >= pts - 1e-6 && t < end - 1e-6; }
    };
    // Decoded frames of every open file together. A film cut from forty files must not hold forty times what one may.
    static inline std::atomic<int64_t> s_kept{0};
    static int64_t mostKept() {
        return std::clamp<int64_t>(int64_t(memory::machineBytes() / 12), int64_t(256) << 20, int64_t(1536) << 20);
    }
    using DecodedPtr = std::shared_ptr<Decoded>;

    // One place in the file being read on from. A file that is cut up and put together again is read in several places at
    // once - the end of one piece and the start of the next, and the frame a scope or a second monitor looks at - and one
    // decoder sent back and forth between them starts again from a key frame every time, with everybody waiting.
    struct Place {
        std::unique_ptr<Demux> file;
        DecodedPtr last;                // where it stands
        std::deque<DecodedPtr> recent;  // the last frames, the newest behind
        double heading = -1;            // while it decodes: what it is on its way to
        bool busy = false;
        std::optional<double> from;     // no frame has come out since the last jump: where that one started
        const FrameWish* wish = nullptr;  // of whoever has it busy
        uint64_t used = 0;
    };
    std::size_t m_mostPlaces = 3;

    static std::optional<double> placeOf(const Place& p) { return p.last ? std::optional<double>(p.last->pts) : p.from; }
    double frameLength() const { return m_info.frameRate.frameDuration().toDouble(); }
    // From where it stands, is `target` reached by reading on? Not when it is behind, and not when there is a key frame in
    // between to start from instead: a jump costs what the decoder has in hand, some eight frames. In a file that does not
    // tell where its key frames are, two seconds is as far as it is worth trying.
    bool readsOnTo(const Place& p, double target) const {
        const auto at = placeOf(p);
        if (!at || !p.file || target < *at - 1e-6) return false;
        if (const auto key = p.file->keyBefore(target)) return *key <= *at + 8 * frameLength();
        return target <= *at + 2.0;
    }

    static DecodedPtr keep(const Demux& file, double pts, double end) {
        auto d = std::make_shared<Decoded>();
        d->pts = pts, d->end = end;
        d->frame = std::shared_ptr<AVFrame>(av_frame_alloc(), FreeFrame{});
        av_frame_ref(d->frame.get(), file.frame);
        for (const AVBufferRef* b : d->frame->buf)
            if (b) d->bytes += int64_t(b->size);
        s_kept += d->bytes;
        return d;
    }

    // Something near `target` to look at while the frame itself is decoded. Null: that takes no time, decode it. `lock` as below.
    Result<DecodedPtr> glimpsed(double target, FrameWish& wish, std::unique_lock<std::mutex>& lock) {
        const double length = frameLength();
        DecodedPtr nearest;
        double off = 1e18;
        for (const auto& p : m_places) {
            for (const auto& d : p->recent) {
                if (d->covers(target)) return DecodedPtr{};
                if (const double far = std::abs(d->pts - target); far < off) off = far, nearest = d;
            }
            if (const auto at = placeOf(*p); !p->busy && at && target >= *at && target <= *at + 3 * length) return DecodedPtr{};
        }
        lock.unlock();
        {
            std::lock_guard glimpse(m_glimpseMutex);
            if (!m_glimpse) {
                m_glimpse = std::make_unique<Demux>();
                if (!m_glimpse->open(m_info.path, AVMEDIA_TYPE_VIDEO, false, m_video, true)) m_glimpse->index = -1;
                m_glimpse->timed = true;
            }
            DecodedPtr key;
            const auto known = [&](double at) {
                const auto it = std::ranges::find_if(m_keys, [at](const auto& d) { return std::abs(d->pts - at) < 1e-6; });
                if (it != m_keys.end()) key = *it;
                // Of no use when something nearer is here, nor when the frame itself is as quickly there: a file with many
                // key frames, or small pictures. What an HD decoder does in a thirtieth of a second is quick.
                if (key || std::abs(at - target) >= std::min(off, wish.within) - 1e-6 || soonThere(target - at)) return true;
                wish.willApproximate();
                return false;
            };
            if (m_glimpse->index >= 0)
                if (const auto at = m_glimpse->keyFrame(target, known)) {
                    if (soonThere(target - *at)) {
                        lock.lock();
                        return DecodedPtr{};
                    }
                    if (std::abs(*at - target) < std::min(off, wish.within) - 1e-6) {
                        if (!key) {
                            key = keep(*m_glimpse, *at, *at + length);
                            m_keys.push_back(key);
                            while (m_keys.size() > (s_kept.load() > mostKept() ? 1u : 12u)) m_keys.pop_front();
                        }
                        off = std::abs(*at - target), nearest = key;
                    }
                }
        }
        if (nearest) wish.willApproximate();
        lock.lock();
        if (!nearest && wish.within > 1e17) return DecodedPtr{};
        if (!nearest || off >= wish.within - 1e-6) {
            wish.givenUp = true;
            return makeError("nothing nearer at hand");
        }
        wish.approximate = true;
        if (off > std::abs(wish.offBy)) wish.offBy = nearest->pts - target;
        return nearest;
    }
    bool soonThere(double seconds) const {
        return seconds / std::max(1e-6, frameLength()) * m_info.width * m_info.height < 4.0 * 1920 * 1080;
    }
    Error leave(FrameWish& wish) const {
        wish.givenUp = true;
        perf::addWork(perf::Work::GivenUp);
        return makeError("the frame is not wanted any more");
    }

    // The decoded frame that covers `target` seconds. `lock` holds m_videoMutex, and is let go while a place decodes: the
    // places work side by side, and each is one caller's at a time.
    Result<DecodedPtr> decoded(double target, std::unique_lock<std::mutex>& lock) {
        if (m_info.isStill) {
            Place& p = *m_places.front();
            if (p.last) return p.last;
            p.file->seek(0);
            if (!p.file->next()) return makeError("could not decode image " + m_info.path);
            return p.last = keep(*p.file, 0, 1e18);
        }
        const double frameDur = frameLength();
        FrameWish* const wish = FrameWish::now();
        if (m_recentLimit == 0) {
            const double frameBytes = double(std::max(1, m_info.width)) * std::max(1, m_info.height) * 8.0;
            m_recentLimit = size_t(std::clamp(512.0 * 1024 * 1024 / frameBytes, 2.0, 8.0));
            // As they were decoded they are far smaller than as pictures. A drag to the left asks for the frame before,
            // and the one before that: in a file with a key frame every few seconds each of them meant decoding from the
            // key frame again, though all of them had just been passed. Kept, a whole stretch of the way back is there.
            m_passedLimit = std::max(m_recentLimit, size_t(std::clamp(frameDur > 0 ? 256.0 * 1024 * 1024 / (frameBytes * 3 / 16 * (m_info.bitDepth > 8 ? 2 : 1)) : 0.0, 8.0, 60.0)));
        }
        Place* place = nullptr;
        for (;;) {
            // Cached: one of the last few frames covers t. Playback renders several frames at once,
            // so requests arrive slightly out of order; serving them from here avoids a seek per frame.
            for (const auto& p : m_places)
                for (const auto& d : p->recent)
                    if (d->covers(target)) return d;
            // The place that comes to it by reading on: the nearest before it. One on its way to a frame a little later
            // passes this one, and keeps it.
            if (wish && !wish->wanted()) return leave(*wish);
            double nearest = 1e18;
            place = nullptr;
            bool leaving = false;
            for (const auto& p : m_places) {
                if (p->busy ? target < p->heading - double(m_recentLimit - 1) * frameDur - 1e-6 || target > p->heading + 2.0 : !readsOnTo(*p, target)) {
                    leaving = leaving || (p->busy && p->wish && !p->wish->wanted());
                    continue;
                }
                const double at = p->busy ? p->heading - double(m_recentLimit - 1) * frameDur : *placeOf(*p);
                if (const double gap = target - at; gap <= nearest) nearest = gap, place = p.get();
            }
            if (!place && leaving) {  // a frame from now one is free, and it may stand well
                m_placeFree.wait(lock);
                continue;
            }
            if (!place) {  // none: the one that has been idle longest, or one more
                for (const auto& p : m_places)
                    if (!p->busy && (!place || p->used < place->used)) place = p.get();
                const bool rested = place && (!placeOf(*place) || m_asked - place->used > 90);
                if (!rested && m_places.size() < m_mostPlaces) {
                    m_places.push_back(std::make_unique<Place>());
                    place = m_places.back().get();
                }
            }
            if (place && !place->busy) break;
            m_placeFree.wait(lock);
        }
        place->busy = true;
        place->heading = target;
        place->used = ++m_asked;
        place->wish = wish;
        const DecodedPtr last = place->last;
        lock.unlock();

        std::vector<DecodedPtr> passed;
        DecodedPtr held;    // the last that was decoded
        DecodedPtr before;  // the one before it; the one that is shown, when `held` begins only after the target
        bool sought = false, there = false, left = false, early = false;
        if (!place->file) {
            auto file = std::make_unique<Demux>();
            if (file->open(m_info.path, AVMEDIA_TYPE_VIDEO, m_video->hwFormat != AV_PIX_FMT_NONE, m_video)) {
                file->timed = true;
                place->file = std::move(file);
            }
        }
        if (Demux* file = place->file.get()) {
            // Seek when going backwards or jumping far ahead; otherwise decode forward (fast playback).
            if (!readsOnTo(*place, target)) {
                file->seek(target);
                sought = true;
            }
            // Frames within this many of the target are kept too: the next requests are likely for them.
            const double keepFrom = target - double(m_passedLimit) * frameDur;
            file->passUntil = keepFrom - frameDur / 2, file->passTo = target;
            before = sought ? nullptr : last;
            // The last decoded frame: when the decoder runs dry (target at or past the last frame) avcodec_receive_frame
            // has already emptied the file's frame.
            // A seek can land past the last packet, and then nothing decodes at all: every MPEG-TS shorter than a few
            // seconds does this, so asking such a file for its own first frame failed. One retry from the top of the
            // file is right in both cases: an in-range target is decoded forward to, and a target past the end lands
            // on the last frame instead of an error.
            for (int attempt = 0; attempt < 2 && !held && !left; ++attempt) {
                if (attempt == 1) {
                    if (!sought) break;
                    file->rewind();
                }
                while (!(left = wish && !wish->wanted()) && file->next()) {
                    if (held) before = std::move(held);
                    const double pts = file->framePts();
                    held = keep(*file, pts, file->endOf(pts, frameDur));
                    // A file can say one thing in its packets and hold another (a frame in two halves): the frame itself settles it.
                    early = before && file->timesKnown && pts > target + file->slack(frameDur) && before->pts <= target + 1e-6;
                    there = early || target < held->end - 1e-6;
                    if (there) break; // this frame covers target
                    if (held->pts >= keepFrom - 1e-6) passed.push_back(held);
                }
            }
        }

        lock.lock();
        place->busy = false;
        place->wish = nullptr;
        for (const auto& d : passed) remember(*place, d);
        if (early) before->end = held->pts, remember(*place, before);
        if (held) remember(*place, held);
        if (held || sought) {
            place->last = held;
            place->from = place->file ? place->file->began : std::nullopt;
        }
        m_placeFree.notify_all();
        if (!place->file) {  // the file does not open again (a graphics card decodes only so many at a time): with the ones there are
            std::erase_if(m_places, [place](const auto& p) { return p.get() == place; });
            m_mostPlaces = m_places.size();
            return decoded(target, lock);
        }
        if (left && !there) return leave(*wish);
        if (early) return before;
        if (held) return held;
        if (last && !sought) return last; // past the end: hold last frame
        return makeError("could not decode frame");
    }

    void remember(Place& p, const DecodedPtr& d) {
        for (auto& r : p.recent)
            if (std::abs(r->pts - d->pts) < 1e-6) { r = d; return; }
        p.recent.push_back(d);
        const std::size_t most = s_kept.load() > mostKept() ? m_recentLimit : m_passedLimit;
        while (p.recent.size() > most) p.recent.pop_front();
        for (std::size_t i = 0; i + m_recentLimit < p.recent.size(); ++i) p.recent[i]->image.reset(), p.recent[i]->small.reset();
    }

    Result<AudioBuffer> audio(Time start, size_t frames, AudioFormat fmt) override {
        std::lock_guard lock(m_audioMutex);
        AudioBuffer out(frames, fmt.channels);
        if (!m_audio) return out;
        if (!m_swr || fmt.sampleRate != m_outFmt.sampleRate || fmt.channels != m_outFmt.channels) {
            if (auto r = setupResampler(fmt); !r) return r.error();
        }
        const int64_t startSample = static_cast<int64_t>(std::llround(start.toDouble() * fmt.sampleRate));
        // Reposition if the request isn't contiguous with what we buffered.
        const int64_t fifoFrames = static_cast<int64_t>(m_fifo.size() / fmt.channels);
        // Before the first sound of the file there is nothing to go back for: it is silence, not a missed range.
        const bool beforeSound = m_fifoStart != kNoSamples && m_fifoStart == m_firstSample && startSample < m_fifoStart;
        const bool covered = beforeSound ||
                             (m_fifoStart != kNoSamples && startSample >= m_fifoStart && startSample <= m_fifoStart + fifoFrames);
        if (!covered) {
            const double seekTo = start.toDouble() - 0.1; // 100 ms pre-roll: decoder warm-up is discarded
            // Every jump starts from a fresh decoder: a flushed one keeps a little state (AAC priming is only
            // skipped on a fresh decoder, and other state survives avcodec_flush_buffers), so the same range
            // would decode slightly differently depending on what was read before - playback, scrubbing and
            // export must agree sample for sample. Opening costs a few milliseconds.
            auto fresh = openAudio();
            if (!fresh) return fresh.error();
            m_audio = std::move(fresh.value());
            if (auto r = setupResampler(fmt); !r) return r.error();
            m_fromTop = seekTo <= 0.0;
            if (!m_fromTop) m_audio->seek(seekTo);
            m_fifo.clear();
            m_fifoStart = kNoSamples; // unknown until first decoded frame
            m_firstSample = kNoSamples;
        }
        const int ch = fmt.channels;
        // Fill FIFO until it covers [startSample, startSample + frames).
        while (m_fifoStart == kNoSamples || m_fifoStart + static_cast<int64_t>(m_fifo.size() / ch) < startSample + static_cast<int64_t>(frames)) {
            if (!m_audio->next()) break;
            AVFrame* f = m_audio->frame;
            if (m_fifoStart == kNoSamples) {
                m_fifoStart = static_cast<int64_t>(std::llround(m_audio->framePts() * fmt.sampleRate));
                if (m_fromTop) m_firstSample = m_fifoStart;
            }
            int outCount = swr_get_out_samples(m_swr, f->nb_samples);
            std::vector<float> tmp(static_cast<size_t>(std::max(outCount, 0)) * ch + 64);
            uint8_t* outPtr = reinterpret_cast<uint8_t*>(tmp.data());
            int got = swr_convert(m_swr, &outPtr, outCount, const_cast<const uint8_t**>(f->extended_data), f->nb_samples);
            if (got > 0) m_fifo.insert(m_fifo.end(), tmp.begin(), tmp.begin() + static_cast<size_t>(got) * ch);
        }
        if (m_fifoStart == kNoSamples) return out;
        // Copy the overlapping region into the output.
        for (size_t i = 0; i < frames; ++i) {
            int64_t s = startSample + static_cast<int64_t>(i) - m_fifoStart;
            if (s < 0 || s >= static_cast<int64_t>(m_fifo.size() / ch)) continue;
            for (int c = 0; c < ch; ++c) out.data()[i * ch + c] = m_fifo[static_cast<size_t>(s) * ch + c];
        }
        // Drop consumed samples (keep a little history for small backward reads).
        int64_t consumedUntil = startSample + static_cast<int64_t>(frames) - fmt.sampleRate / 10;
        if (consumedUntil > m_fifoStart) {
            size_t drop = static_cast<size_t>(std::min<int64_t>(consumedUntil - m_fifoStart, m_fifo.size() / ch));
            m_fifo.erase(m_fifo.begin(), m_fifo.begin() + static_cast<ptrdiff_t>(drop * ch));
            m_fifoStart += static_cast<int64_t>(drop);
        }
        return out;
    }

private:
    std::string m_audioPath;

    Result<std::unique_ptr<Demux>> openAudio() const {
        auto a = std::make_unique<Demux>();
        if (auto r = a->open(m_audioPath, AVMEDIA_TYPE_AUDIO, false, m_audio.get()); !r) return r.error();
        a->origin = m_audioOrigin;
        return a;
    }

    Result<void> setupResampler(AudioFormat fmt) {
        if (m_swr) swr_free(&m_swr);
        AVChannelLayout outLayout;
        av_channel_layout_default(&outLayout, fmt.channels);
        int e = swr_alloc_set_opts2(&m_swr, &outLayout, AV_SAMPLE_FMT_FLT, fmt.sampleRate, &m_audio->dec->ch_layout,
                                    m_audio->dec->sample_fmt, m_audio->dec->sample_rate, 0, nullptr);
        av_channel_layout_uninit(&outLayout);
        if (e < 0 || swr_init(m_swr) < 0) return makeError("resampler init failed");
        m_outFmt = fmt;
        m_fifo.clear();
        m_fifoStart = kNoSamples;
        return {};
    }

    // Plain 8-bit video at its own size is handed on as it was decoded; anything that needs more done to it is not (null).
    ConstImagePtr asCoded(const std::shared_ptr<AVFrame>& f, int width) const {
        const bool plain = f->format == AV_PIX_FMT_YUV420P || f->format == AV_PIX_FMT_YUVJ420P || f->format == AV_PIX_FMT_NV12;
        if (width || !plain || m_info.isStill || !m_presentation.asCoded() || f->linesize[0] <= 0 || f->linesize[1] <= 0 ||
            av_frame_get_side_data(f.get(), AV_FRAME_DATA_ICC_PROFILE) || m_info.colorTransfer == "smpte2084" ||
            m_info.colorTransfer == "arib-std-b67" || m_info.colorPrimaries == "bt2020")
            return nullptr;
        return std::make_shared<Image>(Image::fromPlanes(std::make_shared<FramePlanes>(f, *m_video->stream->codecpar, m_info), f->width, f->height));
    }
    // The frame as linear light in the working space; nullptr when its pixel format cannot be converted.
    // width x height: the size it is wanted at, as it is shown; 0 for its own.
    ConstImagePtr convert(AVFrame* f, FrameToRgb& toRgb, int width, int height) {
        perf::ScopedStage stage(perf::Stage::Convert);
        const auto fmt = static_cast<AVPixelFormat>(f->format);
        const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get(fmt);
        auto [w, h] = m_presentation.squared(f->width, f->height);
        auto [outW, outH] = m_presentation.shown(f->width, f->height);
        const bool planarFloat = fmt == AV_PIX_FMT_GBRPF32LE || fmt == AV_PIX_FMT_GBRAPF32LE;
        if (width && !planarFloat) {
            const bool onItsSide = m_presentation.a == 0;
            w = onItsSide ? height : width, h = onItsSide ? width : height;
            outW = width, outH = height;
        }
        std::shared_ptr<Image> img;
        if (planarFloat) {
            // Scene-linear float (OpenEXR): planar G, B, R, (A). EXR stores premultiplied colour.
            img = std::make_shared<Image>(f->width, f->height);
            const bool alpha = fmt == AV_PIX_FMT_GBRAPF32LE;
            for (int y = 0; y < f->height; ++y) {
                const float* g = reinterpret_cast<const float*>(f->data[0] + y * f->linesize[0]);
                const float* b = reinterpret_cast<const float*>(f->data[1] + y * f->linesize[1]);
                const float* r = reinterpret_cast<const float*>(f->data[2] + y * f->linesize[2]);
                const float* a = alpha ? reinterpret_cast<const float*>(f->data[3] + y * f->linesize[3]) : nullptr;
                float* d = img->row(y);
                for (int x = 0; x < f->width; ++x, d += 4) { d[0] = r[x]; d[1] = g[x]; d[2] = b[x]; d[3] = a ? a[x] : 1.0f; }
            }
        } else if (desc && desc->comp[0].depth > 8) {
            // High bit depth (16-bit PNG/TIFF, 10-bit video): keep the precision.
            SwsContext* sws = toRgb.prepare(*f, *m_video->stream->codecpar, m_info, AV_PIX_FMT_RGBA64LE, w, h);
            if (!sws) return nullptr;
            // swscale's SIMD writes whole vectors: rows are padded to 64 bytes plus slack after the last one,
            // or widths that aren't a multiple of 8 write past the end of the buffer.
            int stride16 = ((w * 8 + 63) / 64) * 64;
            std::vector<uint64_t> px((static_cast<size_t>(stride16) * h + 128) / 8);  // one RGBA pixel each
            uint8_t* dst[4] = {reinterpret_cast<uint8_t*>(px.data()), nullptr, nullptr, nullptr};
            int dstStride[4] = {stride16, 0, 0, 0};
            sws_scale(sws, f->data, f->linesize, 0, f->height, dst, dstStride);
            if (m_presentation.turned()) {
                px = turn(px, w, h, static_cast<size_t>(stride16) / 8, m_presentation);
                stride16 = outW * 8;
            }
            static const std::vector<float> lut = [] {
                std::vector<float> t(65536);
                for (int i = 0; i < 65536; ++i) t[i] = srgbToLinear(i / 65535.0f);
                return t;
            }();
            img = std::make_shared<Image>(Image::uninitialized(outW, outH));
            for (int y = 0; y < outH; ++y) {
                const uint16_t* s = reinterpret_cast<const uint16_t*>(px.data()) + static_cast<size_t>(y) * (stride16 / 2);
                float* d = img->row(y);
                for (int x = 0; x < outW; ++x, s += 4, d += 4) {
                    float a = s[3] / 65535.0f;
                    d[0] = lut[s[0]] * a; d[1] = lut[s[1]] * a; d[2] = lut[s[2]] * a; d[3] = a;
                }
            }
        } else {
            SwsContext* sws = toRgb.prepare(*f, *m_video->stream->codecpar, m_info, AV_PIX_FMT_RGBA, w, h);
            if (!sws) return nullptr;
            const int stride8 = ((w * 4 + 63) / 64) * 64;  // padded rows (see above)
            std::vector<uint8_t> rgba(static_cast<size_t>(stride8) * h + 128);
            uint8_t* dst[4] = {rgba.data(), nullptr, nullptr, nullptr};
            int dstStride[4] = {stride8, 0, 0, 0};
            sws_scale(sws, f->data, f->linesize, 0, f->height, dst, dstStride);
            if (m_presentation.turned()) {
                std::vector<uint32_t> px(rgba.size() / 4);
                std::memcpy(px.data(), rgba.data(), px.size() * 4);
                px = turn(px, w, h, static_cast<size_t>(stride8) / 4, m_presentation);
                rgba.resize(px.size() * 4);
                std::memcpy(rgba.data(), px.data(), rgba.size());
                img = std::make_shared<Image>(Image::fromRGBA8(std::move(rgba), outW, outH, outW * 4));
            } else {
                img = std::make_shared<Image>(Image::fromRGBA8(std::move(rgba), w, h, stride8));
            }
        }
        // Embedded ICC profile (photos from cameras/phones: Display P3, Adobe RGB...) -> working space.
        if (AVFrameSideData* sd = av_frame_get_side_data(f, AV_FRAME_DATA_ICC_PROFILE)) {
            if (std::lock_guard lk(m_convertMutex); m_info.iccProfile.empty()) m_info.iccProfile.assign(sd->data, sd->data + sd->size);
            if (auto r = color::applyIccProfile(*img, sd->data, sd->size); !r)
                QD_WARN("ICC profile ignored: {}", r.error().message);
        }
        // HDR video (PQ / HLG) -> linear scene light in the working space.
        if (m_info.colorTransfer == "smpte2084" || m_info.colorTransfer == "arib-std-b67" || m_info.colorPrimaries == "bt2020")
            color::decodeVideoColor(*img, m_info.colorPrimaries, m_info.colorTransfer);
        return img;
    }

    int64_t rawStart() const {
        const AVStream* st = m_raw->streams[m_rawIndex];
        return st->start_time != AV_NOPTS_VALUE ? st->start_time : 0;
    }
    int64_t packetIndex(const AVPacket& pk) const {
        const AVStream* st = m_raw->streams[m_rawIndex];
        const int64_t pts = pk.pts != AV_NOPTS_VALUE ? pk.pts : pk.dts;
        return std::llround(double(pts - rawStart()) * av_q2d(st->time_base) * m_info.frameRate.fps.toDouble());
    }
    Result<void> openRaw() {
        if (m_raw) return {};
        if (!m_info.hasVideo || m_info.isStill) return makeError("no video stream");
        if (auto opened = openInput(&m_raw, m_info.path, "open"); !opened) return opened;
        if (int e = avformat_find_stream_info(m_raw, nullptr); e < 0) return makeError("stream info: " + ffErr(e));
        m_rawIndex = av_find_best_stream(m_raw, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (m_rawIndex < 0) return makeError("no video stream");
        for (unsigned i = 0; i < m_raw->nb_streams; ++i)
            if (int(i) != m_rawIndex) m_raw->streams[i]->discard = AVDISCARD_ALL;
        m_rawPkt = av_packet_alloc();
        const AVCodecParameters* cp = m_raw->streams[m_rawIndex]->codecpar;
        const AVCodecDescriptor* d = avcodec_descriptor_get(cp->codec_id);
        CompressedFormat f;
        f.codec = avcodec_get_name(cp->codec_id);
        f.tag = cp->codec_tag;
        f.width = cp->width;
        f.height = cp->height;
        f.intraOnly = d && (d->props & AV_CODEC_PROP_INTRA_ONLY);
        f.progressive = cp->field_order == AV_FIELD_PROGRESSIVE || cp->field_order == AV_FIELD_UNKNOWN;
        f.color = colorKey(cp->color_primaries, cp->color_trc, cp->color_space, cp->color_range);
        // Alpha: what the decoder produces (ProRes 4444 carries it only when the frames have it).
        AVPixelFormat pf = AVPixelFormat(cp->format);
        if (m_video && m_video->dec) pf = m_video->hwFormat != AV_PIX_FMT_NONE ? m_video->dec->sw_pix_fmt : m_video->dec->pix_fmt;
        const AVPixFmtDescriptor* pd = av_pix_fmt_desc_get(pf);
        f.alpha = pd && (pd->flags & AV_PIX_FMT_FLAG_ALPHA);
        if (f.codec == "dnxhd") {  // the profile id is in each frame
            while (av_read_frame(m_raw, m_rawPkt) >= 0) {
                const bool mine = m_rawPkt->stream_index == m_rawIndex;
                if (mine) f.dnxCid = dnxCid(m_rawPkt->data, m_rawPkt->size);
                av_packet_unref(m_rawPkt);
                if (mine) break;
            }
            av_seek_frame(m_raw, m_rawIndex, rawStart(), AVSEEK_FLAG_BACKWARD);
        }
        m_rawFormat = f;
        m_rawNext = -1;
        return {};
    }

    std::mutex m_rawMutex;
    AVFormatContext* m_raw = nullptr;
    int m_rawIndex = -1;
    AVPacket* m_rawPkt = nullptr;
    int64_t m_rawNext = -1;  // frame index of the next packet when reading on
    CompressedFormat m_rawFormat;

    MediaInfo m_info;
    Presentation m_presentation;
    std::vector<std::unique_ptr<Place>> m_places;          // the first is the one the file was opened with, and stays
    std::condition_variable m_placeFree;
    uint64_t m_asked = 0;
    Demux* m_video = nullptr;                              // the first place's: what the stream is
    std::unique_ptr<Demux> m_audio;
    std::mutex m_videoMutex, m_audioMutex;
    std::mutex m_glimpseMutex;                             // the two below; never taken while m_videoMutex is held
    std::unique_ptr<Demux> m_glimpse;                      // decodes key frames only, for something to show at once
    std::deque<DecodedPtr> m_keys;                         // the last of them
    std::mutex m_convertMutex;                             // the two below, and the colour profile found on the way
    std::vector<std::unique_ptr<FrameToRgb>> m_converters; // idle ones: as many as ever converted at once
    size_t m_recentLimit = 0;                              // pictures kept; set from the frame size on first use
    size_t m_passedLimit = 0;                              // frames kept as they were decoded

    SwrContext* m_swr = nullptr;
    AudioFormat m_outFmt{0, 0};
    std::vector<float> m_fifo; // interleaved resampled samples
    // Sample index of m_fifo[0]. Negative when the sound starts before the picture.
    static constexpr int64_t kNoSamples = std::numeric_limits<int64_t>::min();
    int64_t m_fifoStart = kNoSamples;
    bool m_fromTop = false;              // the sound decoder has read from the top of the file
    int64_t m_firstSample = kNoSamples;  // where the sound of the file starts, once it has been decoded from its top
    std::optional<double> m_audioOrigin;
};

} // namespace

std::unique_ptr<MediaReader> createFFmpegReader(const std::string& path, Error& err) {
    auto r = std::make_unique<FFmpegReader>();
    if (auto res = r->open(path); !res) {
        err = res.error();
        return nullptr;
    }
    return r;
}

} // namespace qd
