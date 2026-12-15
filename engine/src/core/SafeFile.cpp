#include "qd/core/SafeFile.h"

#include <cstdint>
#include <span>

#include "qcore/storage/atomic_file.hpp"

namespace qd {

std::filesystem::path pathFromUtf8(std::string_view utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

Result<void> writeFileAtomic(const std::string& path, const void* data, std::size_t size) {
    if (path.empty()) return makeError("cannot write: empty path");
    const auto target = pathFromUtf8(path);
    std::error_code ec;
    const auto parent = target.parent_path();
    if (!parent.empty() && !std::filesystem::is_directory(parent, ec))
        return makeError("cannot write " + path + ": the folder does not exist");
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    auto r = qcore::storage::write_file_atomic(target, std::span<const std::uint8_t>(bytes, size));
    if (!r.has_value()) return makeError("cannot write " + path + ": " + r.error().message);
    return {};
}

Result<void> writeFileAtomic(const std::string& path, std::string_view text) {
    return writeFileAtomic(path, text.data(), text.size());
}

void cleanupInterruptedWrites(const std::string& directory) {
    (void)qcore::storage::cleanup_orphan_temps(pathFromUtf8(directory));
}

} // namespace qd
