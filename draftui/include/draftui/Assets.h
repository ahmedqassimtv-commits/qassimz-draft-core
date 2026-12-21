#pragma once
// DraftUI - where the interface files come from. A development build reads the loose folders beside the program; an
// installed program mounts its sealed ui.edpak (ResourcePack.h) and every read of a path under the program's folder
// comes from the pack instead, so nothing of the interface is a loose file on the user's disk. Callers keep using
// the same paths either way.
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "draftui/ResourcePack.h"

namespace draftui::assets {

// Reads under `root` now come from `pack` (opened with the program's key). Fails, and changes nothing, when the pack
// does not open. Mount once, at start, before the first read.
qd::Result<void> mount(const std::filesystem::path& pack, const std::filesystem::path& root);
void unmount();  // tests
bool mounted();

// The bytes of `path`: from the pack when one is mounted and `path` is under its root, else from disk.
std::optional<std::vector<unsigned char>> read(const std::string& path);
std::optional<std::string> readText(const std::string& path);
bool exists(const std::string& path);
// Paths of the files directly in `folder` (not in its subfolders), sorted.
std::vector<std::string> filesIn(const std::string& folder);

}  // namespace draftui::assets
