// DraftUI - interface files from the sealed pack or from disk (see Assets.h).
#include "draftui/Assets.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <memory>

#include "qcore/base/input_limits.hpp"

namespace draftui::assets {
namespace {
namespace fs = std::filesystem;

struct Mount {
    ResourcePack pack;
    fs::path root;
};
std::unique_ptr<Mount>& current() {
    static std::unique_ptr<Mount> m;
    return m;
}

fs::path u8(const std::string& s) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size())); }

// The pack entry name for `path`, when one is mounted and `path` is under its root.
std::optional<std::string> entryOf(const std::string& path) {
    const auto& m = current();
    if (!m) return std::nullopt;
    const fs::path rel = u8(path).lexically_normal().lexically_relative(m->root);
    if (rel.empty() || rel.native().starts_with(fs::path("..").native())) return std::nullopt;
    const auto s = rel.generic_u8string();
    return std::string(s.begin(), s.end());
}

}  // namespace

qd::Result<void> mount(const fs::path& pack, const fs::path& root) {
    auto p = ResourcePack::open(pack, builtInPackKey());
    if (!p) return qd::makeError(p.error().message);
    current() = std::make_unique<Mount>(Mount{std::move(p.value()), root.lexically_normal()});
    return {};
}

void unmount() { current().reset(); }
bool mounted() { return current() != nullptr; }

std::optional<std::vector<unsigned char>> read(const std::string& path) {
    if (const auto e = entryOf(path)) {
        auto r = current()->pack.read(*e);
        if (!r) return std::nullopt;
        if (r.value().size() > qcore::base::kMaxAssetBytes) return std::nullopt;
        return std::move(r.value());
    }
    // An interface file over the limit reads as missing rather than as a partial file: a menu or a theme cut in half
    // draws something nobody designed, which is worse than the caller falling back to its built-in copy.
    std::string bytes, error;
    if (!qcore::base::read_file_whole(path, qcore::base::kMaxAssetBytes, bytes, error)) return std::nullopt;
    return std::vector<unsigned char>(bytes.begin(), bytes.end());
}

std::optional<std::string> readText(const std::string& path) {
    auto b = read(path);
    if (!b) return std::nullopt;
    return std::string(b->begin(), b->end());
}

bool exists(const std::string& path) {
    if (const auto e = entryOf(path)) return current()->pack.contains(*e);
    std::error_code ec;
    return fs::is_regular_file(u8(path), ec);
}

std::vector<std::string> filesIn(const std::string& folder) {
    std::vector<std::string> out;
    if (const auto e = entryOf(folder + "/x")) {
        const std::string prefix = e->substr(0, e->size() - 1);  // "<folder>/"
        for (const auto& n : current()->pack.names(prefix))
            if (n.find('/', prefix.size()) == std::string::npos) out.push_back(folder + "/" + n.substr(prefix.size()));
        return out;
    }
    std::error_code ec;
    for (const auto& f : fs::directory_iterator(u8(folder), ec))
        if (f.is_regular_file()) {
            const auto s = f.path().generic_u8string();
            out.emplace_back(s.begin(), s.end());
        }
    std::ranges::sort(out);
    return out;
}

}  // namespace draftui::assets
