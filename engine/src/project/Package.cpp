#include "qd/project/Package.h"
#include "qd/core/SafeFile.h"

#include <zlib.h>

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
uint16_t get16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t get32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }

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

Result<std::vector<uint8_t>> readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return makeError("cannot read " + path);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

} // namespace

// ---------------------------------------------------------------- ZipArchive
void ZipArchive::add(const std::string& name, std::vector<uint8_t> data, bool compress) {
    m_entries.push_back({name, std::move(data), compress});
}
void ZipArchive::add(const std::string& name, const std::string& text, bool compress) {
    add(name, std::vector<uint8_t>(text.begin(), text.end()), compress);
}

const std::vector<uint8_t>* ZipArchive::find(const std::string& name) const {
    for (const auto& e : m_entries) if (e.name == name) return &e.data;
    return nullptr;
}

std::vector<std::string> ZipArchive::names() const {
    std::vector<std::string> n;
    for (const auto& e : m_entries) n.push_back(e.name);
    return n;
}

Result<void> ZipArchive::write(const std::string& path) const {
    std::vector<uint8_t> out, central;
    for (const auto& e : m_entries) {
        uint32_t crc = static_cast<uint32_t>(crc32(0, e.data.data(), static_cast<uInt>(e.data.size())));
        std::vector<uint8_t> payload;
        uint16_t method = 0;
        if (e.compress && e.data.size() > 64 && deflateRaw(e.data, payload) && payload.size() < e.data.size()) method = 8;
        else payload = e.data;
        if (payload.size() > 0xFFFFFFFFu || out.size() > 0xFFFFFFFFu) return makeError("package exceeds 4 GB (ZIP64 not implemented)");
        const uint32_t offset = static_cast<uint32_t>(out.size());
        // Local file header
        put32(out, 0x04034b50); put16(out, 20); put16(out, 0x0800 /*UTF-8 names*/); put16(out, method);
        put16(out, 0); put16(out, 0x21); // time/date (fixed: reproducible builds)
        put32(out, crc); put32(out, static_cast<uint32_t>(payload.size())); put32(out, static_cast<uint32_t>(e.data.size()));
        put16(out, static_cast<uint16_t>(e.name.size())); put16(out, 0);
        out.insert(out.end(), e.name.begin(), e.name.end());
        out.insert(out.end(), payload.begin(), payload.end());
        // Central directory record
        put32(central, 0x02014b50); put16(central, 20); put16(central, 20); put16(central, 0x0800); put16(central, method);
        put16(central, 0); put16(central, 0x21);
        put32(central, crc); put32(central, static_cast<uint32_t>(payload.size())); put32(central, static_cast<uint32_t>(e.data.size()));
        put16(central, static_cast<uint16_t>(e.name.size())); put16(central, 0); put16(central, 0);
        put16(central, 0); put16(central, 0); put32(central, 0); put32(central, offset);
        central.insert(central.end(), e.name.begin(), e.name.end());
    }
    const uint32_t cdOffset = static_cast<uint32_t>(out.size());
    out.insert(out.end(), central.begin(), central.end());
    put32(out, 0x06054b50); put16(out, 0); put16(out, 0);
    put16(out, static_cast<uint16_t>(m_entries.size())); put16(out, static_cast<uint16_t>(m_entries.size()));
    put32(out, static_cast<uint32_t>(central.size())); put32(out, cdOffset); put16(out, 0);

    // Crash-safe save (qcore storage protocol): never corrupts an existing document, even on power loss.
    if (auto r = writeFileAtomic(path, out.data(), out.size()); !r) return r;
    return {};
}

Result<ZipArchive> ZipArchive::read(const std::string& path) {
    auto fileR = readFile(path);
    if (!fileR) return fileR.error();
    const auto& b = fileR.value();
    if (b.size() < 22) return makeError("not a package: too small");
    size_t eocd = std::string::npos;
    for (size_t i = b.size() - 22 + 1; i-- > 0 && b.size() - i < 70000;)
        if (get32(&b[i]) == 0x06054b50) { eocd = i; break; }
    if (eocd == std::string::npos) return makeError("not a package: missing directory");
    const uint16_t count = get16(&b[eocd + 10]);
    size_t p = get32(&b[eocd + 16]);
    ZipArchive za;
    for (uint16_t i = 0; i < count; ++i) {
        // Every length below comes from the file: each one is checked against what is really there before use.
        if (p > b.size() || b.size() - p < 46 || get32(&b[p]) != 0x02014b50) return makeError("corrupt package directory");
        const uint16_t method = get16(&b[p + 10]);
        const uint32_t crc = get32(&b[p + 16]);
        const uint32_t csize = get32(&b[p + 20]), usize = get32(&b[p + 24]);
        const uint16_t nlen = get16(&b[p + 28]), xlen = get16(&b[p + 30]), clen = get16(&b[p + 32]);
        const uint32_t off = get32(&b[p + 42]);
        const size_t record = size_t(46) + nlen + xlen + clen;
        if (b.size() - p < record) return makeError("corrupt package directory");
        std::string name(reinterpret_cast<const char*>(&b[p + 46]), nlen);
        p += record;
        if (off > b.size() || b.size() - off < 30) return makeError("corrupt entry " + name);
        const size_t dataOff = size_t(off) + 30 + get16(&b[off + 26]) + get16(&b[off + 28]);
        if (dataOff > b.size() || b.size() - dataOff < csize) return makeError("truncated entry " + name);
        std::vector<uint8_t> data;
        try {
            if (method == 0) {
                if (usize != csize) return makeError("corrupt entry " + name);
                data.assign(b.begin() + std::ptrdiff_t(dataOff), b.begin() + std::ptrdiff_t(dataOff + csize));
            } else if (method == 8) {
                if (usize > kMaxInflatedEntry || uint64_t(usize) > uint64_t(csize) * kMaxDeflateRatio + 64)
                    return makeError("entry " + name + " declares an impossible size");
                if (!inflateRaw(&b[dataOff], csize, usize, data)) return makeError("bad data in " + name);
            } else {
                return makeError("unsupported compression in " + name);
            }
        } catch (const std::bad_alloc&) {
            return makeError("not enough memory to read " + name);
        }
        // The checksum written with every entry: a damaged package is refused instead of loading wrong data.
        if (uint32_t(crc32(0, data.data(), static_cast<uInt>(data.size()))) != crc)
            return makeError("damaged entry " + name + " (checksum mismatch)");
        za.m_entries.push_back({name, std::move(data), method == 8});
    }
    return za;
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
            if (media.empty() || failed) return;
            if (!mapped.count(media)) {
                std::string inner = "media/" + std::to_string(mapped.size()) + "_" + fs::path(media).filename().string();
                auto data = readFile(media);
                if (!data) { failed = data.error(); return; }
                zip.add(inner, std::move(data.value()), false); // media is already compressed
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
    auto zipR = ZipArchive::read(path);
    if (!zipR) return zipR.error();
    auto& zip = zipR.value();
    const auto* mime = zip.find("mimetype");
    if (!mime || std::string(mime->begin(), mime->end()) != "application/x-qassimz-draft")
        return makeError("not a Qassimz Draft document");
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
        forEachMediaRef(json.value(), [&](Json& field) {
            std::string media = field.asString();
            if (media.rfind("package:", 0) != 0 || failed) return;
            std::string inner = media.substr(8);
            fs::path out = dir / fs::path(inner).filename();
            if (!fs::exists(out)) {
                const auto* data = zip.find(inner);
                if (!data) { failed = makeError("missing packaged media " + inner); return; }
                // Crash-safe: an interrupted unpack never leaves a half-written file that a later open would
                // mistake for the real media (the exists() check above would skip it forever).
                const auto u8 = out.u8string();
                if (auto w = writeFileAtomic(std::string(u8.begin(), u8.end()), data->data(), data->size()); !w) {
                    failed = w.error();
                    return;
                }
            }
            field = out.string();
        });
        if (failed) return *failed;
    }
    return Project::fromJson(json.value());
}

} // namespace qd
