#include "qd/core/SafeFile.h"

#include <cstdint>
#include <exception>
#include <span>

#include "qcore/storage/atomic_file.hpp"
#include "qcore/storage/errors.hpp"

namespace qd {

std::filesystem::path pathFromUtf8(std::string_view utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

Result<void> writeFileAtomic(const std::string& path, const void* data, std::size_t size) {
    return writeFileAtomic(path, [&](const FileSink& sink) { return sink(data, size); });
}

Result<void> writeFileAtomic(const std::string& path, const std::function<Result<void>(const FileSink&)>& produce) {
    if (path.empty()) return makeError("cannot write: empty path");
    const auto target = pathFromUtf8(path);
    std::error_code ec;
    const auto parent = target.parent_path();
    if (!parent.empty() && !std::filesystem::is_directory(parent, ec))
        return makeError("cannot write " + path + ": the folder does not exist");
    std::string why;  // the producer's own reason, when it is the one that failed
    auto r = qcore::storage::write_file_atomic_streamed(target, [&](const qcore::storage::atomic_write_sink& append) {
        qcore::result<void> written = qcore::result<void>::ok();
        const FileSink sink = [&](const void* data, std::size_t size) -> Result<void> {
            written = append(std::span<const std::uint8_t>(static_cast<const std::uint8_t*>(data), size));
            if (!written.has_value()) return makeError(written.error().message);
            return {};
        };
        Result<void> made;
        try {
            made = produce(sink);
        } catch (const std::exception& e) {  // out of memory half way: the temp file still has to go
            made = makeError("cannot write " + path + ": " + e.what());
        }
        if (!made && written.has_value()) {
            why = made.error().message;
            return qcore::result<void>::err(qcore::error{qcore::storage::errors::kStorageIoFailed, why, "qd.safe_file"});
        }
        return written;
    });
    if (!r.has_value()) return makeError(why.empty() ? "cannot write " + path + ": " + r.error().message : why);
    return {};
}

Result<void> writeFileAtomic(const std::string& path, std::string_view text) {
    return writeFileAtomic(path, text.data(), text.size());
}

void cleanupInterruptedWrites(const std::string& directory) {
    (void)qcore::storage::cleanup_orphan_temps(pathFromUtf8(directory));
}

} // namespace qd
