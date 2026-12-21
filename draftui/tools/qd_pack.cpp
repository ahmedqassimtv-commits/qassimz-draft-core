// qd-pack: seals a program's interface folders into one .edpak (see draftui/ResourcePack.h).
//   qd-pack <out.edpak> <name=folder> [<name=folder> ...]
// Every file under each folder becomes the entry "<name>/<path under the folder>", with the key this build was
// made with. Used by the install step of a release; a development build keeps reading the loose folders.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "draftui/ResourcePack.h"

int main(int argc, char** argv) {
    namespace fs = std::filesystem;
    if (argc < 3) {
        std::fprintf(stderr, "usage: qd-pack <out.edpak> <name=folder>...\n");
        return 2;
    }
    std::vector<std::pair<std::string, fs::path>> files;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto eq = arg.find('=');
        if (eq == std::string::npos) {
            std::fprintf(stderr, "qd-pack: '%s' is not name=folder\n", argv[i]);
            return 2;
        }
        const std::string name = arg.substr(0, eq);
        const fs::path root = arg.substr(eq + 1);
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (!it->is_regular_file()) continue;
            files.emplace_back(name + "/" + fs::relative(it->path(), root).generic_string(), it->path());
        }
        if (ec) {
            std::fprintf(stderr, "qd-pack: cannot read %s: %s\n", root.string().c_str(), ec.message().c_str());
            return 1;
        }
    }
    std::sort(files.begin(), files.end());
    if (auto r = draftui::writeResourcePack(argv[1], files, draftui::builtInPackKey()); !r) {
        std::fprintf(stderr, "qd-pack: %s\n", r.error().message.c_str());
        return 1;
    }
    std::printf("qd-pack: %zu entries into %s\n", files.size(), argv[1]);
    return 0;
}
