#pragma once
// Draft Core engine - crash-safe file writing.
//
// Every document the engine writes (projects, packages, recovery snapshots) goes through here. It uses the
// qcore storage protocol (merged from qassimz-core): write a uniquely named temp file beside the target, flush
// it to disk, then replace the target in one step (MoveFileExW WRITE_THROUGH on Windows, rename + directory
// fsync elsewhere), retrying briefly while antivirus holds the file. A crash or power cut at any moment
// leaves either the old file intact or the new one complete, never a half-written document.
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

#include "qd/core/Result.h"

namespace qd {

// UTF-8 path string -> filesystem path (Arabic folder names work on every platform).
std::filesystem::path pathFromUtf8(std::string_view utf8);

Result<void> writeFileAtomic(const std::string& path, const void* data, std::size_t size);
Result<void> writeFileAtomic(const std::string& path, std::string_view text);

// The same write for a document too large to hold in memory: `produce` hands the bytes over in order, and the old
// file is replaced only if it succeeds.
using FileSink = std::function<Result<void>(const void* data, std::size_t size)>;
Result<void> writeFileAtomic(const std::string& path, const std::function<Result<void>(const FileSink&)>& produce);

// Removes temp files left by a write that was interrupted (call once per folder at start-up).
void cleanupInterruptedWrites(const std::string& directory);

} // namespace qd
