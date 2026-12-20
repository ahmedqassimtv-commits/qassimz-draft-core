// Draft Core (EffectDraft Space) - finding the separate GPL encoder process and asking it what it can do.
//
// The engine names the executable as a string and starts it; it never builds it, links it or includes anything
// from it (tools/ci/check_encoder_boundary.py enforces that from the build files). The probe is one run of
// `--probe`, whose answer is a single JSON line (encoder-gpl/PROTOCOL.md):
//
//     {"version":1,"encoders":{"libx264":true,"libx265":true}}
//
// A program that is absent, that crashes, or that answers with a version we do not know is not an error the caller
// has to handle: it is `found == false` with the reason in one sentence, which the export list shows on the row.
#include "qd/media/ExternalEncoder.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "qd/core/Json.h"

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#else
#include <unistd.h>
#endif

namespace qd {
namespace {

constexpr int kProtocolVersion = 1;
constexpr const char* kExecutableName = "draft-gpl-encoder";
constexpr const char* kPathVariable = "QD_GPL_ENCODER";

std::string executableDir() {
#ifdef _WIN32
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) return {};
        if (n < buf.size()) {
            buf.resize(n);
            break;
        }
        buf.resize(buf.size() * 2);
    }
    return std::filesystem::path(buf).parent_path().string();
#elif defined(__APPLE__)
    char buf[4096];
    uint32_t size = sizeof buf;
    if (_NSGetExecutablePath(buf, &size) != 0) return {};
    return std::filesystem::path(buf).parent_path().string();
#else
    std::error_code ec;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (ec) return {};
    return exe.parent_path().string();
#endif
}

bool isExecutableFile(const std::string& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return false;
#ifndef _WIN32
    const auto perms = std::filesystem::status(path, ec).permissions();
    if (ec) return false;
    using P = std::filesystem::perms;
    if ((perms & (P::owner_exec | P::group_exec | P::others_exec)) == P::none) return false;
#endif
    return true;
}

// Every place the process can be, in the order a person would expect: what they named, what sits next to the
// program, what is on their PATH.
std::vector<std::string> candidatePaths() {
    std::vector<std::string> out;
    if (const char* named = std::getenv(kPathVariable); named && *named) out.emplace_back(named);
    const std::string dir = executableDir();
    if (!dir.empty()) {
#ifdef _WIN32
        out.push_back((std::filesystem::path(dir) / (std::string(kExecutableName) + ".exe")).string());
#else
        out.push_back((std::filesystem::path(dir) / kExecutableName).string());
#endif
    }
    if (const char* path = std::getenv("PATH")) {
#ifdef _WIN32
        constexpr char sep = ';';
#else
        constexpr char sep = ':';
#endif
        std::string all(path);
        size_t start = 0;
        while (start <= all.size()) {
            const size_t end = all.find(sep, start);
            const std::string one = all.substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (!one.empty()) {
#ifdef _WIN32
                out.push_back((std::filesystem::path(one) / (std::string(kExecutableName) + ".exe")).string());
#else
                out.push_back((std::filesystem::path(one) / kExecutableName).string());
#endif
            }
            if (end == std::string::npos) break;
            start = end + 1;
        }
    }
    return out;
}

std::string shellQuote(const std::string& s) {
#ifdef _WIN32
    std::string out = "\"";
    for (char c : s) out += c == '"' ? std::string("\\\"") : std::string(1, c);
    return out + "\"";
#else
    std::string out = "'";
    for (char c : s) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
#endif
}

// One line of stdout from `--probe`, or "" when it did not run or said nothing.
std::string runProbe(const std::string& exe) {
    const std::string command = shellQuote(exe) + " --probe 2>/dev/null";
#ifdef _WIN32
    FILE* pipe = _popen(command.c_str(), "rb");
#else
    FILE* pipe = popen(command.c_str(), "r");
#endif
    if (!pipe) return {};
    std::string line;
    std::array<char, 512> buf{};
    while (line.find('\n') == std::string::npos) {
        const size_t n = std::fread(buf.data(), 1, buf.size(), pipe);
        if (n == 0) break;
        line.append(buf.data(), n);
        if (line.size() > 64 * 1024) break;  // a program that floods stdout is not answering the probe
    }
#ifdef _WIN32
    _pclose(pipe);
#else
    pclose(pipe);
#endif
    const size_t end = line.find('\n');
    return end == std::string::npos ? line : line.substr(0, end);
}

ExternalEncoderProbe probeAt(const std::string& exe) {
    ExternalEncoderProbe p;
    p.path = exe;
    const std::string line = runProbe(exe);
    if (line.empty()) {
        p.error = "the separate encoder program (" + exe + ") did not answer --probe";
        return p;
    }
    Result<Json> parsed = Json::parse(line);
    if (!parsed) {
        p.error = "the separate encoder program answered --probe with something this engine does not understand (" +
                  line + "): " + parsed.error().message;
        return p;
    }
    const Json& j = parsed.value();
    p.version = static_cast<int>(j.at("version").asNumber());
    const Json& encoders = j.at("encoders");
    p.h264 = encoders.at("libx264").asBool();
    p.hevc = encoders.at("libx265").asBool();
    if (p.version != kProtocolVersion) {
        p.error = "the separate encoder program speaks protocol version " + std::to_string(p.version) +
                  ", this engine speaks " + std::to_string(kProtocolVersion);
        return p;
    }
    if (!p.h264 && !p.hevc) {
        p.error = "the separate encoder program is here but has neither libx264 nor libx265";
        return p;
    }
    p.found = true;
    return p;
}

struct Cache {
    std::mutex mutex;
    bool probed = false;
    std::string override;
    ExternalEncoderProbe result;
};

Cache& cache() {
    static Cache c;
    return c;
}

} // namespace

bool ExternalEncoderProbe::canEncode(const std::string& codec) const {
    if (!found) return false;
    if (codec == "h264") return h264;
    if (codec == "hevc") return hevc;
    return false;
}

ExternalEncoderProbe probeExternalEncoder() {
    Cache& c = cache();
    std::lock_guard<std::mutex> lock(c.mutex);
    if (c.probed) return c.result;
    c.probed = true;
    if (!c.override.empty()) {
        if (!isExecutableFile(c.override)) {
            c.result.path = c.override;
            c.result.error = "the separate encoder program named by " + std::string(kPathVariable) + " (" + c.override +
                             ") is not an executable file";
            return c.result;
        }
        c.result = probeAt(c.override);
        return c.result;
    }
    for (const std::string& path : candidatePaths()) {
        if (!isExecutableFile(path)) continue;
        ExternalEncoderProbe p = probeAt(path);
        if (p.found) {
            c.result = p;
            return c.result;
        }
        // Remember the first reason: "it is here but cannot encode anything" is more useful than "not found".
        if (c.result.error.empty()) c.result = p;
    }
    if (c.result.error.empty())
        c.result.error = "no separate encoder program was found: put draft-gpl-encoder beside this program, on PATH, or "
                         "name it in " + std::string(kPathVariable);
    return c.result;
}

void setExternalEncoderPathForTests(const std::string& path) {
    Cache& c = cache();
    std::lock_guard<std::mutex> lock(c.mutex);
    c.override = path;
    c.probed = false;
    c.result = {};
}

bool externalEncoderAvailableFor(const std::string& codec) { return probeExternalEncoder().canEncode(codec); }

} // namespace qd
