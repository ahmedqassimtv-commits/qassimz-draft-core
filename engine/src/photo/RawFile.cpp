// The files of cameras: how their numbers are found and unpacked. Every read is checked against the end of the file,
// because a file can say anything.
#include "qd/photo/RawFile.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "qd/core/JobSystem.h"

namespace qd::photo {
namespace {
constexpr size_t kMost = 160'000'000;  // pixels of a sensor
void eachPart(size_t from, size_t to, size_t least, const std::function<void(size_t, size_t)>& fn) { JobSystem::instance().parallelFor(from, to, least, fn); }

struct Bytes {  // what lies past the end is nought
    std::span<const uint8_t> d;
    bool big = false;
    uint8_t u8(size_t at) const { return at < d.size() ? d[at] : uint8_t{0}; }
    uint16_t u16(size_t at) const { const unsigned a = u8(at), b = u8(at + 1); return static_cast<uint16_t>(big ? a << 8 | b : b << 8 | a); }
    uint32_t u32(size_t at) const { const uint32_t a = u16(at), b = u16(at + 2); return big ? a << 16 | b : b << 16 | a; }
    std::span<const uint8_t> part(size_t at, size_t n) const { return at >= d.size() ? std::span<const uint8_t>{} : d.subspan(at, std::min(n, d.size() - at)); }
    bool is(size_t at, std::string_view s) const { return at + s.size() <= d.size() && std::equal(s.begin(), s.end(), d.begin() + static_cast<std::ptrdiff_t>(at), [](char a, uint8_t b) { return static_cast<uint8_t>(a) == b; }); }
};

struct Tag { uint16_t type = 0; uint32_t count = 0; size_t at = 0; };
struct Dir {
    std::map<uint16_t, Tag> tags;
    size_t base = 0;                 // what its offsets are counted from
    bool big = false;
    const Tag* find(uint16_t id) const { const auto it = tags.find(id); return it == tags.end() ? nullptr : &it->second; }
};
size_t sizeOf(uint16_t type) { constexpr std::array<uint8_t, 14> k{0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8, 4}; return type < k.size() ? k[type] : 0; }

Dir readDir(Bytes f, size_t at, size_t base, size_t* next = nullptr) {
    Dir d;
    d.base = base;
    d.big = f.big;
    const size_t n = f.u16(at);
    if (at + 2 > f.d.size() || n > 1024) return d;
    for (size_t i = 0; i < n; ++i) {
        const size_t e = at + 2 + i * 12;
        if (e + 12 > f.d.size()) return d;
        Tag t{f.u16(e + 2), f.u32(e + 4), e + 8};
        const size_t bytes = sizeOf(t.type) * t.count;
        if (bytes > 4) t.at = base + f.u32(e + 8);
        if (bytes == 0 || t.at + bytes > f.d.size()) { if (bytes == 0) continue; t.count = 0; }
        d.tags.emplace(f.u16(e), t);
    }
    if (next) *next = f.u32(at + 2 + n * 12);
    return d;
}
double value(Bytes f, const Dir& d, uint16_t id, size_t i = 0, double without = 0) {
    f.big = d.big;
    const Tag* t = d.find(id);
    if (!t || i >= t->count) return without;
    const size_t at = t->at + i * sizeOf(t->type);
    switch (t->type) {
    case 1: case 2: case 7: return f.u8(at);
    case 6: return static_cast<int8_t>(f.u8(at));
    case 3: return f.u16(at);
    case 8: return static_cast<int16_t>(f.u16(at));
    case 4: case 13: return f.u32(at);
    case 9: return static_cast<int32_t>(f.u32(at));
    case 5: { const double q = f.u32(at + 4); return q > 0 ? f.u32(at) / q : without; }
    case 10: { const double q = static_cast<int32_t>(f.u32(at + 4)); return q != 0 ? static_cast<int32_t>(f.u32(at)) / q : without; }
    case 11: return static_cast<double>(std::bit_cast<float>(f.u32(at)));
    case 12: { const uint64_t a = f.u32(at), b = f.u32(at + 4); return std::bit_cast<double>(f.big ? a << 32 | b : b << 32 | a); }
    default: return without;
    }
}
size_t whole(Bytes f, const Dir& d, uint16_t id, size_t i = 0, size_t without = 0) { const double v = value(f, d, id, i, static_cast<double>(without)); return std::isfinite(v) && v >= 0 && v < 4.3e9 ? static_cast<size_t>(v) : without; }
std::string words(Bytes f, const Dir& d, uint16_t id) {
    const Tag* t = d.find(id);
    if (!t) return {};
    std::string s;
    for (const uint8_t c : f.part(t->at, std::min<size_t>(t->count, 200))) { if (!c) break; s += c >= 32 && c < 127 ? static_cast<char>(c) : ' '; }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

// ---------------------------------------------------------------- bits, most significant first
class Bits {
public:
    Bits(std::span<const uint8_t> d, bool jpeg) : m_d(d), m_jpeg(jpeg) {}
    uint32_t peek(int n) {
        if (n == 0) return 0;
        while (m_have < n) feed();
        return static_cast<uint32_t>(m_bits >> (m_have - n)) & ((1u << n) - 1);
    }
    void drop(int n) { m_have -= n; }
    uint32_t take(int n) { const uint32_t v = peek(n); drop(n); return v; }
    bool spent() const { return m_past > 64; }
    void align() {  // after a restart mark
        m_have = 0;
        m_bits = 0;
        while (m_at + 1 < m_d.size() && !(m_d[m_at] == 0xFF && m_d[m_at + 1] >= 0xD0 && m_d[m_at + 1] <= 0xD7)) ++m_at;
        m_at += 2;
    }

private:
    void feed() {
        uint8_t v = 0;
        if (m_at < m_d.size()) {
            v = m_d[m_at];
            if (m_jpeg && v == 0xFF) { if (m_at + 1 < m_d.size() && m_d[m_at + 1] != 0) { v = 0; ++m_past; } else m_at += 2; }  // a mark: nothing more
            else ++m_at;
        } else ++m_past;
        m_bits = m_bits << 8 | v;
        m_have += 8;
    }
    std::span<const uint8_t> m_d;
    uint64_t m_bits = 0;
    size_t m_at = 0;
    int m_have = 0, m_past = 0;
    bool m_jpeg;
};
class Codes {  // of how many bits the next difference has; the shortest are the commonest
public:
    bool make(std::span<const uint8_t> counts, std::span<const uint8_t> values) {
        m_longest = 0;
        for (size_t i = 0; i < counts.size(); ++i) if (counts[i]) m_longest = static_cast<int>(i) + 1;
        if (m_longest == 0 || m_longest > 16) return false;
        m_table.assign(size_t{1} << m_longest, 0);
        size_t code = 0, n = 0;
        for (int len = 1; len <= m_longest; ++len) for (int i = 0; i < counts[static_cast<size_t>(len) - 1]; ++i, ++n) {
            const size_t each = size_t{1} << (m_longest - len);
            if (n >= values.size() || code + each > m_table.size()) return false;
            std::fill_n(m_table.begin() + static_cast<std::ptrdiff_t>(code), each, static_cast<uint16_t>(len << 8 | values[n]));
            code += each;
        }
        return true;
    }
    int next(Bits& b) const { const uint16_t c = m_table[b.peek(m_longest)]; b.drop(c ? c >> 8 : 1); return c & 0xFF; }
    explicit operator bool() const { return m_longest > 0; }

private:
    std::vector<uint16_t> m_table;
    int m_longest = 0;
};
int difference(Bits& b, const Codes& c) {
    const int len = c.next(b);
    if (len == 0) return 0;
    if (len >= 16) return -32768;
    const int v = static_cast<int>(b.take(len));
    return v < 1 << (len - 1) ? v - (1 << len) + 1 : v;
}

// ---------------------------------------------------------------- JPEG without loss, as cameras use it
struct Lossless {
    int w = 0, h = 0, parts = 0, deep = 0;
    std::vector<uint16_t> px;  // parts beside one another
    std::array<int, 2> sub{1, 1};
};
Result<Lossless> lossless(std::span<const uint8_t> d, size_t most = kMost) {
    const Bytes f{d, true};
    if (f.u16(0) != 0xFFD8) return makeError("the packed picture does not start as one");
    Lossless out;
    std::array<Codes, 4> tables;
    std::array<int, 4> uses{}, ids{};
    int predictor = 1, shift = 0;
    size_t restart = 0, at = 2;
    for (;;) {
        if (at + 4 > d.size()) return makeError("the packed picture ends too early");
        const uint16_t mark = f.u16(at);
        const size_t len = f.u16(at + 2), in = at + 4;
        if (mark < 0xFF00 || len < 2) return makeError("the packed picture is damaged");
        at += 2 + len;
        if (mark == 0xFFC4) {
            for (size_t q = in; q + 17 <= at;) {
                const size_t id = f.u8(q) & 15;
                const auto counts = f.part(q + 1, 16);
                const size_t n = std::accumulate(counts.begin(), counts.end(), size_t{0});
                if (id > 3 || !tables[id].make(counts, f.part(q + 17, n))) return makeError("the packed picture has no table that can be used");
                q += 17 + n;
            }
        } else if (mark == 0xFFC3) {
            out.deep = f.u8(in);
            out.h = f.u16(in + 1);
            out.w = f.u16(in + 3);
            out.parts = f.u8(in + 5);
            if (out.parts < 1 || out.parts > 4 || out.deep < 2 || out.deep > 16 || out.w < 1 || out.h < 1) return makeError("the packed picture has a shape that is not known");
            for (size_t c = 0; c < static_cast<size_t>(out.parts); ++c) { ids[c] = f.u8(in + 6 + c * 3); if (c == 0) out.sub = {f.u8(in + 7) >> 4, f.u8(in + 7) & 15}; }
        } else if (mark == 0xFFDD) restart = f.u16(in);
        else if (mark == 0xFFDA) {
            const size_t n = f.u8(in);
            for (size_t i = 0; i < n && i < 4; ++i) for (size_t c = 0; c < 4; ++c) if (ids[c] == f.u8(in + 1 + i * 2)) uses[c] = f.u8(in + 2 + i * 2) >> 4;
            predictor = f.u8(in + 1 + n * 2);
            shift = f.u8(in + 3 + n * 2) & 15;
            break;
        } else if (mark == 0xFFC0 || mark == 0xFFC1 || mark == 0xFFC2) return makeError("the picture in this file is packed with loss, which cannot be read yet");
    }
    if (out.w == 0) return makeError("the packed picture has no size");
    if (out.sub[0] != 1 || out.sub[1] != 1) return makeError("this is one of the small raw files (sRAW or mRAW), which cannot be read yet");
    const size_t parts = static_cast<size_t>(out.parts), row = static_cast<size_t>(out.w) * parts;
    if (row * static_cast<size_t>(out.h) > most) return makeError("the picture is too large");
    for (size_t c = 0; c < parts; ++c) if (uses[c] > 3 || !tables[static_cast<size_t>(uses[c])]) return makeError("the packed picture has no table that can be used");
    out.px.resize(row * static_cast<size_t>(out.h));
    Bits bits(d.subspan(std::min(at, d.size())), true);
    std::array<int, 4> first{};
    first.fill(1 << (out.deep - shift - 1));
    size_t until = restart;
    for (int y = 0; y < out.h; ++y) {
        uint16_t* o = out.px.data() + static_cast<size_t>(y) * row;
        const uint16_t* up = y ? o - row : nullptr;
        bool fresh = y == 0;  // or after a restart, which is at the start of a row
        for (size_t x = 0; x < static_cast<size_t>(out.w); ++x) {
            if (restart && until == 0) { bits.align(); until = restart; fresh = true; first.fill(1 << (out.deep - shift - 1)); }
            if (restart) --until;
            for (size_t c = 0; c < parts; ++c) {
                const size_t i = x * parts + c;
                int guess = 0;
                if (x == 0) guess = fresh ? first[c] : up[c];
                else if (!up || fresh) guess = o[i - parts];
                else {
                    const int a = o[i - parts], b = up[i], q = up[i - parts];
                    switch (predictor) {
                    case 1: guess = a; break;
                    case 2: guess = b; break;
                    case 3: guess = q; break;
                    case 4: guess = a + b - q; break;
                    case 5: guess = a + ((b - q) >> 1); break;
                    case 6: guess = b + ((a - q) >> 1); break;
                    case 7: guess = (a + b) >> 1; break;
                    default: break;
                    }
                }
                o[i] = static_cast<uint16_t>(guess + difference(bits, tables[static_cast<size_t>(uses[c])]));
            }
        }
        if (bits.spent()) return makeError("the file ends before its picture does");
    }
    if (shift) for (uint16_t& v : out.px) v = static_cast<uint16_t>(v << shift);
    return out;
}

// ---------------------------------------------------------------- numbers side by side
void packed(std::span<const uint8_t> d, bool big, int deep, size_t rowBytes, int w, int h, uint16_t* o, size_t stride) {
    eachPart(size_t{0}, static_cast<size_t>(h), 16, [&](size_t a, size_t b) {
        for (size_t y = a; y < b; ++y) {
            if (y * rowBytes >= d.size()) return;
            const Bytes f{d.subspan(y * rowBytes, std::min(rowBytes, d.size() - y * rowBytes)), big};
            uint16_t* q = o + y * stride;
            if (deep == 16) for (size_t x = 0; x < static_cast<size_t>(w); ++x) q[x] = f.u16(x * 2);
            else if (deep == 8) for (size_t x = 0; x < static_cast<size_t>(w); ++x) q[x] = f.u8(x);
            else { Bits bits(f.d, false); for (size_t x = 0; x < static_cast<size_t>(w); ++x) q[x] = static_cast<uint16_t>(bits.take(deep)); }
        }
    });
}

struct File {
    Bytes f;
    std::vector<Dir> dirs;             // the first, its followers, and those inside them
    Dir exif, maker;
    SensorPicture out;

    size_t area() const { return static_cast<size_t>(out.w) * static_cast<size_t>(out.h); }
    Result<void> room() {
        if (out.w < 16 || out.h < 16 || area() > kMost) return makeError("the size of the picture in this file cannot be right");
        out.px.assign(area() * static_cast<size_t>(out.planes), 0);
        if (out.seen.empty()) out.seen = {0, 0, out.w, out.h};
        return {};
    }
    double num(const Dir& d, uint16_t id, size_t i = 0, double without = 0) const { return value(f, d, id, i, without); }
    int side(const Dir& d, uint16_t id, size_t i = 0, double without = 0) const { const double v = num(d, id, i, without); return std::isfinite(v) ? static_cast<int>(std::clamp(v, -1e6, 1e6)) : 0; }  // a place on the sensor
    size_t at(const Dir& d, uint16_t id, size_t i = 0, size_t without = 0) const { return whole(f, d, id, i, without); }
    std::vector<uint8_t> joined;
    std::span<const uint8_t> strip(const Dir& d) {
        const Tag* t = d.find(0x111);
        if (!t || t->count < 2) return f.part(d.base + at(d, 0x111), at(d, 0x117, 0, f.d.size()));
        joined.clear();
        for (size_t i = 0; i < t->count && joined.size() <= f.d.size(); ++i) { const auto one = f.part(d.base + at(d, 0x111, i), at(d, 0x117, i)); joined.insert(joined.end(), one.begin(), one.end()); }
        return joined;
    }

    void walk(size_t start, size_t base, int deep) {
        for (size_t next = start, n = 0; next && next < f.d.size() && n < 16 && dirs.size() < 64; ++n) {
            size_t then = 0;
            Dir d = readDir(f, next, base, &then);
            if (d.tags.empty()) return;
            const size_t here = dirs.size();
            dirs.push_back(std::move(d));
            if (deep < 3) if (const Tag* s = dirs[here].find(0x14A)) for (size_t i = 0, all = std::min<size_t>(s->count, 16); i < all; ++i) walk(base + at(dirs[here], 0x14A, i), base, deep + 1);
            next = then ? base + then : 0;
        }
    }
    void about() {
        if (dirs.empty()) return;
        const Dir& d = dirs.front();
        out.maker = words(f, d, 0x10F);
        out.model = words(f, d, 0x110);
        if (const int t = static_cast<int>(at(d, 0x112, 0, 1)); t >= 1 && t <= 8) out.turned = t;
        if (const size_t e = at(d, 0x8769)) exif = readDir(f, d.base + e, d.base);
        out.taken = words(f, exif, 0x9003);
        out.lens = words(f, exif, 0xA434);
        out.iso = num(exif, 0x8827);
        out.shutter = num(exif, 0x829A);
        out.aperture = num(exif, 0x829D);
        out.focal = num(exif, 0x920A);
        if (const Tag* m = exif.find(0x927C)) {
            Bytes g = f;
            if (f.is(m->at, "Nikon")) {  // a file within the file
                const size_t b = m->at + 10;
                g.big = f.is(b, "MM");
                maker = readDir(g, b + g.u32(b + 4), b);
            } else if (f.is(m->at, "OLYMPUS") || f.is(m->at, "OM SYSTEM")) {
                const size_t skip = f.is(m->at, "OM SYSTEM") ? 16 : 12;
                g.big = f.is(m->at + skip - 4, "MM");
                maker = readDir(g, m->at + skip, m->at);
            } else if (f.is(m->at, "AOC")) { g.big = !f.is(m->at + 4, "II"); maker = readDir(g, m->at + 6, 0); }
            else if (f.is(m->at, "PENTAX")) { g.big = !f.is(m->at + 8, "II"); maker = readDir(g, m->at + 10, m->at); }
            else if (f.is(m->at, "SONY")) maker = readDir(g, m->at + 12, 0);
            else maker = readDir(g, m->at, 0);
        }
    }
    void pattern(const Dir& d) {
        const Tag* t = d.find(0x828E);
        if (t && t->count >= 4) for (size_t i = 0; i < 4; ++i) out.colours[i] = static_cast<uint8_t>(std::clamp(side(d, 0x828E, i), 0, 2));
        else out.told = false;
    }
    void balance(double r, double g, double b) { if (r > 0 && g > 0 && b > 0) out.balance = {static_cast<float>(r / g), 1.0f, static_cast<float>(b / g)}; }
    std::array<int, 2> small_{};  // how large the camera's own picture is
    void smallPicture() {  // the largest JPEG of the usual kind
        const auto offer = [&](size_t a, size_t n) {
            if (n <= out.previewSize || n < 1000 || a + n > f.d.size() || f.u8(a) != 0xFF || f.u8(a + 1) != 0xD8) return;
            const Bytes g{f.d, true};
            for (size_t q = a + 2; q + 4 < a + n && g.u8(q) == 0xFF; q += 2 + g.u16(q + 2)) if (const uint8_t m = g.u8(q + 1); m >= 0xC0 && m <= 0xC3) { if (m != 0xC3) { out.previewAt = a; out.previewSize = n; small_ = {g.u16(q + 7), g.u16(q + 5)}; } return; } else if (m == 0xDA) return;
        };
        for (const Dir& d : dirs) {
            offer(d.base + at(d, 0x201), at(d, 0x202));
            if (const size_t c = at(d, 0x103); (c == 6 || c == 7) && d.find(0x111) && d.find(0x111)->count == 1) offer(d.base + at(d, 0x111), at(d, 0x117));
            if (const Tag* t = d.find(0x2E)) offer(t->at, t->count);
        }
        if (maker.find(0x2020)) { const Dir box = inside(0x2020); const Bytes g{f.d, maker.big}; offer(maker.base + whole(g, box, 0x101), whole(g, box, 0x102)); }
    }
    Dir inside(uint16_t id) const {  // a list within the maker's own
        const Tag& t = *maker.find(id);
        const Bytes g{f.d, maker.big};
        return readDir(g, t.type == 13 || t.type == 4 ? maker.base + g.u32(t.at) : t.at, maker.base);
    }
    // Columns and rows at the far ends that hold nothing, and then the size the camera says its picture has.
    void trimmed() {
        const auto w = static_cast<size_t>(out.w);
        const auto dead = [&](size_t n, bool column) {
            const size_t all = column ? static_cast<size_t>(out.h) : w, step = std::max<size_t>(1, all / 600) * 2 + 1;
            const auto px = [&](size_t i, size_t k) { return static_cast<double>(column ? out.px[i * w + k] : out.px[k * w + i]); };
            double sum = 0, squares = 0, inner = 0, innerSquares = 0, apart = 0, count = 0;
            const size_t in = n > 200 ? n - 200 : 0;
            for (size_t i = 0; i < all; i += step) { const double v = px(i, n), u = px(i, in); sum += v; squares += v * v; inner += u; innerSquares += u * u; apart += std::fabs(v - px(i, n - 2)); ++count; }
            const double spread = std::sqrt(std::max(0.0, squares / count - sum * sum / count / count)), usual = std::sqrt(std::max(0.0, innerSquares / count - inner * inner / count / count));
            return apart == 0 || spread < usual * 0.12;
        };
        Rect s = out.seen;
        for (int i = 0; i < 200 && s.w > 400 && dead(static_cast<size_t>(s.right() - 1), true); ++i) --s.w;
        for (int i = 0; i < 500 && s.h > 400 && dead(static_cast<size_t>(s.bottom() - 1), false); ++i) --s.h;
        int tw = side(exif, 0xA002), th = side(exif, 0xA003);
        if (tw < s.w * 0.95 || th < s.h * 0.95) { tw = small_[0]; th = small_[1]; }
        if (tw <= s.w && tw > s.w * 0.95) { s.x += (s.w - tw) / 2; s.w = tw; }
        if (th <= s.h && th > s.h * 0.95) { s.y += (s.h - th) / 2; s.h = th; }
        out.seen = s;
    }

    // Tiles and strips, whichever a DNG is in; each by itself, so by as many hands as there are.
    Result<void> blocks(const Dir& d, int deep, bool sony) {
        const bool tiles = d.find(0x144) != nullptr;
        const size_t planes = static_cast<size_t>(out.planes), full = static_cast<size_t>(out.w), tall = static_cast<size_t>(out.h), tw = tiles ? at(d, 0x142) : full, th = tiles ? at(d, 0x143) : at(d, 0x116, 0, tall);
        const size_t kind = at(d, 0x103, 0, 1);
        const uint16_t where = tiles ? 0x144 : 0x111, sizes = tiles ? 0x145 : 0x117;
        if (tw == 0 || th == 0 || tw > full + 4096 || th > tall + 4096) return makeError("the picture is cut in pieces of no size");
        const size_t across = (full + tw - 1) / tw, down = (tall + th - 1) / th;
        const Tag* t = d.find(where);
        if (!t || t->count < across * down) return makeError("some of the picture is not in the file");
        std::atomic<bool> bad{false};
        std::string why;
        std::atomic_flag said = ATOMIC_FLAG_INIT;
        eachPart(size_t{0}, across * down, 1, [&](size_t a, size_t b) {
            for (size_t n = a; n < b && !bad; ++n) {
                const size_t x0 = n % across * tw, y0 = n / across * th, wide = std::min(tw, full - x0), high = std::min(th, tall - y0);
                const auto data = f.part(d.base + at(d, where, n), at(d, sizes, n, f.d.size()));
                if (kind == 1) {
                    const size_t rowBytes = (tw * planes * static_cast<size_t>(deep) + 7) / 8;
                    std::vector<uint16_t> one(tw * planes * high);
                    packed(data, f.big, deep, rowBytes, static_cast<int>(tw * planes), static_cast<int>(high), one.data(), tw * planes);
                    for (size_t y = 0; y < high; ++y) std::copy_n(one.data() + y * tw * planes, wide * planes, out.px.data() + ((y0 + y) * full + x0) * planes);
                } else {
                    auto j = lossless(data, tw * th * planes + 65536);  // no more than fits there, however many it says
                    if (!j) { if (!said.test_and_set()) { why = j.error().message; bad = true; } return; }
                    const size_t jw = static_cast<size_t>(j->w) * static_cast<size_t>(j->parts), jh = static_cast<size_t>(j->h);
                    if (sony && j->parts == 4) {  // four neighbours at a time, two of them a row down
                        for (size_t y = 0; y < std::min(high / 2, jh); ++y) for (size_t x = 0; x < std::min<size_t>(wide / 2, static_cast<size_t>(j->w)); ++x) {
                            const uint16_t* s = j->px.data() + y * jw + x * 4;
                            uint16_t* o = out.px.data() + (y0 + y * 2) * full + x0 + x * 2;
                            o[0] = s[0]; o[1] = s[1]; o[full] = s[2]; o[full + 1] = s[3];
                        }
                        continue;
                    }
                    // Its rows need not be as long as the tile's: the numbers follow one another all the same.
                    const size_t need = tw * planes, all = std::min(jw * jh, need * th);
                    for (size_t y = 0; y < high && y * need < all; ++y) std::copy_n(j->px.data() + y * need, std::min(wide * planes, all - y * need), out.px.data() + ((y0 + y) * full + x0) * planes);
                }
            }
        });
        if (bad) return makeError(why);
        return {};
    }

    Result<void> dng() {
        const Dir* d = nullptr;
        size_t most = 0;
        for (const Dir& q : dirs) if (const size_t p = at(q, 0x106), n = at(q, 0x100) * at(q, 0x101); (p == 32803 || p == 34892) && (at(q, 0xFE) & 1) == 0 && n > most) { most = n; d = &q; }
        if (!d) return makeError("there is no picture of a sensor in this file");
        const size_t kind = at(*d, 0x103, 0, 1);
        const int deep = static_cast<int>(at(*d, 0x102, 0, 16));
        if ((kind != 1 && kind != 7) || deep < 8 || deep > 16 || at(*d, 0x153, 0, 1) == 3) return makeError(kind == 34892 ? "the picture in this file is packed with loss, which cannot be read yet" : kind == 52546 ? "this file is packed as JPEG XL, which cannot be read yet" : "the way this file is packed is not known");
        out.w = static_cast<int>(std::min<size_t>(at(*d, 0x100), 100000));
        out.h = static_cast<int>(std::min<size_t>(at(*d, 0x101), 100000));
        out.planes = at(*d, 0x106) == 34892 ? 3 : 1;
        if (at(*d, 0x115, 0, 1) != static_cast<size_t>(out.planes)) return makeError("the picture has a number of colours that is not known");
        if (at(*d, 0x828D, 0, 2) != 2 || at(*d, 0x828D, 1, 2) != 2) return makeError("the colours of this sensor lie in a way that is not known yet");
        if (const Tag* t = d->find(0x828E); t && t->count >= 4) for (size_t i = 0; i < 4; ++i) if (side(*d, 0x828E, i) > 2) return makeError("this sensor has colours other than red, green and blue");
        if (auto r = room(); !r) return r;
        if (auto r = blocks(*d, deep, false); !r) return r;
        pattern(*d);
        if (const Tag* t = d->find(0xC618); t && t->count > 1) {
            std::vector<uint16_t> to(t->count);
            for (size_t i = 0; i < to.size(); ++i) to[i] = static_cast<uint16_t>(std::clamp(side(*d, 0xC618, i), 0, 65535));
            for (uint16_t& v : out.px) v = to[std::min<size_t>(v, to.size() - 1)];
        }
        // What is a picture, and in it what is shown.
        Rect live{0, 0, out.w, out.h};
        if (const Tag* t = d->find(0xC68D); t && t->count >= 4) live = intersect(live, {side(*d, 0xC68D, 1), side(*d, 0xC68D, 0), side(*d, 0xC68D, 3) - side(*d, 0xC68D, 1), side(*d, 0xC68D, 2) - side(*d, 0xC68D, 0)});
        if (live.empty()) live = {0, 0, out.w, out.h};
        if (live.x % 2 || live.y % 2) {  // the colours are told from the corner of what lives
            const auto c = out.colours;
            for (int y = 0; y < 2; ++y) for (int x = 0; x < 2; ++x) out.colours[static_cast<size_t>(((y + live.y) % 2) * 2 + (x + live.x) % 2)] = c[static_cast<size_t>(y * 2 + x)];
        }
        const Rect shown{live.x + side(*d, 0xC61F, 0), live.y + side(*d, 0xC61F, 1), side(*d, 0xC620, 0, live.w), side(*d, 0xC620, 1, live.h)};
        out.seen = intersect(live, shown);
        if (out.seen.empty()) out.seen = live;
        const size_t rw = std::max<size_t>(1, at(*d, 0xC619, 1, 1)), rh = std::max<size_t>(1, at(*d, 0xC619, 0, 1));
        double across = 0, down = 0;  // each column's and each row's own, all of them as one
        if (const Tag* t = d->find(0xC61B); t && t->count) { for (size_t i = 0; i < t->count; ++i) across += num(*d, 0xC61B, i); across /= t->count; }
        if (const Tag* t = d->find(0xC61C); t && t->count) { for (size_t i = 0; i < t->count; ++i) down += num(*d, 0xC61C, i); down /= t->count; }
        for (int y = 0; y < 2; ++y) for (int x = 0; x < 2; ++x) out.black[static_cast<size_t>(((y + live.y) % 2) * 2 + (x + live.x) % 2)] = static_cast<float>(num(*d, 0xC61A, static_cast<size_t>(y) % rh * rw + static_cast<size_t>(x) % rw) + across + down);
        out.white = static_cast<float>(num(*d, 0xC61D, 0, (1 << deep) - 1));
        const Dir& first = dirs.front();
        if (const Tag* t = first.find(0xC628); t && t->count >= 3) { const double r = num(first, 0xC628, 0), g = num(first, 0xC628, 1), b = num(first, 0xC628, 2); if (r > 0 && b > 0) balance(1 / r, 1 / std::max(1e-6, g), 1 / b); }
        // The matrix measured under the light most like day.
        const auto day = [&](uint16_t light) { const size_t k = at(first, light); return k == 21 || k == 20 || k == 22 || k == 23 || k == 1 || k == 9 || k == 10; };
        const uint16_t use = first.find(0xC622) && (day(0xC65B) || !day(0xC65A)) ? 0xC622 : 0xC621;
        if (const Tag* t = first.find(use); t && t->count == 9) for (size_t i = 0; i < 9; ++i) out.matrix[i] = static_cast<float>(num(first, use, i) * num(first, 0xC627, i / 3, 1));
        out.brighter = static_cast<float>(num(first, 0xC62A));
        return {};
    }

    Result<void> canon() {
        if (dirs.size() < 4 && dirs.empty()) return makeError("there is no picture of a sensor in this file");
        const Dir* d = nullptr;
        for (const Dir& q : dirs) if (q.find(0xC640)) d = &q;
        if (!d) d = &dirs.back();
        auto j = lossless(strip(*d));
        if (!j) return j.error();
        const size_t all = j->px.size(), n = at(*d, 0xC640, 0), wide = at(*d, 0xC640, 1), last = at(*d, 0xC640, 2);
        // The sensor was read by two or four at once, and so it is as wide as they are together.
        out.w = j->w * j->parts;
        out.h = j->h;
        if (j->parts == 4 && n == 0) { out.w = j->w * 2; out.h = j->h * 2; }
        if (auto r = room(); !r) return r;
        if (n > 0 && n < 64 && wide > 0 && n * wide + last == static_cast<size_t>(out.w)) {  // laid down in upright slices
            size_t from = 0;
            for (size_t s = 0; s <= n; ++s) {
                const size_t x0 = s * wide, sw = s < n ? wide : last;
                for (size_t y = 0; y < static_cast<size_t>(out.h) && from + sw <= all; ++y, from += sw) std::copy_n(j->px.data() + from, sw, out.px.data() + y * static_cast<size_t>(out.w) + x0);
            }
        } else std::copy_n(j->px.begin(), std::min(all, out.px.size()), out.px.begin());
        // Where the picture lies on the sensor, and red at its corner.
        if (const Tag* t = maker.find(0xE0); t && t->count >= 9) {
            const int l = side(maker, 0xE0, 5), u = side(maker, 0xE0, 6), r = side(maker, 0xE0, 7), b = side(maker, 0xE0, 8);
            const Rect s = intersect({0, 0, out.w, out.h}, {l, u, r - l + 1, b - u + 1});
            if (s.w > out.w / 2 && s.h > out.h / 2) out.seen = s;
        }
        out.told = false;
        masked(out.seen.x);
        out.white = clipped(j->deep >= 14 ? 15000.0f : 4095.0f, static_cast<float>((1 << j->deep) - 1));
        if (const Tag* t = maker.find(0x4001)) {
            const size_t c = t->count, w = c == 582 ? 25 : c == 653 ? 34 : c == 5120 ? 71 : 63;
            balance(num(maker, 0x4001, w), num(maker, 0x4001, w + 1), num(maker, 0x4001, w + 3));
        }
        return {};
    }
    // The covered columns at the left say what black is.
    void masked(int wide) {
        if (wide < 24) return;
        std::array<double, 4> sum{}, n{};
        for (int y = 32; y < out.h - 32; ++y) for (int x = 8; x < wide - 12; ++x) { const size_t i = static_cast<size_t>(y % 2 * 2 + x % 2); sum[i] += out.px[static_cast<size_t>(y) * static_cast<size_t>(out.w) + static_cast<size_t>(x)]; ++n[i]; }
        for (size_t i = 0; i < 4; ++i) out.black[i] = n[i] > 0 ? static_cast<float>(sum[i] / n[i]) : 0.0f;
    }
    // A sensor that is full writes one number again and again: that is white. Without one, what is usual.
    float clipped(float usual, float most) const {
        std::vector<uint32_t> count(65536);
        for (int y = out.seen.y; y < out.seen.bottom(); y += 2) for (int x = out.seen.x; x < out.seen.right(); ++x) ++count[out.px[static_cast<size_t>(y) * static_cast<size_t>(out.w) + static_cast<size_t>(x)]];
        const size_t all = static_cast<size_t>(out.seen.w) * static_cast<size_t>(out.seen.h) / 2;
        size_t top = 65535, above = 0;
        while (top > 0 && above + count[top] < all / 200000 + 4) above += count[top--];
        size_t near_ = 0;
        const size_t reach = top / 40 + 1;
        for (size_t i = top > reach ? top - reach : 0; i <= top; ++i) near_ += count[i];
        const bool heap = near_ > all / 4000 && count[top] + (top ? count[top - 1] : 0) + (top > 1 ? count[top - 2] : 0) > near_ / 8;
        return std::min(most, heap && static_cast<float>(top) > usual * 0.7f ? static_cast<float>(top) : std::max(usual, static_cast<float>(top)));
    }

    Result<void> nikon() {
        const Dir* d = nullptr;
        size_t most = 0;
        for (const Dir& q : dirs) if (const size_t n = at(q, 0x100) * at(q, 0x101); at(q, 0x106) == 32803 && n > most) { most = n; d = &q; }
        if (!d) return makeError("there is no picture of a sensor in this file");
        out.w = static_cast<int>(std::min<size_t>(at(*d, 0x100), 100000));
        out.h = static_cast<int>(std::min<size_t>(at(*d, 0x101), 100000));
        if (auto r = room(); !r) return r;
        pattern(*d);
        const int deep = static_cast<int>(at(*d, 0x102, 0, 12));
        const size_t kind = at(*d, 0x103, 0, 1);
        const auto data = strip(*d);
        out.white = static_cast<float>((1 << std::clamp(deep, 8, 16)) - 1);
        if (kind == 34713) { if (auto r = nikonPacked(data, deep, out.white); !r) return r; }
        else if (kind == 1 && deep >= 8 && deep <= 16) {
            const size_t tight = static_cast<size_t>(out.w) * static_cast<size_t>(deep), row = data.size() / static_cast<size_t>(out.h);
            if (row >= static_cast<size_t>(out.w) * 2) packed(data, f.big, 16, row, out.w, out.h, out.px.data(), static_cast<size_t>(out.w));
            else if (deep == 12 && row * 8 >= tight + static_cast<size_t>(out.w) / 10 * 8) {  // after every ten numbers one byte more
                for (size_t y = 0; y < static_cast<size_t>(out.h); ++y) { Bits b(Bytes{data}.part(y * row, row), false); for (size_t x = 0; x < static_cast<size_t>(out.w); ++x) { out.px[y * static_cast<size_t>(out.w) + x] = static_cast<uint16_t>(b.take(12)); if (x % 10 == 9) (void)b.take(8); } }
            } else packed(data, true, deep, row, out.w, out.h, out.px.data(), static_cast<size_t>(out.w));
        } else return makeError("the way this file is packed is not known");
        if (const Tag* t = maker.find(0x3D); t && t->count >= 4) for (size_t i = 0; i < 4; ++i) { const auto b = static_cast<float>(num(maker, 0x3D, i)); out.black[i] = deep == 12 && b >= 400 ? b / 4 : b; }
        balance(num(maker, 0x0C, 0), num(maker, 0x0C, 2, 1), num(maker, 0x0C, 1));
        out.white = clipped(out.white, out.white);
        return {};
    }
    Result<void> nikonPacked(std::span<const uint8_t> data, int deep, float& white) {
        // How often each length comes, and which: twelve bits, fourteen, with loss, after the split, without.
        struct Table { std::array<uint8_t, 16> counts; std::array<uint8_t, 15> values; };
        static constexpr std::array<Table, 6> kTables{{
            {{0, 1, 5, 1, 1, 1, 1, 1, 1, 2}, {5, 4, 3, 6, 2, 7, 1, 0, 8, 9, 11, 10, 12}},
            {{0, 1, 5, 1, 1, 1, 1, 1, 1, 2}, {0x39, 0x5a, 0x38, 0x27, 0x16, 5, 4, 3, 2, 1, 0, 11, 12, 12}},
            {{0, 1, 4, 2, 3, 1, 2}, {5, 4, 6, 3, 7, 2, 8, 1, 9, 0, 10, 11, 12}},
            {{0, 1, 4, 3, 1, 1, 1, 1, 1, 2}, {5, 6, 4, 7, 8, 3, 9, 2, 1, 0, 10, 11, 12, 13, 14}},
            {{0, 1, 5, 1, 1, 1, 1, 1, 1, 1, 2}, {8, 0x5c, 0x4b, 0x3a, 0x29, 7, 6, 5, 4, 3, 2, 1, 0, 13, 14}},
            {{0, 1, 4, 2, 2, 3, 1, 2}, {7, 6, 8, 5, 9, 4, 10, 3, 11, 12, 2, 0, 1, 13, 14}}}};
        const Tag* t = maker.find(0x96);
        if (!t) t = maker.find(0x8C);
        if (!t || (deep != 12 && deep != 14)) return makeError("the file does not say how its picture is packed");
        Bytes g = f;
        g.big = maker.big;
        size_t p = t->at;
        const uint8_t v0 = g.u8(p), v1 = g.u8(p + 1);
        p += 2;
        if (v0 == 0x49 || v1 == 0x58) p += 2110;
        size_t tree = v0 == 0x46 ? 2 : 0;
        if (deep == 14) tree += 3;
        std::array<std::array<int, 2>, 2> up{};
        for (auto& r : up) for (int& v : r) { v = g.u16(p); p += 2; }
        size_t most = size_t{1} << deep;
        std::vector<uint16_t> curve(0x8000);
        std::iota(curve.begin(), curve.end(), uint16_t{0});
        const size_t n = g.u16(p), step = n > 1 ? most / (n - 1) : 0;
        p += 2;
        size_t split = 0;
        if (v0 == 0x44 && (v1 == 0x20 || v1 == 0x40) && step > 0) {
            for (size_t i = 0; i < n && i * step < curve.size(); ++i) curve[i * step] = g.u16(p + i * 2);
            for (size_t i = 0; i < most; ++i) { const size_t r = i % step, a = i - r; if (a + step < curve.size()) curve[i] = static_cast<uint16_t>((curve[a] * (step - r) + curve[a + step] * r) / step); }
            split = g.u16(t->at + 562);
        } else if (v0 != 0x46 && n <= 0x4001 && n > 0) {
            for (size_t i = 0; i < n; ++i) curve[i] = g.u16(p + i * 2);
            most = n;
        }
        while (most > 2 && curve[most - 2] == curve[most - 1]) --most;
        Codes codes;
        if (!codes.make(kTables[tree].counts, kTables[tree].values)) return makeError("no table");
        Bits bits(data, false);
        const auto w = static_cast<size_t>(out.w), h = static_cast<size_t>(out.h);
        for (size_t y = 0; y < h; ++y) {
            if (split && y == split && !codes.make(kTables[tree + 1].counts, kTables[tree + 1].values)) return makeError("no table");
            std::array<int, 2> left{};
            for (size_t x = 0; x < w; ++x) {
                const int c = codes.next(bits), len = c & 15, shl = c >> 4;
                int v = len ? static_cast<int>((((bits.take(std::max(0, len - shl)) << 1) + 1) << shl) >> 1) : 0;
                if (len && !(v & 1 << (len - 1))) v -= (1 << len) - (shl == 0);
                if (x < 2) left[x] = up[y & 1][x] = static_cast<int16_t>(up[y & 1][x] + v); else left[x & 1] = static_cast<int16_t>(left[x & 1] + v);
                out.px[y * w + x] = curve[static_cast<size_t>(std::clamp(left[x & 1], 0, 0x3FFF))];
            }
            if (bits.spent()) return makeError("the file ends before its picture does");
        }
        white = std::max(1.0f, static_cast<float>(curve[most - 1]));
        return {};
    }

    Result<void> oldSony() {  // by columns, from the right
        out.w = 3881;
        out.h = 2608;
        const auto data = f.part(at(dirs.front(), 0x14A), f.d.size());
        if (auto r = room(); !r) return r;
        constexpr std::array<uint16_t, 18> k{0xf11, 0xf10, 0xe0f, 0xd0e, 0xc0d, 0xb0c, 0xa0b, 0x90a, 0x809, 0x708, 0x607, 0x506, 0x405, 0x304, 0x303, 0x300, 0x202, 0x201};
        std::vector<uint16_t> table;
        for (const uint16_t c : k) table.insert(table.end(), size_t{32768} >> (c >> 8), c);
        table.resize(32768);
        Bits bits(data, false);
        int sum = 0;
        const auto w = static_cast<size_t>(out.w), h = static_cast<size_t>(out.h);
        for (size_t x = w; x--;) for (size_t half = 0; half < 2; ++half) for (size_t y = half; y < h; y += 2) {
            const uint16_t c = table[bits.peek(15)];
            bits.drop(c >> 8);
            const int len = c & 0xFF;
            int v = len ? static_cast<int>(bits.take(len)) : 0;
            if (len && v < 1 << (len - 1)) v -= (1 << len) - 1;
            sum += v;
            if (sum >> 12) return makeError("the picture in this file is damaged");
            out.px[y * w + x] = static_cast<uint16_t>(sum);
        }
        out.colours = {1, 0, 2, 1};
        out.white = 4075;
        return {};
    }
    Result<void> sony() {
        if (out.model == "DSLR-A100") return oldSony();
        const Dir* d = nullptr;
        size_t most = 0;
        for (const Dir& q : dirs) if (const size_t n = at(q, 0x100) * at(q, 0x101), k = at(q, 0x103); (k == 32767 || k == 32770 || at(q, 0x106) == 32803) && n >= most) { most = n; d = &q; }
        if (!d) return makeError("there is no picture of a sensor in this file");
        out.w = static_cast<int>(std::min<size_t>(at(*d, 0x100), 100000));
        out.h = static_cast<int>(std::min<size_t>(at(*d, 0x101), 100000));
        const size_t kind = at(*d, 0x103);
        const int deep = static_cast<int>(at(*d, 0x102, 0, 12));
        const auto data = strip(*d);
        if (auto r = room(); !r) return r;
        pattern(*d);
        out.black.fill(512);
        out.white = 16383;
        const auto w = static_cast<size_t>(out.w), h = static_cast<size_t>(out.h);
        if (kind == 7) { if (auto r = blocks(*d, 14, true); !r) return r; }
        else if (kind == 1 || (kind == 32767 && deep != 8 && data.size() >= w * h * 2)) packed(data, f.big, 16, w * 2, out.w, out.h, out.px.data(), w);
        else if (data.size() == w * h * 3 / 2) {  // twelve bits, the low ones first
            for (size_t i = 0; i + 1 < w * h && i / 2 * 3 + 2 < data.size(); i += 2) { const uint8_t* q = data.data() + i / 2 * 3; out.px[i] = static_cast<uint16_t>((q[0] | (q[1] & 15) << 8) << 2); out.px[i + 1] = static_cast<uint16_t>((q[1] >> 4 | q[2] << 4) << 2); }
        } else if (deep == 8 || data.size() == w * h) {
            // Sixteen of one colour in as many bytes: the largest, the smallest, where they are, and the rest between them.
            std::array<size_t, 6> knee{0, 0, 0, 0, 0, 4095};
            for (size_t i = 0; i < 4; ++i) knee[i + 1] = static_cast<size_t>(side(*d, 0x7010, i)) >> 2 & 0xFFF;
            std::vector<uint16_t> curve(4097);
            for (size_t i = 0; i < 5; ++i) for (size_t j = knee[i] + 1; j <= knee[i + 1]; ++j) curve[j] = static_cast<uint16_t>(curve[j - 1] + (1 << i));
            const Bytes g{data};
            eachPart(size_t{0}, h, 16, [&](size_t a, size_t b) {
                for (size_t y = a; y < b; ++y) for (size_t x = 0; x < w; x += 32) for (size_t odd = 0; odd < 2; ++odd) {
                    const size_t at_ = y * w + x + odd * 16;
                    const uint32_t v = g.u32(at_);
                    const int hi = v & 0x7FF, lo = v >> 11 & 0x7FF, iHi = v >> 22 & 15, iLo = v >> 26 & 15;
                    int sh = 0;
                    while (sh < 4 && 0x80 << sh <= hi - lo) ++sh;
                    size_t bit = 30;
                    for (int i = 0; i < 16; ++i) {
                        int q = i == iHi ? hi : lo;
                        if (i != iHi && i != iLo) { q = std::min(0x7FF, ((g.u16(at_ + (bit >> 3)) >> (bit & 7) & 0x7F) << sh) + lo); bit += 7; }
                        if (const size_t to = x + odd + static_cast<size_t>(i) * 2; to < w) out.px[y * w + to] = curve[static_cast<size_t>(q) << 1];
                    }
                }
            });
        } else return makeError("the way this file is packed is not known");
        sonySays(*d);
        if (const Tag* t = d->find(0xC620); t && t->count == 2) out.seen = intersect({0, 0, out.w, out.h}, {side(*d, 0xC61F, 0), side(*d, 0xC61F, 1), side(*d, 0xC620, 0), side(*d, 0xC620, 1)});
        if (out.seen.empty()) out.seen = {0, 0, out.w, out.h};
        if (out.px.size() && out.white > 8000) out.white = clipped(out.white, 16383);
        return {};
    }
    // Black and the balance are in a part of the file that is scrambled, in the newer ones beside the picture too.
    void sonySays(const Dir& raw) {
        std::vector<uint8_t> plain;
        const auto use = [&](Bytes g, const Dir& q) {
            const auto v = [&](uint16_t id, size_t i) { return value(g, q, id, i); };
            if (q.find(0x7310)) for (size_t i = 0; i < 4; ++i) if (const double b = v(0x7310, i); b > 0) out.black[i] = static_cast<float>(b);
            if (q.find(0x7313)) balance(v(0x7313, 0), v(0x7313, 1), v(0x7313, 3));
            else if (q.find(0x7303)) balance(v(0x7303, 1), v(0x7303, 0), v(0x7303, 2));
        };
        use(f, raw);
        if (out.balance[0] > 0) return;
        const Tag* where = dirs.front().find(0xC634);
        if (!where) return;
        const Dir box = readDir(f, f.u32(where->at), 0);
        const size_t start = at(box, 0x7200), size = std::min<size_t>(at(box, 0x7201), 1 << 20);
        if (!start || !size || start >= f.d.size()) return;
        const Tag* k = box.find(0x7221);
        uint32_t key = k ? f.u32(k->at) : 0;
        std::array<uint32_t, 128> pad{};
        for (size_t i = 0; i < 4; ++i) pad[i] = key = key * 48828125u + 1;
        pad[3] = pad[3] << 1 | (pad[0] ^ pad[2]) >> 31;
        for (size_t i = 4; i < 127; ++i) pad[i] = (pad[i - 4] ^ pad[i - 2]) << 1 | (pad[i - 3] ^ pad[i - 1]) >> 31;
        plain.assign(f.d.begin(), f.d.begin() + static_cast<std::ptrdiff_t>(std::min(f.d.size(), start + size)));
        for (size_t i = 0, p = 127; start + i * 4 + 4 <= plain.size(); ++i, ++p) {
            const uint32_t v = pad[p & 127] = pad[(p + 1) & 127] ^ pad[(p + 65) & 127];
            for (size_t b = 0; b < 4; ++b) plain[start + i * 4 + b] ^= static_cast<uint8_t>(v >> (24 - b * 8));
        }
        const Bytes g{plain, f.big};
        use(g, readDir(g, start, 0));
    }

    Result<void> panasonic() {
        const Dir& d = dirs.front();
        out.w = static_cast<int>(std::min<size_t>(at(d, 2), 100000));
        out.h = static_cast<int>(std::min<size_t>(at(d, 3), 100000));
        out.maker = "Panasonic";
        const int top = side(d, 4), left = side(d, 5), bottom = side(d, 6), right = side(d, 7);
        if (auto r = room(); !r) return r;
        if (const Rect s = intersect({0, 0, out.w, out.h}, {left, top, right - left, bottom - top}); s.w > out.w / 2 && s.h > out.h / 2) out.seen = s;
        constexpr std::array<std::array<uint8_t, 4>, 4> k{{{0, 1, 1, 2}, {1, 0, 2, 1}, {1, 2, 0, 1}, {2, 1, 1, 0}}};
        out.colours = k[std::clamp<size_t>(at(d, 9, 0, 1), 1, 4) - 1];
        const size_t from = at(d, 0x118) ? at(d, 0x118) : at(d, 0x111), deep = at(d, 0x0A, 0, 12), how = at(d, 0x2D, 0, 4), format = at(d, 0x0B);
        const auto data = f.part(from, f.d.size());
        const auto w = static_cast<size_t>(out.w), h = static_cast<size_t>(out.h);
        if (how > 4 || deep != 12) return makeError("this Panasonic file is packed in a newer way, which cannot be read yet");
        if (format == 34316 || format == 0 || at(d, 0x118)) {
            // Blocks of 16 KB, the end of each before its start, and their bits from the last to the first.
            constexpr size_t kBlock = 0x4000, kFlip = 0x2008;
            std::vector<uint8_t> block(kBlock + 1);
            size_t left_ = 0, next = 0;
            const auto take = [&](int n) {
                if (left_ == 0) {
                    const auto a = Bytes{data}.part(next, kBlock - kFlip), b = Bytes{data}.part(next + kBlock - kFlip, kFlip);
                    std::ranges::fill(block, uint8_t{0});
                    std::ranges::copy(a, block.begin() + kFlip);
                    std::ranges::copy(b, block.begin());
                    next += kBlock;
                }
                left_ = (left_ - static_cast<size_t>(n)) & 0x1FFFF;
                const size_t q = left_ >> 3 ^ 0x3FF0;
                return static_cast<int>((block[q] | block[q + 1] << 8) >> (left_ & 7) & ((1 << n) - 1));
            };
            for (size_t y = 0; y < h; ++y) {
                std::array<int, 2> now{}, any{};
                int sh = 0;
                for (size_t x = 0; x < w; ++x) {
                    const size_t i = x % 14, c = i & 1;
                    if (i == 0) now = any = {};
                    if (i % 3 == 2) sh = 4 >> (3 - take(2));
                    if (any[c]) {
                        if (const int j = take(8)) { if ((now[c] -= 0x80 << sh) < 0 || sh == 4) now[c] &= ~(~0u << sh); now[c] += j << sh; }
                    } else if ((any[c] = take(8)) || i > 11) now[c] = any[c] << 4 | take(4);
                    out.px[y * w + x] = static_cast<uint16_t>(now[c]);
                }
                if (next > data.size() + kBlock * 2) return makeError("the file ends before its picture does");
            }
        } else return makeError("the way this file is packed is not known");
        const double b = num(d, 0x1C);
        if (b > 0) { const double r = num(d, 0x1C), g = num(d, 0x1D), u = num(d, 0x1E); for (size_t i = 0; i < 4; ++i) out.black[i] = static_cast<float>((out.colours[i] == 0 ? r : out.colours[i] == 1 ? g : u) + 15); }
        else out.black.fill(15);
        out.white = clipped(static_cast<float>(num(d, 0x0E, 0, 4095)), 4095);
        if (d.find(0x24)) balance(num(d, 0x24), num(d, 0x25), num(d, 0x26));
        else if (d.find(0x11)) balance(num(d, 0x11), 256, num(d, 0x12));
        return {};
    }

    Result<void> olympus() {
        const Dir& d = dirs.front();
        out.w = static_cast<int>(std::min<size_t>(at(d, 0x100), 100000));
        out.h = static_cast<int>(std::min<size_t>(at(d, 0x101), 100000));
        if (auto r = room(); !r) return r;
        const auto data = f.part(at(d, 0x111), f.d.size());
        const auto w = static_cast<size_t>(out.w), h = static_cast<size_t>(out.h);
        const Dir box = maker.find(0x2040) ? inside(0x2040) : Dir{};
        size_t bytes = 0;
        for (size_t i = 0; d.find(0x117) && i < d.find(0x117)->count; ++i) bytes += at(d, 0x117, i);
        if (bytes >= w * h * 2) packed(data, f.big, 16, w * 2, out.w, out.h, out.px.data(), w);
        else if (bytes >= w * h * 3 / 2 && maker.big) packed(data, true, 12, w * 3 / 2, out.w, out.h, out.px.data(), w);
        else {  // each number by its neighbours, and how many bits by how far the last ones were off
            Bits bits(data.size() > 7 ? data.subspan(7) : data, false);
            for (size_t y = 0; y < h; ++y) {
                std::array<std::array<int, 3>, 2> keep{};
                for (size_t x = 0; x < w; ++x) {
                    auto& k = keep[x & 1];
                    const int i = 2 * (k[2] < 3);
                    int n = 2 + i;
                    while (static_cast<uint16_t>(k[0]) >> (n + i)) ++n;
                    const auto s = static_cast<int>(bits.take(3));
                    const int low = s & 3, sign = s & 4 ? -1 : 0;
                    int high = 0;
                    while (high < 12 && bits.peek(1) == 0) { bits.drop(1); ++high; }
                    if (high < 12) bits.drop(1); else high = static_cast<int>(bits.take(std::max(0, 16 - n)) >> 1);
                    k[0] = high << n | static_cast<int>(bits.take(n));
                    const int diff = (k[0] ^ sign) + k[1];
                    k[1] = (diff * 3 + k[1]) >> 5;
                    k[2] = k[0] > 16 ? 0 : k[2] + 1;
                    uint16_t* o = out.px.data() + y * w + x;
                    int guess = 0;
                    if (y < 2) guess = x < 2 ? 0 : o[-2];
                    else if (x < 2) guess = *(o - 2 * w);
                    else {
                        const int a = o[-2], b = *(o - 2 * w), c = *(o - 2 * w - 2);
                        if ((a < c && c < b) || (b < c && c < a)) guess = std::abs(a - c) > 32 || std::abs(b - c) > 32 ? a + b - c : (a + b) >> 1;
                        else guess = std::abs(a - c) > std::abs(b - c) ? a : b;
                    }
                    *o = static_cast<uint16_t>(guess + (diff * 4 | low));
                }
                if (bits.spent()) return makeError("the file ends before its picture does");
            }
        }
        const Bytes g{f.d, maker.big};
        const auto say = [&](uint16_t id, size_t i, double without = 0) { return value(g, box, id, i, without); };
        balance(say(0x100, 0), 256, say(0x100, 1));
        for (size_t i = 0; i < 4; ++i) out.black[i] = static_cast<float>(say(0x600, i));
        if (const Tag* t = d.find(0x828E); t) pattern(d);
        const auto place = [&](uint16_t id) { const double v = say(id, 0); return std::isfinite(v) ? static_cast<int>(std::clamp(v, 0.0, 1e6)) : 0; };
        const Rect s{place(0x612), place(0x613), place(0x614), place(0x615)};
        if (const Rect k = intersect({0, 0, out.w, out.h}, s); k.w > out.w / 2 && k.h > out.h / 2) out.seen = k;
        out.white = clipped(4000, 4095);
        return {};
    }

    Result<void> pentax() {
        const Dir* d = nullptr;
        for (const Dir& q : dirs) if (at(q, 0x103) == 65535 || at(q, 0x106) == 32803) { d = &q; break; }
        if (!d) return makeError("there is no picture of a sensor in this file");
        out.w = static_cast<int>(std::min<size_t>(at(*d, 0x100), 100000));
        out.h = static_cast<int>(std::min<size_t>(at(*d, 0x101), 100000));
        if (auto r = room(); !r) return r;
        pattern(*d);
        const auto w = static_cast<size_t>(out.w), h = static_cast<size_t>(out.h);
        const auto data = strip(*d);
        const int deep = static_cast<int>(at(*d, 0x102, 0, 12));
        if (at(*d, 0x103) == 65535) {
            const Tag* t = maker.find(0x220);
            if (!t) return makeError("the file does not say how its picture is packed");
            const Bytes g{f.d, maker.big};
            const size_t n = (g.u16(t->at) + 12u) & 15;
            std::vector<uint16_t> table(4096, 0);
            for (size_t c = 0; c < n; ++c) { const size_t code = g.u16(t->at + 14 + c * 2), len = g.u8(t->at + 14 + n * 2 + c); if (len == 0 || len > 12) continue; for (size_t i = code & 4095, e = std::min<size_t>(4096, (code & 4095) + (4096u >> len)); i < e; ++i) table[i] = static_cast<uint16_t>(len << 8 | c); }
            Bits bits(data, false);
            std::array<std::array<int, 2>, 2> up{};
            for (size_t y = 0; y < h; ++y) {
                std::array<int, 2> left{};
                for (size_t x = 0; x < w; ++x) {
                    const uint16_t c = table[bits.peek(12)];
                    bits.drop(c ? c >> 8 : 1);
                    const int len = c & 0xFF;
                    int v = len ? static_cast<int>(bits.take(len)) : 0;
                    if (len && v < 1 << (len - 1)) v -= (1 << len) - 1;
                    if (x < 2) left[x] = up[y & 1][x] = static_cast<uint16_t>(up[y & 1][x] + v); else left[x & 1] = static_cast<uint16_t>(left[x & 1] + v);
                    out.px[y * w + x] = static_cast<uint16_t>(left[x & 1]);
                }
                if (bits.spent()) return makeError("the file ends before its picture does");
            }
        } else packed(data, true, deep == 16 || data.size() >= w * h * 2 ? 16 : deep, data.size() / h, out.w, out.h, out.px.data(), w);
        const Bytes g{f.d, maker.big};
        for (size_t i = 0; i < 4; ++i) out.black[i] = static_cast<float>(value(g, maker, 0x200, i));
        balance(value(g, maker, 0x201, 0), value(g, maker, 0x201, 1), value(g, maker, 0x201, 3));
        out.white = clipped(static_cast<float>((1 << std::clamp(deep, 8, 14)) - 1), static_cast<float>((1 << std::clamp(deep, 8, 14)) - 1));
        return {};
    }
};
}  // namespace

bool isCameraFile(const std::string& path) {
    const size_t dot = path.rfind('.');
    if (dot == std::string::npos) return false;
    std::string e = path.substr(dot + 1);
    for (char& c : e) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    constexpr std::array<std::string_view, 14> k{"dng", "cr2", "nef", "nrw", "arw", "rw2", "orf", "ori", "pef", "cr3", "raf", "srw", "sr2", "rwl"};
    return std::ranges::find(k, e) != k.end();
}

Result<SensorPicture> readCamera(std::span<const uint8_t> file) {
    File f;
    f.f = {file, false};
    if (f.f.is(0, "FUJIFILM")) return makeError("the files of Fujifilm cameras cannot be read yet");
    if (f.f.is(4, "ftypcrx")) return makeError("CR3 files cannot be read yet; CR2 and DNG can");
    if (f.f.is(0, "MM")) f.f.big = true;
    else if (!f.f.is(0, "II")) return makeError("this is not a file of a camera");
    if (f.f.u16(2) == 43) return makeError("a file of more than four gigabytes' kind cannot be read yet");
    const bool rw2 = f.f.u16(2) == 0x55;
    f.walk(f.f.u32(4), 0, 0);
    if (f.dirs.empty()) return makeError("this is not a file of a camera");
    f.about();
    const std::string who = f.out.maker.substr(0, 5);
    const bool isDng = f.dirs.front().find(0xC612) != nullptr;
    Result<void> r = isDng ? f.dng() : rw2 ? f.panasonic() : who == "Canon" ? f.canon() : who == "NIKON" ? f.nikon() : who == "SONY" ? f.sony() : who == "OLYMP" || who == "OM Di" ? f.olympus() : who == "PENTA" || who == "RICOH" ? f.pentax() : Result<void>(makeError("the files of this camera cannot be read yet: " + f.out.maker + " " + f.out.model));
    if (!r) return r.error();
    // Whatever the file says, these are numbers that can be counted with.
    SensorPicture& p = f.out;
    const auto sane = [](float v, float lo, float hi) { return std::isfinite(v) && v >= lo && v <= hi; };
    if (!sane(p.white, 1, 70000) || !std::ranges::all_of(p.black, [&](float b) { return sane(b, -1000, 70000); })) return makeError("black and white in this file cannot be right");
    if (!sane(p.balance[0], 0.02f, 50) || !sane(p.balance[2], 0.02f, 50)) p.balance = {};
    if (!std::ranges::all_of(p.matrix, [&](float m) { return sane(m, -20, 20); })) p.matrix = {};
    p.brighter = sane(p.brighter, -4, 4) ? p.brighter : 0;
    for (double* v : {&p.iso, &p.shutter, &p.aperture, &p.focal}) if (!std::isfinite(*v) || *v < 0) *v = 0;
    f.smallPicture();
    if (!isDng && !rw2 && f.out.seen == Rect{0, 0, f.out.w, f.out.h}) f.trimmed();
    if (f.out.model.starts_with(f.out.maker.substr(0, 5))) f.out.maker.clear();
    return std::move(f.out);
}

}  // namespace qd::photo
