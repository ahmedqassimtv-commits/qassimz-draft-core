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
