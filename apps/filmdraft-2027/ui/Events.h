#pragma once
// One place that writes an event to the file, so the interface and a command-line run produce the same lines in the
// same file. The Events panel is a window on the last 200 things that happened; this is the record that outlives it.
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>

namespace fd {

inline void appendEventLine(const std::string& settingsDir, const std::string& title, const std::string& detail) {
    static const std::filesystem::path log = std::filesystem::u8path(settingsDir) / "events.log";
    static bool folderMade = false;
    if (!folderMade) {
        std::error_code ec;
        std::filesystem::create_directories(log.parent_path(), ec);
        folderMade = true;
    }
    const std::time_t t = std::time(nullptr);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", std::localtime(&t));
    std::ofstream(log, std::ios::app) << stamp << '\t' << title << '\t' << detail << '\n';
}

}  // namespace fd
