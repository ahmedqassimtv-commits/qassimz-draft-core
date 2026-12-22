#pragma once
// DraftUI - the interface resources of a program packed into one sealed file (owner, 20 Dec 2026: "like Adobe").
//
// An installed program carries its boards, menus, design tokens, icons and fonts inside one `.edpak` file instead of
// as loose files anyone can open. Every entry, and the index of names, is encrypted and authenticated with
// XChaCha20-Poly1305 (libsodium) under a key built into the program. A pack that was changed by one byte, an entry
// that was swapped for another under its name, or a pack made with another key, does not open: the program refuses
// it rather than drawing something it did not ship.
//
// File layout (version 1, integers little-endian):
//   "EDPK" | u32 version | 24-byte index nonce | u32 index length | index ciphertext (AD = the first 8 bytes)
//   then per entry: 24-byte nonce | ciphertext (AD = the entry's name)
// The index, once opened, is lines of "name\toffset\tlength\n", offsets from the end of the index.
//
// Development builds read the loose folders as before; a release build reads the pack. Licence texts that must stay
// readable (OFL, LGPL, GPL) are installed beside the pack, not only inside it.
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "qd/core/Result.h"

namespace draftui {

class ResourcePack {
public:
    using Key = std::array<unsigned char, 32>;

    // Opens and checks the index. Fails on a wrong key, a changed byte in the index, or a file that is not a pack.
    static qd::Result<ResourcePack> open(const std::filesystem::path& file, const Key& key);

    bool contains(std::string_view name) const;
    // Entry names, sorted; with a prefix, only those under it ("boards/").
    std::vector<std::string> names(std::string_view prefix = {}) const;
    // The entry's bytes. Fails when the entry is missing, or its bytes or its name were changed.
    qd::Result<std::vector<unsigned char>> read(std::string_view name) const;

private:
    struct Entry {
        std::uint64_t offset = 0, length = 0;
    };
    std::filesystem::path m_file;
    Key m_key{};
    std::uint64_t m_dataStart = 0;
    std::map<std::string, Entry, std::less<>> m_entries;
};

// Writes a pack of `files`: (entry name, file on disk). Names use '/' and are unique.
qd::Result<void> writeResourcePack(const std::filesystem::path& out,
                                   const std::vector<std::pair<std::string, std::filesystem::path>>& files,
                                   const ResourcePack::Key& key);

// The key this build was made with (release builds take it from the build's secret; others use a development key).
ResourcePack::Key builtInPackKey();

}  // namespace draftui
