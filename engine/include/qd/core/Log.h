#pragma once
// Draft Core engine (EffectDraft Suite) - lightweight thread-safe logging
#include <format>
#include <string>
#include <string_view>
#include <functional>

namespace qd {

enum class LogLevel { Trace, Debug, Info, Warn, Error, Fatal };

class Log {
public:
    using Sink = std::function<void(LogLevel, std::string_view)>;

    static void setLevel(LogLevel level);
    static LogLevel level();
    // Replace the default (stderr) sink, e.g. to forward into a UI console.
    static void setSink(Sink sink);
    static void write(LogLevel level, std::string_view message);

    template <typename... Args>
    static void log(LogLevel lvl, std::format_string<Args...> fmt, Args&&... args) {
        if (lvl < level()) return;
        write(lvl, std::format(fmt, std::forward<Args>(args)...));
    }
};

} // namespace qd

#define QD_TRACE(...) ::qd::Log::log(::qd::LogLevel::Trace, __VA_ARGS__)
#define QD_DEBUG(...) ::qd::Log::log(::qd::LogLevel::Debug, __VA_ARGS__)
#define QD_INFO(...)  ::qd::Log::log(::qd::LogLevel::Info,  __VA_ARGS__)
#define QD_WARN(...)  ::qd::Log::log(::qd::LogLevel::Warn,  __VA_ARGS__)
#define QD_ERROR(...) ::qd::Log::log(::qd::LogLevel::Error, __VA_ARGS__)
