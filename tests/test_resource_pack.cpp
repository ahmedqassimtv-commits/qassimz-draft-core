// The sealed resource pack (.edpak): what goes in comes out byte for byte, and a pack that was changed in any way,
// or made with another key, is refused instead of read.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

#include "draftui/Assets.h"
#include "draftui/ResourcePack.h"

using namespace draftui;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define RPTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define RPCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
namespace fs = std::filesystem;

fs::path scratch(const char* name) {
    const fs::path d = fs::temp_directory_path() / name;
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d);
    return d;
}
void put(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}
std::string bytes(const std::vector<unsigned char>& v) { return std::string(v.begin(), v.end()); }
void flipByte(const fs::path& p, std::uintmax_t at) {
    std::fstream f(p, std::ios::in | std::ios::out | std::ios::binary);
    f.seekg(std::streamoff(at));
    char c = 0;
    f.get(c);
    f.seekp(std::streamoff(at));
    f.put(char(c ^ 0x40));
}
}  // namespace

RPTEST(resource_pack_round_trips_every_entry) {
    const fs::path d = scratch("qd_edpak_rt");
    const std::string board = R"({"w":100,"h":40,"items":[]})";
    std::string png(4096, '\0');
    for (std::size_t i = 0; i < png.size(); ++i) png[i] = char(i * 7);
    put(d / "src/boards/Main.json", board);
    put(d / "src/boards/assets/a.png", png);
    put(d / "src/fonts/Barlow-Regular.ttf", "not really a font");
    const auto key = builtInPackKey();
    RPCHECK(writeResourcePack(d / "ui.edpak",
                              {{"boards/Main.json", d / "src/boards/Main.json"},
                               {"boards/assets/a.png", d / "src/boards/assets/a.png"},
                               {"fonts/Barlow-Regular.ttf", d / "src/fonts/Barlow-Regular.ttf"}},
                              key)
                .ok());
    auto pack = ResourcePack::open(d / "ui.edpak", key);
    RPCHECK(pack.ok());
    if (!pack) return;
    RPCHECK(pack->contains("boards/Main.json") && !pack->contains("boards/Other.json"));
    RPCHECK((pack->names("boards/") == std::vector<std::string>{"boards/Main.json", "boards/assets/a.png"}));
    RPCHECK(pack->names().size() == 3);
    auto b = pack->read("boards/Main.json");
    RPCHECK(b.ok() && bytes(*b) == board);
    auto i = pack->read("boards/assets/a.png");
    RPCHECK(i.ok() && bytes(*i) == png);
    RPCHECK(!pack->read("boards/missing.json").ok());
    // Nothing of the content is readable in the file: the board's text does not appear in the pack.
    std::ifstream in(d / "ui.edpak", std::ios::binary);
    const std::string raw{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    RPCHECK(raw.find("\"items\"") == std::string::npos && raw.find("Main.json") == std::string::npos);
}

RPTEST(resource_pack_refuses_a_changed_pack_or_another_key) {
    const fs::path d = scratch("qd_edpak_tamper");
    put(d / "a.json", "first entry");
    put(d / "b.json", "second entry");
    const auto key = builtInPackKey();
    const std::vector<std::pair<std::string, fs::path>> files{{"a.json", d / "a.json"}, {"b.json", d / "b.json"}};
    RPCHECK(writeResourcePack(d / "ui.edpak", files, key).ok());
    // another key: the index does not open
    auto other = key;
    other[0] ^= 1;
    RPCHECK(!ResourcePack::open(d / "ui.edpak", other).ok());
    // one byte of the last entry changed: the pack opens, that entry is refused, the other still reads
    fs::copy_file(d / "ui.edpak", d / "entry.edpak");
    flipByte(d / "entry.edpak", fs::file_size(d / "entry.edpak") - 3);
    auto p = ResourcePack::open(d / "entry.edpak", key);
    RPCHECK(p.ok());
    if (p) {
        RPCHECK(p->read("a.json").ok());
        RPCHECK(!p->read("b.json").ok());
    }
    // one byte of the index changed: the pack does not open
    fs::copy_file(d / "ui.edpak", d / "index.edpak");
    flipByte(d / "index.edpak", 40);
    RPCHECK(!ResourcePack::open(d / "index.edpak", key).ok());
    // not a pack at all
    put(d / "plain.edpak", "hello");
    RPCHECK(!ResourcePack::open(d / "plain.edpak", key).ok());
    RPCHECK(!ResourcePack::open(d / "missing.edpak", key).ok());
    // a name used twice is refused when writing
    RPCHECK(!writeResourcePack(d / "dup.edpak", {{"a.json", d / "a.json"}, {"a.json", d / "b.json"}}, key).ok());
}

// The program mounts its pack over its own folder: the same paths it used for the loose files now read from the
// pack, and a path outside the folder still reads from disk.
RPTEST(resource_pack_mounted_over_the_program_folder) {
    const fs::path d = scratch("qd_edpak_mount");
    put(d / "src/boards/Main.json", "board");
    put(d / "src/boards/assets/x.png", "png");
    put(d / "src/fonts/A.ttf", "font a");
    put(d / "outside.txt", "on disk");
    RPCHECK(writeResourcePack(d / "app/ui.edpak",
                              {{"boards/Main.json", d / "src/boards/Main.json"},
                               {"boards/assets/x.png", d / "src/boards/assets/x.png"},
                               {"fonts/A.ttf", d / "src/fonts/A.ttf"}},
                              builtInPackKey())
                .ok());
    const std::string app = (d / "app").generic_string();
    // nothing mounted: the program folder has no loose files, so nothing reads
    assets::unmount();
    RPCHECK(!assets::exists(app + "/boards/Main.json"));
    RPCHECK(assets::mount(d / "app/ui.edpak", d / "app").ok() && assets::mounted());
    RPCHECK(assets::readText(app + "/boards/Main.json").value_or("") == "board");
    RPCHECK(assets::exists(app + "/boards/assets/x.png") && !assets::exists(app + "/boards/None.json"));
    RPCHECK((assets::filesIn(app + "/boards") == std::vector<std::string>{app + "/boards/Main.json"}));
    RPCHECK((assets::filesIn(app + "/fonts") == std::vector<std::string>{app + "/fonts/A.ttf"}));
    RPCHECK(assets::readText((d / "outside.txt").generic_string()).value_or("") == "on disk");
    // a damaged pack does not mount, and the mount in place stays
    put(d / "bad.edpak", "EDPK garbage");
    RPCHECK(!assets::mount(d / "bad.edpak", d / "app").ok());
    RPCHECK(assets::readText(app + "/boards/Main.json").value_or("") == "board");
    assets::unmount();
    RPCHECK(!assets::mounted());
}
