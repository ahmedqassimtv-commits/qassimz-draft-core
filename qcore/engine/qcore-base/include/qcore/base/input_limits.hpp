#pragma once
// qcore::base - how much of a file the program will read, in one place.
//
// Every door that turns a file the user chose (or a file another program wrote) into memory asks this header first:
// the interchange importers, the interface's asset reader, the XML parser and the media reader. One policy, so a
// limit cannot be tightened in one door and forgotten in another, and one message, so a refusal names the file, the
// limit and the size that was refused.
//
// The numbers are the largest input each kind of file can legitimately be, not the largest the code could survive:
//   - an interchange file (FCP7 XML, FCPXML, EDL, OTIO JSON): a three-hour feature's FCPXML is a few tens of
//     megabytes, so 128 MiB leaves room for an unusually large one and still refuses a file that is not an edit.
//   - an interface asset (menu, theme, board, string table): kilobytes, so 16 MiB is generous.
//   - the shape of an XML document: 512 deep and four million elements. A real FCPXML nests about twenty deep.
//   - a media probe: 32 MiB of the file and five seconds of stream analysis.
//
// A file over a limit is refused whole. Nothing is read partially and nothing is truncated: half an edit, or half a
// menu, is a worse answer than a refusal that says why.
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <string>
#include <string_view>

namespace qcore::base {

inline constexpr std::size_t kMaxInterchangeBytes = std::size_t(128) * 1024 * 1024;
inline constexpr std::size_t kMaxAssetBytes = std::size_t(16) * 1024 * 1024;
inline constexpr int kMaxXmlDepth = 512;
inline constexpr std::size_t kMaxXmlElements = 4000000;
inline constexpr int kMaxMediaProbeBytes = 32 * 1024 * 1024;
inline constexpr std::int64_t kMaxMediaAnalyzeMicroseconds = 5000000;

// The refusal every door gives: the file, the limit and the size, so the person can see which of the two is wrong.
inline std::string input_too_large(const std::string& path, std::size_t limit, std::uintmax_t size) {
    return path + " is " + std::to_string(size) + " bytes; the largest input this program reads is " +
           std::to_string(limit) + " bytes";
}

// The whole of `path` into `out`, or false with `error` set and `out` untouched. The size comes from the file itself
// before anything is allocated, so an oversized file costs one open, not its own size in memory.
inline bool read_file_whole(const std::string& path, std::size_t limit, std::string& out, std::string& error) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        error = "cannot open " + path;
        return false;
    }
    const std::streamoff end = in.tellg();
    if (end < 0) {
        error = "cannot read " + path;
        return false;
    }
    const auto size = static_cast<std::uintmax_t>(end);
    if (size > limit) {
        error = input_too_large(path, limit, size);
        return false;
    }
    std::string bytes;
    bytes.resize(static_cast<std::size_t>(size));
    in.seekg(0);
    if (!bytes.empty() && !in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) {
        error = "short read on " + path;
        return false;
    }
    out.swap(bytes);
    return true;
}

// True when `path` names a file on this machine. False for anything carrying a scheme, which is what ffmpeg would
// read as a URL: a clip path written by another program must not make this one fetch the network. A single letter
// before the colon is a Windows drive, and a colon anywhere later is part of the name.
inline bool is_local_path(std::string_view path) {
    const auto colon = path.find(':');
    if (colon == std::string_view::npos || colon == 1) return true;
    for (const char c : path.substr(0, colon)) {
        const auto u = static_cast<unsigned char>(c);
        if (!(std::isalnum(u) || c == '+' || c == '.' || c == '-')) return true;
    }
    return path.substr(0, colon) == "file";
}

}  // namespace qcore::base
