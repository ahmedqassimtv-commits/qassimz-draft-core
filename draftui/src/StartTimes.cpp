// DraftUI - how long the stages of a start took, from one start to the next (StartProgress.h).
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

#include "draftui/StartProgress.h"
#include "qd/core/Json.h"

namespace start {

std::map<std::string, double> readTimes(const std::filesystem::path& file) {
    std::map<std::string, double> known;
    std::ifstream in(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (const auto j = qd::Json::parse(text); j && j.value().isObject())
        for (const auto& [id, v] : j.value().asObject()) known[id] = v.asNumber(-1);
    return known;
}

void writeTimes(const std::filesystem::path& file, const std::map<std::string, double>& took) {
    qd::Json j = qd::Json::object();
    for (const auto& [id, seconds] : took) j[id] = seconds;
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream(file, std::ios::binary) << j.dump(1);
}

}  // namespace start
