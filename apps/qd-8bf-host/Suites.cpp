// qd-8bf-host - the functions a plug-in may call: memory, values by name, colours, what the document is, words, and a
// picture in its own window.
#include "Api.h"

#include <commdlg.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <string_view>
#include <vector>

namespace host8bf {
namespace {

// ---------------------------------------------------------------- memory
struct Block { void* at = nullptr; std::int32_t size = 0; };  // the first word is what the plug-in reads through its handle
std::map<const void*, std::unique_ptr<Block>>& blocks() { static std::map<const void*, std::unique_ptr<Block>> all; return all; }
Block* blockOf(Mem h) { const auto it = blocks().find(h); return it == blocks().end() ? nullptr : it->second.get(); }
void* room(std::int32_t size) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, static_cast<SIZE_T>(std::max(size, 1))); }
Mem make(std::int32_t size) {
    if (size < 0) return nullptr;
    auto b = std::make_unique<Block>(Block{room(size), size});
    if (!b->at) return nullptr;
    auto* h = reinterpret_cast<Mem>(b.get());
    blocks()[h] = std::move(b);
    return h;
}
Mem makeOf(std::string_view s) { const Mem h = make(static_cast<std::int32_t>(s.size())); if (h) std::memcpy(*h, s.data(), s.size()); return h; }
// Some hand over what they had from Windows itself.
void dispose(Mem h) {
    if (!h) return;
    if (const auto it = blocks().find(h); it != blocks().end()) { HeapFree(GetProcessHeap(), 0, it->second->at); blocks().erase(it); } else if (GlobalSize(h)) GlobalFree(h);
}
std::int32_t sizeOf(Mem h) { if (const Block* b = blockOf(h)) return b->size; return h ? static_cast<std::int32_t>(GlobalSize(h)) : 0; }
std::int16_t resize(Mem h, std::int32_t size) {
    Block* b = blockOf(h);
    if (!b) return kNoHandle;
    if (size < 0) return kBadParameter;
    void* to = HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, b->at, static_cast<SIZE_T>(std::max(size, 1)));
    if (!to) return kNoMemory;
    *b = {to, size};
    return kFine;
}
void* lockHandle(Mem h, Flag) { if (const Block* b = blockOf(h)) return b->at; return h ? GlobalLock(h) : nullptr; }
void unlockHandle(Mem h) { if (h && !blockOf(h)) GlobalUnlock(h); }
void recover(std::int32_t) {}

std::int16_t allocate(std::int32_t size, void** id) { if (!id || size < 0) return kBadParameter; *id = room(size); return *id ? kFine : kNoMemory; }
void* lockBuffer(void* id, Flag) { return id; }
void unlockBuffer(void*) {}
void releaseBuffer(void* id) { if (id) HeapFree(GetProcessHeap(), 0, id); }

// ---------------------------------------------------------------- small things a plug-in leaves with the program
std::vector<std::pair<Code, std::string>>& kept() { static std::vector<std::pair<Code, std::string>> all; return all; }
std::string bytesOf(Mem h) { const std::int32_t n = sizeOf(h); const void* p = lockHandle(h, 0); std::string s = p && n > 0 ? std::string(static_cast<const char*>(p), static_cast<std::size_t>(n)) : std::string(); unlockHandle(h); return s; }
std::int16_t howManyKept(Code type) { return static_cast<std::int16_t>(std::ranges::count(kept(), type, &std::pair<Code, std::string>::first)); }
auto keptAt(Code type, std::int16_t index) { return std::ranges::find_if(kept(), [&](const auto& k) { return k.first == type && --index == 0; }); }  // the first is one
Mem getKept(Code type, std::int16_t index) { const auto it = keptAt(type, index); return it == kept().end() ? nullptr : makeOf(it->second); }
void removeKept(Code type, std::int16_t index) { if (const auto it = keptAt(type, index); it != kept().end()) kept().erase(it); }
std::int16_t addKept(Code type, Mem data) { if (!data) return kBadParameter; kept().emplace_back(type, bytesOf(data)); return kFine; }

// ---------------------------------------------------------------- what the document is
std::int16_t getProperty(Code maker, Code key, std::int32_t index, std::intptr_t* simple, Mem* whole) {
    if (maker != code("8BIM")) return kNoSuchProperty;
    const auto number = [&](std::intptr_t v) -> std::int16_t { if (!simple) return kBadParameter; *simple = v; return kFine; };
    const auto words = [&](std::string_view v) -> std::int16_t { if (!whole) return kBadParameter; *whole = makeOf(v); return *whole ? kFine : kNoMemory; };
    const Shown& s = shown();
    switch (key) {
    case code("nuch"): return number(s.rgba ? 4 : 3);
    case code("nmch"): { constexpr std::array<std::string_view, 4> names{"Red", "Green", "Blue", "Transparency"}; return index < 0 || index > 3 ? std::int16_t{kNoSuchProperty} : words(names[static_cast<std::size_t>(index)]); }
    case code("mode"): return number(3);
    case code("docW"): return number(s.w);
    case code("docH"): return number(s.h);
    case code("nupa"): return number(0);
    case code("wkpa"): case code("clpa"): case code("tgpa"): return number(-1);
    case code("rulr"): case code("rorH"): case code("rorV"): case code("wtch"): case code("cpyr"): case code("cpyR"): return number(0);
    case code("bndH"): case code("bndV"): return number(10 * kOne);
    case code("grmj"): return number(kOne);
    case code("grmn"): return number(4);
    case code("intp"): return number(3);
    case code("tltp"): return number(1);
    case code("HDPI"): return number(0);
    case code("titl"): return words(s.title);
    case code("unnm"): { std::wstring t(static_cast<std::size_t>(std::max(1, MultiByteToWideChar(CP_UTF8, 0, s.title.c_str(), -1, nullptr, 0))), L'\0'); MultiByteToWideChar(CP_UTF8, 0, s.title.c_str(), -1, t.data(), static_cast<int>(t.size())); return words({reinterpret_cast<const char*>(t.data()), t.size() * sizeof(wchar_t)}); }
    case code("sstr"): return words("0");
    case code("URL "): case code("capt"): case code("EXIF"): case code("xmpd"): return words({});
    default: return kNoSuchProperty;
    }
}
std::int16_t setProperty(Code maker, Code key, std::int32_t, std::intptr_t, Mem) {
    if (maker != code("8BIM")) return kNoSuchProperty;
    for (const Code k : {code("bndH"), code("bndV"), code("capt"), code("cpyr"), code("EXIF"), code("xmpd"), code("grmj"), code("grmn"), code("rorH"), code("rorV"), code("URL "), code("wtch")}) if (k == key) return kFine;
    return kNoSuchProperty;
}

// ---------------------------------------------------------------- pixels between pixels
std::int16_t sampled(ImagePlane* from, ImagePlane* to, Box16* area, Fixed* at, std::int16_t method, bool both) {
    if (!from || !to || !area || !at || !from->data || !to->data) return kBadParameter;
    const Box16 b = from->bounds;
    if (b.empty()) return kBadParameter;
    const auto pixel = [&](int x, int y) { x = std::clamp(x, static_cast<int>(b.left), b.right - 1) - b.left; y = std::clamp(y, static_cast<int>(b.top), b.bottom - 1) - b.top; return static_cast<double>(static_cast<const std::uint8_t*>(from->data)[static_cast<std::ptrdiff_t>(y) * from->rowBytes + static_cast<std::ptrdiff_t>(x) * from->columnBytes]); };
    for (int y = area->top; y < area->bottom; ++y)
        for (int x = area->left; x < area->right; ++x) {
            const double v = both ? static_cast<double>(*at++) / kOne : y, h = static_cast<double>(*at++) / kOne;  // down first, then across
            auto* o = static_cast<std::uint8_t*>(to->data) + static_cast<std::ptrdiff_t>(y - to->bounds.top) * to->rowBytes + static_cast<std::ptrdiff_t>(x - to->bounds.left) * to->columnBytes;
            if (method == 0) { *o = static_cast<std::uint8_t>(pixel(static_cast<int>(std::floor(h + 0.5)), static_cast<int>(std::floor(v + 0.5)))); continue; }
            const int x0 = static_cast<int>(std::floor(h)), y0 = static_cast<int>(std::floor(v));
            const double kx = h - x0, ky = v - y0;
            if (method == 1) { *o = static_cast<std::uint8_t>((pixel(x0, y0) * (1 - kx) + pixel(x0 + 1, y0) * kx) * (1 - ky) + (pixel(x0, y0 + 1) * (1 - kx) + pixel(x0 + 1, y0 + 1) * kx) * ky + 0.5); continue; }
            const auto w = [](double t) { t = std::fabs(t); return t < 1 ? (1.5 * t - 2.5) * t * t + 1 : t < 2 ? ((-0.5 * t + 2.5) * t - 4) * t + 2 : 0; };
            double sum = 0;
            for (int j = -1; j < 3; ++j) for (int i = -1; i < 3; ++i) if (const double k = w(kx - i) * w(ky - j); k != 0) sum += k * pixel(x0 + i, y0 + j);
            *o = static_cast<std::uint8_t>(std::clamp(sum, 0.0, 255.0) + 0.5);
        }
    return kFine;
}
std::int16_t across(ImagePlane* from, ImagePlane* to, Box16* area, Fixed* at, std::int16_t method) { return sampled(from, to, area, at, method, false); }
std::int16_t bothWays(ImagePlane* from, ImagePlane* to, Box16* area, Fixed* at, std::int16_t method) { return sampled(from, to, area, at, method, true); }

// ---------------------------------------------------------------- values by name
struct Value { Code key = 0, type = 0, more = 0; double number = 0; std::string bytes; };
using Values = std::vector<Value>;
constexpr Code kInteger = code("long"), kReal = code("doub"), kUnitReal = code("UntF"), kBoolean = code("bool"), kText = code("TEXT"), kAlias = code("alis"), kChoice = code("enum"), kKind = code("type"), kReference = code("obj "), kObject = code("Objc"), kNone = code("null");
std::string packed(const Values& all) {
    std::string s = "QDv1";
    const auto put = [&](const auto& v) { s.append(reinterpret_cast<const char*>(&v), sizeof v); };
    put(static_cast<std::uint32_t>(all.size()));
    for (const Value& v : all) { put(v.key); put(v.type); put(v.more); put(v.number); put(static_cast<std::uint32_t>(v.bytes.size())); s += v.bytes; }
    return s;
}
Values unpacked(const std::string& s) {
    Values all;
    std::size_t at = 4;
    const auto get = [&](auto& v) { if (s.size() - std::min(at, s.size()) < sizeof v) return false; std::memcpy(&v, s.data() + at, sizeof v); at += sizeof v; return true; };
    std::uint32_t n = 0;
    if (!s.starts_with("QDv1") || !get(n)) return all;
    while (n--) { Value v; std::uint32_t size = 0; if (!get(v.key) || !get(v.type) || !get(v.more) || !get(v.number) || !get(size) || s.size() - at < size) break; v.bytes = s.substr(at, size); at += size; all.push_back(std::move(v)); }
    return all;
}
void* openWrite() { return new Values(); }
std::int16_t closeWrite(void* d, Mem* out) { const std::unique_ptr<Values> all(static_cast<Values*>(d)); if (!all || !out) return kBadParameter; *out = makeOf(packed(*all)); return *out ? kFine : kNoMemory; }
std::int16_t put(void* d, Value v) { if (!d) return kBadParameter; static_cast<Values*>(d)->push_back(std::move(v)); return kFine; }
std::int16_t putInteger(void* d, Code k, std::int32_t v) { return put(d, {k, kInteger, 0, static_cast<double>(v), {}}); }
std::int16_t putReal(void* d, Code k, const double* v) { return v ? put(d, {k, kReal, 0, *v, {}}) : std::int16_t{kBadParameter}; }
std::int16_t putUnitReal(void* d, Code k, Code unit, const double* v) { return v ? put(d, {k, kUnitReal, unit, *v, {}}) : std::int16_t{kBadParameter}; }
std::int16_t putBoolean(void* d, Code k, Flag v) { return put(d, {k, kBoolean, 0, v ? 1.0 : 0.0, {}}); }
std::int16_t putText(void* d, Code k, Mem v) { return put(d, {k, kText, 0, 0, bytesOf(v)}); }
std::int16_t putAlias(void* d, Code k, Mem v) { return put(d, {k, kAlias, 0, 0, bytesOf(v)}); }
std::int16_t putChoice(void* d, Code k, Code type, Code v) { return put(d, {k, kChoice, type, static_cast<double>(v), {}}); }
std::int16_t putKind(void* d, Code k, Code v) { return put(d, {k, kKind, 0, static_cast<double>(v), {}}); }
std::int16_t putReference(void* d, Code k, const Reference* v) { return v ? put(d, {k, kReference, 0, 0, std::string(reinterpret_cast<const char*>(v), sizeof *v)}) : std::int16_t{kBadParameter}; }
std::int16_t putObject(void* d, Code k, Code type, Mem v) { return put(d, {k, kObject, type, 0, bytesOf(v)}); }
std::int16_t putHowMany(void* d, Code k, std::uint32_t n) { return put(d, {k, kInteger, 0, static_cast<double>(n), {}}); }
std::int16_t putString(void* d, Code k, const std::uint8_t* v) { return v ? put(d, {k, kText, 0, 0, std::string(reinterpret_cast<const char*>(v + 1), v[0])}) : std::int16_t{kBadParameter}; }

struct Reading { Values all; std::size_t next = 0; Code* expected = nullptr; const Value* now() const { return next && next <= all.size() ? &all[next - 1] : nullptr; } };
void* openRead(Mem from, Code* expected) { if (!from) return nullptr; auto r = std::make_unique<Reading>(); r->all = unpacked(bytesOf(from)); r->expected = expected; return r.release(); }
std::int16_t closeRead(void* d) { delete static_cast<Reading*>(d); return kFine; }
Flag next(void* d, Code* key, Code* type, std::int32_t* flags) {
    auto* r = static_cast<Reading*>(d);
    if (!r || !key || r->next >= r->all.size()) return 0;
    const Value& v = r->all[r->next++];
    *key = v.key;
    if (type) *type = v.type == kObject ? kObject : v.type;
    if (flags) *flags = 0;
    if (r->expected) for (Code* k = r->expected; *k; ++k) if (*k == v.key) *k = kNone;  // what is left of them was not there
    return 1;
}
const Value* now(void* d) { return d ? static_cast<Reading*>(d)->now() : nullptr; }
template <class T> std::int16_t readNumber(void* d, T* v) { const Value* n = now(d); if (!n || !v) return kBadParameter; *v = static_cast<T>(n->number); return kFine; }
std::int16_t getInteger(void* d, std::int32_t* v) { return readNumber(d, v); }
std::int16_t getReal(void* d, double* v) { return readNumber(d, v); }
std::int16_t getUnitReal(void* d, Code* unit, double* v) { const Value* n = now(d); if (!n || !v) return kBadParameter; if (unit) *unit = n->more; *v = n->number; return kFine; }
std::int16_t getBoolean(void* d, Flag* v) { return readNumber(d, v); }
std::int16_t getBytes(void* d, Mem* v) { const Value* n = now(d); if (!n || !v) return kBadParameter; *v = makeOf(n->bytes); return *v ? kFine : kNoMemory; }
std::int16_t getCode(void* d, Code* v) { return readNumber(d, v); }
std::int16_t getReference(void* d, Reference* v) { const Value* n = now(d); if (!n || !v || n->bytes.size() != sizeof *v) return kBadParameter; std::memcpy(v, n->bytes.data(), sizeof *v); return kFine; }
std::int16_t getObject(void* d, Code* type, Mem* v) { const Value* n = now(d); if (!n) return kBadParameter; if (type) *type = n->more; return getBytes(d, v); }
std::int16_t getHowMany(void* d, std::uint32_t* n) { auto* r = static_cast<Reading*>(d); if (!r || !n) return kBadParameter; *n = static_cast<std::uint32_t>(r->all.size()); return kFine; }
std::int16_t getString(void* d, std::uint8_t* v) { const Value* n = now(d); if (!n || !v) return kBadParameter; const std::size_t size = std::min<std::size_t>(255, n->bytes.size()); v[0] = static_cast<std::uint8_t>(size); std::memcpy(v + 1, n->bytes.data(), size); return kFine; }
template <class T> std::int16_t pinned(void* d, T lo, T hi, T* v) { if (const std::int16_t e = readNumber(d, v); e != kFine) return e; const T was = *v; *v = std::clamp(was, lo, std::max(lo, hi)); return *v == was ? kFine : kPinned; }
std::int16_t getPinnedInteger(void* d, std::int32_t lo, std::int32_t hi, std::int32_t* v) { return pinned(d, lo, hi, v); }
std::int16_t getPinnedReal(void* d, const double* lo, const double* hi, double* v) { return lo && hi ? pinned(d, *lo, *hi, v) : std::int16_t{kBadParameter}; }
std::int16_t getPinnedUnitReal(void* d, const double* lo, const double* hi, const Code*, double* v) { return getPinnedReal(d, lo, hi, v); }

// ---------------------------------------------------------------- colours: 0 RGB, 1 HSB, 2 CMYK, 3 Lab, 4 grey, 5 HSL, 6 XYZ; all 0..255, a hue 0..359
using Rgb = std::array<double, 3>;
double curve(double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); }
double uncurve(double v) { return v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055; }
Rgb ofHue(double h, double chroma, double least) { h = std::fmod(h, 360) / 60; const double x = chroma * (1 - std::fabs(std::fmod(h, 2) - 1)); const std::array<Rgb, 6> t{{{chroma, x, 0}, {x, chroma, 0}, {0, chroma, x}, {0, x, chroma}, {x, 0, chroma}, {chroma, 0, x}}}; Rgb c = t[static_cast<std::size_t>(h) % 6]; for (double& v : c) v += least; return c; }
Rgb ofXyz(const Rgb& c) { return {uncurve(3.2406 * c[0] - 1.5372 * c[1] - 0.4986 * c[2]), uncurve(-0.9689 * c[0] + 1.8758 * c[1] + 0.0415 * c[2]), uncurve(0.0557 * c[0] - 0.2040 * c[1] + 1.0570 * c[2])}; }
Rgb toXyz(const Rgb& c) { const double r = curve(c[0]), g = curve(c[1]), b = curve(c[2]); return {0.4124 * r + 0.3576 * g + 0.1805 * b, 0.2126 * r + 0.7152 * g + 0.0722 * b, 0.0193 * r + 0.1192 * g + 0.9505 * b}; }
constexpr Rgb kWhite{0.95047, 1, 1.08883};
bool convert(int from, int to, std::array<double, 4>& v) {
    if (from < 0 || from > 6 || to < 0 || to > 6) return false;
    if (from == to) return true;
    Rgb c{};
    const auto s = [&](std::size_t i) { return v[i] / 255; };
    switch (from) {
    case 0: c = {s(0), s(1), s(2)}; break;
    case 1: c = ofHue(v[0], s(2) * s(1), s(2) * (1 - s(1))); break;
    case 5: { const double k = (1 - std::fabs(2 * s(2) - 1)) * s(1); c = ofHue(v[0], k, s(2) - k / 2); break; }
    case 2: for (std::size_t i = 0; i < 3; ++i) c[i] = (1 - s(i)) * (1 - s(3)); break;
    case 4: c = {s(0), s(0), s(0)}; break;
    case 6: c = ofXyz({s(0), s(1), s(2)}); break;
    default: {
        const double y = (s(0) * 100 + 16) / 116, x = y + (v[1] - 128) / 500, z = y - (v[2] - 128) / 200;
        const auto back = [](double t) { return t > 6.0 / 29 ? t * t * t : (t - 16.0 / 116) * 3 * 36 / 841; };
        c = ofXyz({back(x) * kWhite[0], back(y), back(z) * kWhite[2]});
    }
    }
    for (double& q : c) q = std::clamp(q, 0.0, 1.0);
    const double hi = std::max({c[0], c[1], c[2]}), lo = std::min({c[0], c[1], c[2]}), d = hi - lo;
    double hue = 0;
    if (d > 0) hue = 60 * (hi == c[0] ? std::fmod((c[1] - c[2]) / d + 6, 6) : hi == c[1] ? (c[2] - c[0]) / d + 2 : (c[0] - c[1]) / d + 4);
    switch (to) {
    case 0: v = {c[0] * 255, c[1] * 255, c[2] * 255, 0}; break;
    case 1: v = {hue, hi > 0 ? d / hi * 255 : 0, hi * 255, 0}; break;
    case 5: { const double l = (hi + lo) / 2; v = {hue, d > 0 ? d / (1 - std::fabs(2 * l - 1)) * 255 : 0, l * 255, 0}; break; }
    case 2: v = hi > 0 ? std::array{(hi - c[0]) / hi * 255, (hi - c[1]) / hi * 255, (hi - c[2]) / hi * 255, (1 - hi) * 255} : std::array<double, 4>{0, 0, 0, 255}; break;
    case 4: v = {(0.3 * c[0] + 0.59 * c[1] + 0.11 * c[2]) * 255, 0, 0, 0}; break;
    case 6: { const Rgb x = toXyz(c); v = {x[0] * 255, x[1] * 255, x[2] * 255, 0}; break; }
    default: { const Rgb x = toXyz(c); const auto f = [](double t) { return t > 216.0 / 24389 ? std::cbrt(t) : (841.0 / 108) * t + 4.0 / 29; }; const double fx = f(x[0] / kWhite[0]), fy = f(x[1]), fz = f(x[2] / kWhite[2]); v = {(116 * fy - 16) * 2.55, 500 * (fx - fy) + 128, 200 * (fy - fz) + 128, 0}; }
    }
    for (std::size_t i = 0; i < 4; ++i) v[i] = std::clamp(std::round(v[i]), 0.0, i == 0 && (to == 1 || to == 5) ? 359.0 : 255.0);
    return true;
}
bool choose(std::array<double, 4>& rgb) {
    static std::array<COLORREF, 16> own{};
    CHOOSECOLORW c{};
    c.lStructSize = sizeof c;
    c.hwndOwner = GetActiveWindow() ? GetActiveWindow() : shown().window;
    c.rgbResult = RGB(static_cast<BYTE>(rgb[0]), static_cast<BYTE>(rgb[1]), static_cast<BYTE>(rgb[2]));
    c.lpCustColors = own.data();
    c.Flags = CC_RGBINIT | CC_FULLOPEN;
    if (!ChooseColorW(&c)) return false;
    rgb = {static_cast<double>(GetRValue(c.rgbResult)), static_cast<double>(GetGValue(c.rgbResult)), static_cast<double>(GetBValue(c.rgbResult)), 0};
    return true;
}

// ---------------------------------------------------------------- the newer lists, asked for by name
struct Words { std::wstring s; int held = 1; };
using Text = Words*;
Words& nothing() { static Words w{{}, 1 << 30}; return w; }
std::int32_t textMade(std::wstring s, Text* out) { if (!out) return kSuiteBadParameter; *out = new Words{std::move(s)}; return 0; }
std::wstring wide(const char* p, std::size_t n) { std::wstring s(static_cast<std::size_t>(std::max(0, MultiByteToWideChar(CP_ACP, 0, p, static_cast<int>(n), nullptr, 0))), L'\0'); MultiByteToWideChar(CP_ACP, 0, p, static_cast<int>(n), s.data(), static_cast<int>(s.size())); return s; }
std::string narrow(const std::wstring& w) { std::string s(static_cast<std::size_t>(std::max(0, WideCharToMultiByte(CP_ACP, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr))), '\0'); WideCharToMultiByte(CP_ACP, 0, w.data(), static_cast<int>(w.size()), s.data(), static_cast<int>(s.size()), nullptr, nullptr); return s; }
std::int32_t textOfWide(const wchar_t* p, std::size_t bytes, Text* out) { if (!p) return kSuiteBadParameter; std::wstring s(p, bytes / 2); while (!s.empty() && !s.back()) s.pop_back(); return textMade(std::move(s), out); }
std::int32_t textOfNarrow(const char* p, std::size_t n, Text* out) { if (!p) return kSuiteBadParameter; while (n && !p[n - 1]) --n; return textMade(wide(p, n), out); }
std::int32_t textOfCounted(const std::uint8_t* p, std::size_t, Text* out) { return p ? textMade(wide(reinterpret_cast<const char*>(p + 1), p[0]), out) : kSuiteBadParameter; }
std::int32_t textOfInteger(std::int32_t v, Text* out) { return textMade(std::to_wstring(v), out); }
std::int32_t textOfFixed(Fixed v, std::int16_t places, std::int32_t, std::int32_t plus, Text* out) { std::array<wchar_t, 64> b{}; swprintf(b.data(), b.size(), plus ? L"%+.*f" : L"%.*f", static_cast<int>(std::clamp<std::int16_t>(places, 0, 8)), static_cast<double>(v) / kOne); return textMade(b.data(), out); }
std::int32_t textOfReal(double v, Text* out) { std::array<wchar_t, 64> b{}; swprintf(b.data(), b.size(), L"%g", v); return textMade(b.data(), out); }
Text textEmpty() { return &nothing(); }
std::int32_t textCopy(Text a, Text* out) { return a ? textMade(a->s, out) : kSuiteBadParameter; }
std::int32_t textReplace(Text a, std::uint32_t at, Text with) { if (!a || !with) return kSuiteBadParameter; const std::wstring mark = L"^" + std::to_wstring(at); for (std::size_t i = a->s.find(mark); i != std::wstring::npos; i = a->s.find(mark, i + with->s.size())) a->s.replace(i, mark.size(), with->s); return 0; }
std::int32_t textTrimDots(Text a) { if (!a) return kSuiteBadParameter; if (a->s.ends_with(L"...")) a->s.resize(a->s.size() - 3); else if (a->s.ends_with(L'\u2026')) a->s.pop_back(); return 0; }
std::int32_t textTrimSpaces(Text a) { if (!a) return kSuiteBadParameter; while (a->s.ends_with(L' ')) a->s.pop_back(); while (a->s.starts_with(L' ')) a->s.erase(0, 1); return 0; }
std::int32_t textNoMarks(Text a) { if (!a) return kSuiteBadParameter; std::erase(a->s, L'&'); return 0; }
std::int32_t textHold(Text a) { if (a) ++a->held; return 0; }
std::int32_t textLetGo(Text a) { if (a && a != &nothing() && --a->held == 0) delete a; return 0; }
std::int32_t textIsSpace(Text a) { return !a || a->s.find_first_not_of(L" \t\r\n") == std::wstring::npos; }
std::int32_t textIsEmpty(Text a) { return !a || a->s.empty(); }
std::int32_t textWillReplace(Text a, std::uint32_t at) { return a && a->s.find(L"^" + std::to_wstring(at)) != std::wstring::npos; }
std::uint32_t textWideSize(Text a) { return a ? static_cast<std::uint32_t>(a->s.size() + 1) : 1; }
std::int32_t textWide(Text a, wchar_t* p, std::uint32_t room_, std::int32_t check) { if (!a || !p || !room_) return kSuiteBadParameter; if (check && room_ < a->s.size() + 1) return kTextTooSmall; const std::size_t n = std::min<std::size_t>(room_ - 1, a->s.size()); std::copy_n(a->s.data(), n, p); p[n] = 0; return 0; }
std::uint32_t textNarrowSize(Text a) { return a ? static_cast<std::uint32_t>(narrow(a->s).size() + 1) : 1; }
std::int32_t textNarrow(Text a, char* p, std::uint32_t room_, std::int32_t check) { if (!a || !p || !room_) return kSuiteBadParameter; const std::string s = narrow(a->s); if (check && room_ < s.size() + 1) return kTextTooSmall; const std::size_t n = std::min<std::size_t>(room_ - 1, s.size()); std::copy_n(s.data(), n, p); p[n] = 0; return 0; }
std::int32_t textCounted(Text a, std::uint8_t* p, std::uint32_t room_, std::int32_t check) { if (!a || !p || !room_) return kSuiteBadParameter; const std::string s = narrow(a->s); if (check && room_ < s.size() + 1) return kTextTooSmall; const std::size_t n = std::min({static_cast<std::size_t>(room_ - 1), s.size(), std::size_t{255}}); p[0] = static_cast<std::uint8_t>(n); std::copy_n(s.data(), n, p + 1); return 0; }
struct TextSuite {
    decltype(&textOfWide) ofWide = textOfWide; decltype(&textOfNarrow) ofNarrow = textOfNarrow; decltype(&textOfCounted) ofCounted = textOfCounted;
    decltype(&textOfInteger) ofInteger = textOfInteger; decltype(&textOfFixed) ofFixed = textOfFixed; decltype(&textOfReal) ofReal = textOfReal;
    decltype(&textEmpty) empty = textEmpty; decltype(&textCopy) copy = textCopy; decltype(&textReplace) replace = textReplace;
    decltype(&textTrimDots) trimDots = textTrimDots; decltype(&textTrimSpaces) trimSpaces = textTrimSpaces; decltype(&textNoMarks) noMarks = textNoMarks;
    decltype(&textHold) hold = textHold; decltype(&textLetGo) letGo = textLetGo; decltype(&textIsSpace) isSpace = textIsSpace; decltype(&textIsEmpty) isEmpty = textIsEmpty; decltype(&textWillReplace) willReplace = textWillReplace;
    decltype(&textWideSize) wideSize = textWideSize; decltype(&textWide) wide_ = textWide; decltype(&textNarrowSize) narrowSize = textNarrowSize; decltype(&textNarrow) narrow_ = textNarrow; decltype(&textNarrowSize) countedSize = textNarrowSize; decltype(&textCounted) counted = textCounted;
};

void* suiteBuffer(std::uint32_t* asked, std::uint32_t least) { const std::uint32_t n = asked && *asked ? *asked : least; void* p = n <= 0x7FFFFFFF ? room(static_cast<std::int32_t>(n)) : nullptr; if (asked) *asked = p ? n : 0; return p; }
void suiteBufferGone(void** p) { if (p && *p) { HeapFree(GetProcessHeap(), 0, *p); *p = nullptr; } }
std::uint32_t suiteBufferSize(void* p) { return p ? static_cast<std::uint32_t>(HeapSize(GetProcessHeap(), 0, p)) : 0; }
std::uint32_t suiteSpace() { return static_cast<std::uint32_t>(space()); }
struct BufferSuite { decltype(&suiteBuffer) make_ = suiteBuffer; decltype(&suiteBufferGone) gone = suiteBufferGone; decltype(&suiteBufferSize) size = suiteBufferSize; decltype(&suiteSpace) space_ = suiteSpace; };

void setLock(Mem h, Flag lock, void** address, Flag* old) { if (old) *old = 0; if (address) *address = lock ? lockHandle(h, 0) : nullptr; if (!lock) unlockHandle(h); }
struct HandleSuite1 { decltype(&make) make_ = make; decltype(&dispose) dispose_ = dispose; decltype(&setLock) lock = setLock; decltype(&sizeOf) size = sizeOf; decltype(&resize) resize_ = resize; decltype(&recover) recover_ = recover; };
struct HandleSuite2 { decltype(&make) make_ = make; decltype(&dispose) dispose_ = dispose; decltype(&dispose) other = dispose; decltype(&setLock) lock = setLock; decltype(&sizeOf) size = sizeOf; decltype(&resize) resize_ = resize; decltype(&recover) recover_ = recover; };
struct PropertySuite { GetProperty get = getProperty; decltype(&setProperty) set = setProperty; };
struct ResourceSuite { decltype(&howManyKept) howMany = howManyKept; decltype(&getKept) get = getKept; decltype(&removeKept) remove = removeKept; decltype(&addKept) add = addKept; };

HWND mainWindow() { return shown().window; }
std::int32_t cursor(HCURSOR c) { SetCursor(c); return 0; }
std::uint32_t ticks() { return static_cast<std::uint32_t>(GetTickCount64() * 60 / 1000); }
std::int32_t pluginName(void*, Text* out) { return textMade(shown().name, out); }
void event(void*) {}
struct WindowSuite { decltype(&event) event_ = event; decltype(&show) show_ = show; decltype(&progress) progress_ = progress; decltype(&aborted) aborted_ = aborted; decltype(&mainWindow) window = mainWindow; decltype(&cursor) cursor_ = cursor; decltype(&ticks) ticks_ = ticks; decltype(&pluginName) name = pluginName; };

struct Colour { std::int16_t kind = 0; std::array<double, 4> v{}; };
using Paint = Colour*;
struct Xyz16 { std::uint16_t x, y, z; };
double shownHue(int kind, std::size_t i, double v) { return i == 0 && (kind == 1 || kind == 5) ? v * 359 / 255 : v; }  // a byte cannot hold 359
std::uint8_t byteOf(int kind, std::size_t i, double v) { return static_cast<std::uint8_t>(std::clamp(std::round(i == 0 && (kind == 1 || kind == 5) ? v * 255 / 359 : v), 0.0, 255.0)); }
std::int32_t paintMake(Paint* c) { if (!c) return kSuiteBadParameter; *c = new Colour(); return 0; }
std::int32_t paintDelete(Paint* c) { if (!c) return kSuiteBadParameter; delete *c; *c = nullptr; return 0; }
std::int32_t paintSet(Paint c, std::int16_t kind, std::uint8_t a, std::uint8_t b, std::uint8_t d, std::uint8_t e) { if (!c || kind < 0 || kind > 6) return kSuiteBadParameter; *c = {kind, {shownHue(kind, 0, a), static_cast<double>(b), static_cast<double>(d), static_cast<double>(e)}}; return 0; }
std::int32_t paintGet(Paint c, std::int16_t kind, std::uint8_t* a, std::uint8_t* b, std::uint8_t* d, std::uint8_t* e, Flag* gamut) {
    if (!c) return kSuiteBadParameter;
    std::array<double, 4> v = c->v;
    if (!convert(c->kind, kind, v)) return kSuiteBadParameter;
    std::size_t i = 0;
    for (std::uint8_t* o : {a, b, d, e}) { if (o) *o = byteOf(kind, i, v[i]); ++i; }
    if (gamut) *gamut = 1;
    return 0;
}
std::int32_t paintSetXyz(Paint c, Xyz16 v) { if (!c) return kSuiteBadParameter; *c = {6, {static_cast<double>(v.x), static_cast<double>(v.y), static_cast<double>(v.z), 0}}; return 0; }
std::int32_t paintGetXyz(Paint c, Xyz16* o) { if (!c || !o) return kSuiteBadParameter; std::array<double, 4> v = c->v; if (!convert(c->kind, 6, v)) return kSuiteBadParameter; *o = {static_cast<std::uint16_t>(v[0]), static_cast<std::uint16_t>(v[1]), static_cast<std::uint16_t>(v[2])}; return 0; }
template <class T, int Top> std::int32_t paintMany(std::int16_t from, std::int16_t to, T* p, std::int16_t n) {
    if (!p) return kSuiteBadParameter;
    for (; n > 0; --n, p += 4) {
        std::array<double, 4> v{};
        for (std::size_t i = 0; i < 4; ++i) v[i] = shownHue(from, i, p[i] * 255.0 / Top);
        if (!convert(from, to, v)) return kSuiteBadParameter;
        for (std::size_t i = 0; i < 4; ++i) p[i] = static_cast<T>(std::round((i == 0 && (to == 1 || to == 5) ? v[i] * 255 / 359 : v[i]) * Top / 255));
    }
    return 0;
}
std::int32_t paintNative(Paint c, std::int16_t* kind) { if (!c || !kind) return kSuiteBadParameter; *kind = c->kind; return 0; }
std::int32_t paintBook(Paint, Flag* yes) { if (!yes) return kSuiteBadParameter; *yes = 0; return 0; }
std::int32_t paintName(Paint, Text*) { return kSuiteBadParameter; }
std::int32_t paintPick(Paint* c, Text) { std::array<double, 4> v{}; if (!c) return kSuiteBadParameter; if (*c) { v = (*c)->v; convert((*c)->kind, 0, v); } if (!choose(v)) return 0x73746F70; if (!*c) *c = new Colour(); **c = {0, v}; return 0; }
std::int32_t paintDeeper(const std::uint8_t* a, std::uint16_t* b, std::int16_t n) { if (!a || !b) return kSuiteBadParameter; for (std::int16_t i = 0; i < n; ++i) b[i] = static_cast<std::uint16_t>((a[i] * 32768 + 127) / 255); return 0; }
std::int32_t paintShallower(const std::uint16_t* a, std::uint8_t* b, std::int16_t n) { if (!a || !b) return kSuiteBadParameter; for (std::int16_t i = 0; i < n; ++i) b[i] = static_cast<std::uint8_t>(std::min(255, (a[i] * 255 + 16384) / 32768)); return 0; }
std::int32_t paintMonitor(std::int16_t from, const std::uint8_t* a, std::uint8_t* b, std::int16_t n) { if (!a || !b) return kSuiteBadParameter; std::vector<std::uint8_t> t(a, a + static_cast<std::ptrdiff_t>(std::max<std::int16_t>(n, 0)) * 4); const std::int32_t e = paintMany<std::uint8_t, 255>(from, 0, t.data(), n); if (!e) std::ranges::copy(t, b); return e; }
struct ColourSuite {
    decltype(&paintMake) make_ = paintMake; decltype(&paintDelete) gone = paintDelete; decltype(&paintSet) set = paintSet; decltype(&paintGet) get = paintGet; decltype(&paintSetXyz) setXyz = paintSetXyz; decltype(&paintGetXyz) getXyz = paintGetXyz;
    decltype(&paintMany<std::uint8_t, 255>) many8 = paintMany<std::uint8_t, 255>; decltype(&paintMany<std::uint16_t, 32768>) many16 = paintMany<std::uint16_t, 32768>;
    decltype(&paintNative) native = paintNative; decltype(&paintBook) book = paintBook; decltype(&paintName) name = paintName; decltype(&paintPick) pick = paintPick;
    decltype(&paintDeeper) deeper = paintDeeper; decltype(&paintShallower) shallower = paintShallower; decltype(&paintMonitor) monitor = paintMonitor;
};

std::int32_t errorCounted(const std::uint8_t* s) { MessageBoxW(GetActiveWindow(), s ? wide(reinterpret_cast<const char*>(s + 1), s[0]).c_str() : L"", shown().name.c_str(), MB_ICONWARNING); return 0; }
std::int32_t errorNarrow(const char* s) { MessageBoxW(GetActiveWindow(), s ? wide(s, std::strlen(s)).c_str() : L"", shown().name.c_str(), MB_ICONWARNING); return 0; }
std::int32_t errorText(Text s) { MessageBoxW(GetActiveWindow(), s ? s->s.c_str() : L"", shown().name.c_str(), MB_ICONWARNING); return 0; }
struct ErrorSuite { decltype(&errorCounted) counted = errorCounted; decltype(&errorNarrow) narrow_ = errorNarrow; decltype(&errorText) text = errorText; };

std::int32_t acquire(const char* name, std::int32_t version, const void** suite) {
    static const BufferSuite buffer; static const HandleSuite1 handle1; static const HandleSuite2 handle2; static const PropertySuite property; static const ResourceSuite resource;
    static const WindowSuite window; static const TextSuite text; static const ColourSuite colour; static const ErrorSuite error;
    if (!name || !suite) return kSuiteBadParameter;
    *suite = nullptr;
    struct Known { std::string_view name; std::int32_t version; const void* at; };
    const std::array<Known, 9> all{{{"Photoshop Buffer Suite for Plug-ins", 1, &buffer}, {"Photoshop Handle Suite for Plug-ins", 1, &handle1}, {"Photoshop Handle Suite for Plug-ins", 2, &handle2}, {"Photoshop Property Suite for Plug-ins", 1, &property}, {"Photoshop Resource Suite for Plug-ins", 1, &resource},
                                     {"Photoshop UIHooks Suite for Plug-ins", 1, &window}, {"AS ZString Suite", 1, &text}, {"Photoshop ColorSpace Suite for Plug-ins", 1, &colour}, {"Photoshop Error Suite for Plug-ins", 1, &error}}};
    for (const Known& k : all) if (k.name == name && k.version == version) { *suite = k.at; return 0; }
    return kSuiteMissing;
}
std::int32_t releaseSuite(const char*, std::int32_t) { return 0; }
std::int32_t same(const char* a, const char* b) { return a == b || (a && b && std::strcmp(a, b) == 0); }
std::int32_t basicAllocate(std::size_t n, void** p) { if (!p) return kSuiteBadParameter; *p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, std::max<std::size_t>(n, 1)); return *p ? 0 : kNoMemory; }
std::int32_t basicFree(void* p) { if (p) HeapFree(GetProcessHeap(), 0, p); return 0; }
std::int32_t basicResize(void* p, std::size_t n, void** to) { if (!to) return kSuiteBadParameter; void* q = p ? HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, p, std::max<std::size_t>(n, 1)) : HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, std::max<std::size_t>(n, 1)); if (!q) return kNoMemory; *to = q; return 0; }
std::int32_t undefined() { return kSuiteNotMade; }
}  // namespace

std::int32_t space() { return 1 << 30; }

const BufferCalls kBuffers{2, 5, allocate, lockBuffer, unlockBuffer, releaseBuffer, space};
const HandleCalls kHandles{1, 8, make, dispose, sizeOf, resize, lockHandle, unlockHandle, recover, dispose};
const ResourceCalls kResources{3, 4, howManyKept, getKept, removeKept, addKept};
const PropertyCalls kProperties{1, 2, getProperty, setProperty};
const ImageCalls kImages{1, 2, across, bothWays};
const WriteCalls kWrite{0, 16, openWrite, closeWrite, putInteger, putReal, putUnitReal, putBoolean, putText, putAlias, putChoice, putKind, putReference, putObject, putHowMany, putString, putKind, putObject};
const ReadCalls kRead{0, 18, openRead, closeRead, next, getInteger, getReal, getUnitReal, getBoolean, getBytes, getBytes, getCode, getCode, getReference, getObject, getHowMany, getString, getPinnedInteger, getPinnedReal, getPinnedUnitReal};
const BasicSuite kSuites{acquire, releaseSuite, same, basicAllocate, basicFree, basicResize, undefined};

std::int16_t colours(ColourAsk* a) {
    if (!a || a->size < static_cast<std::int32_t>(offsetof(ColourAsk, more))) return kBadParameter;
    std::array<double, 4> v{};
    for (std::size_t i = 0; i < 4; ++i) v[i] = a->v[i];
    int from = a->from;
    const Shown& s = shown();
    switch (a->what) {
    case 0: if (!convert(from, 0, v)) return kBadParameter; if (!choose(v)) return kCancelled; from = 0; if (a->to == -1) a->to = 0; break;
    case 1: break;
    case 2: {
        const Point16* p = a->more.at;
        if (!p || !s.rgba || p->h < 0 || p->v < 0 || p->h >= s.w || p->v >= s.h) return kBadSample;
        const std::uint8_t* c = s.rgba + (static_cast<std::size_t>(p->v) * s.w + p->h) * 4;
        v = {static_cast<double>(c[0]), static_cast<double>(c[1]), static_cast<double>(c[2]), 0};
        from = 0;
        break;
    }
    case 3: { if (a->more.which < 0 || a->more.which > 1) return kBadParameter; const std::uint8_t* c = a->more.which ? s.back : s.fore; v = {static_cast<double>(c[0]), static_cast<double>(c[1]), static_cast<double>(c[2]), 0}; from = 0; break; }
    default: return kBadParameter;
    }
    if (!convert(from, a->to, v)) return kBadParameter;
    for (std::size_t i = 0; i < 4; ++i) a->v[i] = static_cast<std::int16_t>(v[i]);
    a->gamutKnown = 1;
    a->inGamut = 1;
    return kFine;
}

std::int16_t show(const ShownPicture* p, const Box32* part, std::int32_t row, std::int32_t column, void* context) {
    if (!p || !part || !context || !p->data || (p->mode != 3 && p->mode != 1)) return kBadParameter;
    const int l = std::max(part->left, p->bounds.left), t = std::max(part->top, p->bounds.top), w = std::min(part->right, p->bounds.right) - l, h = std::min(part->bottom, p->bounds.bottom) - t;
    if (w <= 0 || h <= 0) return kFine;
    std::vector<std::uint8_t> px(static_cast<std::size_t>(w) * h * 4);
    const auto* from = static_cast<const std::uint8_t*>(p->data);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::ptrdiff_t r = t + y - p->bounds.top, c = l + x - p->bounds.left;
            const std::uint8_t* s = from + r * p->rowBytes + c * p->columnBytes;
            int cover = 255;
            for (const ShownMask* m = p->version >= 1 ? p->masks : nullptr; m; m = m->next) if (m->data) { const int v = static_cast<const std::uint8_t*>(m->data)[r * m->rowBytes + c * m->columnBytes]; cover = cover * (m->kind == 4 ? 255 - v : v) / 255; }
            const int ground = ((x + column) / 8 + (y + row) / 8) % 2 ? 204 : 255;  // squares where it is clear
            std::uint8_t* o = px.data() + (static_cast<std::size_t>(y) * w + x) * 4;
            for (int k = 0; k < 3; ++k) o[2 - k] = static_cast<std::uint8_t>((s[p->mode == 3 ? k * static_cast<std::ptrdiff_t>(p->planeBytes) : 0] * cover + ground * (255 - cover) + 127) / 255);
        }
    BITMAPINFO b{};
    b.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    SetDIBitsToDevice(static_cast<HDC>(context), column + (l - part->left), row + (t - part->top), static_cast<DWORD>(w), static_cast<DWORD>(h), 0, 0, 0, static_cast<UINT>(h), px.data(), &b, DIB_RGB_COLORS);
    return kFine;
}

}  // namespace host8bf
