#pragma once
// Draft Core engine (Qassimz Draft) - Arabic & English speech-to-text transcription (whisper.cpp, MIT),
// consent-gated on-demand model download with SHA-256 verification, RTL subtitle line-wrapping,
// SubRip (.srt) generation/parsing, and timeline subtitle clip creation.
//
// Model weights are NEVER bundled in the installer or repository. A model is downloaded only after
// explicit user consent and verified against its pinned SHA-256 digest before it is ever loaded.
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "qd/core/Id.h"
#include "qd/core/Json.h"
#include "qd/core/Result.h"
#include "qd/timeline/Timeline.h"

namespace qd {

class Editor;
class Project;

struct WhisperModelInfo {
    std::string id;                // e.g. "tiny-q5_1", "tiny", "base", "small-q5_1", "large-v3-turbo-q5_0"
    std::string name;              // human-readable label
    std::string filename;          // e.g. "ggml-base.bin"
    std::string url;               // official HTTPS URL (Hugging Face ggerganov/whisper.cpp, MIT)
    std::string sha256;            // pinned 64-hex lowercase SHA-256 digest
    std::string licence = "MIT";   // OpenAI Whisper weights licence
    uint64_t sizeBytes = 0;
    bool recommendedForArabic = false;
    std::string localPath;         // resolved cache path on disk
    bool installed = false;        // file exists at localPath
    bool verified = false;         // file exists AND matches pinned sha256
};

// Catalog of official Whisper GGML models (MIT) with current local installation/verification status.
std::vector<WhisperModelInfo> whisperModelCatalog();
std::optional<WhisperModelInfo> findWhisperModel(const std::string& modelId);
Json whisperModelsJson();

// Directory where downloaded Whisper models are cached (never inside the installer).
// Overridable via setWhisperModelsDirectory() or the QD_WHISPER_MODELS_DIR environment variable.
std::string whisperModelsDirectory();
void setWhisperModelsDirectory(const std::string& dir);

// Whether this build compiled GPU acceleration for whisper.cpp (Vulkan) and a GPU device is present.
bool whisperGpuAvailable();
std::string whisperBackendName();

// Verify a local file's SHA-256 against an expected 64-char hex digest (case-insensitive).
Result<void> verifyFileSha256(const std::string& path, const std::string& expectedHex);

// Download `url` (supports https:// and local file:// for offline verification tests) to `destPath`
// atomically via a `.part` file, verifying SHA-256 before moving into place. Deletes `.part` on error.
Result<std::string> downloadFileVerified(const std::string& url, const std::string& destPath,
                                         const std::string& expectedSha256,
                                         const std::function<void(double)>& onProgress = nullptr,
                                         const std::atomic<bool>* cancel = nullptr);

// Ensures the named catalog model is present and SHA-256 verified on disk.
// If not yet downloaded and `userConsented` is false, refuses with a clear error message.
Result<std::string> ensureWhisperModel(const std::string& modelId, bool userConsented,
                                       const std::function<void(double)>& onProgress = nullptr,
                                       const std::atomic<bool>* cancel = nullptr);

// ---- Arabic RTL detection, line wrapping, and SubRip (.srt)
bool containsArabic(const std::string& utf8);
bool isRtlText(const std::string& utf8);

// Wraps UTF-8 text into balanced subtitle lines (at most `maxLines` lines, targeting <= `maxCharsPerLine`
// visible base characters per line, counting Arabic diacritics/tashkeel as zero-width combining marks,
// and never splitting inside a word so Arabic letter joining is preserved).
std::string wrapSubtitleText(const std::string& utf8, int maxCharsPerLine = 42, int maxLines = 2);

struct SubtitleSegment {
    double startSec = 0.0;
    double endSec = 0.0;
    std::string text;         // raw trimmed text from Whisper or caller
    std::string wrappedText;  // line-wrapped display text
    bool rtl = false;
};

// Formats segments as standard SubRip (.srt). When `addRtlMarks` is true, RTL lines are wrapped with
// Unicode RLE (U+202B) ... PDF (U+202C) so external players keep Arabic punctuation on the left edge.
std::string formatSrt(const std::vector<SubtitleSegment>& segments, bool addRtlMarks = true);
Result<std::vector<SubtitleSegment>> parseSrt(const std::string& srtText);

// ---- Transcription service
enum class TranscribeState { Queued, Downloading, Loading, Transcribing, Done, Failed, Canceled };
const char* transcribeStateName(TranscribeState s);

struct TranscribeOptions {
    std::string mediaPath;             // source media file (audio or video)
    // Optional direct 16 kHz mono float PCM (used when transcribing a rendered sequence or test buffer).
    std::vector<float> pcm16k;
    double fromSec = 0.0;              // optional start trim in seconds
    double toSec = 0.0;                // optional end trim (<= fromSec = full duration)
    std::string language = "auto";     // "ar", "en", "auto", ...
    std::string modelId = "base";      // catalog id (ignored when modelPath is non-empty)
    std::string modelPath;             // optional explicit local GGML model path
    std::string expectedSha256;        // optional SHA-256 check for explicit modelPath
    bool allowDownload = false;        // MUST be true (explicit user consent) to download missing catalog models
    bool useGpu = true;                // use GPU backend if compiled & available, else CPU
    bool translateToEnglish = false;
    int maxCharsPerLine = 42;
    int maxLines = 2;
    bool rtlMarks = true;
    int threads = 0;                   // 0 = auto (clamped 1..8)
};

struct SubtitleClipStyle {
    std::string font = "Noto Sans Arabic";
    float fontSize = 44.0f;
    Color textColor{1.0f, 1.0f, 1.0f, 1.0f};
    Color bgColor{0.02f, 0.02f, 0.03f, 0.78f};
    int maxCharsPerLine = 42;
    int maxLines = 2;
    std::string language; // optional override ("ar" forces RTL, "en" forces LTR, "" = auto-detect)
};

struct TranscribeJobStatus {
    ObjectId id = 0;
    TranscribeState state = TranscribeState::Queued;
    double progress = 0.0;             // 0..1
    std::string backend = "cpu";       // "cpu" or "vulkan"
    std::string model;
    std::string language;
    std::string detectedLanguage;
    std::vector<SubtitleSegment> segments;
    std::string srt;
    std::string error;

    Json toJson() const;
};

class Transcriber {
public:
    Transcriber() = default;
    ~Transcriber();
    Transcriber(const Transcriber&) = delete;
    Transcriber& operator=(const Transcriber&) = delete;

    // Starts a background transcription job and returns its job id.
    Result<ObjectId> start(TranscribeOptions opts);
    Result<TranscribeJobStatus> status(ObjectId jobId) const;
    Result<std::string> resultSrt(ObjectId jobId) const;
    Result<void> cancel(ObjectId jobId);
    // Waits until job finishes or `timeoutMs` elapses (<= 0 = wait indefinitely). Returns true if finished.
    Result<bool> wait(ObjectId jobId, int timeoutMs = 0) const;

    // Stops and joins all active jobs.
    void shutdown();

private:
    struct Job {
        ObjectId id = 0;
        mutable std::mutex mutex;
        TranscribeJobStatus status;
        std::atomic<bool> cancel{false};
        std::atomic<bool> finished{false};
        std::thread worker;
    };

    void runJob(const std::shared_ptr<Job>& job, TranscribeOptions opts);

    mutable std::mutex m_jobsMutex;
    std::unordered_map<ObjectId, std::shared_ptr<Job>> m_jobs;
};

Transcriber& globalTranscriber();

// Places a single RTL-aware subtitle clip on `trackId` (undoable via `Editor::addTemplateClip` on `builtin.caption`).
Result<ClipPtr> addSubtitleClip(Editor& editor, Sequence& seq, ObjectId trackId, const std::string& text,
                                Time start, Time duration, const SubtitleClipStyle& style = {});

// Places all transcribed subtitle segments onto `trackId` (if `trackId == 0`, creates a new "Subtitles" video track).
// Returns the list of created clip ids.
Result<std::vector<ObjectId>> applySubtitlesToTimeline(Editor& editor, Sequence& seq, ObjectId trackId,
                                                       const std::vector<SubtitleSegment>& segments,
                                                       const SubtitleClipStyle& style = {});

} // namespace qd
