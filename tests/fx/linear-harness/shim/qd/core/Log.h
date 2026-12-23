// Local harness only (not part of the repository): the real qd/core/Log.h needs <format>, which the compiler
// available here (GCC 12 / jammy) does not ship. The sources this harness builds include Log.h but do not log
// through it, so this stand-in changes nothing they do.
#pragma once
#include <functional>
#include <string>
#include <string_view>
namespace qd {
enum class LogLevel { Trace, Debug, Info, Warn, Error, Fatal };
class Log {
public:
    using Sink = std::function<void(LogLevel, std::string_view)>;
    static void setLevel(LogLevel) {}
    static LogLevel level() { return LogLevel::Warn; }
    static void setSink(Sink) {}
    static void write(LogLevel, std::string_view) {}
    template <typename... Args>
    static void log(LogLevel, const char*, Args&&...) {}
};
}  // namespace qd
