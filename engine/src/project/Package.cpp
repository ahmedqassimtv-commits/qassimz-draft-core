#include "qd/media/MadeMedia.h"
#include "qd/project/Package.h"
#include "qd/core/SafeFile.h"

#include <zlib.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <sstream>

#include "qd/core/Log.h"

namespace qd {

namespace fs = std::filesystem;

namespace {

void put16(std::vector<uint8_t>& b, uint16_t v) { b.push_back(v & 0xFF); b.push_back(v >> 8); }
void put32(std::vector<uint8_t>& b, uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back((v >> (8 * i)) & 0xFF); }
void put64(std::vector<uint8_t>& b, uint64_t v) { for (int i = 0; i < 8; ++i) b.push_back((v >> (8 * i)) & 0xFF); }
uint16_t get16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t get32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }
uint64_t get64(const uint8_t* p) { return get32(p) | (static_cast<uint64_t>(get32(p + 4)) << 32); }

bool deflateRaw(const std::vector<uint8_t>& in, std::vector<uint8_t>& out) {
    z_stream zs{};
    if (deflateInit2(&zs, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) return false;
    out.resize(deflateBound(&zs, static_cast<uLong>(in.size())));
    zs.next_in = const_cast<Bytef*>(in.data());
    zs.avail_in = static_cast<uInt>(in.size());
    zs.next_out = out.data();
    zs.avail_out = static_cast<uInt>(out.size());
    int r = deflate(&zs, Z_FINISH);
    out.resize(zs.total_out);
    deflateEnd(&zs);
    return r == Z_STREAM_END;
}

// Limits for reading a package someone else made. Compressed entries are the project, its manifest and its
// thumbnail (collected media are stored, not compressed), so 256 MiB is far above any real one. Deflate cannot
// expand data more than 1032 to 1, so an entry that declares more than that for the bytes it really has is a lie,
// refused before any memory is set aside for it.
constexpr uint64_t kMaxInflatedEntry = 256ull << 20;
constexpr uint64_t kMaxDeflateRatio = 1032;

bool inflateRaw(const uint8_t* in, size_t inSize, size_t outSize, std::vector<uint8_t>& out) {
    z_stream zs{};
    if (inflateInit2(&zs, -15) != Z_OK) return false;
    out.resize(outSize);
    zs.next_in = const_cast<Bytef*>(in);
    zs.avail_in = static_cast<uInt>(inSize);
    zs.next_out = out.data();
    zs.avail_out = static_cast<uInt>(out.size());
    int r = inflate(&zs, Z_FINISH);
    inflateEnd(&zs);
    return r == Z_STREAM_END && zs.total_out == outSize;
}

std::string kindName(DocumentKind k) {
    switch (k) {
        case DocumentKind::Movie: return "movie";
        case DocumentKind::Motion: return "motion";
        case DocumentKind::Photo: return "photo";
        case DocumentKind::Sound: return "sound";
        default: return "generic";
    }
}

std::vector<uint8_t> encodePPM(const Image& img) {
    std::string header = "P6\n" + std::to_string(img.width()) + " " + std::to_string(img.height()) + "\n255\n";
    std::vector<uint8_t> rgba(img.pixelCount() * 4);
    img.toRGBA8(rgba.data(), img.width() * 4);
    std::vector<uint8_t> out(header.begin(), header.end());
    out.reserve(out.size() + img.pixelCount() * 3);
    for (size_t i = 0; i < img.pixelCount(); ++i) out.insert(out.end(), {rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2]});
    return out;
}

} // namespace

// ---------------------------------------------------------------- ZipArchive
namespace {

constexpr uint32_t kLocalHeader = 0x04034b50, kDirectoryRecord = 0x02014b50, kDirectoryEnd = 0x06054b50;
constexpr uint32_t kZip64DirectoryEnd = 0x06064b50, kZip64Locator = 0x07064b50;
constexpr uint16_t kZip64Extra = 0x0001;
constexpr uint16_t kPlainVersion = 20, kZip64Version = 45;  // the ZIP version a reader needs
constexpr size_t kCopyBlock = 1u << 20;
// An entry held in memory rather than left in the file: a project, a layer. Media are the large ones, and they stay.
constexpr uint64_t kMaxStoredInMemory = 4ull << 30;

uint32_t crcOf(uint32_t crc, const uint8_t* data, size_t size) {
    // zlib takes 32-bit lengths.
    while (size > 0) {
        const auto n = static_cast<uInt>(std::min<size_t>(size, 1u << 30));
        crc = static_cast<uint32_t>(crc32(crc, data, n));
        data += n;
        size -= n;
    }
    return crc;
}

// Hands `size` bytes of `path` from `offset` to `use`, a block at a time.
Result<void> forEachBlock(const std::string& path, uint64_t offset, uint64_t size,
                          const std::function<Result<void>(const uint8_t*, size_t)>& use) {
    std::ifstream f(pathFromUtf8(path), std::ios::binary);
    if (!f) return makeError("cannot read " + path);
    f.seekg(static_cast<std::streamoff>(offset));
    std::vector<uint8_t> block(static_cast<size_t>(std::min<uint64_t>(size, kCopyBlock)));
    while (size > 0) {
        const auto n = static_cast<size_t>(std::min<uint64_t>(size, block.size()));
        if (!f.read(reinterpret_cast<char*>(block.data()), static_cast<std::streamsize>(n)))
            return makeError("cannot read " + path + " to its end");
        if (auto r = use(block.data(), n); !r) return r;
        size -= n;
    }
    return {};
}

// A file read by position, for the parts of a package that are looked up rather than streamed.
class PackageFile {
public:
    explicit PackageFile(const std::string& path) : m_in(pathFromUtf8(path), std::ios::binary | std::ios::ate) {
        if (m_in) m_size = static_cast<uint64_t>(m_in.tellg());
    }
    bool ok() const { return static_cast<bool>(m_in); }
    uint64_t size() const { return m_size; }
    bool has(uint64_t offset, uint64_t bytes) const { return offset <= m_size && m_size - offset >= bytes; }
    // False when the range is not all inside the file or cannot be read.
    bool read(uint64_t offset, uint64_t bytes, std::vector<uint8_t>& out) {
        if (!has(offset, bytes)) return false;
        out.resize(static_cast<size_t>(bytes));
        m_in.clear();
        m_in.seekg(static_cast<std::streamoff>(offset));
        return bytes == 0 || static_cast<bool>(m_in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(bytes)));
    }

private:
    std::ifstream m_in;
    uint64_t m_size = 0;
};

struct Directory { uint64_t offset = 0, size = 0, count = 0; };

// Where the directory is: the plain end record, or the ZIP64 one when the plain one says its fields do not fit.
Result<Directory> findDirectory(PackageFile& file) {
    constexpr uint64_t kEnd = 22, kLocator = 20, kEnd64 = 56, kMaxComment = 0xFFFF;
    if (file.size() < kEnd) return makeError("not a package: too small");
    const uint64_t tailSize = std::min<uint64_t>(file.size(), kEnd + kMaxComment);
    const uint64_t tailAt = file.size() - tailSize;
    std::vector<uint8_t> tail;
    if (!file.read(tailAt, tailSize, tail)) return makeError("cannot read the package");
    size_t at = tail.size() - kEnd + 1;
    while (at-- > 0)
        if (get32(&tail[at]) == kDirectoryEnd) break;
    if (at == static_cast<size_t>(-1)) return makeError("not a package: missing directory");
    Directory d{get32(&tail[at + 16]), get32(&tail[at + 12]), get16(&tail[at + 10])};
    if (d.offset != 0xFFFFFFFFu && d.size != 0xFFFFFFFFu && d.count != 0xFFFFu) return d;

    // Some field may be at its limit on its own merit: without a ZIP64 locator the plain values stand.
    std::vector<uint8_t> rec;
    const uint64_t end = tailAt + at;
    if (end < kLocator || !file.read(end - kLocator, kLocator, rec) || get32(rec.data()) != kZip64Locator) return d;
    if (!file.read(get64(&rec[8]), kEnd64, rec) || get32(rec.data()) != kZip64DirectoryEnd)
        return makeError("corrupt package directory");
    return Directory{get64(&rec[48]), get64(&rec[40]), get64(&rec[32])};
}

} // namespace

void ZipArchive::add(const std::string& name, std::vector<uint8_t> data, bool compress) {
    Entry e;
    e.name = name;
    e.data = std::move(data);
    e.compress = compress;
    m_entries.push_back(std::move(e));
}
void ZipArchive::add(const std::string& name, const std::string& text, bool compress) {
    add(name, std::vector<uint8_t>(text.begin(), text.end()), compress);
}
void ZipArchive::addFile(const std::string& name, const std::string& sourcePath) {
    Entry e;
    e.name = name;
    e.file = sourcePath;
    m_entries.push_back(std::move(e));
}

const std::vector<uint8_t>* ZipArchive::find(const std::string& name) const {
    for (const auto& e : m_entries)
        if (e.name == name && e.file.empty()) return &e.data;
    return nullptr;
}

const ZipArchive::Entry* ZipArchive::leftInFile(const std::string& name) const {
    for (const auto& e : m_entries)
        if (e.name == name && !e.file.empty()) return &e;
    return nullptr;
}

std::vector<std::string> ZipArchive::names() const {
    std::vector<std::string> n;
    for (const auto& e : m_entries) n.push_back(e.name);
    return n;
}

Result<void> ZipArchive::write(const std::string& path, uint64_t plainLimit) const {
    const uint64_t limit = std::min(plainLimit, kPlainZipLimit - 1);  // the limit itself means "see the ZIP64 record"
    const auto cap32 = [&](uint64_t v) { return v > limit ? 0xFFFFFFFFu : static_cast<uint32_t>(v); };

    // Crash-safe save (qcore storage protocol): never corrupts an existing document, even on power loss.
    return writeFileAtomic(path, [&](const FileSink& sink) -> Result<void> {
        uint64_t at = 0;
        const auto put = [&](const uint8_t* data, size_t size) -> Result<void> {
            at += size;
            return sink(data, size);
        };
        std::vector<uint8_t> central;
        for (const auto& e : m_entries) {
            if (e.name.size() > 0xFFFF) return makeError("package entry name is too long");
            std::vector<uint8_t> packed;
            uint64_t rawSize = e.data.size(), size = rawSize;
            uint32_t crc = 0;
            bool deflated = false;
            if (!e.file.empty()) {
                // The header comes before the bytes and holds their checksum, so a file is read twice: once to
                // measure it here, once to copy it below - where it has to measure the same.
                std::error_code ec;
                rawSize = size = fs::file_size(pathFromUtf8(e.file), ec);
                if (ec) return makeError("cannot read " + e.file);
                auto measured = forEachBlock(e.file, 0, size, [&](const uint8_t* d, size_t n) -> Result<void> {
                    crc = crcOf(crc, d, n);
                    return {};
                });
                if (!measured) return measured;
            } else {
                crc = crcOf(0, e.data.data(), e.data.size());
                deflated = e.compress && e.data.size() > 64 && e.data.size() <= kMaxInflatedEntry &&
                           deflateRaw(e.data, packed) && packed.size() < e.data.size();
                if (deflated) size = packed.size();
            }
            const uint64_t offset = at;
            const uint16_t method = deflated ? 8 : 0;
            const bool wide = size > limit || rawSize > limit;

            std::vector<uint8_t> h;
            put32(h, kLocalHeader); put16(h, wide ? kZip64Version : kPlainVersion); put16(h, 0x0800 /*UTF-8 names*/); put16(h, method);
            put16(h, 0); put16(h, 0x21); // time/date (fixed: reproducible builds)
            put32(h, crc); put32(h, wide ? 0xFFFFFFFFu : static_cast<uint32_t>(size));
            put32(h, wide ? 0xFFFFFFFFu : static_cast<uint32_t>(rawSize));
            put16(h, static_cast<uint16_t>(e.name.size())); put16(h, wide ? 20 : 0);
            h.insert(h.end(), e.name.begin(), e.name.end());
            if (wide) { put16(h, kZip64Extra); put16(h, 16); put64(h, rawSize); put64(h, size); }
            if (auto r = put(h.data(), h.size()); !r) return r;

            if (!e.file.empty()) {
                uint32_t copied = 0;
                auto r = forEachBlock(e.file, 0, size, [&](const uint8_t* d, size_t n) -> Result<void> {
                    copied = crcOf(copied, d, n);
                    return put(d, n);
                });
                if (!r) return r;
                if (copied != crc) return makeError(e.file + " changed while it was being collected");
            } else {
                const auto& bytes = deflated ? packed : e.data;
                if (auto r = put(bytes.data(), bytes.size()); !r) return r;
            }

            // Central directory record. Its ZIP64 field holds only the values that do not fit, in this order.
            std::vector<uint8_t> extra;
            if (wide) { put64(extra, rawSize); put64(extra, size); }
            if (offset > limit) put64(extra, offset);
            const uint16_t version = extra.empty() ? kPlainVersion : kZip64Version;
            put32(central, kDirectoryRecord); put16(central, version); put16(central, version); put16(central, 0x0800); put16(central, method);
            put16(central, 0); put16(central, 0x21);
            put32(central, crc); put32(central, wide ? 0xFFFFFFFFu : static_cast<uint32_t>(size));
            put32(central, wide ? 0xFFFFFFFFu : static_cast<uint32_t>(rawSize));
            put16(central, static_cast<uint16_t>(e.name.size()));
            put16(central, static_cast<uint16_t>(extra.empty() ? 0 : extra.size() + 4)); put16(central, 0);
            put16(central, 0); put16(central, 0); put32(central, 0); put32(central, cap32(offset));
            central.insert(central.end(), e.name.begin(), e.name.end());
            if (!extra.empty()) {
                put16(central, kZip64Extra); put16(central, static_cast<uint16_t>(extra.size()));
                central.insert(central.end(), extra.begin(), extra.end());
            }
        }

        const uint64_t directory = at, count = m_entries.size();
        if (auto r = put(central.data(), central.size()); !r) return r;
        std::vector<uint8_t> end;
        const bool manyEntries = count >= 0xFFFF;
        if (directory > limit || central.size() > limit || manyEntries) {
            put32(end, kZip64DirectoryEnd); put64(end, 44); put16(end, kZip64Version); put16(end, kZip64Version);
            put32(end, 0); put32(end, 0); put64(end, count); put64(end, count); put64(end, central.size()); put64(end, directory);
            put32(end, kZip64Locator); put32(end, 0); put64(end, directory + central.size()); put32(end, 1);
        }
        const auto shownCount = static_cast<uint16_t>(manyEntries ? 0xFFFF : count);
        put32(end, kDirectoryEnd); put16(end, 0); put16(end, 0); put16(end, shownCount); put16(end, shownCount);
        put32(end, cap32(central.size())); put32(end, cap32(directory)); put16(end, 0);
        return put(end.data(), end.size());
    });
}

Result<ZipArchive> ZipArchive::read(const std::string& path, const std::string& leaveInFile) {
    PackageFile file(path);
    if (!file.ok()) return makeError("cannot read " + path);
    auto found = findDirectory(file);
    if (!found) return found.error();
    const Directory dir = found.value();
    std::vector<uint8_t> b;
    try {
        if (!file.read(dir.offset, dir.size, b)) return makeError("corrupt package directory");
    } catch (const std::bad_alloc&) {
        return makeError("not enough memory to read the package directory");
    }
    ZipArchive za;
    size_t p = 0;
    for (uint64_t i = 0; i < dir.count; ++i) {
        // Every length below comes from the file: each one is checked against what is really there before use.
        if (b.size() - p < 46 || get32(&b[p]) != kDirectoryRecord) return makeError("corrupt package directory");
        const uint16_t method = get16(&b[p + 10]);
        const uint32_t crc = get32(&b[p + 16]);
        uint64_t csize = get32(&b[p + 20]), usize = get32(&b[p + 24]), off = get32(&b[p + 42]);
        const uint16_t nlen = get16(&b[p + 28]), xlen = get16(&b[p + 30]), clen = get16(&b[p + 32]);
        const size_t record = size_t(46) + nlen + xlen + clen;
        if (b.size() - p < record) return makeError("corrupt package directory");
        std::string name(reinterpret_cast<const char*>(&b[p + 46]), nlen);
        // ZIP64: the values that did not fit, in a fixed order, each present only when its plain field is full.
        const uint8_t* extra = &b[p] + 46 + nlen;
        for (size_t x = 0; xlen - x >= 4 && x < xlen;) {
            const size_t len = get16(extra + x + 2);
            if (xlen - x - 4 < len) return makeError("corrupt package directory");
            if (get16(extra + x) == kZip64Extra) {
                const uint8_t* v = extra + x + 4;
                size_t left = len;
                for (uint64_t* field : {&usize, &csize, &off}) {
                    if (*field != 0xFFFFFFFFu) continue;
                    if (left < 8) return makeError("corrupt entry " + name);
                    *field = get64(v);
                    v += 8;
                    left -= 8;
                }
            }
            x += 4 + len;
        }
        p += record;

        std::vector<uint8_t> local;
        if (!file.read(off, 30, local)) return makeError("corrupt entry " + name);
        const uint64_t dataOff = off + 30 + get16(&local[26]) + get16(&local[28]);
        if (!file.has(dataOff, csize)) return makeError("truncated entry " + name);
        Entry e;
        e.name = std::move(name);
        e.compress = method == 8;
        e.crc = crc;
        if (method == 0 && usize != csize) return makeError("corrupt entry " + e.name);
        if (method == 0 && !leaveInFile.empty() && e.name.starts_with(leaveInFile)) {
            e.file = path;
            e.offset = dataOff;
            e.size = csize;
            za.m_entries.push_back(std::move(e));
            continue;
        }
        try {
            if (method == 0) {
                if (csize > kMaxStoredInMemory) return makeError("entry " + e.name + " is too large to load");
                if (!file.read(dataOff, csize, e.data)) return makeError("cannot read entry " + e.name);
            } else if (method == 8) {
                if (usize > kMaxInflatedEntry || csize > kMaxInflatedEntry * 2 || usize > csize * kMaxDeflateRatio + 64)
                    return makeError("entry " + e.name + " declares an impossible size");
                std::vector<uint8_t> packed;
                if (!file.read(dataOff, csize, packed)) return makeError("cannot read entry " + e.name);
                if (!inflateRaw(packed.data(), packed.size(), static_cast<size_t>(usize), e.data))
                    return makeError("bad data in " + e.name);
            } else {
                return makeError("unsupported compression in " + e.name);
            }
        } catch (const std::bad_alloc&) {
            return makeError("not enough memory to read " + e.name);
        }
        // The checksum written with every entry: a damaged package is refused instead of loading wrong data.
        if (crcOf(0, e.data.data(), e.data.size()) != crc) return makeError("damaged entry " + e.name + " (checksum mismatch)");
        za.m_entries.push_back(std::move(e));
    }
    return za;
}

Result<void> ZipArchive::extract(const std::string& name, const std::string& destination) const {
    const Entry* e = leftInFile(name);
    if (!e) {
        // A package another tool wrote again may hold its media compressed: those were loaded, and checked, by read().
        const auto* data = find(name);
        if (!data) return makeError("missing packaged media " + name);
        return writeFileAtomic(destination, data->data(), data->size());
    }
    return writeFileAtomic(destination, [&](const FileSink& sink) -> Result<void> {
        uint32_t crc = 0;
        auto r = forEachBlock(e->file, e->offset, e->size, [&](const uint8_t* d, size_t n) -> Result<void> {
            crc = crcOf(crc, d, n);
            return sink(d, n);
        });
        if (!r) return r;
        if (crc != e->crc) return makeError("damaged entry " + name + " (checksum mismatch)");
        return {};
    });
}

bool ZipArchive::looksLike(const std::string& name, const std::string& file) const {
    const Entry* e = leftInFile(name);
    const auto* loaded = e ? nullptr : find(name);
    if (!e && !loaded) return false;
    const uint64_t size = e ? e->size : loaded->size();
    std::error_code ec;
    if (!fs::is_regular_file(pathFromUtf8(file), ec) || fs::file_size(pathFromUtf8(file), ec) != size || ec) return false;
    if (loaded) {
        PackageFile there(file);
        std::vector<uint8_t> bytes;
        return there.ok() && there.read(0, size, bytes) && bytes == *loaded;
    }
    // Not the whole of it: opening a project would then read all its media twice over. Where two media files of one
    // length differ, they differ in their headers, their index or their pictures.
    PackageFile there(file), here(e->file);
    if (!there.ok() || !here.ok()) return false;
    const uint64_t sample = std::min<uint64_t>(size, 64 * 1024);
    std::vector<uint8_t> a, b;
    for (const uint64_t at : {uint64_t{0}, (size - sample) / 2, size - sample})
        if (!there.read(at, sample, a) || !here.read(e->offset + at, sample, b) || a != b) return false;
    return true;
}

// ---------------------------------------------------------------- packages
const char* documentExtension(DocumentKind kind) {
    switch (kind) {
        case DocumentKind::Movie: return ".fdproj";  // earlier projects: .qdmovie (opened the same way)
        case DocumentKind::Motion: return ".qdmotion";
        case DocumentKind::Photo: return ".qdphoto";
        case DocumentKind::Sound: return ".qdsound";
        default: return ".qdraft";
    }
}

// Every JSON field that holds a media file path: clip "media" on every track, and Project panel item "path".
static void forEachMediaRef(Json& projectJson, const std::function<void(Json& field)>& fn) {
    for (auto& sj : projectJson["sequences"].asArray())
        for (const char* key : {"videoTracks", "audioTracks"})
            for (auto& tj : sj[key].asArray())
                for (auto& cj : tj["clips"].asArray())
                    if (cj.contains("media")) fn(cj["media"]);
    if (projectJson.contains("panel"))
        for (auto& ij : projectJson["panel"]["items"].asArray()) fn(ij["path"]);
}

constexpr const char* kMediaFolder = "media/";

Result<void> savePackage(const Project& project, const std::string& path, const PackageOptions& opts) {
    ZipArchive zip;
    zip.add("mimetype", std::string("application/x-qassimz-draft"), false);

    Json projectJson = project.toJson();
    if (opts.collectMedia) {
        // Rewrite media paths to package-relative "media/<n>_<file>".
        std::map<std::string, std::string> mapped;
        std::optional<Error> failed;
        forEachMediaRef(projectJson, [&](Json& field) {
            std::string media = field.asString();
            if (media.empty() || failed || isMade(media)) return;
            if (!mapped.count(media)) {
                std::string inner = kMediaFolder + std::to_string(mapped.size()) + "_" + fs::path(media).filename().string();
                std::error_code ec;
                if (!fs::is_regular_file(pathFromUtf8(media), ec)) { failed = makeError("cannot read " + media); return; }
                zip.addFile(inner, media); // stored: media is already compressed
                mapped[media] = inner;
            }
            field = "package:" + mapped[media];
        });
        if (failed) return *failed;
    }

    Json manifest = Json::object();
    manifest["format"] = "qassimz-draft";
    manifest["formatVersion"] = 1;
    manifest["kind"] = kindName(opts.kind);
    manifest["generator"] = "Draft Core 0.1";
    manifest["modified"] = static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    manifest["mediaCollected"] = opts.collectMedia;
    zip.add("manifest.json", manifest.dump(2));
    zip.add("project.json", projectJson.dump(1));
    if (opts.thumbnail) zip.add("thumbnail.ppm", encodePPM(*opts.thumbnail));
    auto written = zip.write(path);
    if (written) LinkedDocuments::noteSaved(path);
    return written;
}

Result<ProjectPtr> loadPackage(const std::string& path) {
    auto zipR = ZipArchive::read(path, kMediaFolder);
    if (!zipR) return zipR.error();
    auto& zip = zipR.value();
    const auto* mime = zip.find("mimetype");
    if (!mime || std::string(mime->begin(), mime->end()) != "application/x-qassimz-draft")
        return makeError("not a Draft Core document");
    const auto* man = zip.find("manifest.json");
    if (!man) return makeError("package has no manifest");
    auto manifest = Json::parse(std::string(man->begin(), man->end()));
    if (!manifest) return manifest.error();
    if (manifest.value().at("formatVersion").asInt() > 1)
        QD_WARN("document was saved by a newer version (format {}), some features may be missing",
                manifest.value().at("formatVersion").asInt());
    const auto* pj = zip.find("project.json");
    if (!pj) return makeError("package has no project.json");
    auto json = Json::parse(std::string(pj->begin(), pj->end()));
    if (!json) return json.error();

    // Extract collected media next to the package and re-link.
    if (manifest.value().at("mediaCollected").asBool()) {
        fs::path dir = fs::path(path).parent_path() / (fs::path(path).stem().string() + "_media");
        fs::create_directories(dir);
        std::optional<Error> failed;
        std::map<std::string, std::string> unpacked;  // name in the package -> the file on disk
        forEachMediaRef(json.value(), [&](Json& field) {
            std::string media = field.asString();
            if (media.rfind("package:", 0) != 0 || failed) return;
            std::string inner = media.substr(8);
            auto known = unpacked.find(inner);
            if (known == unpacked.end()) {
                const fs::path file = fs::path(inner).filename();
                if (file.empty() || file == "." || file == "..") { failed = makeError("bad media name " + inner); return; }
                // Already unpacked by an earlier opening: used as it is. A different file of that name - another
                // package of the same name was opened here - is neither used nor overwritten; this one goes beside it.
                fs::path out = dir / file;
                std::error_code ec;
                for (int n = 2; fs::exists(out, ec) && !zip.looksLike(inner, out.string()); ++n)
                    out = dir / (file.stem().string() + " (" + std::to_string(n) + ")" + file.extension().string());
                // Crash-safe: an interrupted unpack never leaves a half-written file that a later open would mistake
                // for the real media.
                if (!fs::exists(out, ec))
                    if (auto w = zip.extract(inner, out.string()); !w) { failed = w.error(); return; }
                known = unpacked.emplace(inner, out.string()).first;
            }
            field = known->second;
        });
        if (failed) return *failed;
    }
    return Project::fromJson(json.value());
}

} // namespace qd
