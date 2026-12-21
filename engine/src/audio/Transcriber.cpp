// Draft Core engine (Qassimz Draft) - Arabic & English speech-to-text transcription (whisper.cpp, MIT),
// consent-gated on-demand model download with SHA-256 verification, RTL subtitle line-wrapping,
// SubRip (.srt) formatting/parsing, and timeline subtitle clip placement.
#include "qd/audio/Transcriber.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>

#include "qd/core/Log.h"
#include "qd/hub/Hub.h"
#include "qd/media/Media.h"
#include "qd/project/Project.h"

#if defined(QD_HAS_WHISPER)
#include <whisper.h>
#endif

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cwchar>
#include <windows.h>
#include <winhttp.h>
#else
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace qd {

namespace {

namespace fs = std::filesystem;

std::mutex g_modelsDirMutex;
std::string g_modelsDirOverride;

std::string toLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimAscii(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool isValidSha256Hex(const std::string& hex) {
    if (hex.size() != 64) return false;
    for (char c : hex) {
        if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
    }
    return true;
}

// Official OpenAI Whisper GGML models hosted on Hugging Face (MIT licence).
// Never bundled into the installer; downloaded on demand only with explicit user consent.
const std::vector<WhisperModelInfo>& staticModelCatalog() {
    static const std::vector<WhisperModelInfo> kModels = {
        {"tiny-q5_1", "Whisper Tiny (Quantized Q5_1, ~31 MB)", "ggml-tiny-q5_1.bin",
         "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-tiny-q5_1.bin",
         "818710568da3ca15689e31a743197b520007872ff9576237bda97bd1b469c3d7", "MIT", 32152673ULL, false, "", false,
         false},
        {"tiny", "Whisper Tiny (~74 MB)", "ggml-tiny.bin",
         "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-tiny.bin",
         "be07e048e1e599ad46341c8d2a135645097a538221678b7acdd1b1919c6e1b21", "MIT", 77691713ULL, false, "", false,
         false},
        {"base-q5_1", "Whisper Base (Quantized Q5_1, ~57 MB)", "ggml-base-q5_1.bin",
         "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-base-q5_1.bin",
         "422f1ae452ade6f30a004d7e5c6a43195e4433bc370bf23fac9cc591f01a8898", "MIT", 59707625ULL, false, "", false,
         false},
        {"base", "Whisper Base (~141 MB)", "ggml-base.bin",
         "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-base.bin",
         "60ed5bc3dd14eea856493d334349b405782ddcaf0028d4b5df4088345fba2efe", "MIT", 147951465ULL, false, "", false,
         false},
        {"small-q5_1", "Whisper Small (Quantized Q5_1, ~181 MB — Arabic/English)", "ggml-small-q5_1.bin",
         "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-small-q5_1.bin",
         "ae85e4a935d7a567bd102fe55afc16bb595bdb618e11b2fc7591bc08120411bb", "MIT", 190085487ULL, true, "", false,
         false},
        {"small", "Whisper Small (~465 MB — Arabic/English)", "ggml-small.bin",
         "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-small.bin",
         "1be3a9b2063867b937e64e2ec7483364a79917e157fa98c5d94b5c1fffea987b", "MIT", 487601967ULL, true, "", false,
         false},
        {"medium", "Whisper Medium (~1.43 GB — High Arabic accuracy)", "ggml-medium.bin",
         "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-medium.bin",
         "6c14d5adee5f86394037b4e4e8b59f1673b6cee10e3cf0b11bbdbee79c156208", "MIT", 1533763059ULL, true, "", false,
         false},
        {"large-v3-turbo-q5_0", "Whisper Large v3 Turbo (Quantized Q5_0, ~547 MB — Best Arabic/Speed)",
         "ggml-large-v3-turbo-q5_0.bin",
         "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-large-v3-turbo-q5_0.bin",
         "394221709cd5ad1f40c46e6031ca61bce88931e6e088c188294c6d5a55ffa7e2", "MIT", 574041195ULL, true, "", false,
         false},
        {"large-v3-turbo", "Whisper Large v3 Turbo (~1.51 GB — Best Arabic/English)", "ggml-large-v3-turbo.bin",
         "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-large-v3-turbo.bin",
         "1fc70f774d38eb169993ac391eea357ef47c88757ef72ee5943879b7e8e2bc69", "MIT", 1624555275ULL, true, "", false,
         false},
    };
    return kModels;
}

std::string defaultModelsDir() {
#if defined(_WIN32)
    if (const char* local = std::getenv("LOCALAPPDATA"); local && *local)
        return (fs::path(local) / "QassimzDraft" / "whisper-models").string();
    return (fs::temp_directory_path() / "QassimzDraft" / "whisper-models").string();
#elif defined(__APPLE__)
    if (const char* home = std::getenv("HOME"); home && *home)
        return (fs::path(home) / "Library" / "Caches" / "QassimzDraft" / "whisper-models").string();
    return (fs::temp_directory_path() / "qassimz-draft" / "whisper-models").string();
#else
    if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg)
        return (fs::path(xdg) / "qassimz-draft" / "whisper-models").string();
    if (const char* home = std::getenv("HOME"); home && *home)
        return (fs::path(home) / ".cache" / "qassimz-draft" / "whisper-models").string();
    return (fs::temp_directory_path() / "qassimz-draft" / "whisper-models").string();
#endif
}

// ---- UTF-8 & Arabic RTL helpers
std::u32string decodeUtf8(const std::string& s) {
    std::u32string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        uint32_t c = static_cast<uint8_t>(s[i]);
        int extra = 0;
        if (c < 0x80) {
            extra = 0;
        } else if ((c & 0xE0) == 0xC0) {
            c &= 0x1F;
            extra = 1;
        } else if ((c & 0xF0) == 0xE0) {
            c &= 0x0F;
            extra = 2;
        } else if ((c & 0xF8) == 0xF0) {
            c &= 0x07;
            extra = 3;
        } else {
            ++i;
            continue;
        }
        ++i;
        for (int k = 0; k < extra && i < s.size(); ++k, ++i) {
            c = (c << 6) | (static_cast<uint8_t>(s[i]) & 0x3Fu);
        }
        out.push_back(static_cast<char32_t>(c));
    }
    return out;
}

bool isArabicCodepoint(char32_t c) {
    return (c >= 0x0600 && c <= 0x06FF) || (c >= 0x0750 && c <= 0x077F) || (c >= 0x08A0 && c <= 0x08FF) ||
           (c >= 0xFB50 && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFF);
}

bool isHebrewOrRtlCodepoint(char32_t c) {
    return isArabicCodepoint(c) || (c >= 0x0590 && c <= 0x05FF);
}

bool isStrongLtrCodepoint(char32_t c) {
    return (c >= U'A' && c <= U'Z') || (c >= U'a' && c <= U'z') || (c >= 0x00C0 && c <= 0x024F) ||
           (c >= 0x0370 && c <= 0x052F);
}

bool isZeroWidthOrCombining(char32_t c) {
    // Arabic harakat/tashkeel, tatweel/marks, bidi control chars, and general combining marks.
    return (c >= 0x0300 && c <= 0x036F) || (c >= 0x0610 && c <= 0x061A) || (c >= 0x064B && c <= 0x065F) ||
           c == 0x0670 || (c >= 0x06D6 && c <= 0x06ED) || c == 0x200C || c == 0x200D || c == 0x200E ||
           c == 0x200F || (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069) || c == 0xFEFF;
}

int visibleCharCount(const std::string& utf8) {
    int count = 0;
    for (char32_t c : decodeUtf8(utf8)) {
        if (!isZeroWidthOrCombining(c)) ++count;
    }
    return count;
}

std::string stripBidiControls(const std::string& utf8) {
    std::string out;
    out.reserve(utf8.size());
    for (size_t i = 0; i < utf8.size();) {
        const unsigned char b0 = static_cast<unsigned char>(utf8[i]);
        // Strip UTF-8 BOM (EF BB BF), LRM/RLM (E2 80 8E/8F), LRE/RLE/PDF/LRO/RLO (E2 80 AA..AE).
        if (i + 2 < utf8.size() && b0 == 0xEF && static_cast<unsigned char>(utf8[i + 1]) == 0xBB &&
            static_cast<unsigned char>(utf8[i + 2]) == 0xBF) {
            i += 3;
            continue;
        }
        if (i + 2 < utf8.size() && b0 == 0xE2 && static_cast<unsigned char>(utf8[i + 1]) == 0x80) {
            const unsigned char b2 = static_cast<unsigned char>(utf8[i + 2]);
            if (b2 == 0x8E || b2 == 0x8F || (b2 >= 0xAA && b2 <= 0xAE)) {
                i += 3;
                continue;
            }
        }
        out.push_back(utf8[i++]);
    }
    return out;
}

std::string formatSrtTimestamp(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0) seconds = 0.0;
    const int64_t totalMs = static_cast<int64_t>(std::llround(seconds * 1000.0));
    const int64_t ms = totalMs % 1000;
    const int64_t totalSec = totalMs / 1000;
    const int64_t sec = totalSec % 60;
    const int64_t min = (totalSec / 60) % 60;
    const int64_t hr = totalSec / 3600;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02lld:%02lld:%02lld,%03lld", static_cast<long long>(hr),
                  static_cast<long long>(min), static_cast<long long>(sec), static_cast<long long>(ms));
    return buf;
}

bool parseSrtTimestamp(const std::string& raw, double& outSec) {
    int hh = 0, mm = 0, ss = 0, ms = 0;
    char sep = ',';
    if (std::sscanf(raw.c_str(), "%d:%d:%d%c%d", &hh, &mm, &ss, &sep, &ms) != 5) return false;
    if (sep != ',' && sep != '.') return false;
    if (hh < 0 || mm < 0 || mm > 59 || ss < 0 || ss > 59 || ms < 0 || ms > 999) return false;
    outSec = static_cast<double>(hh) * 3600.0 + static_cast<double>(mm) * 60.0 + static_cast<double>(ss) +
             static_cast<double>(ms) / 1000.0;
    return true;
}

// ---- Download helpers (local file:// + Windows WinHTTP / POSIX curl)
Result<void> downloadLocalFileUrl(const std::string& url, const fs::path& partPath,
                                  const std::function<void(double)>& onProgress, const std::atomic<bool>* cancel) {
    std::string srcStr = url.substr(7); // strip "file://"
#if defined(_WIN32)
    if (srcStr.size() >= 3 && srcStr[0] == '/' && std::isalpha(static_cast<unsigned char>(srcStr[1])) &&
        srcStr[2] == ':') {
        srcStr.erase(srcStr.begin());
    }
#endif
    std::ifstream in(fs::path(srcStr), std::ios::binary);
    if (!in) return makeError("cannot open source file: " + srcStr);
    std::error_code ec;
    const uint64_t total = fs::file_size(fs::path(srcStr), ec);
    std::ofstream out(partPath, std::ios::binary | std::ios::trunc);
    if (!out) return makeError("cannot write temporary model file: " + partPath.string());

    std::vector<char> buf(65536);
    uint64_t copied = 0;
    while (in) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return makeError("model download canceled");
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const std::streamsize n = in.gcount();
        if (n > 0) {
            out.write(buf.data(), n);
            if (!out) return makeError("failed writing temporary model file: " + partPath.string());
            copied += static_cast<uint64_t>(n);
            if (onProgress && total > 0) onProgress(std::clamp(static_cast<double>(copied) / double(total), 0.0, 1.0));
        }
    }
    out.flush();
    if (!out) return makeError("failed flushing temporary model file");
    if (onProgress) onProgress(1.0);
    return {};
}

#if defined(_WIN32)
std::wstring widenUtf8(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

struct WinHttpHandle {
    HINTERNET h = nullptr;
    ~WinHttpHandle() {
        if (h) WinHttpCloseHandle(h);
    }
};

Result<void> downloadHttps(const std::string& url, const fs::path& partPath,
                           const std::function<void(double)>& onProgress, const std::atomic<bool>* cancel) {
    const std::wstring wurl = widenUtf8(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256]{};
    wchar_t pathBuf[2048]{};
    uc.lpszHostName = hostBuf;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = pathBuf;
    uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) return makeError("invalid model download URL: " + url);
    if (uc.nScheme != INTERNET_SCHEME_HTTPS) return makeError("model download URL must use https://");

    WinHttpHandle session{WinHttpOpen(L"FilmDraftPro/2027", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                      WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.h) return makeError("WinHttpOpen failed");
    WinHttpHandle conn{WinHttpConnect(session.h, hostBuf, uc.nPort, 0)};
    if (!conn.h) return makeError("WinHttpConnect failed");
    WinHttpHandle req{WinHttpOpenRequest(conn.h, L"GET", pathBuf, nullptr, WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
    if (!req.h) return makeError("WinHttpOpenRequest failed");

    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(req.h, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

    if (!WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(req.h, nullptr)) {
        return makeError("HTTPS request failed for: " + url);
    }

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
    if (status < 200 || status >= 300) return makeError("HTTPS download failed with HTTP " + std::to_string(status));

    uint64_t total = 0;
    wchar_t lenBuf[64]{};
    DWORD lenSize = sizeof(lenBuf);
    if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lenBuf, &lenSize,
                            WINHTTP_NO_HEADER_INDEX)) {
        total = std::wcstoull(lenBuf, nullptr, 10);
    }

    std::ofstream out(partPath, std::ios::binary | std::ios::trunc);
    if (!out) return makeError("cannot open temporary model file: " + partPath.string());

    std::vector<char> buf(65536);
    uint64_t written = 0;
    for (;;) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return makeError("model download canceled");
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req.h, &avail)) return makeError("WinHttpQueryDataAvailable failed");
        if (avail == 0) break;
        const DWORD toRead = static_cast<DWORD>(std::min<size_t>(avail, buf.size()));
        DWORD got = 0;
        if (!WinHttpReadData(req.h, buf.data(), toRead, &got)) return makeError("WinHttpReadData failed");
        if (got == 0) break;
        out.write(buf.data(), static_cast<std::streamsize>(got));
        if (!out) return makeError("failed writing downloaded model bytes");
        written += got;
        if (onProgress && total > 0) onProgress(std::clamp(static_cast<double>(written) / double(total), 0.0, 1.0));
    }
    out.flush();
    if (!out) return makeError("failed flushing downloaded model");
    if (onProgress) onProgress(1.0);
    return {};
}
#else
Result<void> downloadHttps(const std::string& url, const fs::path& partPath,
                           const std::function<void(double)>& onProgress, const std::atomic<bool>* cancel) {
    if (url.rfind("https://", 0) != 0) return makeError("model download URL must use https://");
    const std::string outPath = partPath.string();
    pid_t pid = fork();
    if (pid < 0) return makeError("failed to fork downloader process");
    if (pid == 0) {
        const char* argv[] = {"curl", "-fsSL", "--connect-timeout", "20", "-o", outPath.c_str(), "--", url.c_str(),
                              nullptr};
        execvp("curl", const_cast<char* const*>(argv));
        _exit(127);
    }

    int status = 0;
    for (;;) {
        const pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) break;
        if (r < 0) return makeError("waitpid failed while downloading model");
        if (cancel && cancel->load(std::memory_order_relaxed)) {
            kill(pid, SIGTERM);
            waitpid(pid, &status, 0);
            return makeError("model download canceled");
        }
        if (onProgress) onProgress(0.5);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return makeError("HTTPS download via curl failed (exit " + std::to_string(WEXITSTATUS(status)) + ") for " + url);
    }
    if (onProgress) onProgress(1.0);
    return {};
}
#endif

#if defined(QD_HAS_WHISPER)
void quietWhisperLog(enum ggml_log_level level, const char* text, void*) {
    if (level == GGML_LOG_LEVEL_ERROR && text && *text) {
        std::string msg = trimAscii(text);
        if (!msg.empty()) Log::write(LogLevel::Warn, "whisper: " + msg);
    }
}

void installQuietWhisperLogger() {
    static std::once_flag once;
    std::call_once(once, []() { whisper_log_set(quietWhisperLog, nullptr); });
}

struct WhisperCtxGuard {
    whisper_context* ctx = nullptr;
    ~WhisperCtxGuard() {
        if (ctx) whisper_free(ctx);
    }
};
#endif

} // namespace

// ---------------------------------------------------------------- model catalog & storage
std::string whisperModelsDirectory() {
    std::lock_guard lk(g_modelsDirMutex);
    if (!g_modelsDirOverride.empty()) return g_modelsDirOverride;
    if (const char* env = std::getenv("QD_WHISPER_MODELS_DIR"); env && *env) return env;
    return defaultModelsDir();
}

void setWhisperModelsDirectory(const std::string& dir) {
    std::lock_guard lk(g_modelsDirMutex);
    g_modelsDirOverride = dir;
}

bool whisperGpuAvailable() {
#if defined(QD_HAS_WHISPER) && defined(QD_WHISPER_HAS_GPU)
    return true;
#else
    return false;
#endif
}

std::string whisperBackendName() { return whisperGpuAvailable() ? "vulkan" : "cpu"; }

Result<void> verifyFileSha256(const std::string& path, const std::string& expectedHex) {
    if (!isValidSha256Hex(expectedHex)) return makeError("expected SHA-256 must be 64 hex characters");
    auto actual = hub::sha256File(path);
    if (!actual) return actual.error();
    if (toLowerAscii(actual.value()) != toLowerAscii(expectedHex)) {
        return makeError("SHA-256 mismatch for '" + path + "': expected " + toLowerAscii(expectedHex) + ", got " +
                         toLowerAscii(actual.value()));
    }
    return {};
}

std::vector<WhisperModelInfo> whisperModelCatalog() {
    const fs::path dir(whisperModelsDirectory());
    std::vector<WhisperModelInfo> list = staticModelCatalog();
    for (auto& m : list) {
        const fs::path p = dir / m.filename;
        m.localPath = p.string();
        std::error_code ec;
        m.installed = fs::is_regular_file(p, ec);
        if (m.installed) {
            // Fast size check before full SHA-256 so listing stays responsive, then verify hash.
            const uint64_t sz = fs::file_size(p, ec);
            m.verified = (!ec && sz == m.sizeBytes && verifyFileSha256(m.localPath, m.sha256).ok());
        }
    }
    return list;
}

std::optional<WhisperModelInfo> findWhisperModel(const std::string& modelId) {
    for (const auto& m : whisperModelCatalog()) {
        if (m.id == modelId) return m;
    }
    return std::nullopt;
}

Json whisperModelsJson() {
    Json root = Json::object();
    root["modelsDir"] = whisperModelsDirectory();
    root["backend"] = whisperBackendName();
    root["gpuAvailable"] = whisperGpuAvailable();
    root["bundledInInstaller"] = false;
    Json arr = Json::array();
    for (const auto& m : whisperModelCatalog()) {
        Json j = Json::object();
        j["id"] = m.id;
        j["name"] = m.name;
        j["filename"] = m.filename;
        j["url"] = m.url;
        j["sha256"] = m.sha256;
        j["licence"] = m.licence;
        j["sizeBytes"] = Json(m.sizeBytes);
        j["recommendedForArabic"] = m.recommendedForArabic;
        j["localPath"] = m.localPath;
        j["installed"] = m.installed;
        j["verified"] = m.verified;
        arr.push(std::move(j));
    }
    root["models"] = std::move(arr);
    return root;
}

Result<std::string> downloadFileVerified(const std::string& url, const std::string& destPath,
                                         const std::string& expectedSha256,
                                         const std::function<void(double)>& onProgress,
                                         const std::atomic<bool>* cancel) {
    if (url.empty()) return makeError("download URL is empty");
    if (destPath.empty()) return makeError("destination path is empty");
    if (!isValidSha256Hex(expectedSha256)) return makeError("pinned SHA-256 is required for model download");

    const fs::path dst(destPath);
    std::error_code ec;
    if (dst.has_parent_path()) fs::create_directories(dst.parent_path(), ec);
    const fs::path partPath = fs::path(destPath + ".part");
    fs::remove(partPath, ec);

    Result<void> dl;
    if (url.rfind("file://", 0) == 0) {
        dl = downloadLocalFileUrl(url, partPath, onProgress, cancel);
    } else if (url.rfind("https://", 0) == 0) {
        dl = downloadHttps(url, partPath, onProgress, cancel);
    } else {
        return makeError("unsupported model download scheme (must be https:// or file://): " + url);
    }
    if (!dl) {
        fs::remove(partPath, ec);
        return dl.error();
    }

    if (auto v = verifyFileSha256(partPath.string(), expectedSha256); !v) {
        fs::remove(partPath, ec);
        return v.error();
    }

    fs::rename(partPath, dst, ec);
    if (ec) {
        fs::remove(dst, ec);
        ec.clear();
        fs::rename(partPath, dst, ec);
        if (ec) {
            fs::remove(partPath, ec);
            return makeError("failed to move verified model into place: " + ec.message());
        }
    }
    return dst.string();
}

Result<std::string> ensureWhisperModel(const std::string& modelId, bool userConsented,
                                       const std::function<void(double)>& onProgress,
                                       const std::atomic<bool>* cancel) {
    const auto info = findWhisperModel(modelId);
    if (!info) return makeError("unknown whisper model id: '" + modelId + "'");

    std::error_code ec;
    if (fs::is_regular_file(info->localPath, ec)) {
        if (auto v = verifyFileSha256(info->localPath, info->sha256); !v) {
            return makeError("cached whisper model '" + info->id + "' failed SHA-256 verification: " +
                             v.error().message);
        }
        if (onProgress) onProgress(1.0);
        return info->localPath;
    }

    if (!userConsented) {
        const double mb = static_cast<double>(info->sizeBytes) / (1024.0 * 1024.0);
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.1f MB", mb);
        return makeError("whisper model '" + info->id + "' (" + buf +
                         ") is not installed; explicit user consent is required to download it from " + info->url);
    }

    return downloadFileVerified(info->url, info->localPath, info->sha256, onProgress, cancel);
}

// ---------------------------------------------------------------- Arabic RTL & SRT
bool containsArabic(const std::string& utf8) {
    for (char32_t c : decodeUtf8(utf8)) {
        if (isArabicCodepoint(c)) return true;
    }
    return false;
}

bool isRtlText(const std::string& utf8) {
    int rtlCount = 0;
    int ltrCount = 0;
    for (char32_t c : decodeUtf8(utf8)) {
        if (isHebrewOrRtlCodepoint(c)) ++rtlCount;
        else if (isStrongLtrCodepoint(c)) ++ltrCount;
    }
    if (rtlCount > 0 && rtlCount >= ltrCount) return true;
    // If Arabic is present alongside a product/brand name in Latin, treat as RTL base when Arabic appears first.
    for (char32_t c : decodeUtf8(utf8)) {
        if (isHebrewOrRtlCodepoint(c)) return true;
        if (isStrongLtrCodepoint(c)) return false;
    }
    return false;
}

std::string wrapSubtitleText(const std::string& utf8, int maxCharsPerLine, int maxLines) {
    const std::string clean = trimAscii(stripBidiControls(utf8));
    if (clean.empty()) return {};
    maxCharsPerLine = std::clamp(maxCharsPerLine, 12, 120);
    maxLines = std::clamp(maxLines, 1, 6);

    // Split into logical words on ASCII whitespace so Arabic words are never split mid-word.
    std::vector<std::string> words;
    std::vector<int> widths;
    size_t i = 0;
    while (i < clean.size()) {
        while (i < clean.size() && std::isspace(static_cast<unsigned char>(clean[i]))) ++i;
        if (i >= clean.size()) break;
        size_t j = i;
        while (j < clean.size() && !std::isspace(static_cast<unsigned char>(clean[j]))) ++j;
        std::string w = clean.substr(i, j - i);
        widths.push_back(std::max(1, visibleCharCount(w)));
        words.push_back(std::move(w));
        i = j;
    }
    if (words.empty()) return {};

    auto joinRange = [&](size_t a, size_t b) {
        std::string out;
        for (size_t k = a; k < b; ++k) {
            if (k > a) out.push_back(' ');
            out += words[k];
        }
        return out;
    };

    auto rangeWidth = [&](size_t a, size_t b) {
        int sum = 0;
        for (size_t k = a; k < b; ++k) {
            if (k > a) ++sum;
            sum += widths[k];
        }
        return sum;
    };

    const int totalWidth = rangeWidth(0, words.size());
    if (maxLines == 1 || words.size() == 1 || totalWidth <= maxCharsPerLine) {
        return joinRange(0, words.size());
    }

    // Optimal balanced 2-line split (the standard broadcast/SRT subtitle layout).
    if (maxLines == 2) {
        size_t bestSplit = 1;
        int bestScore = std::numeric_limits<int>::max();
        for (size_t s = 1; s < words.size(); ++s) {
            const int w1 = rangeWidth(0, s);
            const int w2 = rangeWidth(s, words.size());
            const int overflow = std::max(0, w1 - maxCharsPerLine) + std::max(0, w2 - maxCharsPerLine);
            const int imbalance = std::abs(w1 - w2);
            const int score = overflow * 1000 + imbalance;
            if (score < bestScore) {
                bestScore = score;
                bestSplit = s;
            }
        }
        return joinRange(0, bestSplit) + "\n" + joinRange(bestSplit, words.size());
    }

    // General multi-line balanced packing for maxLines >= 3.
    const int target = std::min(maxCharsPerLine, std::max(12, (totalWidth + maxLines - 1) / maxLines));
    std::vector<std::string> lines;
    size_t cur = 0;
    while (cur < words.size()) {
        if (static_cast<int>(lines.size()) + 1 == maxLines) {
            lines.push_back(joinRange(cur, words.size()));
            break;
        }
        size_t next = cur + 1;
        int w = widths[cur];
        while (next < words.size() && w + 1 + widths[next] <= target) {
            w += 1 + widths[next];
            ++next;
        }
        lines.push_back(joinRange(cur, next));
        cur = next;
    }

    std::string out;
    for (size_t l = 0; l < lines.size(); ++l) {
        if (l > 0) out.push_back('\n');
        out += lines[l];
    }
    return out;
}

std::string formatSrt(const std::vector<SubtitleSegment>& segments, bool addRtlMarks) {
    static const char* kRle = "\xE2\x80\xAB"; // U+202B Right-to-Left Embedding
    static const char* kPdf = "\xE2\x80\xAC"; // U+202C Pop Directional Formatting

    std::ostringstream os;
    int index = 1;
    for (const auto& seg : segments) {
        const std::string body = seg.wrappedText.empty() ? trimAscii(seg.text) : seg.wrappedText;
        if (body.empty()) continue;
        const double t0 = std::max(0.0, seg.startSec);
        const double t1 = std::max(t0 + 0.05, seg.endSec);
        os << index++ << "\n";
        os << formatSrtTimestamp(t0) << " --> " << formatSrtTimestamp(t1) << "\n";
        std::istringstream ls(body);
        std::string line;
        while (std::getline(ls, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (addRtlMarks && seg.rtl && !line.empty()) {
                os << kRle << line << kPdf << "\n";
            } else {
                os << line << "\n";
            }
        }
        os << "\n";
    }
    return os.str();
}

Result<std::vector<SubtitleSegment>> parseSrt(const std::string& srtText) {
    std::vector<SubtitleSegment> out;
    std::istringstream in(srtText);
    std::string line;
    auto readLineClean = [&](std::string& dst) -> bool {
        if (!std::getline(in, dst)) return false;
        if (!dst.empty() && dst.back() == '\r') dst.pop_back();
        dst = stripBidiControls(dst);
        return true;
    };

    while (readLineClean(line)) {
        std::string trimmed = trimAscii(line);
        if (trimmed.empty()) continue;
        // Optional cue index line; if this line itself contains "-->" treat as timestamp line directly.
        std::string timeLine = trimmed;
        if (timeLine.find("-->") == std::string::npos) {
            if (!readLineClean(timeLine)) break;
            timeLine = trimAscii(timeLine);
        }
        const size_t arrow = timeLine.find("-->");
        if (arrow == std::string::npos) return makeError("invalid SRT cue timestamp line: " + timeLine);
        double t0 = 0.0, t1 = 0.0;
        if (!parseSrtTimestamp(trimAscii(timeLine.substr(0, arrow)), t0) ||
            !parseSrtTimestamp(trimAscii(timeLine.substr(arrow + 3)), t1)) {
            return makeError("invalid SRT timestamp format: " + timeLine);
        }

        std::string wrapped;
        std::string flat;
        while (readLineClean(line)) {
            const std::string lt = trimAscii(line);
            if (lt.empty()) break;
            if (!wrapped.empty()) wrapped.push_back('\n');
            wrapped += lt;
            if (!flat.empty()) flat.push_back(' ');
            flat += lt;
        }
        if (!flat.empty()) {
            SubtitleSegment seg;
            seg.startSec = t0;
            seg.endSec = std::max(t0, t1);
            seg.text = flat;
            seg.wrappedText = wrapped;
            seg.rtl = isRtlText(flat);
            out.push_back(std::move(seg));
        }
    }
    return out;
}

// ---------------------------------------------------------------- Transcriber service
const char* transcribeStateName(TranscribeState s) {
    switch (s) {
    case TranscribeState::Queued: return "queued";
    case TranscribeState::Downloading: return "downloading";
    case TranscribeState::Loading: return "loading";
    case TranscribeState::Transcribing: return "transcribing";
    case TranscribeState::Done: return "done";
    case TranscribeState::Failed: return "failed";
    case TranscribeState::Canceled: return "canceled";
    }
    return "failed";
}

Json TranscribeJobStatus::toJson() const {
    Json j = Json::object();
    j["id"] = Json(id);
    j["state"] = transcribeStateName(state);
    j["progress"] = progress;
    j["backend"] = backend;
    j["model"] = model;
    j["language"] = language;
    j["detectedLanguage"] = detectedLanguage;
    j["segmentCount"] = static_cast<int>(segments.size());
    Json arr = Json::array();
    for (const auto& s : segments) {
        Json sj = Json::object();
        sj["start"] = s.startSec;
        sj["end"] = s.endSec;
        sj["text"] = s.text;
        sj["wrappedText"] = s.wrappedText;
        sj["rtl"] = s.rtl;
        arr.push(std::move(sj));
    }
    j["segments"] = std::move(arr);
    j["error"] = error;
    return j;
}

Transcriber::~Transcriber() { shutdown(); }

void Transcriber::shutdown() {
    std::vector<std::shared_ptr<Job>> jobs;
    {
        std::lock_guard lk(m_jobsMutex);
        for (auto& [id, j] : m_jobs) {
            j->cancel.store(true, std::memory_order_relaxed);
            jobs.push_back(j);
        }
    }
    for (auto& j : jobs) {
        if (j->worker.joinable()) j->worker.join();
    }
}

Result<ObjectId> Transcriber::start(TranscribeOptions opts) {
    if (opts.mediaPath.empty() && opts.pcm16k.empty())
        return makeError("transcription requires either mediaPath or 16 kHz PCM samples");
    if (opts.modelPath.empty() && !findWhisperModel(opts.modelId))
        return makeError("unknown whisper model id: '" + opts.modelId + "'");
    if (!opts.expectedSha256.empty() && !isValidSha256Hex(opts.expectedSha256))
        return makeError("expectedSha256 must be 64 hex characters");

    auto job = std::make_shared<Job>();
    job->id = generateId();
    job->status.id = job->id;
    job->status.state = TranscribeState::Queued;
    job->status.backend = (opts.useGpu && whisperGpuAvailable()) ? "vulkan" : "cpu";
    job->status.model = opts.modelPath.empty() ? opts.modelId : opts.modelPath;
    job->status.language = opts.language.empty() ? "auto" : opts.language;

    {
        std::lock_guard lk(m_jobsMutex);
        m_jobs[job->id] = job;
    }

    job->worker = std::thread(&Transcriber::runJob, this, job, std::move(opts));
    return job->id;
}

Result<TranscribeJobStatus> Transcriber::status(ObjectId jobId) const {
    std::shared_ptr<Job> job;
    {
        std::lock_guard lk(m_jobsMutex);
        auto it = m_jobs.find(jobId);
        if (it == m_jobs.end()) return makeError("unknown transcription job id");
        job = it->second;
    }
    std::lock_guard jlk(job->mutex);
    return job->status;
}

Result<std::string> Transcriber::resultSrt(ObjectId jobId) const {
    auto st = status(jobId);
    if (!st) return st.error();
    if (st.value().state != TranscribeState::Done) {
        if (st.value().state == TranscribeState::Failed)
            return makeError("transcription failed: " + st.value().error);
        if (st.value().state == TranscribeState::Canceled) return makeError("transcription was canceled");
        return makeError(std::string("transcription not finished (state: ") + transcribeStateName(st.value().state) +
                         ")");
    }
    return st.value().srt;
}

Result<void> Transcriber::cancel(ObjectId jobId) {
    std::shared_ptr<Job> job;
    {
        std::lock_guard lk(m_jobsMutex);
        auto it = m_jobs.find(jobId);
        if (it == m_jobs.end()) return makeError("unknown transcription job id");
        job = it->second;
    }
    job->cancel.store(true, std::memory_order_relaxed);
    return {};
}

Result<bool> Transcriber::wait(ObjectId jobId, int timeoutMs) const {
    std::shared_ptr<Job> job;
    {
        std::lock_guard lk(m_jobsMutex);
        auto it = m_jobs.find(jobId);
        if (it == m_jobs.end()) return makeError("unknown transcription job id");
        job = it->second;
    }
    const auto start = std::chrono::steady_clock::now();
    while (!job->finished.load(std::memory_order_acquire)) {
        if (timeoutMs > 0) {
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
            if (elapsed >= timeoutMs) return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}

void Transcriber::runJob(const std::shared_ptr<Job>& job, TranscribeOptions opts) {
    auto setFailed = [&](const std::string& msg) {
        std::lock_guard lk(job->mutex);
        job->status.state = job->cancel.load(std::memory_order_relaxed) ? TranscribeState::Canceled : TranscribeState::Failed;
        job->status.error = msg;
        job->finished.store(true, std::memory_order_release);
    };

#if !defined(QD_HAS_WHISPER)
    setFailed("whisper.cpp backend is disabled in this build (QD_WITH_WHISPER=OFF)");
    return;
#else
    installQuietWhisperLogger();

    // 1. Resolve & SHA-256 verify the model (never silently download without explicit consent).
    std::string resolvedModelPath;
    if (!opts.modelPath.empty()) {
        std::error_code ec;
        if (!fs::is_regular_file(opts.modelPath, ec)) {
            setFailed("whisper model file not found: " + opts.modelPath);
            return;
        }
        if (!opts.expectedSha256.empty()) {
            if (auto v = verifyFileSha256(opts.modelPath, opts.expectedSha256); !v) {
                setFailed(v.error().message);
                return;
            }
        }
        resolvedModelPath = opts.modelPath;
    } else {
        {
            std::lock_guard lk(job->mutex);
            job->status.state = TranscribeState::Downloading;
            job->status.progress = 0.0;
        }
        auto m = ensureWhisperModel(
            opts.modelId, opts.allowDownload,
            [&](double frac) {
                std::lock_guard lk(job->mutex);
                job->status.progress = std::clamp(frac * 0.25, 0.0, 0.25);
            },
            &job->cancel);
        if (!m) {
            setFailed(m.error().message);
            return;
        }
        resolvedModelPath = m.value();
    }

    if (job->cancel.load(std::memory_order_relaxed)) {
        setFailed("transcription canceled");
        return;
    }

    // 2. Decode & resample audio to 16 kHz mono float PCM (whisper.cpp native format).
    std::vector<float> pcm = std::move(opts.pcm16k);
    double timeOffsetSec = std::max(0.0, opts.fromSec);
    if (pcm.empty()) {
        auto reader = openMediaReader(opts.mediaPath);
        if (!reader) {
            setFailed("cannot open media for transcription: " + reader.error().message);
            return;
        }
        const MediaInfo& info = reader.value()->info();
        if (!info.hasAudio) {
            setFailed("media file has no audio stream: " + opts.mediaPath);
            return;
        }
        const double dur = std::max(0.0, info.duration.toDouble());
        const double t0 = std::clamp(opts.fromSec, 0.0, dur);
        const double t1 = (opts.toSec > t0) ? std::min(opts.toSec, dur) : dur;
        const double span = t1 - t0;
        if (span <= 0.0) {
            setFailed("audio range is empty");
            return;
        }
        timeOffsetSec = t0;
        const size_t totalFrames = static_cast<size_t>(std::ceil(span * 16000.0));
        auto buf = reader.value()->audio(Time(static_cast<int64_t>(std::llround(t0 * 1000000.0)), 1000000),
                                         totalFrames, AudioFormat{16000, 1});
        if (!buf) {
            setFailed("failed reading audio samples: " + buf.error().message);
            return;
        }
        pcm = std::move(buf.value().samples());
    }

    if (pcm.empty()) {
        setFailed("no audio samples available to transcribe");
        return;
    }

    // 3. Load Whisper model into context (GPU if available & requested, otherwise CPU).
    {
        std::lock_guard lk(job->mutex);
        job->status.state = TranscribeState::Loading;
        job->status.progress = 0.25;
    }

    whisper_context_params cparams = whisper_context_default_params();
    const bool useGpu = opts.useGpu && whisperGpuAvailable();
    cparams.use_gpu = useGpu;
    cparams.flash_attn = useGpu;

    WhisperCtxGuard guard{whisper_init_from_file_with_params(resolvedModelPath.c_str(), cparams)};
    if (!guard.ctx) {
        setFailed("whisper_init_from_file_with_params failed for: " + resolvedModelPath);
        return;
    }

    if (job->cancel.load(std::memory_order_relaxed)) {
        setFailed("transcription canceled");
        return;
    }

    // 4. Run Whisper inference with live progress and cooperative cancellation.
    {
        std::lock_guard lk(job->mutex);
        job->status.state = TranscribeState::Transcribing;
        job->status.progress = 0.30;
        job->status.backend = useGpu ? "vulkan" : "cpu";
    }

    whisper_full_params wparams = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    wparams.n_threads = opts.threads > 0 ? std::clamp(opts.threads, 1, 16) : static_cast<int>(std::clamp(hw, 1u, 8u));
    wparams.translate = opts.translateToEnglish;
    wparams.print_realtime = false;
    wparams.print_progress = false;
    wparams.print_timestamps = false;
    wparams.print_special = false;
    wparams.no_timestamps = false;
    wparams.token_timestamps = true;
    wparams.single_segment = false;

    const std::string lang = opts.language.empty() ? "auto" : opts.language;
    wparams.language = lang.c_str();
    wparams.detect_language = false;

    struct CallbackData {
        std::shared_ptr<Job> job;
    } cbData{job};

    wparams.progress_callback = [](struct whisper_context*, struct whisper_state*, int progress, void* user) {
        auto* d = static_cast<CallbackData*>(user);
        if (!d || !d->job) return;
        std::lock_guard lk(d->job->mutex);
        d->job->status.progress = 0.30 + 0.65 * std::clamp(static_cast<double>(progress) / 100.0, 0.0, 1.0);
    };
    wparams.progress_callback_user_data = &cbData;
    wparams.abort_callback = [](void* user) -> bool {
        auto* d = static_cast<CallbackData*>(user);
        return d && d->job && d->job->cancel.load(std::memory_order_relaxed);
    };
    wparams.abort_callback_user_data = &cbData;

    const int rc = whisper_full(guard.ctx, wparams, pcm.data(), static_cast<int>(pcm.size()));
    if (job->cancel.load(std::memory_order_relaxed)) {
        setFailed("transcription canceled");
        return;
    }
    if (rc != 0) {
        setFailed("whisper_full failed with code " + std::to_string(rc));
        return;
    }

    // 5. Extract timed segments, wrap lines cleanly for Arabic RTL / English, and format SRT.
    const int nSeg = whisper_full_n_segments(guard.ctx);
    const int langId = whisper_full_lang_id(guard.ctx);
    const std::string detected = (langId >= 0 && whisper_lang_str(langId)) ? whisper_lang_str(langId) : lang;

    std::vector<SubtitleSegment> segments;
    segments.reserve(static_cast<size_t>(std::max(0, nSeg)));
    for (int i = 0; i < nSeg; ++i) {
        const char* rawText = whisper_full_get_segment_text(guard.ctx, i);
        const std::string text = trimAscii(rawText ? rawText : "");
        if (text.empty()) continue;
        const int64_t t0 = whisper_full_get_segment_t0(guard.ctx, i); // 10 ms units
        const int64_t t1 = whisper_full_get_segment_t1(guard.ctx, i);
        SubtitleSegment seg;
        seg.startSec = timeOffsetSec + static_cast<double>(t0) * 0.01;
        seg.endSec = timeOffsetSec + static_cast<double>(std::max(t1, t0 + 10)) * 0.01;
        seg.text = text;
        seg.rtl = isRtlText(text) || (detected == "ar" && containsArabic(text));
        seg.wrappedText = wrapSubtitleText(text, opts.maxCharsPerLine, opts.maxLines);
        segments.push_back(std::move(seg));
    }

    const std::string srt = formatSrt(segments, opts.rtlMarks);

    {
        std::lock_guard lk(job->mutex);
        job->status.detectedLanguage = detected;
        job->status.segments = std::move(segments);
        job->status.srt = srt;
        job->status.progress = 1.0;
        job->status.state = TranscribeState::Done;
        job->status.error.clear();
    }
    job->finished.store(true, std::memory_order_release);
#endif
}

Transcriber& globalTranscriber() {
    static Transcriber inst;
    return inst;
}

// ---------------------------------------------------------------- Timeline subtitle clips
namespace {

Json colorToJson(const Color& c) {
    Json arr = Json::array();
    arr.push(double(c.r));
    arr.push(double(c.g));
    arr.push(double(c.b));
    arr.push(double(c.a));
    return arr;
}

Time secToTime(double sec) {
    return Time(static_cast<int64_t>(std::llround(std::max(0.0, sec) * 1000000.0)), 1000000);
}

} // namespace

Result<ClipPtr> addSubtitleClip(Editor& editor, Sequence& seq, ObjectId trackId, const std::string& text,
                                Time start, Time duration, const SubtitleClipStyle& style) {
    const std::string wrapped = wrapSubtitleText(text, style.maxCharsPerLine, style.maxLines);
    if (wrapped.empty()) return makeError("subtitle text is empty");
    if (duration <= Time{}) return makeError("subtitle clip duration must be positive");

    bool rtl = isRtlText(wrapped);
    if (style.language == "ar" || style.language == "he" || style.language == "fa" || style.language == "ur") {
        rtl = true;
    } else if (style.language == "en") {
        rtl = false;
    }

    Json overrides = Json::object();
    overrides["text"] = wrapped;
    overrides["font"] = style.font.empty() ? std::string("Noto Sans Arabic") : style.font;
    overrides["font_size"] = double(std::clamp(style.fontSize, 18.0f, 120.0f));
    overrides["text_color"] = colorToJson(style.textColor);
    overrides["bg_color"] = colorToJson(style.bgColor);
    overrides["direction"] = rtl ? 2 : 1; // 0=Auto, 1=LTR, 2=RTL
    overrides["duration"] = duration.toDouble();

    return editor.addTemplateClip(seq, trackId, "builtin.caption", overrides, start, duration.toDouble());
}

Result<std::vector<ObjectId>> applySubtitlesToTimeline(Editor& editor, Sequence& seq, ObjectId trackId,
                                                       const std::vector<SubtitleSegment>& segments,
                                                       const SubtitleClipStyle& style) {
    if (trackId == 0) {
        auto tr = editor.addTrack(seq, TrackType::Video, "Subtitles");
        if (!tr) return tr.error();
        trackId = tr.value()->id;
    }

    std::vector<ObjectId> created;
    created.reserve(segments.size());
    double cursorEnd = 0.0;
    for (size_t i = 0; i < segments.size(); ++i) {
        const auto& seg = segments[i];
        const std::string raw = seg.wrappedText.empty() ? seg.text : seg.wrappedText;
        if (trimAscii(raw).empty()) continue;

        double t0 = std::max(0.0, seg.startSec);
        double t1 = std::max(t0 + 0.1, seg.endSec);
        if (t0 < cursorEnd) t0 = cursorEnd;
        if (i + 1 < segments.size()) {
            const double nextStart = std::max(0.0, segments[i + 1].startSec);
            if (nextStart > t0 + 0.05 && t1 > nextStart) t1 = nextStart;
        }
        if (t1 <= t0 + 0.02) t1 = t0 + 0.1;

        SubtitleClipStyle segStyle = style;
        if (segStyle.language.empty()) segStyle.language = seg.rtl ? "ar" : "en";
        auto clip = addSubtitleClip(editor, seq, trackId, raw, secToTime(t0), secToTime(t1 - t0), segStyle);
        if (!clip) return clip.error();
        created.push_back(clip.value()->id);
        cursorEnd = t1;
    }
    return created;
}

} // namespace qd
