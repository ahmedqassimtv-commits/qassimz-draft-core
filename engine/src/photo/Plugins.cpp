// Draft Core engine - what a plug-in file says of itself (see Plugins.h). The description lies in the file's resources, in
// a list of properties each with a four-letter key; Windows programs write those letters back to front.
#include "qd/photo/Plugins.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#endif

namespace qd::photo {
namespace {
constexpr std::uint32_t key(const char (&s)[5]) { return static_cast<std::uint32_t>(s[0]) << 24 | static_cast<std::uint32_t>(s[1]) << 16 | static_cast<std::uint32_t>(s[2]) << 8 | static_cast<std::uint32_t>(s[3]); }

// Numbers of a file whose end is never read over: out of it everything is nought.
struct Bytes {
    std::span<const std::uint8_t> all;
    std::uint32_t u16(std::size_t at) const { return at < all.size() && all.size() - at >= 2 ? static_cast<std::uint32_t>(all[at] | all[at + 1] << 8) : 0; }
    std::uint32_t u32(std::size_t at) const { return u16(at) | u16(at + 2) << 16; }
    Bytes part(std::size_t at, std::size_t n) const { return at <= all.size() && n <= all.size() - at ? Bytes{all.subspan(at, n)} : Bytes{}; }
    std::string words(std::size_t at) const { std::string s; for (; at < all.size() && all[at] && s.size() < 512; ++at) s += static_cast<char>(all[at]); return s; }
    std::string counted(std::size_t at) const { std::string s; if (at < all.size()) for (std::size_t n = all[at], i = at + 1; n && i < all.size(); --n, ++i) if (all[i]) s += static_cast<char>(all[i]); return s; }
};
// The old one-byte letters of Western Windows, as UTF-8.
std::string utf8(std::string_view s) {
    const auto first = s.find_first_not_of(" \t"), last = s.find_last_not_of(" \t");
    std::string out;
    if (first == std::string_view::npos) return out;
    for (const char c : s.substr(first, last - first + 1)) {
        const auto u = static_cast<unsigned char>(c);
        if (u == 0x85) out += "...";
        else if (u == 0x99) out += "\u2122";
        else if (u < 0x80) out += c;
        else { out += static_cast<char>(0xC0 | u >> 6); out += static_cast<char>(0x80 | (u & 0x3F)); }
    }
    return out;
}
struct Section { std::uint32_t at = 0, size = 0, raw = 0, rawSize = 0; };
struct Module {
    Bytes file;
    std::uint32_t machine = 0, resources = 0;
    std::vector<Section> sections;
    std::optional<std::size_t> place(std::uint32_t address) const {
        for (const Section& s : sections) if (address >= s.at && address - s.at < std::max(s.size, s.rawSize)) return address - s.at < s.rawSize ? std::optional(static_cast<std::size_t>(s.raw) + (address - s.at)) : std::nullopt;
        return std::nullopt;
    }
};
std::optional<Module> moduleOf(std::span<const std::uint8_t> file) {
    Module m{{file}, 0, 0, {}};
    const Bytes& f = m.file;
    const std::size_t head = f.u32(0x3C);
    if (f.u16(0) != 0x5A4D || f.u32(head) != 0x4550) return std::nullopt;
    m.machine = f.u16(head + 4);
    const std::uint32_t count = f.u16(head + 6), optional = f.u16(head + 20), kind = f.u16(head + 24);
    if (kind != 0x10B && kind != 0x20B) return std::nullopt;
    m.resources = f.u32(head + 24 + (kind == 0x20B ? 112 : 96) + 16);  // the third of the directories
    for (std::uint32_t i = 0; i < std::min(count, 96u); ++i) { const std::size_t at = head + 24 + optional + i * 40ull; m.sections.push_back({f.u32(at + 12), f.u32(at + 8), f.u32(at + 20), f.u32(at + 16)}); }
    return m;
}
// Every resource of one kind, whatever its name and language.
std::vector<Bytes> resourcesOf(const Module& m, std::string_view kind) {
    std::vector<Bytes> out;
    const auto root = m.resources ? m.place(m.resources) : std::nullopt;
    if (!root) return out;
    const Bytes& f = m.file;
    const auto each = [&](std::size_t dir, auto&& go) { const std::uint32_t n = std::min(f.u16(dir + 12) + f.u16(dir + 14), 4096u); for (std::uint32_t i = 0; i < n; ++i) go(f.u32(dir + 16 + i * 8ull), f.u32(dir + 20 + i * 8ull)); };
    const auto called = [&](std::uint32_t name) {  // two bytes a letter, how many there are before them
        if (!(name >> 31)) return false;
        const std::size_t at = *root + (name & 0x7FFFFFFF);
        if (f.u16(at) != kind.size()) return false;
        for (std::size_t i = 0; i < kind.size(); ++i) if (std::toupper(static_cast<int>(f.u16(at + 2 + i * 2) & 0x7F)) != std::toupper(static_cast<unsigned char>(kind[i]))) return false;
        return true;
    };
    each(*root, [&](std::uint32_t name, std::uint32_t names) {
        if (!called(name) || !(names >> 31)) return;
        each(*root + (names & 0x7FFFFFFF), [&](std::uint32_t, std::uint32_t languages) {
            if (!(languages >> 31)) return;
            bool one = false;
            each(*root + (languages & 0x7FFFFFFF), [&](std::uint32_t, std::uint32_t leaf) {
                if (one || leaf >> 31 || out.size() >= 1024) return;
                if (const auto at = m.place(f.u32(*root + leaf))) if (const Bytes b = f.part(*at, f.u32(*root + leaf + 4)); !b.all.empty()) { out.push_back(b); one = true; }
            });
        });
    });
    return out;
}
// Seven times four numbers. Some tools wrote a number above 127 as the letters "/x" and its digits.
bool casesOf(const Bytes& b, std::array<std::uint8_t, 28>& out) {
    std::size_t at = 0;
    for (std::uint8_t& v : out) {
        if (at >= b.all.size()) return false;
        if (b.all[at] == '/' && at + 2 < b.all.size() && b.all[at + 1] == 'x') {
            unsigned n = 0;
            for (at += 2; at < b.all.size() && std::isxdigit(b.all[at]); ++at) n = n * 16 + static_cast<unsigned>(std::isdigit(b.all[at]) ? b.all[at] - '0' : std::toupper(b.all[at]) - 'A' + 10);
            v = static_cast<std::uint8_t>(n);
        } else v = b.all[at++];
    }
    return true;
}
std::optional<FilterPlugin> described(const Bytes& b, std::uint32_t machine) {
    FilterPlugin p;
    std::uint32_t kind = 0;
    std::string x64, x86, arm;
    std::size_t at = 10;  // a number that is always one, the version, how many there are
    for (std::uint32_t i = 0, n = std::min(b.u32(6), 256u); i < n && at + 16 <= b.all.size(); ++i) {
        const std::uint32_t maker = b.u32(at), name = b.u32(at + 4), size = b.u32(at + 12);
        const Bytes v = b.part(at + 16, size);
        if (v.all.size() != size) break;
        if (maker == key("8BIM")) {
            if (name == key("kind")) kind = v.u32(0);
            else if (name == key("name")) p.name = utf8(v.counted(0));
            else if (name == key("catg")) p.category = utf8(v.counted(0));
            else if (name == key("8664")) x64 = v.words(0);
            else if (name == key("wx86")) x86 = v.words(0);
            else if (name == key("wa64")) arm = v.words(0);
            else if (name == key("vers")) { if (v.u32(0) >> 16 > 4) p.why = "It was made for a newer Photoshop than any that is known here"; }
            else if (name == key("mode")) { if (!v.all.empty() && !(v.all[0] & 0x10)) p.why = "It takes no RGB pictures"; }
            else if (name == key("fici")) p.told = casesOf(v, p.takes);
        }
        at += 16 + (static_cast<std::size_t>(size) + 3) / 4 * 4;
    }
    if (kind != key("8BFM") || p.name.empty() || p.category.starts_with("**Hidden")) return std::nullopt;
    p.entry = machine == 0x8664 ? x64 : machine == 0xAA64 ? arm : x86;
    if (p.category.empty()) p.category = "Other";
    if (machine == 0x14C) p.why = "It is a 32-bit plug-in, and this program is 64-bit: ask its maker for the 64-bit one";
    else if (machine != 0x8664) p.why = "It was made for another kind of processor";
    else if (p.entry.empty()) p.why = "The file does not say where it starts";
    return p;
}
std::string textOf(const std::filesystem::path& p) { const auto u = p.u8string(); return {u.begin(), u.end()}; }
}  // namespace

Result<std::vector<FilterPlugin>> readFilterPlugins(std::span<const std::uint8_t> file, const std::string& path) {
    const auto m = moduleOf(file);
    if (!m) return makeError("this is not a Windows program file");
    std::vector<FilterPlugin> all;
    for (const Bytes& b : resourcesOf(*m, "PIPL")) if (auto p = described(b, m->machine)) { p->path = path; all.push_back(std::move(*p)); }
    return all;
}
std::vector<FilterPlugin> findFilterPlugins(const std::vector<std::string>& folders) {
    namespace fs = std::filesystem;
    std::vector<FilterPlugin> all;
    std::vector<std::string> seen;
    for (const std::string& folder : folders) {
        std::error_code e;
        const fs::path root(std::u8string(folder.begin(), folder.end()));
        if (folder.empty() || !fs::is_directory(root, e)) continue;
        for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, e); !e && it != fs::recursive_directory_iterator(); it.increment(e)) {
            std::error_code own;
            const std::string name = textOf(it->path().filename());
            if (name.starts_with('~')) { if (it->is_directory(own)) it.disable_recursion_pending(); continue; }
            std::string end = textOf(it->path().extension());
            std::ranges::transform(end, end.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (end != ".8bf" || !it->is_regular_file(own) || it->file_size(own) > (512u << 20)) continue;
            std::string path = textOf(it->path());
            if (std::ranges::find(seen, path) != seen.end()) continue;
            std::ifstream in(it->path(), std::ios::binary);
            const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (auto r = readFilterPlugins(bytes, path)) std::ranges::move(*r, std::back_inserter(all));
            seen.push_back(std::move(path));
        }
    }
    std::ranges::stable_sort(all, [](const FilterPlugin& a, const FilterPlugin& b) { return std::tie(a.category, a.name) < std::tie(b.category, b.name); });
    return all;
}
std::vector<std::string> pluginFolders() {
    std::vector<std::string> out;
#ifdef _WIN32
    std::array<wchar_t, 32768> own{};
    const DWORD n = GetModuleFileNameW(nullptr, own.data(), static_cast<DWORD>(own.size()));
    std::vector<std::filesystem::path> all{std::filesystem::path(std::wstring(own.data(), n)).parent_path() / L"Plug-ins"};
    const auto known = [&](REFKNOWNFOLDERID id, const wchar_t* under) { PWSTR p = nullptr; if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) all.push_back(std::filesystem::path(p) / under); CoTaskMemFree(p); };
    known(FOLDERID_RoamingAppData, L"EffectDraft\\Plug-ins");
    known(FOLDERID_ProgramFilesCommon, L"Adobe\\Plug-Ins\\CC");
    std::error_code e;
    for (const std::filesystem::path& p : all) if (std::filesystem::is_directory(p, e)) out.push_back(textOf(p));
#endif
    return out;
}

int pluginCase(const FilterPlugin& p, bool clear, bool selected) {
    const auto can = [&](int kind) { const std::size_t at = static_cast<std::size_t>(kind - 1) * 4; return p.takes[at] != 0 && p.takes[at + 1] != 0; };
    const int with = selected ? 1 : 0;
    if (!p.told) return clear ? 6 + with : 1 + with;  // from before there were layers: it sees the colours, and what is clear stays so
    for (const int kind : {4, 6}) if (can(kind + with)) return kind + with;  // a layer, with what is clear in it to change or to keep
    if (can(1 + with)) return 1 + with;
    if (selected) for (const int kind : {4, 6, 1}) if (can(kind)) return kind;  // it knows no selection: that is kept to here
    return 0;
}

}  // namespace qd::photo
