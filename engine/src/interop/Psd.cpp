#include "qd/interop/Psd.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <zlib.h>

#include "qd/core/Log.h"

namespace qd::psd {

namespace {

class Reader {
public:
    explicit Reader(std::vector<uint8_t> d) : m_d(std::move(d)) {}
    bool ok() const { return !m_fail; }
    size_t pos() const { return m_p; }
    size_t size() const { return m_d.size(); }
    void seek(size_t p) { if (p > m_d.size()) m_fail = true; else m_p = p; }
    void skip(uint64_t n) { if (n > m_d.size() - m_p) { m_fail = true; m_p = m_d.size(); } else m_p += static_cast<size_t>(n); }
    const uint8_t* ptr() const { return m_d.data() + m_p; }
    // End of a block of `len` bytes starting here, never past the file (a longer block marks the read failed).
    size_t endOf(uint64_t len) {
        if (len > m_d.size() - m_p) { m_fail = true; return m_d.size(); }
        return m_p + static_cast<size_t>(len);
    }
    bool has(size_t n) const { return n <= m_d.size() - m_p; }  // m_p never passes the end; this form cannot wrap

    uint8_t u8() { if (!has(1)) { m_fail = true; return 0; } return m_d[m_p++]; }
    uint16_t u16() { uint16_t v = static_cast<uint16_t>(u8() << 8); return static_cast<uint16_t>(v | u8()); }
    uint32_t u32() { uint32_t v = static_cast<uint32_t>(u16()) << 16; return v | u16(); }
    uint64_t u64() { uint64_t v = static_cast<uint64_t>(u32()) << 32; return v | u32(); }
    int16_t i16() { return static_cast<int16_t>(u16()); }
    int32_t i32() { return static_cast<int32_t>(u32()); }
    std::string str(size_t n) {
        if (!has(n)) { m_fail = true; return {}; }
        std::string s(reinterpret_cast<const char*>(ptr()), n);
        m_p += n;
        return s;
    }

private:
    std::vector<uint8_t> m_d;
    size_t m_p = 0;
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

bool isAdjustment(const std::string& key) {
    static constexpr std::string_view keys[] = {"levl", "curv", "expA", "hue2", "nvrt", "post", "thrs", "brit", "blnc", "blwh", "phfl", "mixr", "clrL", "selc", "grdm", "vibA"};
    return std::ranges::find(keys, std::string_view(key)) != std::end(keys);
}

// Largest channel plane read (a 32000 x 32000 16-bit plane is 2 GB; larger documents are refused, not allocated).
constexpr size_t kMaxPlaneBytes = size_t(2) << 30;

// Decodes one channel plane (w*h samples of `depth` bits) into 8-bit values.
bool decodePlane(Reader& r, int compression, int w, int h, int depth, bool psb, size_t dataEnd,
                 const uint16_t* rowCountsOverride, std::vector<uint8_t>& out) {
    const int bps = depth / 8;
    if (w <= 0 || h <= 0 || bps <= 0) return false;
    const size_t rowBytes = static_cast<size_t>(w) * bps;
    const size_t planeBytes = rowBytes * static_cast<size_t>(h);
    // Before allocating: raw data must be in the file; PackBits expands at most 128 bytes per 2 read.
    const size_t left = r.size() > r.pos() ? r.size() - r.pos() : 0;
    if (compression == 0 && planeBytes > left) return false;
    if (compression == 1 && planeBytes / 64 > left) return false;
    if (planeBytes > kMaxPlaneBytes) return false;
    std::vector<uint8_t> raw(planeBytes);
    if (compression == 0) {
        if (!r.has(raw.size())) return false;
        std::memcpy(raw.data(), r.ptr(), raw.size());
        r.skip(raw.size());
    } else if (compression == 1) {
        std::vector<uint32_t> counts(static_cast<size_t>(h));
        for (int y = 0; y < h; ++y) counts[y] = rowCountsOverride ? rowCountsOverride[y] : (psb ? r.u32() : r.u16());
        for (int y = 0; y < h; ++y) {
            const size_t end = r.endOf(counts[y]);
            uint8_t* row = raw.data() + rowBytes * y;
            size_t x = 0;
            while (r.pos() < end && x < rowBytes) {
                int8_t n = static_cast<int8_t>(r.u8());
                if (n >= 0) { for (int k = 0; k <= n && x < rowBytes; ++k) row[x++] = r.u8(); }
                else if (n != -128) { uint8_t v = r.u8(); for (int k = 0; k < 1 - n && x < rowBytes; ++k) row[x++] = v; }
            }
            r.seek(end);
        }
    } else if (compression == 2 || compression == 3) {
        size_t len = dataEnd > r.pos() ? dataEnd - r.pos() : 0;
        uLongf outLen = static_cast<uLongf>(raw.size());
        if (uncompress(raw.data(), &outLen, r.ptr(), static_cast<uLong>(len)) != Z_OK) return false;
        r.skip(len);
        if (compression == 3) { // delta prediction per row
            for (int y = 0; y < h; ++y) {
                uint8_t* row = raw.data() + rowBytes * y;
                if (bps == 1) for (int x = 1; x < w; ++x) row[x] = static_cast<uint8_t>(row[x] + row[x - 1]);
                else if (bps == 2) for (int x = 1; x < w; ++x) {
                    uint16_t prev = static_cast<uint16_t>(row[(x - 1) * 2] << 8 | row[(x - 1) * 2 + 1]);
                    uint16_t cur = static_cast<uint16_t>((row[x * 2] << 8 | row[x * 2 + 1]) + prev);
                    row[x * 2] = static_cast<uint8_t>(cur >> 8); row[x * 2 + 1] = static_cast<uint8_t>(cur & 0xFF);
                }
            }
        }
    } else {
        return false;
    }
    out.resize(static_cast<size_t>(w) * h);
    for (size_t i = 0; i < out.size(); ++i) out[i] = raw[i * bps]; // 16-bit: take high byte
    return r.ok();
}

Image planesToImage(int w, int h, const std::vector<uint8_t>* rgb[3], const std::vector<uint8_t>* alpha, bool gray) {
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
        rgba[i * 4 + 0] = (*rgb[0])[i];
        rgba[i * 4 + 1] = gray ? (*rgb[0])[i] : (*rgb[1])[i];
        rgba[i * 4 + 2] = gray ? (*rgb[0])[i] : (*rgb[2])[i];
        rgba[i * 4 + 3] = alpha ? (*alpha)[i] : 255;
    }
    return Image::fromRGBA8(rgba.data(), w, h, w * 4);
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

Result<Document> load(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return makeError("cannot open " + path);
    Reader r(std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()));

    if (r.str(4) != "8BPS") return makeError("not a Photoshop file");
    const uint16_t version = r.u16();
    if (version != 1 && version != 2) return makeError("unsupported PSD version");
    Document doc;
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
        (void)liEnd; // global layer mask info follows; we jump to lmEnd below
        if (liLen > 0) {
            // A negative count means the first alpha channel holds the merged transparency; the layers are |count|.
            // Widened before negating: -(-32768) does not fit in 16 bits.
            const int count = std::abs(static_cast<int>(r.i16()));
            // Each layer record takes at least 34 bytes, so a count the remaining bytes cannot hold is a corrupt file.
            if (static_cast<size_t>(count) * 34 > r.size() - r.pos()) return makeError("corrupt layer count");
            struct ChanInfo { int16_t id; uint64_t len; };
            struct Rec { Layer layer; int w = 0, h = 0; std::vector<ChanInfo> chans; std::string groupKey; };
            std::vector<Rec> recs(static_cast<size_t>(count));
            for (auto& rec : recs) {
                const int32_t top = r.i32(), left = r.i32(), bottom = r.i32(), right = r.i32();
                // Layers may lie partly off the canvas, but no side can be longer than the format allows.
                const int64_t lw = int64_t(right) - left, lh = int64_t(bottom) - top;
                if (lw < 0 || lh < 0 || lw > maxSide || lh > maxSide) return makeError("corrupt layer bounds");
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
                    const int64_t mw = int64_t(mr) - ml, mh = int64_t(mb) - mt;
                    if (mw < 0 || mh < 0 || mw > maxSide || mh > maxSide) return makeError("corrupt layer mask bounds");
                    m.present = true;
                    m.top = mt; m.left = ml; m.width = static_cast<int>(mw); m.height = static_cast<int>(mh);
                    m.outside = r.u8();
                    const uint8_t maskFlags = r.u8();
                    m.linked = (maskFlags & 1) == 0;
                    m.enabled = (maskFlags & 2) == 0;
                }
                r.seek(maskEnd);
                r.skip(r.u32()); // blending ranges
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
                        if (r.has(size_t(chars) * 2)) rec.layer.name = utf16beToUtf8(r.ptr(), chars);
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
                    } else if (key == "clbl" && len >= 1) {
                        rec.layer.clipsTogether = r.u8() != 0;
                    } else if (key == "lspf" && len >= 4) {
                        const uint32_t locks = r.u32();
                        rec.layer.lockAlpha = rec.layer.lockAlpha || (locks & 1);
                        rec.layer.locked = (locks & 0x80000000u) != 0 || (locks & 7) == 7;
                    } else if ((key == "SoCo" || key == "vmsk" || key == "vsms" || key == "vstk" || key == "vscg" || key == "GdFl" || key == "PtFl" || key == "lfx2" || key == "lmfx" || key == "lfxs" || key == "infx") && len <= 4 << 20 && r.has(static_cast<size_t>(len))) {
                        rec.layer.blocks[key].assign(r.ptr(), r.ptr() + len);
                    } else if (isAdjustment(key) && len <= 1 << 20 && r.has(static_cast<size_t>(len))) {
                        rec.layer.adjustKey = key;
                        rec.layer.adjustData.assign(r.ptr(), r.ptr() + len);
                    }
                    r.seek(blockEnd + (len % 2)); // blocks are even-padded in practice
                    if (r.pos() > extraEnd) r.seek(extraEnd);
                }
                r.seek(extraEnd);
                if (rec.groupKey.size() == 4) rec.layer.blendKey = rec.groupKey;  // a group's own mode ("pass" by default)
            }
            // Channel image data, in the same order as the records.
            for (auto& rec : recs) {
                std::vector<uint8_t> planes[4];
                bool hasAlpha = false;
                for (const auto& ch : rec.chans) {
                    const size_t start = r.pos(), end = start + static_cast<size_t>(ch.len);
                    if (auto& m = rec.layer.mask; ch.id == -2 && m.present && m.width > 0 && m.height > 0 && ch.len >= 2) {
                        const int comp = r.u16();
                        if (!decodePlane(r, comp, m.width, m.height, doc.depth, psb, end, nullptr, m.grey))
                            return makeError("failed to decode the mask of layer '" + rec.layer.name + "'");
                        r.seek(end);
                        continue;
                    }
                    // The vector mask's channel (-3) is a picture of an outline this reader does not keep.
                    if (rec.w <= 0 || rec.h <= 0 || ch.id < -1 || ch.id > 2 || ch.len < 2) { r.seek(end); continue; }
                    const int comp = r.u16();
                    std::vector<uint8_t> plane;
                    if (!decodePlane(r, comp, rec.w, rec.h, doc.depth, psb, end, nullptr, plane))
                        return makeError("failed to decode layer '" + rec.layer.name + "'");
                    int slot = ch.id == -1 ? 3 : ch.id;
                    if (slot == 3) hasAlpha = true;
                    planes[slot] = std::move(plane);
                    r.seek(end);
                }
                if (rec.w > 0 && rec.h > 0 && !planes[0].empty()) {
                    if (!gray && (planes[1].empty() || planes[2].empty())) continue;
                    const std::vector<uint8_t>* rgb[3] = {&planes[0], &planes[1], &planes[2]};
                    rec.layer.pixels = planesToImage(rec.w, rec.h, rgb, hasAlpha ? &planes[3] : nullptr, gray);
                }
                doc.layers.push_back(std::move(rec.layer));
            }
        }
        r.seek(lmEnd);
    }

    // ---- merged composite
    if (r.has(2)) {
        const int comp = r.u16();
        const int w = doc.width, h = doc.height;
        std::vector<std::vector<uint8_t>> planes(static_cast<size_t>(channels));
        std::vector<uint16_t> counts;
        if (comp == 1) { // all row counts for all channels come first
            for (int i = 0; i < channels * h; ++i) counts.push_back(static_cast<uint16_t>(psb ? r.u32() : r.u16()));
        }
        bool ok = true;
        for (int c = 0; c < channels && ok; ++c)
            ok = decodePlane(r, comp, w, h, doc.depth, psb, r.size(), comp == 1 ? counts.data() + c * h : nullptr, planes[c]);
        if (ok && !planes.empty()) {
            const int colorCh = gray ? 1 : 3;
            if (channels >= colorCh) {
                const std::vector<uint8_t>* rgb[3] = {&planes[0], gray ? &planes[0] : &planes[1], gray ? &planes[0] : &planes[2]};
                doc.composite = planesToImage(w, h, rgb, channels > colorCh ? &planes[colorCh] : nullptr, gray);
            }
        } else {
            QD_WARN("PSD composite image could not be decoded; use Document::flatten()");
        }
    }
    QD_INFO("PSD {}x{} {}-bit, {} layers", doc.width, doc.height, doc.depth, doc.layers.size());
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
    void patch(size_t m) {
        uint32_t len = uint32_t(b.size() - m - 4);
        b[m] = uint8_t(len >> 24); b[m + 1] = uint8_t(len >> 16); b[m + 2] = uint8_t(len >> 8); b[m + 3] = uint8_t(len);
    }
    void padTo(size_t from, size_t mult) { while ((b.size() - from) % mult) u8(0); }
};

// PackBits (Apple RLE), as Photoshop uses per scanline.
std::vector<uint8_t> packBits(const uint8_t* p, size_t n) {
    std::vector<uint8_t> o;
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
    return o;
}

// Straight (un-premultiplied) sRGB 8-bit planes R, G, B, A.
std::array<std::vector<uint8_t>, 4> toPlanes(const Image& img) {
    std::array<std::vector<uint8_t>, 4> pl;
    for (auto& p : pl) p.resize(img.pixelCount());
    const float* s = img.data();
    for (size_t i = 0; i < img.pixelCount(); ++i, s += 4) {
        float a = std::clamp(s[3], 0.0f, 1.0f);
        for (int c = 0; c < 3; ++c) {
            float v = a > 1e-6f ? linearToSrgb(std::clamp(s[c] / a, 0.0f, 1.0f)) : 0.0f;
            pl[c][i] = uint8_t(std::lround(v * 255.0f));
        }
        pl[3][i] = uint8_t(std::lround(a * 255.0f));
    }
    return pl;
}

// RLE-compressed channel: row byte counts followed by the packed rows.
struct Packed { std::vector<uint16_t> counts; std::vector<uint8_t> data; };
Packed packPlane(const std::vector<uint8_t>& plane, int w, int h) {
    Packed p;
    for (int y = 0; y < h; ++y) {
        auto row = packBits(plane.data() + size_t(y) * w, size_t(w));
        p.counts.push_back(uint16_t(row.size()));
        p.data.insert(p.data.end(), row.begin(), row.end());
    }
    return p;
}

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

} // namespace

Result<void> save(const std::string& path, const Document& doc) {
    if (doc.width <= 0 || doc.height <= 0) return makeError("PSD save: empty document");
    if (doc.width > 30000 || doc.height > 30000) return makeError("PSD save: larger than 30000 px needs PSB");
    Out o;
    // Header: RGB + alpha composite, 8 bit.
    o.str("8BPS"); o.u16(1);
    for (int i = 0; i < 6; ++i) o.u8(0);
    o.u16(4); o.u32(uint32_t(doc.height)); o.u32(uint32_t(doc.width)); o.u16(8); o.u16(3);
    o.u32(0);  // colour mode data
    o.u32(0);  // image resources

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

    std::vector<std::array<Packed, 4>> packed(layers.size());
    std::vector<Packed> packedMasks(layers.size());
    for (size_t k = 0; k < layers.size(); ++k) {
        const Layer& l = *layers[k];
        const int w = l.pixels.width(), h = l.pixels.height();
        if (w > 0 && h > 0) {
            auto pl = toPlanes(l.pixels);
            for (int c = 0; c < 4; ++c) packed[k][c] = packPlane(pl[c], w, h);
        }
        o.i32(l.top); o.i32(l.left); o.i32(l.top + h); o.i32(l.left + w);
        const Layer::Mask& m = l.mask;
        const bool maskPixels = m.present && m.width > 0 && m.height > 0 && m.grey.size() == static_cast<size_t>(m.width) * m.height;
        if (maskPixels) packedMasks[k] = packPlane(m.grey, m.width, m.height);
        o.u16(uint16_t(m.present ? 5 : 4));
        const int16_t ids[4] = {-1, 0, 1, 2};
        const int src[4] = {3, 0, 1, 2};
        for (int c = 0; c < 4; ++c) {
            const Packed& p = packed[k][src[c]];
            o.i16(ids[c]);
            o.u32(uint32_t(2 + p.counts.size() * 2 + p.data.size()));
        }
        if (m.present) {
            o.i16(-2);
            o.u32(uint32_t(2 + packedMasks[k].counts.size() * 2 + packedMasks[k].data.size()));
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
            o.u32(20);
            o.i32(m.top); o.i32(m.left);
            o.i32(m.top + (maskPixels ? m.height : 0)); o.i32(m.left + (maskPixels ? m.width : 0));
            o.u8(m.outside);
            o.u8(uint8_t((m.linked ? 0 : 1) | (m.enabled ? 0 : 2)));
            o.u16(0);
        } else {
            o.u32(0);
        }
        o.u32(0);  // blending ranges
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
        for (const char* key : {"lfx2", "lmfx", "lfxs", "infx"}) {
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
    for (size_t k = 0; k < layers.size(); ++k) {
        const int src[4] = {3, 0, 1, 2};
        for (int c = 0; c < 4; ++c) {
            const Packed& p = packed[k][src[c]];
            o.u16(1);  // RLE
            for (uint16_t n : p.counts) o.u16(n);
            o.bytes(p.data);
        }
        if (layers[k]->mask.present) {
            o.u16(1);
            for (uint16_t n : packedMasks[k].counts) o.u16(n);
            o.bytes(packedMasks[k].data);
        }
    }
    o.padTo(liStart, 4);
    o.patch(li);
    o.u32(0);  // global layer mask info
    o.patch(lmi);

    // Flattened composite (what viewers and "maximize compatibility" readers show).
    const Image comp = doc.composite.empty() ? doc.flatten() : doc.composite;
    auto pl = toPlanes(comp);
    std::array<Packed, 4> cp;
    for (int c = 0; c < 4; ++c) cp[c] = packPlane(pl[c], comp.width(), comp.height());
    o.u16(1);
    for (int c = 0; c < 4; ++c)
        for (uint16_t n : cp[c].counts) o.u16(n);
    for (int c = 0; c < 4; ++c) o.bytes(cp[c].data);

    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary);
        if (!f) return makeError("PSD save: cannot write " + path);
        f.write(reinterpret_cast<const char*>(o.b.data()), std::streamsize(o.b.size()));
        if (!f) return makeError("PSD save: write failed " + path);
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) return makeError("PSD save: " + ec.message());
    return {};
}

} // namespace qd::psd
