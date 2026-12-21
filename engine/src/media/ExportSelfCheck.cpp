#include "qd/media/ExportSelfCheck.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>

#include "qd/core/Log.h"
#include "qd/media/ExportFormats.h"
#include "qd/media/Media.h"
#include "qd/render/Renderer.h"

namespace qd {
namespace {

namespace fs = std::filesystem;

constexpr int kWidth = 320;
constexpr int kHeight = 180;
constexpr int kFps = 25;

// The clip every row is proved on: one second of a moving, detailed picture and one second of tone. It is made here
// rather than shipped as a file so the check has nothing to find missing, and it is deliberately not a flat colour -
// a flat frame compresses the same at every quality, which is how a broken quality control hid for a day.
struct Fixture {
    ProjectPtr project = std::make_shared<Project>();
    Editor ed{project};
    SequencePtr seq;
    std::string tone;
    bool ready = false;

    bool build(const fs::path& folder, double seconds) {
        tone = (folder / "selfcheck-tone.wav").string();
        {
            EncodeSettings es;
            es.audioOnly = true;
            es.audioCodec = "pcm_s16le";
            es.audioFormat = AudioFormat{48000, 2};
            auto w = createMediaWriter(tone, es);
            if (!w) return false;
            const int blocks = std::max(1, int(std::lround(seconds * 10.0)));
            for (int block = 0; block < blocks; ++block) {
                AudioBuffer a(4800, 2);
                for (size_t i = 0; i < a.frames(); ++i) {
                    const double t = double(block * 4800 + int(i)) / 48000.0;
                    const float v = float(0.4 * std::sin(2 * 3.14159265358979 * 440.0 * t));
                    a.data()[i * 2] = a.data()[i * 2 + 1] = v;
                }
                if (!w.value()->writeAudio(a)) return false;
            }
            if (!w.value()->finish()) return false;
        }
        seq = project->addSequence("Self check", kWidth, kHeight, FrameRate{Rational(kFps)});
        if (!seq) return false;
        auto vt = ed.addTrack(*seq, TrackType::Video);
        auto at = ed.addTrack(*seq, TrackType::Audio);
        if (!vt || !at) return false;
        const ObjectId videoTrack = vt.value()->id;
        const ObjectId audioTrack = at.value()->id;
        NodeGraph g;
        auto ramp = NodeRegistry::instance().create("source.gradient");
        if (!ramp) return false;
        ramp->setColor("from", Color(0.05f, 0.1f, 0.35f, 1));
        ramp->setColor("to", Color(0.95f, 0.75f, 0.15f, 1));
        g.setOutput(g.add(ramp));
        const Time end = Rational(int(std::lround(seconds * 1000.0)), 1000);
        if (!ed.addGeneratorClip(*seq, videoTrack, std::make_shared<NodeGraph>(g), Rational(0), end, "Ramp"))
            return false;
        if (!ed.addMediaClip(*seq, audioTrack, tone, Rational(0), Rational(0), end)) return false;
        ready = true;
        return true;
    }
};

std::string withExtension(const ExportFormat& f, const std::string& id) {
    std::string ext = f.extension.empty() ? std::string("bin") : f.extension;
    return id + "." + ext;
}

}  // namespace

std::string SelfCheckRow::line() const {
    char buf[512];
    if (!ran) {
        std::snprintf(buf, sizeof buf, "export self-check: %s (%s) not offered here - %s", id.c_str(), label.c_str(),
                      reason.c_str());
        return buf;
    }
    if (!ok) {
        std::snprintf(buf, sizeof buf, "export self-check: %s (%s) FAILED - %s", id.c_str(), label.c_str(),
                      reason.c_str());
        return buf;
    }
    std::snprintf(buf, sizeof buf,
                  "export self-check: %s (%s) wrote %lld bytes, %d frames, %dx%d, %.2f s with %s (%s) and a reader "
                  "opened it",
                  id.c_str(), label.c_str(), bytes, frames, width, height, seconds, encoder.c_str(),
                  hardware ? "GPU" : "processor");
    return buf;
}

std::string SelfCheckResult::summary() const {
    char buf[256];
    std::snprintf(buf, sizeof buf, "export self-check: %zu rows, %d written and read back, %d failed, %d not offered "
                                   "on this machine (files in %s)",
                  rows.size(), passed, failed, skipped, folder.c_str());
    return buf;
}

SelfCheckResult runExportSelfCheck(const std::string& folder, double seconds,
                                   const std::function<void(const SelfCheckRow&)>& onRow) {
    SelfCheckResult result;
    result.folder = folder;
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (!fs::is_directory(folder, ec)) {
        SelfCheckRow r;
        r.id = "self-check";
        r.reason = "the folder could not be created: " + folder;
        result.rows.push_back(r);
        result.failed = 1;
        if (onRow) onRow(r);
        return result;
    }
    if (seconds <= 0) seconds = 1.0;

    Fixture fx;
    const bool fixtureOk = fx.build(fs::path(folder), seconds);

    for (const ExportFormat& f : exportFormats()) {
        SelfCheckRow r;
        r.id = f.id;
        r.label = f.label;
        r.kind = f.group;
        r.codec = f.codec;
        r.width = kWidth;
        r.height = kHeight;
        if (!f.available) {
            r.ran = false;
            r.reason = f.reason.empty() ? "not offered on this machine" : f.reason;
            ++result.skipped;
            result.rows.push_back(r);
            if (onRow) onRow(r);
            continue;
        }
        r.ran = true;
        if (!fixtureOk) {
            r.reason = "the check's own clip could not be built, so no row could be tried";
            ++result.failed;
            result.rows.push_back(r);
            if (onRow) onRow(r);
            continue;
        }
        const fs::path out = fs::path(folder) / withExtension(f, f.id);
        fs::remove(out, ec);
        Renderer renderer(*fx.project);
        Renderer::ExportOptions eo;
        const bool audioRow = f.group == "audio";
        if (audioRow) {
            eo.encode.audioOnly = true;
            eo.encode.audioCodec = f.codec;
        } else {
            eo.encode.videoCodec = f.codec;
            eo.encode.profile = f.profile;
            eo.encode.audioCodec = f.audioCodec;
            eo.encode.withAudio = !f.audioCodec.empty();
        }
        eo.encode.container = f.container;
        eo.encode.hardware = HardwareMode::Auto;
        eo.encode.crf = 20;
        std::string used;
        eo.onEncoder = [&used](const std::string& e) { used = e; };
        auto res = renderer.exportSequence(*fx.seq, out.string(), eo);
        r.encoder = used;
        if (!res) {
            r.reason = res.error().message;
            ++result.failed;
            result.rows.push_back(r);
            if (onRow) onRow(r);
            continue;
        }
        // The file has to exist, hold something, and open in a reader that reports the shape that was asked for.
        const auto size = fs::file_size(out, ec);
        if (ec) {
            r.reason = "the export said it succeeded and there is no file at " + out.string();
            ++result.failed;
            result.rows.push_back(r);
            if (onRow) onRow(r);
            continue;
        }
        r.bytes = static_cast<long long>(size);
        if (r.bytes <= 0) {
            r.reason = "the file is empty";
            ++result.failed;
            result.rows.push_back(r);
            if (onRow) onRow(r);
            continue;
        }
        auto reader = openMediaReader(out.string());
        if (!reader) {
            r.reason = "no reader could open it: " + reader.error().message;
            ++result.failed;
            result.rows.push_back(r);
            if (onRow) onRow(r);
            continue;
        }
        const MediaInfo& info = reader.value()->info();
        r.seconds = info.duration.toDouble();
        if (audioRow) {
            if (!info.hasAudio) {
                r.reason = "the reader found no sound in it";
                ++result.failed;
                result.rows.push_back(r);
                if (onRow) onRow(r);
                continue;
            }
            r.codec = info.audioCodec;
            r.width = r.height = 0;
        } else if (f.group == "still" || info.isStill) {
            if (!info.isStill && !info.hasVideo) {
                r.reason = "the reader found no picture in it";
                ++result.failed;
                result.rows.push_back(r);
                if (onRow) onRow(r);
                continue;
            }
            r.codec = info.imageFormat.empty() ? info.videoCodec : info.imageFormat;
            r.frames = 1;
            r.width = info.width;
            r.height = info.height;
            if (info.width != kWidth || info.height != kHeight) {
                r.reason = "the picture came out " + std::to_string(info.width) + "x" + std::to_string(info.height) +
                           ", not " + std::to_string(kWidth) + "x" + std::to_string(kHeight);
                ++result.failed;
                result.rows.push_back(r);
                if (onRow) onRow(r);
                continue;
            }
            r.ok = true;
            ++result.passed;
            result.rows.push_back(r);
            if (onRow) onRow(r);
            continue;
        } else {
            if (!info.hasVideo) {
                r.reason = "the reader found no picture in it";
                ++result.failed;
                result.rows.push_back(r);
                if (onRow) onRow(r);
                continue;
            }
            r.codec = info.videoCodec;
            r.width = info.width;
            r.height = info.height;
            r.frames = int(std::lround(info.duration.toDouble() * kFps));
        }
        std::string problem;
        if (r.width != kWidth || r.height != kHeight)
            problem = "it came out " + std::to_string(r.width) + "x" + std::to_string(r.height) + ", not " +
                      std::to_string(kWidth) + "x" + std::to_string(kHeight);
        else if (std::abs(r.seconds - seconds) > (2.0 / kFps))
            problem = "it is " + std::to_string(r.seconds) + " s long, not " + std::to_string(seconds);
        if (!problem.empty()) {
            r.reason = problem;
            ++result.failed;
            result.rows.push_back(r);
            if (onRow) onRow(r);
            continue;
        }
        r.ok = true;
        ++result.passed;
        result.rows.push_back(r);
        if (onRow) onRow(r);
    }
    QD_INFO("{}", result.summary());
    return result;
}

}  // namespace qd
