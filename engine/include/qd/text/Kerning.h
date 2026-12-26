// Draft Core engine (EffectDraft) - kerning between single letters, as a setting keeps it: "3:-40;7:25" - after the fourth
// letter 40 thousandths of the size less. Header only: the interface reads and writes it too.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace qd::text {
inline std::vector<std::pair<std::size_t, float>> kernFrom(const std::string& written) {
    std::vector<std::pair<std::size_t, float>> out;
    for (const char* at = written.c_str(); *at;) {
        char* end = nullptr;
        const unsigned long long i = std::strtoull(at, &end, 10);
        if (end == at || *end != ':') break;
        at = end + 1;
        const float v = std::strtof(at, &end);
        if (end == at || !std::isfinite(v)) break;
        if (v != 0) out.emplace_back(std::size_t(i), std::clamp(v, -1000.0f, 10000.0f));
        at = *end == ';' ? end + 1 : end;
    }
    return out;
}

inline std::string kernText(const std::vector<std::pair<std::size_t, float>>& kern) {
    std::string out;
    for (const auto& [i, v] : kern)
        if (v != 0) {
            char s[64];
            std::snprintf(s, sizeof s, "%s%llu:%g", out.empty() ? "" : ";", static_cast<unsigned long long>(i), double(v));
            out += s;
        }
    return out;
}
}  // namespace qd::text
