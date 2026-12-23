// Reading a project package (.qdmovie and the other Draft documents) that someone else made: every length in
// the file is checked before it is used, a compressed entry cannot ask for more memory than its bytes can hold,
// and a damaged entry is refused by its checksum. Each test edits a real package the engine wrote.
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include "qd/project/Package.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define PKTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define PKCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
namespace fs = std::filesystem;

std::string tempPath(const char* name) { return (fs::temp_directory_path() / name).string(); }

std::vector<uint8_t> load(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}
void store(const std::string& path, const std::vector<uint8_t>& b) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
}
uint32_t get32(const std::vector<uint8_t>& b, size_t p) {
    return b[p] | (b[p + 1] << 8) | (b[p + 2] << 16) | (uint32_t(b[p + 3]) << 24);
}
void put16(std::vector<uint8_t>& b, size_t p, uint16_t v) { b[p] = uint8_t(v); b[p + 1] = uint8_t(v >> 8); }
void put32(std::vector<uint8_t>& b, size_t p, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[p + size_t(i)] = uint8_t(v >> (8 * i));
}
// Offset of the central directory record of entry `index` (0-based).
size_t centralRecord(const std::vector<uint8_t>& b, int index) {
    size_t eocd = b.size() - 22;
    while (get32(b, eocd) != 0x06054b50) --eocd;
    size_t p = get32(b, eocd + 16);
    for (int i = 0; i < index; ++i)
        p += 46 + (b[p + 28] | (b[p + 29] << 8)) + (b[p + 30] | (b[p + 31] << 8)) + (b[p + 32] | (b[p + 33] << 8));
    return p;
}

// A package of two entries: "stored.txt" kept as is, then "packed.txt" compressed.
std::vector<uint8_t> samplePackage(const std::string& path) {
    ZipArchive zip;
    zip.add("stored.txt", std::string("plain text kept as it is"), false);
    zip.add("packed.txt", std::string(4000, 'x'), true);
    (void)zip.write(path);
    return load(path);
}
} // namespace

PKTEST(package_reader_reads_what_it_wrote) {
    const std::string path = tempPath("qd_pkg_ok.zip");
    samplePackage(path);
    auto zip = ZipArchive::read(path);
    PKCHECK(zip.ok());
    if (!zip) return;
    const auto* packed = zip.value().find("packed.txt");
    PKCHECK(packed && packed->size() == 4000 && (*packed)[3999] == 'x');
    fs::remove(path);
}

PKTEST(package_reader_refuses_a_name_longer_than_the_file) {
    // The last directory record says its name is 65535 bytes long; the file ends long before that.
    const std::string path = tempPath("qd_pkg_name.zip");
    auto b = samplePackage(path);
    put16(b, centralRecord(b, 1) + 28, 0xFFFF);
    store(path, b);
    auto zip = ZipArchive::read(path);
    PKCHECK(!zip.ok());
    if (!zip) PKCHECK(zip.error().message == "corrupt package directory");
    fs::remove(path);
}

PKTEST(package_reader_refuses_an_impossible_uncompressed_size) {
    // A few bytes of compressed data that claim to unpack to 3 GiB: refused before any memory is set aside.
    const std::string path = tempPath("qd_pkg_bomb.zip");
    auto b = samplePackage(path);
    put32(b, centralRecord(b, 1) + 24, 0xC0000000u);
    store(path, b);
    auto zip = ZipArchive::read(path);
    PKCHECK(!zip.ok());
    if (!zip) PKCHECK(zip.error().message.find("impossible size") != std::string::npos);
    fs::remove(path);
}

PKTEST(package_reader_refuses_a_damaged_entry) {
    // One byte of the stored entry changed on disk: its checksum no longer matches.
    const std::string path = tempPath("qd_pkg_crc.zip");
    auto b = samplePackage(path);
    const size_t local = get32(b, centralRecord(b, 0) + 42);
    const size_t data = local + 30 + (b[local + 26] | (b[local + 27] << 8)) + (b[local + 28] | (b[local + 29] << 8));
    b[data] ^= 0x20;
    store(path, b);
    auto zip = ZipArchive::read(path);
    PKCHECK(!zip.ok());
    if (!zip) PKCHECK(zip.error().message.find("checksum") != std::string::npos);
    fs::remove(path);
}

// ---- packages with media: streamed, ZIP64, and what is already on disk beside them

namespace {
std::vector<uint8_t> pattern(size_t size, unsigned seed) {
    std::vector<uint8_t> v(size);
    unsigned x = seed;
    for (auto& b : v) { x = x * 1664525u + 1013904223u; b = uint8_t(x >> 24); }
    return v;
}
bool contains(const std::vector<uint8_t>& b, uint32_t signature) {
    for (size_t i = 0; i + 4 <= b.size(); ++i)
        if (get32(b, i) == signature) return true;
    return false;
}
fs::path freshFolder(const char* name) {
    const auto d = fs::temp_directory_path() / name;
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d);
    return d;
}
// A project whose panel holds these media files, in order.
ProjectPtr projectWith(const std::vector<std::string>& media) {
    auto p = std::make_shared<Project>();
    for (const auto& path : media) {
        MediaItem item;
        item.id = ObjectId(p->panel.items.size() + 1);
        item.path = path;
        p->panel.items.push_back(item);
    }
    return p;
}
constexpr uint32_t kZip64End = 0x06064b50;
} // namespace

PKTEST(package_zip64_records_carry_what_the_plain_ones_cannot) {
    // The plain limit lowered to 1000 bytes: the same records a package past 4 GB gets, on a few kilobytes.
    const auto dir = freshFolder("qd_pkg_zip64");
    const auto big = pattern(5000, 7), late = pattern(300, 9);
    store((dir / "big.bin").string(), big);
    ZipArchive zip;
    zip.add("first.txt", std::string("small, near the start"), false);
    zip.addFile("media/big.bin", (dir / "big.bin").string());
    zip.add("late.bin", late, false);                     // small itself, but it starts past the limit
    zip.add("packed.txt", std::string(4000, 'x'), true);  // only its unpacked size is past the limit
    const std::string path = (dir / "wide.zip").string();
    PKCHECK(zip.write(path, 1000).ok());
    PKCHECK(contains(load(path), kZip64End));

    auto all = ZipArchive::read(path);
    PKCHECK(all.ok());
    if (!all) return;
    const auto* b = all.value().find("media/big.bin");
    const auto* l = all.value().find("late.bin");
    const auto* t = all.value().find("packed.txt");
    PKCHECK(b && *b == big);
    PKCHECK(l && *l == late);
    PKCHECK(t && *t == std::vector<uint8_t>(4000, 'x'));

    // Left in the file, and copied out of it.
    auto some = ZipArchive::read(path, "media/");
    PKCHECK(some.ok());
    if (!some) return;
    PKCHECK(some.value().find("media/big.bin") == nullptr);
    PKCHECK(some.value().names().size() == 4);
    const std::string out = (dir / "out.bin").string();
    PKCHECK(some.value().extract("media/big.bin", out).ok());
    PKCHECK(load(out) == big);
}

PKTEST(package_below_the_limit_has_no_zip64_records) {
    const std::string path = tempPath("qd_pkg_plain.zip");
    const auto b = samplePackage(path);
    PKCHECK(!contains(b, kZip64End));
    PKCHECK(b[4] == 20);  // the version a reader needs: 2.0, as every earlier package said
    fs::remove(path);
}

PKTEST(package_refuses_a_broken_zip64_directory) {
    const auto dir = freshFolder("qd_pkg_zip64_broken");
    ZipArchive zip;
    zip.add("a.bin", pattern(5000, 3), false);
    const std::string path = (dir / "wide.zip").string();
    PKCHECK(zip.write(path, 1000).ok());
    const auto good = load(path);
    size_t end64 = 0;
    while (get32(good, end64) != kZip64End) ++end64;
    for (const size_t field : {size_t{24}, size_t{32}, size_t{40}, size_t{48}}) {  // counts, size, offset: absurd
        auto bad = good;
        for (size_t i = 0; i < 8; ++i) bad[end64 + field + i] = 0xFF;
        store(path, bad);
        const auto r = ZipArchive::read(path);
        PKCHECK(field == 24 ? r.ok() : !r.ok());  // 24 is the count on this disk, which a one-file package ignores
    }
    auto cut = good;
    cut.erase(cut.begin() + 100, cut.begin() + 200);  // everything after it has moved
    store(path, cut);
    PKCHECK(!ZipArchive::read(path).ok());
}

PKTEST(package_media_damaged_inside_the_package_is_not_unpacked) {
    const auto dir = freshFolder("qd_pkg_media_crc");
    const std::string clip = (dir / "clip.bin").string(), pkg = (dir / "film.fdproj").string();
    store(clip, pattern(200000, 5));
    PackageOptions o;
    o.collectMedia = true;
    PKCHECK(savePackage(*projectWith({clip}), pkg, o).ok());
    auto b = load(pkg);
    b[100000] ^= 0x01;
    store(pkg, b);
    auto back = loadPackage(pkg);
    PKCHECK(!back.ok());
    if (!back) PKCHECK(back.error().message.find("checksum") != std::string::npos);
    PKCHECK(fs::is_empty(dir / "film_media"));  // no half of it is left to be taken for the real clip
}

PKTEST(package_opens_its_own_media_when_another_package_of_that_name_was_opened_here) {
    // Two projects called "film", each with its own "clip.bin", one after the other in one folder. The second used to
    // open on the first one's clip, because a file of that name was already there.
    const auto dir = freshFolder("qd_pkg_same_name");
    fs::create_directories(dir / "one");
    fs::create_directories(dir / "two");
    const auto first = pattern(200000, 11), second = pattern(200000, 12);
    store((dir / "one" / "clip.bin").string(), first);
    store((dir / "two" / "clip.bin").string(), second);
    const std::string pkg = (dir / "film.fdproj").string();
    PackageOptions o;
    o.collectMedia = true;

    PKCHECK(savePackage(*projectWith({(dir / "one" / "clip.bin").string()}), pkg, o).ok());
    auto a = loadPackage(pkg);
    PKCHECK(a.ok());
    if (!a) return;
    const std::string pathA = a.value()->panel.items.at(0).path;
    PKCHECK(load(pathA) == first);
    auto again = loadPackage(pkg);  // opened again: the unpacked file is used, not copied a second time
    PKCHECK(again.ok() && again.value()->panel.items.at(0).path == pathA);

    PKCHECK(savePackage(*projectWith({(dir / "two" / "clip.bin").string()}), pkg, o).ok());
    auto b = loadPackage(pkg);
    PKCHECK(b.ok());
    if (!b) return;
    PKCHECK(load(b.value()->panel.items.at(0).path) == second);
    PKCHECK(load(pathA) == first);  // and the first one's file is left as it was
}
