// Speech-to-text transcription & Arabic RTL subtitle tests (whisper.cpp, MIT):
// model catalog & consent gate, SHA-256 verified download & tamper rejection,
// Arabic RTL & bilingual balanced line wrapping, SRT formatting/parsing,
// real whisper.cpp inference on tests/media/transcribe/arabic_sample.wav,
// and timeline subtitle clip placement + CPU/GPU parity + Undo/Redo.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include "qassimz/draft.h"
#include "qd/audio/Transcriber.h"
#include "qd/core/Json.h"
#include "qd/gpu/Gpu.h"
#include "qd/hub/Hub.h"
#include "qd/media/Media.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define TRTEST(name) \
    static void name(); \
    static int reg_##name = (qdTestRegister(#name, name), 0); \
    static void name()
#define TRCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

// The wait a real transcription is given. It is a margin, not a measurement: on the normal Linux job the 4.59 s
// Arabic fixture finishes in a few seconds, but under ThreadSanitizer ggml runs on one thread and every instruction
// carries the sanitizer's bookkeeping, and the same fixture did not finish inside the flat 60 s the test used to ask
// for - run 50880465319, a docs-only branch, where the test failed on `qd_transcribe_wait(...) == 1` and then on the
// four assertions that read the job it never got to, while the job itself was still working. A margin that thin
// costs a run every so often, and a red that is only sometimes real teaches everyone to ignore red.
int transcriptionWaitMs(int normalMs) {
#if defined(__SANITIZE_THREAD__)
    return normalMs * 5;
#else
    return normalMs;
#endif
}

fs::path transcribeTestDir(const std::string& sub) {
    fs::path d = fs::temp_directory_path() / ("qd_transcribe_" + sub);
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d, ec);
    return d;
}

std::string fileUrlFor(const fs::path& p) {
    std::string s = fs::absolute(p).generic_string();
    if (!s.empty() && s[0] != '/') s = "/" + s;
    return "file://" + s;
}

fs::path arabicFixturePath() {
#if defined(QD_SOURCE_DIR)
    return fs::path(QD_SOURCE_DIR) / "tests" / "media" / "transcribe" / "arabic_sample.wav";
#else
    return fs::path("tests/media/transcribe/arabic_sample.wav");
#endif
}

std::string whisperTestModelPath() {
#if defined(QD_WHISPER_TEST_MODEL)
    return std::string(QD_WHISPER_TEST_MODEL);
#else
    return {};
#endif
}

} // namespace

TRTEST(transcribe_model_catalog_consent_gate_and_sha256_verification) {
    const fs::path dir = transcribeTestDir("models");
    const std::string prevDir = whisperModelsDirectory();
    setWhisperModelsDirectory(dir.string());
    qd_transcribe_set_models_dir(dir.string().c_str());

    // 1. Catalog lists MIT models, never bundled in the installer, none installed in empty cache dir.
    const char* raw = qd_transcribe_models_json();
    TRCHECK(raw != nullptr);
    auto parsed = Json::parse(raw ? raw : "");
    TRCHECK(parsed && parsed.value().isObject());
    TRCHECK(!parsed.value().at("bundledInInstaller").asBool());
    TRCHECK(parsed.value().at("models").isArray());
    TRCHECK(parsed.value().at("models").asArray().size() >= 6);

    bool sawBase = false;
    bool sawTurbo = false;
    for (const auto& m : parsed.value().at("models").asArray()) {
        TRCHECK(m.at("licence").asString() == "MIT");
        TRCHECK(m.at("sha256").asString().size() == 64);
        TRCHECK(m.at("url").asString().rfind("https://", 0) == 0);
        TRCHECK(!m.at("installed").asBool());
        if (m.at("id").asString() == "base") sawBase = true;
        if (m.at("id").asString() == "large-v3-turbo-q5_0") sawTurbo = true;
    }
    TRCHECK(sawBase);
    TRCHECK(sawTurbo);

    // 2. Without explicit user consent, download MUST be refused (no silent downloads).
    TRCHECK(qd_transcribe_download_model("base", 0, nullptr, nullptr) == 0);
    const std::string errNoConsent = qd_last_error();
    TRCHECK(errNoConsent.find("consent") != std::string::npos);

    // 3. Offline downloadFileVerified proves atomic .part -> SHA-256 verification -> rename.
    const fs::path srcFile = dir / "fake_model_src.bin";
    {
        std::ofstream out(srcFile, std::ios::binary);
        out << "QassimzDraftWhisperModelVerificationPayload2027";
    }
    auto goodHash = hub::sha256File(srcFile.string());
    TRCHECK(goodHash.ok());

    const fs::path dstBad = dir / "bad_model.bin";
    const std::string wrongHash(64, '0');
    auto badRes = downloadFileVerified(fileUrlFor(srcFile), dstBad.string(), wrongHash);
    TRCHECK(!badRes.ok());
    TRCHECK(!fs::exists(dstBad));
    TRCHECK(!fs::exists(dstBad.string() + ".part"));

    const fs::path dstGood = dir / "good_model.bin";
    double lastProgress = 0.0;
    auto goodRes = downloadFileVerified(
        fileUrlFor(srcFile), dstGood.string(), goodHash.value(),
        [&](double p) { lastProgress = std::max(lastProgress, p); });
    TRCHECK(goodRes.ok());
    TRCHECK(fs::exists(dstGood));
    TRCHECK(!fs::exists(dstGood.string() + ".part"));
    TRCHECK(lastProgress >= 0.99);

    // 4. Tampered cached catalog model MUST be rejected by ensureWhisperModel.
    const auto baseInfo = findWhisperModel("base");
    TRCHECK(baseInfo.has_value());
    {
        std::ofstream tampered(baseInfo->localPath, std::ios::binary);
        tampered << "corrupted bytes";
    }
    auto tamperCheck = ensureWhisperModel("base", false);
    TRCHECK(!tamperCheck.ok());
    TRCHECK(tamperCheck.error().message.find("SHA-256") != std::string::npos);

    setWhisperModelsDirectory(prevDir);
    qd_transcribe_set_models_dir("");
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TRTEST(transcribe_arabic_rtl_line_wrapping_and_srt_roundtrip) {
    // Arabic RTL detection & diacritic-aware word-boundary balanced wrapping.
    const std::string arShort = "أهلاً بكم في مونتاج 2027";
    TRCHECK(containsArabic(arShort));
    TRCHECK(isRtlText(arShort));
    TRCHECK(wrapSubtitleText(arShort, 42, 2) == arShort);

    const std::string arLong = "أهلاً بكم في برنامج FilmDraft Pro 2027 لتحرير الفيديو والمونتاج الاحترافي باللغة العربية";
    TRCHECK(isRtlText(arLong));
    const std::string wrappedAr = wrapSubtitleText(arLong, 42, 2);
    const size_t nl = wrappedAr.find('\n');
    TRCHECK(nl != std::string::npos);
    // Must never split inside an Arabic word: rejoining '\n' as ' ' restores exact original words.
    std::string rejoined = wrappedAr;
    std::replace(rejoined.begin(), rejoined.end(), '\n', ' ');
    TRCHECK(rejoined == arLong);
    // Balanced 2-line wrap: neither line should be a tiny 1-word orphan.
    const std::string line1 = wrappedAr.substr(0, nl);
    const std::string line2 = wrappedAr.substr(nl + 1);
    TRCHECK(line1.size() > 15 && line2.size() > 15);

    // English LTR detection & wrapping.
    const std::string enLong = "Welcome to FilmDraft Pro 2027 with native Arabic and English speech to text subtitles";
    TRCHECK(!containsArabic(enLong));
    TRCHECK(!isRtlText(enLong));
    const std::string wrappedEn = wrapSubtitleText(enLong, 42, 2);
    TRCHECK(wrappedEn.find('\n') != std::string::npos);

    // SRT formatting with Unicode RLE/PDF marks for RTL cues + clean round-trip parsing.
    std::vector<SubtitleSegment> segs = {
        {0.25, 2.75, arLong, wrappedAr, true},
        {3.00, 5.50, enLong, wrappedEn, false},
    };
    const std::string srt = formatSrt(segs, true);
    TRCHECK(srt.find("00:00:00,250 --> 00:00:02,750") != std::string::npos);
    TRCHECK(srt.find("00:00:03,000 --> 00:00:05,500") != std::string::npos);
    TRCHECK(srt.find("\xE2\x80\xAB") != std::string::npos); // RLE mark on Arabic lines

    auto parsed = parseSrt(srt);
    TRCHECK(parsed.ok());
    TRCHECK(parsed.value().size() == 2);
    if (parsed && parsed.value().size() == 2) {
        TRCHECK(std::abs(parsed.value()[0].startSec - 0.25) < 0.005);
        TRCHECK(std::abs(parsed.value()[0].endSec - 2.75) < 0.005);
        TRCHECK(parsed.value()[0].rtl);
        TRCHECK(parsed.value()[0].text == arLong);
        TRCHECK(parsed.value()[0].wrappedText == wrappedAr);
        TRCHECK(!parsed.value()[1].rtl);
        TRCHECK(parsed.value()[1].text == enLong);
    }
}

TRTEST(transcribe_whisper_engine_runs_on_arabic_fixture) {
    const fs::path audioPath = arabicFixturePath();
    TRCHECK(fs::exists(audioPath));

    // Verify our Arabic audio fixture decodes cleanly to 16 kHz mono via MediaReader.
    auto reader = openMediaReader(audioPath.string());
    TRCHECK(reader.ok());
    if (reader) {
        TRCHECK(reader.value()->info().hasAudio);
        TRCHECK(reader.value()->info().duration.toDouble() >= 1.0);
    }

    // 1. Refusal path: missing catalog model without allowDownload must fail with consent message.
    const fs::path emptyCache = transcribeTestDir("no_consent");
    const std::string prevDir = whisperModelsDirectory();
    setWhisperModelsDirectory(emptyCache.string());
    qd_transcribe_set_models_dir(emptyCache.string().c_str());
    {
        Json opts = Json::object();
        opts["mediaPath"] = audioPath.string();
        opts["language"] = "ar";
        opts["model"] = "tiny";
        opts["allowDownload"] = false;
        qd_id jid = qd_transcribe_start(nullptr, opts.dump(0).c_str());
        TRCHECK(jid != 0);
        TRCHECK(qd_transcribe_wait(jid, 10000) == 1);
        const char* stRaw = qd_transcribe_status_json(jid);
        auto st = Json::parse(stRaw ? stRaw : "");
        TRCHECK(st && st.value().at("state").asString() == "failed");
        TRCHECK(st.value().at("error").asString().find("consent") != std::string::npos);
        TRCHECK(qd_transcribe_result_srt(jid) == nullptr);
    }
    setWhisperModelsDirectory(prevDir);
    qd_transcribe_set_models_dir("");
    std::error_code ec;
    fs::remove_all(emptyCache, ec);

    // 2. End-to-end whisper.cpp inference on tests/media/transcribe/arabic_sample.wav using the
    // whisper.cpp test model (plus optional full Arabic accuracy check if real weights are cached).
    const std::string testModel = whisperTestModelPath();
    TRCHECK(!testModel.empty() && fs::exists(testModel));
    if (!testModel.empty() && fs::exists(testModel)) {
        auto modelHash = hub::sha256File(testModel);
        TRCHECK(modelHash.ok());

        // Bad expectedSha256 on explicit modelPath must refuse to load.
        {
            Json badOpts = Json::object();
            badOpts["mediaPath"] = audioPath.string();
            badOpts["modelPath"] = testModel;
            badOpts["expectedSha256"] = std::string(64, 'f');
            qd_id badJob = qd_transcribe_start(nullptr, badOpts.dump(0).c_str());
            TRCHECK(badJob != 0);
            TRCHECK(qd_transcribe_wait(badJob, 10000) == 1);
            auto st = Json::parse(qd_transcribe_status_json(badJob));
            TRCHECK(st && st.value().at("state").asString() == "failed");
        }

        // Valid SHA-256 runs real whisper_init_from_file_with_params + whisper_full on the Arabic WAV!
        Json opts = Json::object();
        opts["mediaPath"] = audioPath.string();
        opts["modelPath"] = testModel;
        opts["expectedSha256"] = modelHash.value();
        opts["language"] = "ar";
        opts["useGpu"] = true;
#if defined(__SANITIZE_THREAD__)
        // Under ThreadSanitizer, ggml runs on one thread. Its CPU thread pool hands work between threads with
        // atomic fences, which ThreadSanitizer does not model, so with several threads it reports a race between
        // two ggml workers (CI run on #172, both stacks inside ggml, created by the transcription worker). Our own
        // job thread, its status and its cancel flag still run concurrently with this test thread and stay checked.
        opts["threads"] = 1;
#endif
        qd_id jid = qd_transcribe_start(nullptr, opts.dump(0).c_str());
        TRCHECK(jid != 0);
        TRCHECK(qd_transcribe_wait(jid, transcriptionWaitMs(60000)) == 1);

        const char* stRaw = qd_transcribe_status_json(jid);
        TRCHECK(stRaw != nullptr);
        auto st = Json::parse(stRaw ? stRaw : "");
        TRCHECK(st && st.value().isObject());
        TRCHECK(st.value().at("state").asString() == "done");
        TRCHECK(st.value().at("progress").asNumber() >= 0.99);
        TRCHECK(st.value().at("detectedLanguage").asString() == "ar");
        const char* srt = qd_transcribe_result_srt(jid);
        TRCHECK(srt != nullptr);
    }

    // 3. If a real MIT Whisper model (small-q5_1 / base / tiny) is cached locally via QD_WHISPER_MODELS_DIR,
    // also run a real Arabic transcription check and log the recognized Arabic text.
    const char* envDir = std::getenv("QD_WHISPER_MODELS_DIR");
    if (envDir && *envDir) {
        for (const char* id : {"small-q5_1", "base", "tiny"}) {
            auto info = findWhisperModel(id);
            if (info && info->verified) {
                Json opts = Json::object();
                opts["mediaPath"] = audioPath.string();
                opts["model"] = id;
                opts["language"] = "ar";
                opts["allowDownload"] = false;
                qd_id jid = qd_transcribe_start(nullptr, opts.dump(0).c_str());
                TRCHECK(jid != 0);
                TRCHECK(qd_transcribe_wait(jid, transcriptionWaitMs(120000)) == 1);
                auto st = Json::parse(qd_transcribe_status_json(jid));
                TRCHECK(st && st.value().at("state").asString() == "done");
                const char* srt = qd_transcribe_result_srt(jid);
                TRCHECK(srt != nullptr);
                std::printf("  [transcribe] Real %s Arabic output:\n%s\n", id, srt ? srt : "");
                break;
            }
        }
    }
}

TRTEST(transcribe_subtitle_clips_timeline_rtl_and_gpu_parity) {
    qd_project* p = qd_project_new("ArabicSubtitles");
    TRCHECK(p != nullptr);
    qd_id seq = qd_sequence_add(p, "Main", 640, 360, 30, 1);
    TRCHECK(seq != 0);
    qd_id v1 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    TRCHECK(v1 != 0);

    const std::string arLine = "أهلاً بكم في برنامج المونتاج الجديد لتحرير الفيديو باللغة العربية 2027";
    qd_id clipId = qd_subtitle_add_clip(p, seq, v1, arLine.c_str(), 0.0, 3.0,
                                        R"({"maxCharsPerLine":36,"maxLines":2,"language":"ar"})");
    TRCHECK(clipId != 0);

    // Verify stored template slots carry properly wrapped Arabic text and RTL direction (2).
    const char* slotsRaw = qd_template_clip_slots_json(p, seq, clipId);
    TRCHECK(slotsRaw != nullptr);
    auto slots = Json::parse(slotsRaw ? slotsRaw : "");
    TRCHECK(slots && slots.value().isObject());
    const Json& values = slots.value().at("values");
    const std::string storedText = values.at("text").asString();
    TRCHECK(storedText.find('\n') != std::string::npos);
    TRCHECK(values.at("direction").asInt() == 2); // RTL

    // Render frame at t=1.0s via C API and verify visible non-black subtitle pixels.
    std::vector<uint8_t> frame(640 * 360 * 4, 0);
    int outW = 0, outH = 0;
    TRCHECK(qd_render_frame(p, seq, 1.0, 1.0f, frame.data(), 640 * 4, &outW, &outH) == 1);
    TRCHECK(outW == 640 && outH == 360);
    int brightPixels = 0;
    for (size_t i = 0; i < frame.size(); i += 4) {
        if (frame[i] > 180 && frame[i + 1] > 180 && frame[i + 2] > 180) ++brightPixels;
    }
    TRCHECK(brightPixels > 50);

    // Undo / Redo removes and restores the subtitle clip cleanly.
    TRCHECK(qd_undo(p) == 1);
    TRCHECK(qd_template_clip_slots_json(p, seq, clipId) == nullptr);
    TRCHECK(qd_redo(p) == 1);
    TRCHECK(qd_template_clip_slots_json(p, seq, clipId) != nullptr);

    // Also test applySubtitlesToTimeline creating its own "Subtitles" track + CPU == GPU render parity.
    auto proj = std::make_shared<Project>();
    Editor ed(proj);
    auto seqPtr = proj->addSequence("Seq", 640, 360, FrameRate{Rational(30, 1)});
    std::vector<SubtitleSegment> cues = {
        {0.0, 1.5, arLine, wrapSubtitleText(arLine, 36, 2), true},
        {1.5, 3.0, "English subtitle cue for bilingual editing", "English subtitle cue\nfor bilingual editing", false},
    };
    auto ids = applySubtitlesToTimeline(ed, *seqPtr, 0, cues);
    TRCHECK(ids.ok() && ids.value().size() == 2);

    Renderer ren(*proj);
    RenderSettings cpuSet;
    cpuSet.quality = 1.0f;
    cpuSet.backend = RenderBackend::Cpu;
    auto imgCpu = ren.renderFrame(*seqPtr, Time(1, 2), cpuSet);
    TRCHECK(imgCpu.ok() && imgCpu.value() != nullptr);

    auto dev = gpu::defaultDevice();
    if (dev) {
        RenderSettings gpuSet = cpuSet;
        gpuSet.backend = RenderBackend::Gpu;
        auto imgGpu = ren.renderFrame(*seqPtr, Time(1, 2), gpuSet);
        TRCHECK(imgGpu.ok() && imgGpu.value() != nullptr);
        if (imgCpu && imgCpu.value() && imgGpu && imgGpu.value()) {
            const float diff = ops::meanAbsDiff(*imgCpu.value(), *imgGpu.value());
            TRCHECK(diff < 2e-3f);
        }
    }

    qd_project_free(p);
}
