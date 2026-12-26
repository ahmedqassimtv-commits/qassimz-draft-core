// Audio-only export (order 6.1): a sequence's sound written with no picture at all. Every format the build offers
// is written here and read back, so a format in the program's list is one a test has actually produced.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>

#include "qd/audio/AudioEffects.h"
#include "qd/media/ExportFormats.h"
#include "qd/media/Media.h"
#include "qd/render/Renderer.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define AUTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define AUCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

fs::path dir() {
    const fs::path d = fs::temp_directory_path() / "qd_export_audio";
    std::error_code ec;
    fs::create_directories(d, ec);
    return d;
}

// One second of a 440 Hz tone as a WAV, which is the media a sequence plays.
std::string toneFile() {
    const std::string path = (dir() / "tone.wav").string();
    if (fs::exists(path)) return path;
    EncodeSettings es;
    es.audioOnly = true;
    es.audioCodec = "pcm_s16le";
    es.audioFormat = AudioFormat{48000, 2};
    auto w = createMediaWriter(path, es);
    if (!w) {
        std::printf("  tone: %s\n", w.error().message.c_str());
        return {};
    }
    for (int block = 0; block < 10; ++block) {
        AudioBuffer a(4800, 2);
        for (size_t i = 0; i < a.frames(); ++i) {
            const double t = double(block * 4800 + int(i)) / 48000.0;
            const float v = float(0.4 * std::sin(2 * 3.14159265358979 * 440.0 * t));
            a.data()[i * 2] = a.data()[i * 2 + 1] = v;
        }
        MUST(w.value()->writeAudio(a));
    }
    MUST(w.value()->finish());
    return path;
}

// A sequence with that tone on an audio track, one second long.
struct Sound {
    ProjectPtr project = std::make_shared<Project>();
    Editor ed{project};
    SequencePtr seq;
    explicit Sound(const std::string& src) {
        seq = project->addSequence("S", 320, 180, FrameRate{Rational(25)});
        auto a = ed.addTrack(*seq, TrackType::Audio).value();
        MUST(ed.addMediaClip(*seq, a->id, src, Rational(0), Rational(0), Rational(1)).ok());
    }
};

// The audio codec a format should read back as (the container's name for it, not the encoder's).
const char* expectedCodec(const std::string& id) {
    if (id == "mp3") return "mp3";
    if (id == "wav") return "pcm_s16le";
    if (id == "m4a") return "aac";
    if (id == "flac") return "flac";
    if (id == "opus") return "opus";
    if (id == "aiff") return "pcm_s16be";
    return "";
}

} // namespace

AUTEST(export_audio_every_offered_format_writes_a_file_a_reader_opens) {
    if (!mediaBackendAvailable()) return;
    const std::string tone = toneFile();
    AUCHECK(!tone.empty());
    if (tone.empty()) return;
    Sound sound(tone);
    int written = 0;
    for (const ExportFormat& f : audioExportFormats()) {
        if (!f.available) {
            AUCHECK(!f.reason.empty());  // a format this build cannot write says why
            continue;
        }
        const std::string path = (dir() / ("sound." + f.extension)).string();
        std::error_code ec;
        fs::remove(path, ec);
        Renderer r(*sound.project);
        Renderer::ExportOptions eo;
        eo.encode.audioOnly = true;
        eo.encode.audioCodec = f.codec;
        eo.encode.container = f.container;
        auto res = r.exportSequence(*sound.seq, path, eo);
        if (!res) std::printf("  %s: %s\n", f.id.c_str(), res.error().message.c_str());
        AUCHECK(res.ok());
        if (!res) continue;
        ++written;
        {
            auto reader = openMediaReader(path);
            AUCHECK(reader.ok());
            if (!reader) continue;
            const MediaInfo& i = reader.value()->info();
            AUCHECK(!i.hasVideo);                      // the whole point: no picture stream at all
            AUCHECK(i.hasAudio);
            // The decoder's own name: FFmpeg calls its MP3 decoder "mp3float", so the family is what is compared.
            AUCHECK(i.audioCodec.rfind(expectedCodec(f.id), 0) == 0);
            AUCHECK(std::fabs(i.duration.toDouble() - 1.0) < 0.1);
            // The tone is in the file, not silence.
            auto pcm = reader.value()->audio(Rational(0), 4800, AudioFormat{48000, 2});
            AUCHECK(pcm.ok() && pcm.value().peak() > 0.1f);
        }
        AUCHECK(fs::file_size(path, ec) > 1000);  // a real file, not an empty container
        for (const ExportAudioOption& o : f.audioOptions) {  // each fineness it offers
            fs::remove(path, ec);
            eo.encode.audioCodec = o.codec;
            AUCHECK(r.exportSequence(*sound.seq, path, eo).ok());
            auto reader = openMediaReader(path);
            AUCHECK(reader && reader.value()->info().audioCodec == o.codec && reader.value()->audio(Rational(0), 4800, AudioFormat{48000, 2}).value().peak() > 0.1f);
        }
        fs::remove(path, ec);
    }
    AUCHECK(written > 0);
}

// The echoes of a clip's own delay are heard after the clip has ended, for as long as they last, and no longer; and a
// mix made in small pieces is the mix made in one.
AUTEST(an_echo_goes_on_after_its_clip_has_ended) {
    if (!mediaBackendAvailable()) return;
    const std::string tone = toneFile();
    AUCHECK(!tone.empty());
    if (tone.empty()) return;
    Sound sound(tone);
    Renderer r(*sound.project);
    const auto level = [&](double from, double seconds) {
        auto a = r.renderAudio(*sound.seq, Rational(int64_t(from * 1000), 1000), size_t(seconds * 48000));
        AUCHECK(a.ok());
        return a ? a.value().peak() : -1.0f;
    };
    const auto played = [&](double from, double to) {  // as playback asks: one piece after another
        float most = 0;
        for (int at = 0; at < 48000 * 2; at += 1024) {
            auto a = r.renderAudio(*sound.seq, Rational(at, 48000), 1024);
            AUCHECK(a.ok());
            if (a && at >= int(from * 48000) && at + 1024 <= int(to * 48000)) most = std::max(most, a.value().peak());
        }
        return most;
    };
    AUCHECK(level(0.2, 0.5) > 0.2f && played(1.05, 1.9) == 0.0f);  // nothing follows a clip without one
    auto fx = AudioEffectRegistry::instance().create("afx.delay");
    fx->set("time", 300);
    fx->set("feedback", 0);
    fx->set("mix", 50);
    auto clip = sound.seq->audioTracks[0]->clips[0];
    clip->audioEffects.push_back(fx);
    sound.seq->touch();
    AUCHECK(std::fabs(chainTailSeconds(clip->audioEffects) - 0.3) < 1e-6);
    AUCHECK(played(1.05, 1.25) > 0.1f);   // the one echo of its last moments
    AUCHECK(played(1.35, 1.9) == 0.0f);   // and then it is over
    fx->set("feedback", 50);
    AUCHECK(chainTailSeconds(clip->audioEffects) > 2.5);
    AUCHECK(played(1.35, 1.6) > 0.05f);
    clip->fadeOut = Rational(1, 4);  // a clip that has faded out has no echo left to hear
    AUCHECK(played(1.05, 1.6) < 1e-4f);
    clip->fadeOut = Rational(0);
    fx->setEnabled(false);
    AUCHECK(chainTailSeconds(clip->audioEffects) == 0 && played(1.05, 1.9) == 0.0f);
}

AUTEST(export_audio_refuses_an_encoder_this_build_does_not_have) {
    if (!mediaBackendAvailable()) return;
    EncodeSettings es;
    es.audioOnly = true;
    es.audioCodec = "no_such_audio_encoder";
    const std::string path = (dir() / "refused.mp3").string();
    auto w = createMediaWriter(path, es);
    AUCHECK(!w.ok());
    if (!w) AUCHECK(w.error().message.find("no_such_audio_encoder") != std::string::npos);
    std::error_code ec;
    fs::remove(path, ec);
}

AUTEST(export_audio_refuses_to_take_pictures) {
    if (!mediaBackendAvailable()) return;
    EncodeSettings es;
    es.width = 64;
    es.height = 36;
    es.frameRate = FrameRate{Rational(25)};
    es.audioOnly = true;
    es.audioCodec = "pcm_s16le";
    const std::string path = (dir() / "pictures.wav").string();
    auto w = createMediaWriter(path, es);
    AUCHECK(w.ok());
    if (!w) return;
    Image frame(64, 36, Color(0.2f, 0.3f, 0.4f, 1.0f));
    auto r = w.value()->writeVideo(frame);
    AUCHECK(!r.ok());  // an audio-only file has no stream to put it in, and says so
    if (!r) AUCHECK(r.error().message.find("no video stream") != std::string::npos);
    AUCHECK(w.value()->finish().ok());
    w = makeError("closed");  // releases the file before it is removed (Windows keeps it open otherwise)
    std::error_code ec;
    fs::remove(path, ec);
}

AUTEST(export_audio_formats_are_listed_with_an_extension_and_a_reason) {
    const auto& all = audioExportFormats();
    AUCHECK(all.size() == 6);
    for (const ExportFormat& f : all) {
        AUCHECK(!f.id.empty() && !f.label.empty() && !f.container.empty() && !f.extension.empty());
        AUCHECK(f.group == "audio");
        AUCHECK(!f.codec.empty());
        AUCHECK(f.available ? f.reason.empty() : !f.reason.empty());
    }
    // Each id names one format, and an id that is not in the list is not found.
    AUCHECK(findAudioExportFormat("flac") != nullptr && findAudioExportFormat("flac")->extension == "flac");
    AUCHECK(findAudioExportFormat("no-such-format") == nullptr);
}
