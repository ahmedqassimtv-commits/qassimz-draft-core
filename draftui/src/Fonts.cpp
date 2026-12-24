// DraftUI - the font families in a fonts folder, read from the files themselves (the OpenType 'name' table), so
// the Preferences can offer every font the program ships, and any font an update adds, by its real family name.
#include "draftui/Canvas.h"
#include "draftui/Tokens.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace draftui {
namespace {

std::uint16_t be16(const std::vector<unsigned char>& b, std::size_t at) {
    return at + 2 <= b.size() ? std::uint16_t((b[at] << 8) | b[at + 1]) : 0;
}
std::uint32_t be32(const std::vector<unsigned char>& b, std::size_t at) {
    return at + 4 <= b.size() ? (std::uint32_t(be16(b, at)) << 16) | be16(b, at + 2) : 0;
}

// UTF-16BE (Windows platform names) to UTF-8.
std::string utf16beToUtf8(const std::vector<unsigned char>& b, std::size_t at, std::size_t len) {
    std::string out;
    for (std::size_t i = 0; i + 1 < len && at + i + 1 < b.size(); i += 2) {
        std::uint32_t c = be16(b, at + i);
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < len) {
            const std::uint32_t lo = be16(b, at + i + 2);
            c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
            i += 2;
        }
        if (c < 0x80) out += char(c);
        else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
        else { out += char(0xF0 | (c >> 18)); out += char(0x80 | ((c >> 12) & 0x3F)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
    }
    return out;
}

// The family name of one font file: name ID 16 (typographic family) if present, else 1 (family). Windows (3, 1 or
// 3, 10) English names first, then Macintosh Roman (1, 0) names.
std::optional<std::string> familyOf(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    const std::vector<unsigned char> b{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const std::uint32_t tag = be32(b, 0);
    if (tag != 0x00010000 && tag != 0x4F54544F /* OTTO */ && tag != 0x74727565 /* true */) return std::nullopt;
    const std::uint16_t tables = be16(b, 4);
    std::size_t nameAt = 0;
    for (std::uint16_t i = 0; i < tables; ++i) {
        const std::size_t rec = 12 + std::size_t(i) * 16;
        if (be32(b, rec) == 0x6E616D65 /* name */) nameAt = be32(b, rec + 8);
    }
    if (nameAt == 0 || nameAt + 6 > b.size()) return std::nullopt;
    const std::uint16_t count = be16(b, nameAt + 2);
    const std::size_t strings = nameAt + be16(b, nameAt + 4);
    std::optional<std::string> best[2];  // [0] typographic family, [1] family
    for (std::uint16_t i = 0; i < count; ++i) {
        const std::size_t r = nameAt + 6 + std::size_t(i) * 12;
        if (r + 12 > b.size()) break;
        const std::uint16_t platform = be16(b, r), encoding = be16(b, r + 2), language = be16(b, r + 4), id = be16(b, r + 6);
        const std::size_t len = be16(b, r + 8), off = strings + be16(b, r + 10);
        if ((id != 16 && id != 1) || off + len > b.size()) continue;
        std::optional<std::string> s;
        if (platform == 3 && (encoding == 1 || encoding == 10) && (language & 0xFF) == 0x09) s = utf16beToUtf8(b, off, len);
        else if (platform == 1 && encoding == 0) s = std::string(b.begin() + std::ptrdiff_t(off), b.begin() + std::ptrdiff_t(off + len));
        auto& slot = best[id == 16 ? 0 : 1];
        if (s && !s->empty() && (!slot || platform == 3)) slot = s;
    }
    if (best[0]) return best[0];
    return best[1];
}

}  // namespace

std::vector<std::string> fontFamiliesIn(const std::string& folder) {
    namespace fs = std::filesystem;
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(fs::path(std::u8string(reinterpret_cast<const char8_t*>(folder.data()), folder.size())), ec)) {
        auto ext = e.path().extension().string();
        std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (ext != ".ttf" && ext != ".otf") continue;
        if (auto f = familyOf(e.path())) out.push_back(std::move(*f));
    }
    std::ranges::sort(out);
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool readsFromRight(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) return false;
        const int more = (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : 0;
        if (i + std::size_t(more) >= s.size()) return false;
        unsigned cp = more == 1 ? c & 0x1F : more == 2 ? c & 0x0F : more == 3 ? c & 0x07 : c;
        for (int k = 1; k <= more; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + std::size_t(k)]) & 0x3F);
        i += std::size_t(more) + 1;
        const bool digit = (cp >= 0x0660 && cp <= 0x0669) || (cp >= 0x06F0 && cp <= 0x06F9);
        const bool sign = cp == 0x060C || cp == 0x061B || cp == 0x061F;
        if (!digit && !sign && ((cp >= 0x0590 && cp <= 0x08FF) || (cp >= 0xFB1D && cp <= 0xFEFC))) return true;
        if (cp >= 0x00C0 && cp < 0x0590) return false;  // Latin with marks, Greek, Cyrillic
    }
    return false;
}

}  // namespace draftui
