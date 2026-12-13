#include "qd/core/Log.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>

namespace qd {

namespace {
std::atomic<LogLevel> g_level{LogLevel::Info};
std::mutex g_mutex;
Log::Sink g_sink;

const char* levelName(LogLevel l) {
    switch (l) {
        case LogLevel::Trace: return "TRACE";
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO ";
        case LogLevel::Warn:  return "WARN ";
        case LogLevel::Error: return "ERROR";
        case LogLevel::Fatal: return "FATAL";
    }
    return "?";
}
} // namespace

void Log::setLevel(LogLevel level) { g_level = level; }
LogLevel Log::level() { return g_level.load(); }

void Log::setSink(Sink sink) {
    std::lock_guard lock(g_mutex);
    g_sink = std::move(sink);
}

void Log::write(LogLevel level, std::string_view message) {
    std::lock_guard lock(g_mutex);
    if (g_sink) {
        g_sink(level, message);
        return;
    }
    using namespace std::chrono;
    auto ms = duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count() % 100000000;
    std::fprintf(stderr, "[%08lld][%s] %.*s\n", static_cast<long long>(ms), levelName(level),
                 static_cast<int>(message.size()), message.data());
}

} // namespace qd
