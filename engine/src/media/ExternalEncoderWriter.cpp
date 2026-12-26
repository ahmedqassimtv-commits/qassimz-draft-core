// Draft Core (EffectDraft Suite) - the writer that sends the picture through the separate GPL encoder process.
//
// Why this file exists: on an LGPL build the software H.264 encoder is OpenH264, which has no quality setting, and
// there is no software H.265 encoder at all. The codings with a real quality setting are x264 and x265, which are
// GPL, so they live in a separate program (encoder-gpl/) that the engine starts and talks to over a pipe. The
// engine writes RGBA frames into that pipe and reads a finished video file back.
//
// The sound is not the process's business: it writes a picture and nothing else (encoder-gpl/PROTOCOL.md, version 1).
// This writer encodes the sound with the engine's own LGPL encoder into a temporary file, then writes the final
// container with both streams - the video stream copied, never decoded, never re-encoded, and never linked. Muxing
// a stream that another program produced is not linking that program: no GPL code is loaded into this process and
// no GPL symbol is referenced. tools/ci/check_encoder_boundary.py proves the build side; this paragraph is the
// reason the mux step is outside it.
#include "qd/media/ExternalEncoder.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#ifdef QD_HAS_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
}

#include "qd/core/Json.h"
#include "qd/core/Log.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace qd {
namespace {

// ---- the child process, with a pipe in and a pipe out ------------------------------------------------------
//
// Two platforms, one shape: start the program, write its stdin, read lines from its stdout. Nothing here knows what
// the program is - the boundary gate allows the engine to name an executable and forbids it to build or link one.
class ChildProcess {
public:
    ~ChildProcess() { kill(); }

    // Starts `exe` with one argument. On failure `error` says why, in a sentence.
    bool start(const std::string& exe, const std::string& arg, std::string& error);
    bool write(const void* data, size_t bytes, std::string& error);
    bool closeStdin();
    // One line of stdout, without its newline. "" at end of file.
    std::string readLine();
    // Waits for the program and returns its exit code (-1 when it could not be waited for).
    int wait();
    void kill();

private:
#ifdef _WIN32
    HANDLE m_in = nullptr;   // our write end
    HANDLE m_out = nullptr;  // our read end
    HANDLE m_process = nullptr;
    std::string m_pending;
#else
    int m_in = -1;
    int m_out = -1;
    pid_t m_pid = -1;
    std::string m_pending;
#endif
};

#ifdef _WIN32

bool ChildProcess::start(const std::string& exe, const std::string& arg, std::string& error) {
    SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE inRead = nullptr, outWrite = nullptr;
    if (!CreatePipe(&inRead, &m_in, &sa, 0) || !CreatePipe(&m_out, &outWrite, &sa, 0)) {
        error = "could not create the pipes to the encoder process";
        return false;
    }
    SetHandleInformation(m_in, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(m_out, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = inRead;
    si.hStdOutput = outWrite;
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi{};
    std::string command = "\"" + exe + "\" " + arg;
    if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
        error = "could not start the encoder process (" + exe + "), error " + std::to_string(GetLastError());
        CloseHandle(inRead);
        CloseHandle(outWrite);
        return false;
    }
    CloseHandle(inRead);
    CloseHandle(outWrite);
    CloseHandle(pi.hThread);
    m_process = pi.hProcess;
    return true;
}

bool ChildProcess::write(const void* data, size_t bytes, std::string& error) {
    const char* p = static_cast<const char*>(data);
    while (bytes > 0) {
        DWORD written = 0;
        if (!WriteFile(m_in, p, static_cast<DWORD>(bytes), &written, nullptr) || written == 0) {
            error = "the encoder process stopped reading its input";
            return false;
        }
        p += written;
        bytes -= written;
    }
    return true;
}

bool ChildProcess::closeStdin() {
    if (m_in) CloseHandle(m_in);
    m_in = nullptr;
    return true;
}

std::string ChildProcess::readLine() {
    for (;;) {
        const size_t nl = m_pending.find('\n');
        if (nl != std::string::npos) {
            std::string line = m_pending.substr(0, nl);
            m_pending.erase(0, nl + 1);
            return line;
        }
        char buf[512];
        DWORD n = 0;
        if (!ReadFile(m_out, buf, sizeof buf, &n, nullptr) || n == 0) return {};
        m_pending.append(buf, n);
    }
}

int ChildProcess::wait() {
    if (!m_process) return -1;
    WaitForSingleObject(m_process, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(m_process, &code);
    return static_cast<int>(code);
}

void ChildProcess::kill() {
    if (m_in) CloseHandle(m_in);
    if (m_out) CloseHandle(m_out);
    if (m_process) CloseHandle(m_process);
    m_in = m_out = nullptr;
    m_process = nullptr;
}

#else

bool ChildProcess::start(const std::string& exe, const std::string& arg, std::string& error) {
    int inPipe[2] = {-1, -1}, outPipe[2] = {-1, -1};
    if (pipe(inPipe) != 0 || pipe(outPipe) != 0) {
        error = "could not create the pipes to the encoder process";
        return false;
    }
    const pid_t pid = fork();
    if (pid < 0) {
        error = "could not fork for the encoder process";
        return false;
    }
    if (pid == 0) {
        dup2(inPipe[0], STDIN_FILENO);
        dup2(outPipe[1], STDOUT_FILENO);
        close(inPipe[0]);
        close(inPipe[1]);
        close(outPipe[0]);
        close(outPipe[1]);
        execl(exe.c_str(), exe.c_str(), arg.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    close(inPipe[0]);
    close(outPipe[1]);
    m_in = inPipe[1];
    m_out = outPipe[0];
    m_pid = pid;
    return true;
}

bool ChildProcess::write(const void* data, size_t bytes, std::string& error) {
    const char* p = static_cast<const char*>(data);
    while (bytes > 0) {
        const ssize_t n = ::write(m_in, p, bytes);
        if (n <= 0) {
            if (errno == EINTR) continue;
            error = "the encoder process stopped reading its input";
            return false;
        }
        p += n;
        bytes -= static_cast<size_t>(n);
    }
    return true;
}

bool ChildProcess::closeStdin() {
    if (m_in >= 0) close(m_in);
    m_in = -1;
    return true;
}

std::string ChildProcess::readLine() {
    for (;;) {
        const size_t nl = m_pending.find('\n');
        if (nl != std::string::npos) {
            std::string line = m_pending.substr(0, nl);
            m_pending.erase(0, nl + 1);
            return line;
        }
        char buf[512];
        const ssize_t n = ::read(m_out, buf, sizeof buf);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return {};
        }
        m_pending.append(buf, static_cast<size_t>(n));
    }
}

int ChildProcess::wait() {
    if (m_pid <= 0) return -1;
    int status = 0;
    while (waitpid(m_pid, &status, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    m_pid = -1;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return -1;
}

void ChildProcess::kill() {
    if (m_in >= 0) close(m_in);
    if (m_out >= 0) close(m_out);
    m_in = m_out = -1;
    if (m_pid > 0) {
        int status = 0;
        waitpid(m_pid, &status, 0);
        m_pid = -1;
    }
}

#endif

std::string ffErr(int e) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(e, buf, sizeof buf);
    return buf;
}

std::string jsonEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out;
}

// The muxer for a container name, so the temporary picture file is written in one the final container can copy out
// of: Matroska holds H.264 and H.265 and copies into every container the export list offers.
const char* intermediateMuxer() { return "matroska"; }

// Writes `video` and `audio` into `path` with `container`, copying both streams. Returns an error in a sentence.
Result<void> muxInto(const std::string& video, const std::string& audio, const std::string& path,
                     const std::string& container, const std::string& audioCodec) {
    AVFormatContext* vin = nullptr;
    AVFormatContext* ain = nullptr;
    AVFormatContext* out = nullptr;
    auto fail = [&](const std::string& what, int e) {
        if (vin) avformat_close_input(&vin);
        if (ain) avformat_close_input(&ain);
        if (out) avformat_free_context(out);
        return makeError(what + (e < 0 ? ": " + ffErr(e) : std::string()));
    };
    int e = avformat_open_input(&vin, video.c_str(), nullptr, nullptr);
    if (e < 0) return fail("could not open the picture the encoder process wrote", e);
    if (avformat_find_stream_info(vin, nullptr) < 0) return fail("could not read the picture the process wrote", -1);
    if (!audio.empty()) {
        e = avformat_open_input(&ain, audio.c_str(), nullptr, nullptr);
        if (e < 0) return fail("could not open the encoded sound", e);
        if (avformat_find_stream_info(ain, nullptr) < 0) return fail("could not read the encoded sound", -1);
    }
    const char* fmt = container.empty() ? nullptr : container.c_str();
    if (avformat_alloc_output_context2(&out, nullptr, fmt, path.c_str()) < 0 || !out)
        return fail("the container " + container + " cannot be written here", -1);

    std::vector<int> videoMap(vin->nb_streams, -1), audioMap(ain ? ain->nb_streams : 0, -1);
    for (unsigned i = 0; i < vin->nb_streams; ++i) {
        if (vin->streams[i]->codecpar->codec_type != AVMEDIA_TYPE_VIDEO) continue;
        AVStream* s = avformat_new_stream(out, nullptr);
        avcodec_parameters_copy(s->codecpar, vin->streams[i]->codecpar);
        s->codecpar->codec_tag = 0;
        s->time_base = vin->streams[i]->time_base;
        videoMap[i] = s->index;
    }
    if (ain) {
        for (unsigned i = 0; i < ain->nb_streams; ++i) {
            if (ain->streams[i]->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) continue;
            AVStream* s = avformat_new_stream(out, nullptr);
            avcodec_parameters_copy(s->codecpar, ain->streams[i]->codecpar);
            s->codecpar->codec_tag = 0;
            s->time_base = ain->streams[i]->time_base;
            audioMap[i] = s->index;
        }
    }
    if (!(out->oformat->flags & AVFMT_NOFILE)) {
        e = avio_open(&out->pb, path.c_str(), AVIO_FLAG_WRITE);
        if (e < 0) return fail("could not open " + path + " for writing", e);
    }
    e = avformat_write_header(out, nullptr);
    if (e < 0) return fail("the container " + container + " refused this stream combination", e);

    auto copy = [&](AVFormatContext* in, const std::vector<int>& map) -> Result<void> {
        AVPacket* pkt = av_packet_alloc();
        Result<void> result;
        while (av_read_frame(in, pkt) >= 0) {
            if (pkt->stream_index < static_cast<int>(map.size()) && map[static_cast<size_t>(pkt->stream_index)] >= 0) {
                AVStream* src = in->streams[pkt->stream_index];
                AVStream* dst = out->streams[static_cast<size_t>(map[static_cast<size_t>(pkt->stream_index)])];
                pkt->stream_index = dst->index;
                av_packet_rescale_ts(pkt, src->time_base, dst->time_base);
                pkt->pos = -1;
                if (av_interleaved_write_frame(out, pkt) < 0) {
                    av_packet_unref(pkt);
                    result = makeError("could not write a packet into " + path);
                    break;
                }
            }
            av_packet_unref(pkt);
        }
        av_packet_free(&pkt);
        return result;
    };
    if (auto r = copy(vin, videoMap); !r) return fail(r.error().message, -1);
    if (ain) {
        if (auto r = copy(ain, audioMap); !r) return fail(r.error().message, -1);
    }
    av_write_trailer(out);
    if (out->pb) avio_closep(&out->pb);
    avformat_free_context(out);
    avformat_close_input(&vin);
    if (ain) avformat_close_input(&ain);
    (void)audioCodec;
    return {};
}

// ---- the writer -------------------------------------------------------------------------------------------

class ExternalEncoderWriter final : public MediaWriter {
public:
    ExternalEncoderWriter(std::string path, EncodeSettings settings)
        : m_path(std::move(path)), m_settings(std::move(settings)) {}

    ~ExternalEncoderWriter() override { m_child.kill(); }

    Result<void> open() {
        const ExternalEncoderProbe probe = probeExternalEncoder();
        if (!probe.canEncode(m_settings.videoCodec))
            return makeError(probe.error.empty() ? "the separate encoder program cannot encode " + m_settings.videoCodec
                                                 : probe.error);
        m_videoTemp = m_path + ".video.mkv";
        std::error_code ec;
        std::filesystem::remove(m_videoTemp, ec);
        std::string error;
        if (!m_child.start(probe.path, "", error)) return makeError(error);

        Json header = Json::object();
        header["version"] = Json("1");
        header["path"] = Json(m_videoTemp);
        header["container"] = Json(intermediateMuxer());
        header["codec"] = Json(m_settings.videoCodec);
        header["width"] = Json(m_settings.width);
        header["height"] = Json(m_settings.height);
        header["fpsNum"] = Json(static_cast<int>(m_settings.frameRate.fps.num));
        header["fpsDen"] = Json(static_cast<int>(m_settings.frameRate.fps.den));
        header["crf"] = Json(m_settings.crf);
        header["preset"] = Json(m_settings.preset.empty() ? std::string("medium") : m_settings.preset);
        std::string line = header.dump(0) + "\n";
        if (!m_child.write(line.data(), line.size(), error)) return makeError(error);

        const std::string answer = m_child.readLine();
        Result<Json> parsed = Json::parse(answer);
        if (!parsed) return makeError("the encoder process did not answer the header: " + answer);
        if (parsed.value().at("error").isString())
            return makeError("the encoder process refused the export: " + parsed.value().at("error").asString());
        if (!parsed.value().at("ready").asBool())
            return makeError("the encoder process did not report ready: " + answer);
        m_ready = true;
        return {};
    }

    Result<void> writeVideo(const Image& frame) override {
        if (!m_ready) return makeError("the encoder process was never opened");
        const int stride = m_settings.width * 4;
        m_frameBytes.resize(static_cast<size_t>(stride) * static_cast<size_t>(m_settings.height));
        frame.toRGBA8(m_frameBytes.data(), stride);
        std::string error;
        if (!m_child.write(m_frameBytes.data(), m_frameBytes.size(), error)) return makeError(error);
        ++m_frames;
        return {};
    }

    Result<void> writeAudio(const AudioBuffer& samples) override {
        // The process writes no sound: the engine keeps the samples and encodes them itself at the end.
        m_audio.insert(m_audio.end(), samples.samples().begin(), samples.samples().end());
        m_audioChannels = samples.channels();
        return {};
    }

    Result<void> finish() override {
        if (m_finished) return {};
        m_finished = true;
        if (!m_ready) return makeError("the encoder process was never opened");
        m_child.closeStdin();
        // The process reports one line when it is done, or an error line and a non-zero exit.
        std::string problem;
        long long frames = -1;
        for (std::string line = m_child.readLine(); !line.empty(); line = m_child.readLine()) {
            Result<Json> parsed = Json::parse(line);
            if (!parsed) continue;
            if (parsed.value().at("error").isString()) problem = parsed.value().at("error").asString();
            if (parsed.value().at("frames").isNumber()) frames = parsed.value().at("frames").asInt();
        }
        const int code = m_child.wait();
        if (!problem.empty()) return makeError("the encoder process failed: " + problem);
        if (code != 0) return makeError("the encoder process exited with code " + std::to_string(code));
        if (frames < 0) return makeError("the encoder process never said how many frames it wrote");

        std::string audioTemp;
        if (!m_audio.empty() && m_settings.withAudio) {
            audioTemp = m_path + ".audio";
            EncodeSettings as = m_settings;
            as.audioOnly = true;
            as.withAudio = false;
            as.audioFormat = AudioFormat{m_settings.audioFormat.sampleRate > 0 ? m_settings.audioFormat.sampleRate : 48000, m_audioChannels > 0 ? m_audioChannels : 2};
            const std::string& coding = m_settings.audioCodec;
            as.container = coding.rfind("pcm_", 0) == 0 ? "wav" : coding.empty() || coding == "aac" ? "ipod" : "matroska";
            audioTemp += as.container == "wav" ? ".wav" : as.container == "ipod" ? ".m4a" : ".mka";
            Error err;
            auto aw = createMediaWriter(audioTemp, as);
            if (!aw) return makeError("could not encode the sound: " + err.message);
            const size_t channels = static_cast<size_t>(as.audioFormat.channels);
            const size_t block = 1024;
            for (size_t i = 0; i < m_audio.size(); i += block * channels) {
                const size_t n = std::min(block * channels, m_audio.size() - i);
                AudioBuffer buf(n / channels, as.audioFormat.channels);
                std::copy(m_audio.begin() + static_cast<long>(i), m_audio.begin() + static_cast<long>(i + n),
                          buf.samples().begin());
                if (auto r = aw.value()->writeAudio(buf); !r) return r;
            }
            if (auto r = aw.value()->finish(); !r) return r;
        }
        if (auto r = muxInto(m_videoTemp, audioTemp, m_path, m_settings.container, m_settings.audioCodec); !r) return r;
        std::error_code ec;
        std::filesystem::remove(m_videoTemp, ec);
        if (!audioTemp.empty()) std::filesystem::remove(audioTemp, ec);
        QD_INFO("export finished through the separate encoder process: {} frames, {} audio samples", m_frames,
                m_audio.size());
        return {};
    }

    std::string encoderName() const override { return "draft-gpl-encoder"; }

private:
    std::string m_path;
    EncodeSettings m_settings;
    ChildProcess m_child;
    std::string m_videoTemp;
    std::vector<uint8_t> m_frameBytes;
    std::vector<float> m_audio;
    int m_audioChannels = 2;
    long long m_frames = 0;
    bool m_ready = false;
    bool m_finished = false;
};

} // namespace

Result<std::unique_ptr<MediaWriter>> createExternalEncoderWriter(const std::string& path, const EncodeSettings& settings,
                                                                Error& error) {
    auto writer = std::make_unique<ExternalEncoderWriter>(path, settings);
    if (auto r = writer->open(); !r) {
        error = r.error();
        return makeError(r.error().message);
    }
    return std::unique_ptr<MediaWriter>(std::move(writer));
}

} // namespace qd

#else  // !QD_HAS_FFMPEG

namespace qd {

Result<std::unique_ptr<MediaWriter>> createExternalEncoderWriter(const std::string&, const EncodeSettings&, Error& error) {
    error = makeError("built without a media backend (FFmpeg)");
    return error;
}

} // namespace qd

#endif
