#include "qd/interop/Psd.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <zlib.h>

#include "qd/core/JobSystem.h"
#include "qd/core/Log.h"
#include "qd/core/SafeFile.h"

namespace qd::psd {

namespace {

// The file, read where it is asked for: the whole of it is never held.
class File {
public:
    explicit File(const std::string& path) : m_f(pathFromUtf8(path), std::ios::binary) {
        if (!m_f) return;
        m_f.seekg(0, std::ios::end);
        const auto n = m_f.tellg();
        m_size = n > 0 ? static_cast<size_t>(n) : 0;
    }
    explicit File(std::span<const uint8_t> held) : m_held(held.data()), m_size(held.size()) {}  // or bytes somebody holds
    bool ok() const { return m_held || m_f.is_open(); }
    size_t size() const { return m_size; }
    bool read(size_t at, uint8_t* to, size_t n) {
        if (n > m_size || at > m_size - n) return false;
        if (m_held) { std::copy_n(m_held + at, n, to); return true; }
        const std::lock_guard lock(m_lock);
        m_f.clear();
        m_f.seekg(static_cast<std::streamoff>(at));
        m_f.read(reinterpret_cast<char*>(to), static_cast<std::streamsize>(n));
        return static_cast<size_t>(m_f.gcount()) == n;
    }

private:
    const uint8_t* m_held = nullptr;
    std::ifstream m_f;
    std::mutex m_lock;
    size_t m_size = 0;
};

class Reader {
public:
    explicit Reader(File& f) : m_f(f) {}
    bool ok() const { return !m_fail; }
    size_t pos() const { return m_p; }
    size_t size() const { return m_f.size(); }
    void seek(size_t p) { if (p > size()) m_fail = true; else m_p = p; }
    void skip(uint64_t n) { if (n > size() - m_p) { m_fail = true; m_p = size(); } else m_p += static_cast<size_t>(n); }
    // End of a block of `len` bytes starting here, never past the file (a longer block marks the read failed).
    size_t endOf(uint64_t len) {
        if (len > size() - m_p) { m_fail = true; return size(); }
        return m_p + static_cast<size_t>(len);
    }
    bool has(size_t n) const { return n <= size() - m_p; }  // m_p never passes the end; this form cannot wrap

    uint8_t u8() {
        if (!has(1)) { m_fail = true; return 0; }
        if (m_p < m_at || m_p >= m_at + m_window.size()) {
            m_window.resize(std::min(kWindow, size() - m_p));
            m_at = m_p;
            if (!m_f.read(m_at, m_window.data(), m_window.size())) { m_fail = true; m_window.clear(); return 0; }
        }
        return m_window[m_p++ - m_at];
    }
    uint16_t u16() { uint16_t v = static_cast<uint16_t>(u8() << 8); return static_cast<uint16_t>(v | u8()); }
    uint32_t u32() { uint32_t v = static_cast<uint32_t>(u16()) << 16; return v | u16(); }
    uint64_t u64() { uint64_t v = static_cast<uint64_t>(u32()) << 32; return v | u32(); }
    int16_t i16() { return static_cast<int16_t>(u16()); }
    int32_t i32() { return static_cast<int32_t>(u32()); }
    std::vector<uint8_t> bytes(size_t n) {
        if (!has(n)) { m_fail = true; return {}; }
        std::vector<uint8_t> b(n);
        if (n && !m_f.read(m_p, b.data(), n)) { m_fail = true; return {}; }
        m_p += n;
        return b;
    }
    std::string str(size_t n) {
        if (!has(n)) { m_fail = true; return {}; }
        std::string s(n, '\0');
        for (char& c : s) c = static_cast<char>(u8());
        return s;
    }

private:
    static constexpr size_t kWindow = 1 << 16;
    File& m_f;
    std::vector<uint8_t> m_window;
    size_t m_at = 0, m_p = 0;
    bool m_fail = false;
};

BlendMode mapBlend(const std::string& key) {
    if (key == "mul ") return BlendMode::Multiply;
    if (key == "scrn") return BlendMode::Screen;
    if (key == "over") return BlendMode::Overlay;
    if (key == "dark") return BlendMode::Darken;
    if (key == "lite") return BlendMode::Lighten;
    if (key == "diff") return BlendMode::Difference;
    if (key == "sLit") return BlendMode::SoftLight;
    if (key == "hLit") return BlendMode::HardLight;
    if (key == "lddg") return BlendMode::Add; // linear dodge (add)
    if (key != "norm" && key != "pass") QD_WARN("PSD blend mode '{}' not supported yet, using normal", key);
    return BlendMode::Normal;
}

std::string utf16beToUtf8(const uint8_t* p, size_t chars) {
    std::string out;
    for (size_t i = 0; i < chars; ++i) {
        uint32_t c = static_cast<uint32_t>(p[i * 2] << 8 | p[i * 2 + 1]);
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < chars) {
            uint32_t lo = static_cast<uint32_t>(p[(i + 1) * 2] << 8 | p[(i + 1) * 2 + 1]);
            c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
            ++i;
        }
        if (c == 0) break;
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) { out += static_cast<char>(0xC0 | (c >> 6)); out += static_cast<char>(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { out += static_cast<char>(0xE0 | (c >> 12)); out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F)); }
        else { out += static_cast<char>(0xF0 | (c >> 18)); out += static_cast<char>(0x80 | ((c >> 12) & 0x3F)); out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F)); }
    }
    return out;
}

// The patterns of a document: each a few planes of its own, raw or in runs, 8 or 16 bits deep.
void patternsIn(Reader& r, size_t end, std::vector<Document::Pattern>& out) {
    while (r.pos() + 20 <= end && out.size() < 2000) {
        const uint32_t length = r.u32();
        const size_t next = std::min(end, r.endOf(length) + (4 - length % 4) % 4);
        Document::Pattern p;
        const uint32_t version = r.u32(), mode = r.u32();
        r.skip(4);
        const uint32_t letters = r.u32();
        if (version != 1 || !r.has(size_t(letters) * 2) || r.pos() + size_t(letters) * 2 > next) { r.seek(next); continue; }
        p.name = utf16beToUtf8(r.bytes(size_t(letters) * 2).data(), letters);
        p.id = r.str(r.u8());
        std::vector<uint8_t> table;
        if (mode == 2) { table = r.bytes(768); r.skip(4); }
        r.skip(8);  // a version and the length of what follows
        const int32_t top = r.i32(), left = r.i32(), bottom = r.i32(), right = r.i32();
        const uint32_t planes = r.u32();
        const int64_t w = int64_t(right) - left, h = int64_t(bottom) - top;
        if (!r.ok() || w < 1 || h < 1 || w > 8192 || h > 8192 || planes > 56 || (mode != 1 && mode != 2 && mode != 3)) { r.seek(next); continue; }
        p.width = static_cast<int>(w);
        p.height = static_cast<int>(h);
        const size_t n = static_cast<size_t>(w * h);
        p.rgba.assign(n * 4, 255);
        size_t colour = 0;
        for (uint32_t k = 0; k < planes + 2 && r.pos() + 8 <= next; ++k) {
            const uint32_t written = r.u32();
            if (!written) continue;
            const uint32_t size = r.u32();
            if (!size) continue;
            const size_t after = std::min(next, r.endOf(size));
            r.skip(4);
            const int32_t t = r.i32(), l = r.i32(), b = r.i32(), rr = r.i32();
            const int depth = r.u16(), how = r.u8();
            const size_t to = k < planes ? colour++ : 3, bps = static_cast<size_t>(depth) / 8;
            if (int64_t(rr) - l == w && int64_t(b) - t == h && (depth == 8 || depth == 16) && to < 4 && (how == 0 || how == 1)) {
                const size_t row = static_cast<size_t>(w) * bps;
                std::vector<uint32_t> counts(static_cast<size_t>(h), static_cast<uint32_t>(row));
                if (how == 1) for (uint32_t& c : counts) c = r.u16();
                std::vector<uint8_t> line(row);
                for (size_t y = 0; y < counts.size() && r.has(counts[y]) && r.pos() + counts[y] <= after; ++y) {
                    const std::vector<uint8_t> in = r.bytes(counts[y]);
                    if (how == 0) std::copy_n(in.begin(), std::min(in.size(), row), line.begin());
                    else
                        for (size_t i = 0, o = 0; i < in.size() && o < row;) {
                            const uint8_t c = in[i++];
                            if (c < 128) { const size_t m = std::min({size_t(c) + 1, in.size() - i, row - o}); std::copy_n(in.begin() + static_cast<std::ptrdiff_t>(i), m, line.begin() + static_cast<std::ptrdiff_t>(o)); i += m; o += m; }
                            else if (c > 128 && i < in.size()) { const size_t m = std::min(size_t(257 - c), row - o); std::fill_n(line.begin() + static_cast<std::ptrdiff_t>(o), m, in[i++]); o += m; }
                        }
                    for (size_t x = 0; x < static_cast<size_t>(w); ++x) p.rgba[(y * static_cast<size_t>(w) + x) * 4 + to] = line[x * bps];
                }
            }
            r.seek(after);
        }
        if (mode == 1) for (size_t i = 0; i < n; ++i) p.rgba[i * 4 + 1] = p.rgba[i * 4 + 2] = p.rgba[i * 4];
        if (mode == 2 && table.size() == 768) for (size_t i = 0; i < n; ++i) { const size_t v = p.rgba[i * 4]; for (size_t c = 0; c < 3; ++c) p.rgba[i * 4 + c] = table[v * 3 + c]; }
        out.push_back(std::move(p));
        r.seek(next);
    }
}

bool isAdjustment(const std::string& key) {
    static constexpr std::string_view keys[] = {"levl", "curv", "expA", "hue2", "nvrt", "post", "thrs", "brit", "blnc", "blwh", "phfl", "mixr", "clrL", "selc", "grdm", "vibA"};
    return std::ranges::find(keys, std::string_view(key)) != std::end(keys);
}

// Largest channel plane read (a 32000 x 32000 16-bit plane is 2 GB; larger documents are refused, not allocated).
constexpr size_t kMaxPlaneBytes = size_t(2) << 30;

// One channel of a picture, decoded a few rows at a time from the first on.
class Plane {
public:
    // The data after its compression word, at `at`; a layer's ends at `end`. With `counts` the rows' packed sizes were
    // somewhere else (the composite keeps those of all its channels first). Nothing when it cannot be what it says.
    static std::optional<Plane> open(File& f, size_t at, size_t end, int compression, int w, int h, int depth, bool psb, const uint32_t* counts = nullptr) {
        const size_t bps = static_cast<size_t>(depth) / 8;
        if (w <= 0 || h <= 0 || bps == 0 || compression < 0 || compression > 3 || at > f.size()) return std::nullopt;
        Plane p;
        p.m_f = &f;
        p.m_at = at;
        p.m_end = std::min(end, f.size());
        p.m_how = compression;
        p.m_bps = bps;
        p.m_row = static_cast<size_t>(w) * bps;
        // Before anything is allocated: raw data must be in the file; PackBits expands at most 128 bytes per 2 read, and
        // deflate 1032 per byte.
        const size_t all = p.m_row * static_cast<size_t>(h), left = f.size() - at, zipped = p.m_end > at ? p.m_end - at : 0;
        if (all > kMaxPlaneBytes || (compression == 0 && all > left) || (compression == 1 && all / 64 > left) || (compression >= 2 && all / 1032 > zipped)) return std::nullopt;
        if (compression == 1) {
            p.m_counts.resize(static_cast<size_t>(h));
            if (counts) std::copy_n(counts, h, p.m_counts.begin());
            else {
                Reader r(f);
                r.seek(at);
                for (uint32_t& n : p.m_counts) n = psb ? r.u32() : r.u16();
                if (!r.ok()) return std::nullopt;
                p.m_at = r.pos();
            }
        } else if (compression >= 2) {
            p.m_zip.reset(new z_stream{});
            if (inflateInit(p.m_zip.get()) != Z_OK) return std::nullopt;
        }
        return p;
    }

    // The next rows as 8-bit samples, `step` bytes apart (of 16 bits, the high byte).
    bool next(int rows, uint8_t* out, size_t step) {
        std::vector<uint8_t> raw(m_row * static_cast<size_t>(rows));
        if (!(m_how == 0 ? stored(raw) : m_how == 1 ? packed(raw) : zipped(raw))) return false;
        for (size_t i = 0; i < raw.size(); i += m_bps, out += step) *out = raw[i];
        return true;
    }

private:
    struct EndInflate { void operator()(z_stream* z) const { inflateEnd(z); delete z; } };

    bool stored(std::vector<uint8_t>& raw) {
        if (!m_f->read(m_at, raw.data(), raw.size())) return false;
        m_at += raw.size();
        return true;
    }
    bool packed(std::vector<uint8_t>& raw) {
        const size_t rows = raw.size() / m_row;
        uint64_t total = 0;
        for (size_t y = 0; y < rows; ++y) total += m_counts[m_y + y];
        if (total > m_f->size() - m_at) return false;
        std::vector<uint8_t> in(static_cast<size_t>(total));
        if (!in.empty() && !m_f->read(m_at, in.data(), in.size())) return false;
        size_t from = 0;
        for (size_t y = 0; y < rows; ++y) {
            uint8_t* row = raw.data() + m_row * y;
            const size_t end = from + m_counts[m_y + y];
            for (size_t p = from, x = 0; p < end && x < m_row;) {
                const auto n = static_cast<int8_t>(in[p++]);
                if (n >= 0) {
                    const size_t many = std::min({static_cast<size_t>(n) + 1, m_row - x, end - p});
                    std::memcpy(row + x, in.data() + p, many);
                    x += many;
                    p += static_cast<size_t>(n) + 1;
                } else if (n != -128 && p < end) {
                    const size_t many = std::min(static_cast<size_t>(1 - n), m_row - x);
                    std::memset(row + x, in[p++], many);
                    x += many;
                }
            }
            from = end;
        }
        m_at += in.size();
        m_y += rows;
        return true;
    }
    bool zipped(std::vector<uint8_t>& raw) {
        z_stream& z = *m_zip;
        for (size_t done = 0; done < raw.size() && !m_over;) {  // a stream that ends early leaves the rest clear
            if (z.avail_in == 0) {
                m_in.resize(std::min<size_t>(1 << 16, m_end > m_at ? m_end - m_at : 0));
                if (m_in.empty() || !m_f->read(m_at, m_in.data(), m_in.size())) return false;
                m_at += m_in.size();
                z.next_in = m_in.data();
                z.avail_in = static_cast<uInt>(m_in.size());
            }
            const auto room = static_cast<uInt>(std::min<size_t>(raw.size() - done, 1 << 30));
            z.next_out = raw.data() + done;
            z.avail_out = room;
            const int r = inflate(&z, Z_NO_FLUSH);
            if (r != Z_OK && r != Z_STREAM_END && r != Z_BUF_ERROR) return false;
            done += room - z.avail_out;
            m_over = r == Z_STREAM_END;
        }
        if (m_how == 3)  // each sample as the step from the one before
            for (size_t y = 0; y < raw.size(); y += m_row) {
                uint8_t* row = raw.data() + y;
                if (m_bps == 1) for (size_t x = 1; x < m_row; ++x) row[x] = static_cast<uint8_t>(row[x] + row[x - 1]);
                else for (size_t x = 2; x + 1 < m_row; x += 2) {
                    const int v = (row[x] << 8 | row[x + 1]) + (row[x - 2] << 8 | row[x - 1]);
                    row[x] = static_cast<uint8_t>(v >> 8);
                    row[x + 1] = static_cast<uint8_t>(v);
                }
            }
        return true;
    }

    File* m_f = nullptr;
    size_t m_at = 0, m_end = 0, m_row = 0, m_bps = 1, m_y = 0;
    int m_how = 0;
    std::vector<uint32_t> m_counts;
    std::unique_ptr<z_stream, EndInflate> m_zip;
    std::vector<uint8_t> m_in;
    bool m_over = false;
};

// Red, green, blue and alpha as RGBA rows; a missing alpha is solid, and one colour plane is grey.
Rows rgbaRows(std::array<std::optional<Plane>, 4>& planes, int w, bool gray) {
    return [&planes, w, gray](int, int rows, uint8_t* out) {
        std::array<char, 4> ok{1, 1, 1, 1};
        JobSystem::instance().parallelFor(0, 4, 1, [&](size_t from, size_t to) {
            for (size_t c = from; c < to; ++c)
                if (planes[c]) ok[c] = planes[c]->next(rows, out + c, 4);
        });
        if (std::ranges::find(ok, char{0}) != ok.end()) return false;
        const size_t n = static_cast<size_t>(w) * static_cast<size_t>(rows);
        if (gray) for (size_t i = 0; i < n; ++i) out[i * 4 + 1] = out[i * 4 + 2] = out[i * 4];
        if (!planes[3]) for (size_t i = 0; i < n; ++i) out[i * 4 + 3] = 255;
        return true;
    };
}

} // namespace

// Photoshop composites in the document's gamma-encoded space (not linear light).
// To reproduce Photoshop's look exactly, we temporarily encode layers to sRGB values,
// composite with the same blend math, then decode the result back to linear.
namespace {
Image encodedCopy(const Image& lin) {
    Image out(lin.width(), lin.height());
    const float* s = lin.data();
    float* d = out.data();
    for (size_t i = 0; i < lin.pixelCount(); ++i, s += 4, d += 4) {
        float a = s[3];
        if (a <= 1e-6f) continue;
        for (int c = 0; c < 3; ++c) d[c] = linearToSrgb(s[c] / a) * a;
        d[3] = a;
    }
    return out;
}
void decodeInPlace(Image& enc) {
    float* d = enc.data();
    for (size_t i = 0; i < enc.pixelCount(); ++i, d += 4) {
        float a = d[3];
        if (a <= 1e-6f) continue;
        for (int c = 0; c < 3; ++c) d[c] = srgbToLinear(std::min(1.0f, d[c] / a)) * a;
    }
}
} // namespace

Image Document::flatten(Color background) const {
    Image out = encodedCopy(ops::solid(width, height, background));
    for (const auto& l : layers) {
        if (!l.visible || l.isGroupMarker || l.pixels.empty()) continue;
        ops::composite(out, encodedCopy(l.pixels), Mat3::translate(Vec2(float(l.left), float(l.top))), l.opacity, l.blend);
    }
    decodeInPlace(out);
    return out;
}

namespace {
Result<void> loadInto(Document& doc, const std::string& path, const Receiver& to) {
    File f(path);
    if (!f.ok()) return makeError("cannot open " + path);
    Reader r(f);

    if (r.str(4) != "8BPS") return makeError("not a Photoshop file");
    const uint16_t version = r.u16();
    if (version != 1 && version != 2) return makeError("unsupported PSD version");
    doc.isPsb = version == 2;
    r.skip(6);
    const int channels = r.u16();
    doc.height = static_cast<int>(r.u32());
    doc.width = static_cast<int>(r.u32());
    doc.depth = r.u16();
    const int mode = r.u16();
    // The format's own limits: 1..56 channels, 30000 px a side (PSB 300000).
    const int maxSide = doc.isPsb ? 300000 : 30000;
    if (channels < 1 || channels > 56) return makeError("PSD has an invalid channel count");
    if (doc.width < 1 || doc.height < 1 || doc.width > maxSide || doc.height > maxSide)
        return makeError("PSD has an invalid size");
    if (doc.depth != 8 && doc.depth != 16) return makeError("only 8/16-bit PSD supported (file is " + std::to_string(doc.depth) + "-bit)");
    if (mode != 3 && mode != 1) return makeError("only RGB and Grayscale PSD supported (color mode " + std::to_string(mode) + ")");
    const bool gray = mode == 1;
    const bool psb = doc.isPsb;

    r.skip(r.u32()); // color mode data
    {   // image resources: only the light that layer effects share
        const size_t length = r.u32(), end = r.pos() + length;
        while (r.ok() && r.pos() + 12 <= end) {
            if (r.str(4) != "8BIM") break;
            const uint16_t id = r.u16();
            const uint8_t name = r.u8();
            r.skip(name + (name % 2 == 0 ? 1u : 0u));
            const size_t size = r.u32(), next = r.pos() + size + size % 2;
            if (id == 1005 && size >= 16) {  // pixels an inch as 16.16, whatever unit it is shown in
                const float ppi = static_cast<float>(r.u32()) / 65536.0f;
                if (ppi >= 1 && ppi <= 30000) doc.ppi = ppi;
            }
            if (id == 1032 && size >= 16) {  // the grid and the guides, in 32nds of a pixel
                r.skip(12);
                for (uint32_t n = std::min<uint32_t>({r.u32(), static_cast<uint32_t>((size - 16) / 5), 1000}); n; --n) {
                    const float at = static_cast<float>(r.i32()) / 32;
                    doc.guides.push_back({r.u8() == 0, at});
                }
            }
            if (id == 1037 && size >= 4) doc.lightAngle = std::clamp(r.i32(), -360, 360);
            if (id == 1049 && size >= 4) doc.lightAltitude = std::clamp(r.i32(), 0, 90);
            if (next > end) break;
            r.seek(next);
        }
        r.seek(end);
    }

    // ---- layer & mask information
    const uint64_t lmLen = psb ? r.u64() : r.u32();
    const size_t lmEnd = r.endOf(lmLen);
    if (lmLen > 0) {
        const uint64_t liLen = psb ? r.u64() : r.u32();
        const size_t liEnd = r.endOf(liLen);
        // What the whole document has besides its layers lies after them, and is needed for them: the patterns.
        const size_t layersAt = r.pos();
        r.seek(liEnd);
        if (r.has(4) && r.pos() + 4 <= lmEnd) {
            r.skip(r.u32());
            while (r.pos() + 12 <= lmEnd) {
                const std::string sig = r.str(4);
                if (sig != "8BIM" && sig != "8B64") break;
                const std::string key = r.str(4);
                const bool longLen = psb && (key == "LMsk" || key == "Lr16" || key == "Lr32" || key == "Layr" || key == "Mt16" || key == "Mt32" || key == "Mtrn" || key == "Alph" || key == "FMsk" || key == "lnk2" || key == "lnkE" || key == "FEid" || key == "FXid" || key == "PxSD");
                const uint64_t len = longLen ? r.u64() : r.u32();
                const size_t end = r.endOf(len);
                if (key == "Patt" || key == "Pat2" || key == "Pat3") patternsIn(r, end, doc.patterns);
                r.seek(end + (4 - len % 4) % 4);
            }
        }
        r.seek(layersAt);
        if (liLen > 0) {
            // A negative count means the first alpha channel holds the merged transparency; the layers are |count|.
            // Widened before negating: -(-32768) does not fit in 16 bits.
            const int count = std::abs(static_cast<int>(r.i16()));
            // Each layer record takes at least 34 bytes, so a count the remaining bytes cannot hold is a corrupt file.
            if (static_cast<size_t>(count) * 34 > r.size() - r.pos()) return makeError("corrupt layer count");
            struct ChanInfo { int16_t id; uint64_t len; };
            struct Rec { Layer layer; int w = 0, h = 0; std::vector<ChanInfo> chans; std::string groupKey; int maskChannel = -2; };
            std::vector<Rec> recs(static_cast<size_t>(count));
            for (auto& rec : recs) {
                const int32_t top = r.i32(), left = r.i32(), bottom = r.i32(), right = r.i32();
                // Layers may lie partly off the canvas, but no side can be longer than the format allows.
                // Turned round, they are an empty layer: Photoshop writes such ones.
                const int64_t lw = std::max<int64_t>(0, int64_t(right) - left), lh = std::max<int64_t>(0, int64_t(bottom) - top);
                if (lw > maxSide || lh > maxSide) return makeError("corrupt layer bounds");
                rec.layer.top = top; rec.layer.left = left;
                rec.w = static_cast<int>(lw); rec.h = static_cast<int>(lh);
                const int nch = r.u16();
                if (nch > 56) return makeError("corrupt layer channel count");
                for (int c = 0; c < nch; ++c) rec.chans.push_back({r.i16(), psb ? r.u64() : r.u32()});
                if (r.str(4) != "8BIM") return makeError("corrupt layer record");
                rec.layer.blendKey = r.str(4);
                rec.layer.blend = mapBlend(rec.layer.blendKey);
                rec.layer.opacity = r.u8() / 255.0f;
                rec.layer.clipped = r.u8() != 0;
                const uint8_t flags = r.u8();
                rec.layer.visible = (flags & 0x02) == 0;
                rec.layer.lockAlpha = (flags & 0x01) != 0;
                r.u8(); // filler
                const uint32_t extraLen = r.u32();
                const size_t extraEnd = r.endOf(extraLen);
                const uint32_t maskLen = r.u32();
                const size_t maskEnd = r.endOf(maskLen);
                if (maskLen >= 18) {
                    auto& m = rec.layer.mask;
                    const int32_t mt = r.i32(), ml = r.i32(), mb = r.i32(), mr = r.i32();
                    const auto place = [&](int32_t t, int32_t l, int32_t b, int32_t w) {
                        const int64_t mw = std::max<int64_t>(0, int64_t(w) - l), mh = std::max<int64_t>(0, int64_t(b) - t);
                        if (mw > maxSide || mh > maxSide) return false;
                        m.top = t; m.left = l; m.width = static_cast<int>(mw); m.height = static_cast<int>(mh);
                        return true;
                    };
                    if (!place(mt, ml, mb, mr)) return makeError("corrupt layer mask bounds");
                    m.present = true;
                    m.outside = r.u8();
                    uint8_t maskFlags = r.u8();
                    const bool more = (maskFlags & 16) != 0;
                    // A layer with an outline too has both together in this mask, and the painted one by itself in another.
                    if (maskLen >= 36 && std::ranges::any_of(rec.chans, [](const ChanInfo& c) { return c.id == -3; })) {
                        maskFlags = r.u8();
                        m.outside = r.u8();
                        const int32_t rt = r.i32(), rl = r.i32(), rb = r.i32(), rr = r.i32();
                        rec.maskChannel = -3;
                        if (!place(rt, rl, rb, rr)) return makeError("corrupt layer mask bounds");
                    }
                    else if (maskFlags & 8) m.present = false;  // only the outline, drawn: nothing was painted
                    if (more && r.pos() < maskEnd) {
                        const uint8_t which = r.u8();
                        const auto real = [&] { const double v = std::bit_cast<double>(r.u64()); return static_cast<float>(std::isfinite(v) ? std::clamp(v, 0.0, 1000.0) : 0.0); };
                        if (which & 1) m.density = r.u8() / 255.0f;
                        if (which & 2) m.feather = real();
                        if (which & 4) m.outlineDensity = r.u8() / 255.0f;
                        if (which & 8) m.outlineFeather = real();
                    }
                    m.linked = (maskFlags & 1) == 0;
                    m.enabled = (maskFlags & 2) == 0;
                }
                r.seek(maskEnd);
                const uint32_t rangesLen = r.u32();
                const size_t rangesEnd = r.endOf(rangesLen);
                if (!gray) for (size_t k = 0; k < 4 && r.pos() + 8 <= rangesEnd; ++k) for (uint8_t& v : rec.layer.ranges[k]) v = r.u8();
                r.seek(rangesEnd);
                const uint8_t nameLen = r.u8();
                rec.layer.name = r.str(nameLen);
                r.skip((4 - ((nameLen + 1) % 4)) % 4);
                // Additional layer info blocks (we read Unicode name and section dividers).
                while (r.pos() + 12 <= extraEnd) {
                    std::string sig = r.str(4);
                    if (sig != "8BIM" && sig != "8B64") break;
                    std::string key = r.str(4);
                    const bool longLen = psb && (key == "LMsk" || key == "Lr16" || key == "Lr32" || key == "Layr" ||
                                                 key == "Mt16" || key == "Mt32" || key == "Mtrn" || key == "Alph" ||
                                                 key == "FMsk" || key == "lnk2" || key == "FEid" || key == "FXid" || key == "PxSD");
                    const uint64_t len = longLen ? r.u64() : r.u32();
                    const size_t blockEnd = r.endOf(len);
                    if (key == "luni") {
                        uint32_t chars = r.u32();
                        if (r.has(size_t(chars) * 2)) rec.layer.name = utf16beToUtf8(r.bytes(size_t(chars) * 2).data(), chars);
                    } else if (key == "lsct" || key == "lsdk") {
                        uint32_t type = r.u32();
                        rec.layer.isGroupMarker = type == 1 || type == 2 || type == 3;
                        rec.layer.group = type == 1 ? Layer::Group::Open : type == 2 ? Layer::Group::Closed : type == 3 ? Layer::Group::End : Layer::Group::None;
                        if (len >= 12) {
                            r.str(4);
                            rec.groupKey = r.str(4);
                        }
                    } else if (key == "iOpa" && len >= 1) {
                        rec.layer.fill = r.u8() / 255.0f;
                    } else if (key == "brst") {
                        for (uint64_t n = std::min<uint64_t>(len / 4, 8); n; --n) if (const uint32_t c = r.u32(); c < 3) rec.layer.channels[c] = false;
                    } else if (key == "tsly" && len >= 1) {
                        rec.layer.shapes = r.u8() != 0;
                    } else if (key == "knko" && len >= 1) {
                        const uint8_t how = r.u8();
                        rec.layer.knockout = how == 1 ? Layer::Knockout::Shallow : how == 2 ? Layer::Knockout::Deep : Layer::Knockout::None;
                    } else if (key == "lnsr" && len >= 4) {
                        rec.layer.background = r.str(4) == "bgnd";
                    } else if (key == "clbl" && len >= 1) {
                        rec.layer.clipsTogether = r.u8() != 0;
                    } else if (key == "lspf" && len >= 4) {
                        const uint32_t locks = r.u32();
                        rec.layer.lockAlpha = rec.layer.lockAlpha || (locks & 1);
                        rec.layer.locked = (locks & 0x80000000u) != 0 || (locks & 7) == 7;
                    } else if ((key == "SoCo" || key == "vmsk" || key == "vsms" || key == "vstk" || key == "vscg" || key == "GdFl" || key == "PtFl" || key == "lfx2" || key == "lmfx" || key == "lfxs" || key == "infx" || key == "CgEd" || key == "fxrp" || key == "TySh") && len <= 4 << 20 && r.has(static_cast<size_t>(len))) {
                        rec.layer.blocks[key] = r.bytes(static_cast<size_t>(len));
                    } else if (isAdjustment(key) && len <= (key == "clrL" ? 64 << 20 : 1 << 20) && r.has(static_cast<size_t>(len))) {
                        rec.layer.adjustKey = key;
                        rec.layer.adjustData = r.bytes(static_cast<size_t>(len));
                    }
                    r.seek(blockEnd + (len % 2)); // blocks are even-padded in practice
                    if (r.pos() > extraEnd) r.seek(extraEnd);
                }
                r.seek(extraEnd);
                if (rec.groupKey.size() == 4) rec.layer.blendKey = rec.groupKey;  // a group's own mode ("pass" by default)
            }
            for (Rec& rec : recs) doc.layers.push_back(std::move(rec.layer));
            // Channel image data, in the same order as the records.
            for (size_t i = 0; i < recs.size(); ++i) {
                const Rec& rec = recs[i];
                const Layer& layer = doc.layers[i];
                std::array<std::optional<Plane>, 4> planes;
                for (const ChanInfo& ch : rec.chans) {
                    const size_t end = r.endOf(ch.len);
                    if (const Layer::Mask& m = layer.mask; ch.id == rec.maskChannel && m.present && m.width > 0 && m.height > 0 && ch.len >= 2) {
                        const int comp = r.u16();
                        auto plane = Plane::open(f, r.pos(), end, comp, m.width, m.height, doc.depth, psb);
                        const Rows rows = [&](int, int n, uint8_t* out) { return plane->next(n, out, 1); };
                        if (!plane || (to.mask && !to.mask(doc, i, rows))) return makeError("failed to decode the mask of layer '" + layer.name + "'");
                    } else if (rec.w > 0 && rec.h > 0 && ch.id >= -1 && ch.id <= 2 && ch.len >= 2) {
                        // The vector mask's channel (-3) is a picture of an outline this reader does not keep.
                        const int comp = r.u16();
                        auto& plane = planes[ch.id == -1 ? 3 : static_cast<size_t>(ch.id)];
                        plane = Plane::open(f, r.pos(), end, comp, rec.w, rec.h, doc.depth, psb);
                        if (!plane) return makeError("failed to decode layer '" + layer.name + "'");
                    }
                    r.seek(end);
                }
                if (!planes[0] || (!gray && (!planes[1] || !planes[2]))) continue;
                if (to.layer && !to.layer(doc, i, rec.w, rec.h, rgbaRows(planes, rec.w, gray))) return makeError("failed to decode layer '" + layer.name + "'");
            }
        }
        r.seek(lmEnd);
    }

    // ---- merged composite
    if (r.has(2) && to.composite) {
        const int comp = r.u16(), w = doc.width, h = doc.height;
        const size_t colours = gray ? 1 : 3, used = std::min(static_cast<size_t>(channels), colours + 1);
        std::array<std::optional<Plane>, 4> planes;
        bool whole = used >= colours && comp <= 1;
        if (whole && comp == 1) {  // the row sizes of all channels come first
            const size_t rows = static_cast<size_t>(channels) * static_cast<size_t>(h);
            whole = r.has(rows * (psb ? 4 : 2));
            std::vector<uint32_t> counts(whole ? rows : 0);
            for (uint32_t& n : counts) n = psb ? r.u32() : r.u16();
            uint64_t at = r.pos();
            for (size_t c = 0; whole && c < used; ++c) {
                const uint32_t* mine = counts.data() + c * static_cast<size_t>(h);
                auto& plane = planes[c == colours ? 3 : c];
                if (at <= r.size()) plane = Plane::open(f, static_cast<size_t>(at), r.size(), comp, w, h, doc.depth, psb, mine);
                whole = plane.has_value();
                for (int y = 0; y < h; ++y) at += mine[y];
            }
        } else if (whole) {
            const size_t bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * (static_cast<size_t>(doc.depth) / 8);
            for (size_t c = 0; whole && c < used; ++c) {
                auto& plane = planes[c == colours ? 3 : c];
                plane = Plane::open(f, r.pos() + c * bytes, r.size(), comp, w, h, doc.depth, psb);
                whole = plane.has_value();
            }
        }
        if (!whole || !to.composite(doc, rgbaRows(planes, w, gray))) QD_WARN("PSD composite image could not be decoded; use Document::flatten()");
    }
    QD_INFO("PSD {}x{} {}-bit, {} layers", doc.width, doc.height, doc.depth, doc.layers.size());
    return {};
}
} // namespace

Result<Document> load(const std::string& path, const Receiver& to) {
    Document doc;
    if (auto r = loadInto(doc, path, to); !r) return r.error();
    return doc;
}

Result<Document> load(const std::string& path) {
    Document doc;
    const auto image = [](int w, int h, const Rows& rows) {
        std::vector<uint8_t> px(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
        return rows(0, h, px.data()) ? Image::fromRGBA8(px.data(), w, h, w * 4) : Image();
    };
    const Receiver keep{
        [&](const Document&, size_t i, int w, int h, const Rows& rows) { doc.layers[i].pixels = image(w, h, rows); return !doc.layers[i].pixels.empty(); },
        [&](const Document&, size_t i, const Rows& rows) {
            Layer::Mask& m = doc.layers[i].mask;
            m.grey.resize(static_cast<size_t>(m.width) * static_cast<size_t>(m.height));
            return rows(0, m.height, m.grey.data());
        },
        [&](const Document&, const Rows& rows) { doc.composite = image(doc.width, doc.height, rows); return !doc.composite.empty(); }};
    if (auto r = loadInto(doc, path, keep); !r) return r.error();
    return doc;
}


// ---------------------------------------------------------------------------------------------
// Writer
// ---------------------------------------------------------------------------------------------
namespace {

struct Out {
    std::vector<uint8_t> b;
    void u8(uint8_t v) { b.push_back(v); }
    void u16(uint16_t v) { u8(uint8_t(v >> 8)); u8(uint8_t(v)); }
    void i16(int16_t v) { u16(uint16_t(v)); }
    void u32(uint32_t v) { u16(uint16_t(v >> 16)); u16(uint16_t(v)); }
    void i32(int32_t v) { u32(uint32_t(v)); }
    void str(const char* s) { while (*s) u8(uint8_t(*s++)); }
    void bytes(const std::vector<uint8_t>& v) { b.insert(b.end(), v.begin(), v.end()); }
    size_t mark() { size_t m = b.size(); u32(0); return m; }  // placeholder for a length
    void patch(size_t m) { patch(m, uint32_t(b.size() - m - 4)); }
    void patch(size_t m, uint32_t len) {
        b[m] = uint8_t(len >> 24); b[m + 1] = uint8_t(len >> 16); b[m + 2] = uint8_t(len >> 8); b[m + 3] = uint8_t(len);
    }
    void padTo(size_t from, size_t mult) { while ((b.size() - from) % mult) u8(0); }
};

// PackBits (Apple RLE), as Photoshop uses per scanline, onto the end of `o`.
void packBits(const uint8_t* p, size_t n, std::vector<uint8_t>& o) {
    size_t i = 0;
    while (i < n) {
        size_t run = 1;
        while (i + run < n && run < 128 && p[i + run] == p[i]) ++run;
        if (run >= 2) {
            o.push_back(uint8_t(257 - run));
            o.push_back(p[i]);
            i += run;
            continue;
        }
        size_t j = i;
        while (j < n && j - i < 128 && !(j + 1 < n && p[j] == p[j + 1])) ++j;
        if (j == i) j = i + 1;
        o.push_back(uint8_t(j - i - 1));
        o.insert(o.end(), p + i, p + j);
        i = j;
    }
}

// Straight (un-premultiplied) sRGB 8-bit rows of an image.
Rows rowsOf(const Image& img) {
    return [&img](int y, int rows, uint8_t* out) {
        const size_t w = static_cast<size_t>(img.width());
        const float* s = img.data() + static_cast<size_t>(y) * w * 4;
        for (size_t i = 0; i < w * static_cast<size_t>(rows); ++i, s += 4, out += 4) {
            const float a = std::clamp(s[3], 0.0f, 1.0f);
            for (int c = 0; c < 3; ++c) {
                const float v = a > 1e-6f ? linearToSrgb(std::clamp(s[c] / a, 0.0f, 1.0f)) : 0.0f;
                out[c] = uint8_t(std::lround(v * 255.0f));
            }
            out[3] = uint8_t(std::lround(a * 255.0f));
        }
        return true;
    };
}

// The channels of a picture, RLE-compressed in bands of rows. The sizes must be known before the first byte is written,
// so everything is packed once up front; bands past `room` keep only their sizes and are packed again when written.
class Packed {
public:
    Packed() = default;
    Packed(Rows rows, int w, int h, size_t channels, std::atomic<int64_t>& room) : m_rows(std::move(rows)), m_w(w), m_h(h), m_channels(channels) {
        const size_t bands = (static_cast<size_t>(h) + kBand - 1) / kBand;
        m_counts.assign(channels, std::vector<uint16_t>(static_cast<size_t>(h)));
        m_kept.assign(channels, std::vector<std::vector<uint8_t>>(bands));
        std::atomic<bool> good{true};
        JobSystem::instance().parallelFor(0, bands, 1, [&](size_t from, size_t to) {
            for (size_t b = from; b < to; ++b) {
                const std::vector<uint8_t> px = read(b);
                if (px.empty()) { good = false; return; }
                for (size_t c = 0; c < channels; ++c) {
                    std::vector<uint8_t> packed = pack(px, b, c, m_counts[c].data());
                    const auto n = static_cast<int64_t>(packed.size());
                    if (room.fetch_sub(n) >= n) {
                        packed.shrink_to_fit();
                        m_kept[c][b] = std::move(packed);
                    } else {
                        room.fetch_add(n);
                    }
                }
            }
        });
        m_good = good;
    }
    bool good() const { return m_good; }
    uint64_t dataBytes(size_t c) const {
        uint64_t n = 0;
        if (c < m_counts.size()) for (const uint16_t v : m_counts[c]) n += v;
        return n;
    }
    // With the compression word and the row sizes, as a layer's channel is stored.
    uint64_t channelBytes(size_t c) const { return 2 + (c < m_counts.size() ? m_counts[c].size() * 2 : 0) + dataBytes(c); }
    void sizes(size_t c, Out& o) const { if (c < m_counts.size()) for (const uint16_t v : m_counts[c]) o.u16(v); }
    Result<void> write(size_t c, const FileSink& sink) const {
        if (c >= m_kept.size()) return {};
        const auto& kept = m_kept[c];
        const size_t together = 8;
        for (size_t first = 0; first < kept.size(); first += together) {
            const size_t last = std::min(kept.size(), first + together);
            std::array<std::vector<uint8_t>, 8> again;
            std::atomic<bool> good{true};
            JobSystem::instance().parallelFor(first, last, 1, [&](size_t from, size_t to) {
                for (size_t b = from; b < to; ++b) {
                    if (!kept[b].empty()) continue;  // a band is never empty: every row packs to two bytes at least
                    const std::vector<uint8_t> px = read(b);
                    if (px.empty()) { good = false; return; }
                    again[b - first] = pack(px, b, c, nullptr);
                }
            });
            if (!good) return makeError("PSD save: a layer could not be read");
            for (size_t b = first; b < last; ++b) {
                const auto& bytes = kept[b].empty() ? again[b - first] : kept[b];
                if (auto r = sink(bytes.data(), bytes.size()); !r) return r;
            }
        }
        return {};
    }

private:
    static constexpr size_t kBand = 256;  // a row of the photo engine's tiles
    size_t rowsIn(size_t band) const { return std::min(kBand, static_cast<size_t>(m_h) - band * kBand); }
    std::vector<uint8_t> read(size_t band) const {
        const size_t rows = rowsIn(band);
        std::vector<uint8_t> px(static_cast<size_t>(m_w) * rows * m_channels);
        if (!m_rows(static_cast<int>(band * kBand), static_cast<int>(rows), px.data())) px.clear();
        return px;
    }
    std::vector<uint8_t> pack(const std::vector<uint8_t>& px, size_t band, size_t c, uint16_t* counts) const {
        const size_t w = static_cast<size_t>(m_w), rows = rowsIn(band);
        std::vector<uint8_t> out, row(w);
        for (size_t y = 0; y < rows; ++y) {
            const uint8_t* p = px.data() + y * w * m_channels + c;
            for (size_t x = 0; x < w; ++x, p += m_channels) row[x] = *p;
            const size_t before = out.size();
            packBits(row.data(), w, out);
            if (counts) counts[band * kBand + y] = static_cast<uint16_t>(out.size() - before);
        }
        return out;
    }

    Rows m_rows;
    int m_w = 0, m_h = 0;
    size_t m_channels = 0;
    std::vector<std::vector<uint16_t>> m_counts;            // per channel, per row
    std::vector<std::vector<std::vector<uint8_t>>> m_kept;  // per channel, per band; empty = packed again
    bool m_good = true;
};

const char* blendKeyFor(BlendMode m) {
    switch (m) {
    case BlendMode::Normal: return "norm";
    case BlendMode::Add: return "lddg";
    case BlendMode::Multiply: return "mul ";
    case BlendMode::Screen: return "scrn";
    case BlendMode::Overlay: return "over";
    case BlendMode::Darken: return "dark";
    case BlendMode::Lighten: return "lite";
    case BlendMode::Difference: return "diff";
    case BlendMode::SoftLight: return "sLit";
    case BlendMode::HardLight: return "hLit";
    }
    return "norm";
}

std::u16string utf8ToUtf16(const std::string& s) {
    std::u16string out;
    for (size_t i = 0; i < s.size();) {
        uint32_t c = uint8_t(s[i]);
        int n = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
        c = n == 0 ? c : n == 1 ? c & 0x1F : n == 2 ? c & 0x0F : c & 0x07;
        ++i;
        for (int k = 0; k < n && i < s.size(); ++k, ++i) c = (c << 6) | (uint8_t(s[i]) & 0x3F);
        if (c >= 0x10000) {
            c -= 0x10000;
            out.push_back(char16_t(0xD800 + (c >> 10)));
            out.push_back(char16_t(0xDC00 + (c & 0x3FF)));
        } else {
            out.push_back(char16_t(c));
        }
    }
    return out;
}

void patternsOut(Out& o, std::span<const Document::Pattern> patterns) {
    for (const Document::Pattern& p : patterns) {
        const size_t n = static_cast<size_t>(p.width) * p.height;
        if (p.width < 1 || p.height < 1 || p.rgba.size() != n * 4 || p.id.size() > 255) continue;
        const size_t from = o.mark();
        o.u32(1); o.u32(3);
        o.i16(static_cast<int16_t>(p.height)); o.i16(static_cast<int16_t>(p.width));
        const std::u16string name = utf8ToUtf16(p.name);
        o.u32(uint32_t(name.size() + 1));
        for (const char16_t c : name) o.u16(uint16_t(c));
        o.u16(0);
        o.u8(uint8_t(p.id.size())); o.str(p.id.c_str());
        o.u32(3);
        const size_t list = o.mark();
        o.i32(0); o.i32(0); o.i32(p.height); o.i32(p.width);
        o.u32(24);
        for (int k = 0; k < 26; ++k) {
            const int plane = k < 3 ? k : k == 25 ? 3 : -1;
            o.u32(plane >= 0 ? 1 : 0);
            if (plane < 0) continue;
            o.u32(uint32_t(23 + n));
            o.u32(8);
            o.i32(0); o.i32(0); o.i32(p.height); o.i32(p.width);
            o.u16(8); o.u8(0);
            for (size_t i = 0; i < n; ++i) o.b.push_back(p.rgba[i * 4 + static_cast<size_t>(plane)]);
        }
        o.patch(list);
        o.patch(from);
        o.padTo(from, 4);
    }
}

} // namespace

Result<void> save(const std::string& path, const Document& doc, size_t packedInMemory) {
    if (doc.width <= 0 || doc.height <= 0) return makeError("PSD save: empty document");
    if (doc.width > 30000 || doc.height > 30000) return makeError("PSD save: larger than 30000 px needs PSB");
    Out o;
    // Header: RGB + alpha composite, 8 bit.
    o.str("8BPS"); o.u16(1);
    for (int i = 0; i < 6; ++i) o.u8(0);
    o.u16(4); o.u32(uint32_t(doc.height)); o.u32(uint32_t(doc.width)); o.u16(8); o.u16(3);
    o.u32(0);  // colour mode data
    const size_t resources = o.mark();
    if (doc.ppi != 72 && doc.ppi >= 1 && doc.ppi <= 30000) {  // image resources: the resolution, when it says something
        const auto fixed = static_cast<uint32_t>(std::lround(static_cast<double>(doc.ppi) * 65536));
        o.str("8BIM"); o.u16(1005); o.u16(0); o.u32(16);
        for (int i = 0; i < 2; ++i) { o.u32(fixed); o.u16(1); o.u16(1); }
    }
    if (!doc.guides.empty()) {
        const size_t n = std::min<size_t>(doc.guides.size(), 1000), size = 16 + n * 5;
        o.str("8BIM"); o.u16(1032); o.u16(0); o.u32(static_cast<uint32_t>(size));
        o.u32(1); o.u32(576); o.u32(576); o.u32(static_cast<uint32_t>(n));
        for (size_t i = 0; i < n; ++i) { o.u32(static_cast<uint32_t>(static_cast<int32_t>(std::lround(doc.guides[i].at * 32)))); o.u8(doc.guides[i].vertical ? 0 : 1); }
        if (size % 2) o.u8(0);
    }
    o.patch(resources);

    // Layer and mask information.
    const size_t lmi = o.mark();
    const size_t li = o.mark();
    const size_t liStart = o.b.size();
    std::vector<const Layer*> layers;
    int depth = 0;
    for (const auto& l : doc.layers) {
        if (l.group == Layer::Group::End) ++depth;
        else if (l.isGroupMarker && --depth < 0) return makeError("PSD save: a group has no beginning");
        layers.push_back(&l);
    }
    if (depth != 0) return makeError("PSD save: a group is not closed");
    o.i16(int16_t(-int(layers.size())));  // negative: first alpha channel is the composite's transparency

    std::atomic<int64_t> room{static_cast<int64_t>(packedInMemory)};
    std::vector<Packed> packed(layers.size()), packedMasks(layers.size());
    uint64_t channelData = 0;
    for (size_t k = 0; k < layers.size(); ++k) {
        const Layer& l = *layers[k];
        const int w = l.rows ? l.width : l.pixels.width(), h = l.rows ? l.height : l.pixels.height();
        if (w > 0 && h > 0) packed[k] = Packed(l.rows ? l.rows : rowsOf(l.pixels), w, h, 4, room);
        o.i32(l.top); o.i32(l.left); o.i32(l.top + h); o.i32(l.left + w);
        const Layer::Mask& m = l.mask;
        const bool maskPixels = m.present && m.width > 0 && m.height > 0 && (m.rows || m.grey.size() == static_cast<size_t>(m.width) * m.height);
        if (maskPixels) {
            const auto held = [&m](int y, int rows, uint8_t* out) {
                std::copy_n(m.grey.data() + static_cast<size_t>(y) * m.width, static_cast<size_t>(rows) * m.width, out);
                return true;
            };
            packedMasks[k] = Packed(m.rows ? m.rows : Rows(held), m.width, m.height, 1, room);
        }
        if (!packed[k].good() || !packedMasks[k].good()) return makeError("PSD save: layer '" + l.name + "' could not be read");
        o.u16(uint16_t(m.present ? 5 : 4));
        const int16_t ids[4] = {-1, 0, 1, 2};
        const size_t src[4] = {3, 0, 1, 2};
        for (int c = 0; c < 4; ++c) {
            const uint64_t bytes = packed[k].channelBytes(src[c]);
            channelData += bytes;
            o.i16(ids[c]);
            o.u32(uint32_t(bytes));
        }
        if (m.present) {
            o.i16(-2);
            const uint64_t bytes = packedMasks[k].channelBytes(0);
            channelData += bytes;
            o.u32(uint32_t(bytes));
        }
        const std::string mode = l.blendKey.size() == 4 ? l.blendKey : std::string(blendKeyFor(l.blend));
        o.str("8BIM");
        o.str(mode == "pass" ? "norm" : mode.c_str());
        o.u8(uint8_t(std::lround(std::clamp(l.opacity, 0.0f, 1.0f) * 255.0f)));
        o.u8(uint8_t(l.clipped ? 1 : 0));
        // Flags: bit 0 = transparency locked, bit 1 = hidden, bits 3-4 = the pixels mean nothing (groups, adjustments).
        o.u8(uint8_t((l.lockAlpha ? 1 : 0) | (l.visible ? 0 : 2) | (l.isGroupMarker || !l.adjustKey.empty() ? 0x18 : 0)));
        o.u8(0);
        const size_t extra = o.mark();
        if (m.present) {
            const bool more = m.density < 1 || m.feather > 0;
            const size_t block = o.mark();
            o.i32(m.top); o.i32(m.left);
            o.i32(m.top + (maskPixels ? m.height : 0)); o.i32(m.left + (maskPixels ? m.width : 0));
            o.u8(m.outside);
            o.u8(uint8_t((m.linked ? 0 : 1) | (m.enabled ? 0 : 2) | (more ? 16 : 0)));
            if (more) {
                o.u8(uint8_t((m.density < 1 ? 1 : 0) | (m.feather > 0 ? 2 : 0)));
                if (m.density < 1) o.u8(uint8_t(std::lround(std::clamp(m.density, 0.0f, 1.0f) * 255)));
                if (m.feather > 0) { const auto bits = std::bit_cast<uint64_t>(static_cast<double>(m.feather)); o.u32(uint32_t(bits >> 32)); o.u32(uint32_t(bits)); }
                if ((o.b.size() - block) % 2) o.u8(0);
            } else {
                o.u16(0);
            }
            o.patch(block);
        } else {
            o.u32(0);
        }
        if (l.ranges == Layer{}.ranges) o.u32(0);  // blending ranges
        else {
            o.u32(40);
            for (const auto& k : l.ranges) for (const uint8_t v : k) o.u8(v);
            for (int k = 0; k < 2; ++k) o.u32(0x0000FFFF);  // the transparency's
        }
        // Pascal name (legacy, ASCII only), padded to 4 bytes.
        std::string ascii;
        for (unsigned char ch : l.name) ascii += ch < 0x80 ? char(ch) : '_';
        if (ascii.size() > 255) ascii.resize(255);
        const size_t nameStart = o.b.size();
        o.u8(uint8_t(ascii.size()));
        o.str(ascii.c_str());
        o.padTo(nameStart, 4);
        // 'luni': the real Unicode name (Arabic etc.).
        const std::u16string u = utf8ToUtf16(l.name);
        o.str("8BIM"); o.str("luni");
        const size_t lu = o.mark();
        o.u32(uint32_t(u.size()));
        for (char16_t ch : u) o.u16(uint16_t(ch));
        if ((o.b.size() - lu - 4) % 4) o.u16(0);
        o.patch(lu);
        if (l.isGroupMarker) {
            o.str("8BIM"); o.str("lsct");
            o.u32(12);
            o.u32(l.group == Layer::Group::End ? 3u : l.group == Layer::Group::Closed ? 2u : 1u);
            o.str("8BIM"); o.str(mode.c_str());
        }
        if (l.fill < 1.0f) {
            o.str("8BIM"); o.str("iOpa");
            o.u32(4);
            o.u8(uint8_t(std::lround(std::clamp(l.fill, 0.0f, 1.0f) * 255.0f)));
            o.u8(0); o.u16(0);
        }
        if (const auto off = static_cast<uint32_t>(std::ranges::count(l.channels, false))) {
            o.str("8BIM"); o.str("brst"); o.u32(off * 4);
            for (uint32_t c = 0; c < 3; ++c) if (!l.channels[c]) o.u32(c);
        }
        if (!l.shapes) { o.str("8BIM"); o.str("tsly"); o.u32(4); o.u32(0); }
        if (l.knockout != Layer::Knockout::None) { o.str("8BIM"); o.str("knko"); o.u32(4); o.u8(l.knockout == Layer::Knockout::Deep ? 2 : 1); o.u8(0); o.u16(0); }
        if (!l.clipsTogether) {
            o.str("8BIM"); o.str("clbl");
            o.u32(4);
            o.u32(0);
        }
        if (l.locked || l.lockAlpha) {
            o.str("8BIM"); o.str("lspf");
            o.u32(4);
            o.u32(l.locked ? 0x80000007u : 1u);
        }
        for (const char* key : {"lfx2", "lmfx", "lfxs", "infx", "CgEd", "TySh"}) {
            const auto it = l.blocks.find(key);
            if (it == l.blocks.end()) continue;
            o.str("8BIM"); o.str(key);
            const size_t block = o.mark(), from = o.b.size();
            o.bytes(it->second);
            o.padTo(from, 4);
            o.patch(block);
        }
        if (l.adjustKey.size() == 4) {
            o.str("8BIM"); o.str(l.adjustKey.c_str());
            const size_t block = o.mark(), from = o.b.size();
            o.bytes(l.adjustData);
            o.padTo(from, 4);
            o.patch(block);
        }
        o.patch(extra);
    }
    // Flattened composite (what viewers and "maximize compatibility" readers show). Always kept once packed: to make it
    // again is to flatten the document again.
    const Image made = doc.compositeRows || !doc.composite.empty() ? Image() : doc.flatten();
    const Image& picture = doc.composite.empty() ? made : doc.composite;
    std::atomic<int64_t> all{std::numeric_limits<int64_t>::max()};
    const Packed composite(doc.compositeRows ? doc.compositeRows : rowsOf(picture), doc.width, doc.height, 4, all);
    if (!composite.good()) return makeError("PSD save: the picture could not be flattened");

    const uint64_t info = o.b.size() - liStart + channelData, pad = (4 - info % 4) % 4;
    // The patterns the layers name, for whoever opens it: each three planes and its opacity, as they are.
    Out besides;
    if (!doc.patterns.empty()) {
        besides.str("8BIM"); besides.str("Patt");
        const size_t block = besides.mark();
        patternsOut(besides, doc.patterns);
        besides.patch(block);
    }
    uint64_t total = o.b.size() + besides.b.size() + channelData + pad + 6 + 4 * uint64_t{2} * static_cast<uint64_t>(doc.height);
    for (size_t c = 0; c < 4; ++c) total += composite.dataBytes(c);
    if (total > uint64_t{1} << 31) return makeError("the file would be over 2 GB, the most a .psd can be; save it as .ftd");
    o.patch(li, uint32_t(info + pad));
    o.patch(lmi, uint32_t(4 + info + pad + 4 + besides.b.size()));  // the layers' length and theirs, the global mask's, the patterns

    return writeFileAtomic(path, [&](const FileSink& sink) -> Result<void> {
        const auto put = [&sink](const Out& part) { return sink(part.b.data(), part.b.size()); };
        if (auto r = put(o); !r) return r;
        const auto channel = [&](const Packed& p, size_t c) -> Result<void> {
            Out head;
            head.u16(1);  // RLE
            p.sizes(c, head);
            if (auto r = put(head); !r) return r;
            return p.write(c, sink);
        };
        for (size_t k = 0; k < layers.size(); ++k) {
            for (const size_t c : {3, 0, 1, 2})
                if (auto r = channel(packed[k], c); !r) return r;
            if (layers[k]->mask.present)
                if (auto r = channel(packedMasks[k], 0); !r) return r;
        }
        Out rest;
        for (uint64_t i = 0; i < pad; ++i) rest.u8(0);
        rest.u32(0);  // global layer mask info
        rest.b.insert(rest.b.end(), besides.b.begin(), besides.b.end());
        rest.u16(1);
        for (size_t c = 0; c < 4; ++c) composite.sizes(c, rest);
        if (auto r = put(rest); !r) return r;
        for (size_t c = 0; c < 4; ++c)
            if (auto r = composite.write(c, sink); !r) return r;
        return {};
    });
}

std::vector<Document::Pattern> readPatterns(std::span<const uint8_t> bytes) {
    std::vector<Document::Pattern> out;
    if (bytes.empty()) return out;
    File f(bytes);
    Reader r(f);
    patternsIn(r, bytes.size(), out);
    return out;
}
std::vector<uint8_t> writePatterns(std::span<const Document::Pattern> patterns) {
    Out o;
    patternsOut(o, patterns);
    return std::move(o.b);
}

} // namespace qd::psd
