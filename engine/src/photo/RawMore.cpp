// Draft Core engine - what goes round the developing of a photograph (Raw.h): places mended in it before, and tables of
// colours laid over it after - our own looks, and .cube files.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#ifndef __wasm__
#include <mutex>
#endif

#include "qd/photo/Paint.h"
#include "qd/photo/Raster.h"
#include "qd/photo/Raw.h"

namespace qd::photo {
namespace {

// ---------------------------------------------------------------- looks
struct Recipe { RawProfile is; const char* made; };
constexpr std::array<Recipe, 24> kRecipes{{
    {{"Artistic", "Ember"}, R"({"values":{"shadow.hue":14,"shadow.saturation":42,"high.hue":44,"high.saturation":34,"saturation.blue":-60,"saturation.green":-35,"contrast":14}})"},
    {{"Artistic", "Deep Sea"}, R"({"values":{"shadow.hue":208,"shadow.saturation":48,"mid.hue":188,"mid.saturation":18,"saturation.red":-30,"hue.green":35,"contrast":10}})"},
    {{"Artistic", "Orchard"}, R"({"values":{"hue.green":-28,"saturation.green":-12,"hue.yellow":-16,"high.hue":52,"high.saturation":22,"shadow.hue":160,"shadow.saturation":14}})"},
    {{"Artistic", "Violet Hour"}, R"({"values":{"shadow.hue":268,"shadow.saturation":38,"high.hue":22,"high.saturation":26,"hue.blue":24,"contrast":8}})"},
    {{"Artistic", "Two Inks"}, R"({"values":{"saturation":-72,"shadow.hue":222,"shadow.saturation":62,"high.hue":40,"high.saturation":56,"contrast":18}})"},
    {{"B&W", "Even"}, R"({"grey":true})"},
    {{"B&W", "Red Glass"}, R"({"grey":true,"values":{"grey.red":46,"grey.orange":34,"grey.yellow":16,"grey.blue":-58,"grey.aqua":-46,"contrast":16}})"},
    {{"B&W", "Green Glass"}, R"({"grey":true,"values":{"grey.green":40,"grey.yellow":26,"grey.red":-26,"grey.magenta":-30,"contrast":8}})"},
    {{"B&W", "Blue Glass"}, R"({"grey":true,"values":{"grey.blue":52,"grey.aqua":36,"grey.orange":-30,"grey.red":-36,"contrast":-4}})"},
    {{"B&W", "Ink"}, R"({"grey":true,"values":{"contrast":62,"whites":20,"blacks":-34}})"},
    {{"B&W", "Silver"}, R"({"grey":true,"values":{"contrast":-14,"all.hue":214,"all.saturation":8},"curves":{"all":[[0,18],[128,136],[255,244]]}})"},
    {{"Film-Inspired", "Day Negative"}, R"({"values":{"contrast":-6,"saturation":-6,"hue.green":14,"high.hue":46,"high.saturation":14,"shadow.hue":176,"shadow.saturation":12},"curves":{"all":[[0,14],[64,66],[192,200],[255,246]]}})"},
    {{"Film-Inspired", "Portrait Negative"}, R"({"values":{"contrast":-12,"saturation.orange":-10,"luminance.orange":10,"high.hue":36,"high.saturation":12,"vibrance":6},"curves":{"all":[[0,18],[64,72],[192,202],[255,248]]}})"},
    {{"Film-Inspired", "Slide"}, R"({"values":{"contrast":30,"vibrance":24,"saturation.blue":18,"luminance.blue":-16,"shadow.hue":232,"shadow.saturation":10}})"},
    {{"Film-Inspired", "Tungsten Roll"}, R"({"values":{"temp":-12,"high.hue":34,"high.saturation":26,"shadow.hue":200,"shadow.saturation":26,"contrast":12}})"},
    {{"Film-Inspired", "Expired"}, R"({"values":{"contrast":-18,"tint":10,"saturation":-14,"high.hue":56,"high.saturation":24,"shadow.hue":286,"shadow.saturation":18},"curves":{"all":[[0,30],[128,132],[255,236]]}})"},
    {{"Modern", "Clean"}, R"({"values":{"contrast":10,"vibrance":14,"saturation":-6,"whites":10}})"},
    {{"Modern", "Soft Pastel"}, R"({"values":{"contrast":-24,"vibrance":18,"saturation":-16,"shadow.luminance":12},"curves":{"all":[[0,26],[128,144],[255,250]]}})"},
    {{"Modern", "Teal Street"}, R"({"values":{"hue.blue":-34,"hue.aqua":-10,"saturation.green":-40,"saturation.yellow":-18,"shadow.hue":196,"shadow.saturation":24,"high.hue":32,"high.saturation":18,"contrast":16}})"},
    {{"Modern", "Cold Steel"}, R"({"values":{"saturation":-28,"temp":-12,"contrast":22,"mid.hue":210,"mid.saturation":14}})"},
    {{"Vintage", "Sepia"}, R"({"grey":true,"values":{"all.hue":34,"all.saturation":34,"contrast":-4},"curves":{"all":[[0,20],[255,242]]}})"},
    {{"Vintage", "Seventies"}, R"({"values":{"temp":18,"saturation":-10,"high.hue":48,"high.saturation":32,"shadow.hue":20,"shadow.saturation":22,"contrast":-8},"curves":{"blue":[[0,22],[255,214]],"all":[[0,16],[255,244]]}})"},
    {{"Vintage", "Postcard"}, R"({"values":{"contrast":12,"saturation":16,"hue.blue":-22,"hue.green":-12},"curves":{"red":[[0,12],[255,250]],"blue":[[0,30],[255,222]]}})"},
    {{"Vintage", "Washed"}, R"({"values":{"contrast":-30,"saturation":-34,"high.hue":190,"high.saturation":10},"curves":{"all":[[0,40],[128,140],[255,238]]}})"},
}};
// The look once for every colour of a net, from which all others are worked out.
std::shared_ptr<const Cube> baked(const Recipe& r) {
    constexpr int n = 25;
    std::vector<uint8_t> px(static_cast<size_t>(n) * n * n * 4);
    for (size_t i = 0; i < px.size() / 4; ++i) { const std::array<size_t, 3> at{i % n, i / n % n, i / n / n}; for (size_t c = 0; c < 3; ++c) px[i * 4 + c] = static_cast<uint8_t>(std::lround(static_cast<double>(at[c]) * 255 / (n - 1))); px[i * 4 + 3] = 255; }
    const Rect all{0, 0, n * n, n};
    auto j = Json::parse(r.made);
    if (!j) return nullptr;
    const std::vector<uint8_t> out = develop(rawFromJson(*j), RawSource(std::move(px), all), {0, 0, 1, all.w, all.h});
    auto c = std::make_shared<Cube>();
    c->name = r.is.name;
    c->size = n;
    c->rgb.resize(static_cast<size_t>(n) * n * n * 3);
    for (size_t i = 0; i < c->rgb.size() / 3; ++i) for (size_t k = 0; k < 3; ++k) c->rgb[i * 3 + k] = static_cast<float>(out[i * 4 + k]) / 255;
    return c;
}

// ---------------------------------------------------------------- places
struct Place { Rect at; std::vector<uint8_t> whole, soft; };  // of the picture; how much of each pixel: all it touches, and with its soft edge
Place placeOf(const RawFix& f, const Rect& area) {
    Place p;
    if (f.points.empty()) return p;
    const float rad = std::max(0.75f, f.size / 2), hard = rad * (1 - f.feather * 0.9f);
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (const RawPoint& q : f.points) { x0 = std::min(x0, q.x); y0 = std::min(y0, q.y); x1 = std::max(x1, q.x); y1 = std::max(y1, q.y); }
    const Rect box{static_cast<int>(std::floor(x0 - rad)), static_cast<int>(std::floor(y0 - rad)), static_cast<int>(std::ceil(x1 - x0 + 2 * rad)) + 2, static_cast<int>(std::ceil(y1 - y0 + 2 * rad)) + 2};
    p.at = intersect(box, area);
    if (p.at.empty()) return p;
    const size_t w = static_cast<size_t>(p.at.w);
    p.whole.assign(w * p.at.h, 0);
    p.soft.assign(w * p.at.h, 0);
    for (size_t i = 0; i < f.points.size(); ++i) {
        const RawPoint a = f.points[i], b = f.points[std::min(i + 1, f.points.size() - 1)];
        const float dx = b.x - a.x, dy = b.y - a.y, len = dx * dx + dy * dy;
        for (int y = std::max(p.at.y, static_cast<int>(std::min(a.y, b.y) - rad)); y < std::min(p.at.bottom(), static_cast<int>(std::max(a.y, b.y) + rad) + 2); ++y)
            for (int x = std::max(p.at.x, static_cast<int>(std::min(a.x, b.x) - rad)); x < std::min(p.at.right(), static_cast<int>(std::max(a.x, b.x) + rad) + 2); ++x) {
                const float u = static_cast<float>(x) + 0.5f - a.x, v = static_cast<float>(y) + 0.5f - a.y, t = len > 0 ? std::clamp((u * dx + v * dy) / len, 0.0f, 1.0f) : 0.0f, d = std::hypot(u - t * dx, v - t * dy);
                if (d >= rad) continue;
                const float k = d <= hard ? 1.0f : 1 - (d - hard) / std::max(1e-3f, rad - hard);
                const size_t at = static_cast<size_t>(y - p.at.y) * w + static_cast<size_t>(x - p.at.x);
                p.whole[at] = 255;
                p.soft[at] = std::max(p.soft[at], static_cast<uint8_t>(k * k * (3 - 2 * k) * 255 + 0.5f));
            }
    }
    return p;
}
Rect roundIt(const Rect& r, int by, const Rect& in) { return intersect({r.x - by, r.y - by, r.w + 2 * by, r.h + 2 * by}, in); }
std::vector<uint8_t> cut(std::span<const uint8_t> px, const Rect& all, const Rect& r) {
    std::vector<uint8_t> out(static_cast<size_t>(r.w) * r.h * 4);
    for (int y = 0; y < r.h; ++y) std::copy_n(px.begin() + static_cast<std::ptrdiff_t>((static_cast<size_t>(r.y - all.y + y) * all.w + static_cast<size_t>(r.x - all.x)) * 4), static_cast<size_t>(r.w) * 4, out.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(y) * r.w * 4));
    return out;
}
// The room a place is looked for in: not the whole of a large picture.
Rect nearby(const Rect& at, const RawFix& f, const Rect& all) { return roundIt(at, static_cast<int>(std::clamp(static_cast<float>(std::max({at.w, at.h})) * 1.5f + f.size * 2, 48.0f, 900.0f)), all); }
std::array<int, 2> found(const RawFix& f, const Place& p, const Raster& on, const Rect& room) {
    if (!f.found) return {f.byX, f.byY};
    const auto by = likePlace(on, p.at, p.whole, room);
    return by ? *by : std::array<int, 2>{};
}
void mended(const RawFix& f, std::vector<uint8_t>& px, const Rect& all) {
    const Place p = placeOf(f, all);
    if (p.at.empty()) return;
    const size_t w = static_cast<size_t>(p.at.w);
    std::vector<uint8_t> now;
    if (f.kind == "eye") {
        now = cut(px, all, p.at);
        for (size_t i = 0; i < now.size(); i += 4) {  // red is what an eye is not: as bright as its other two colours, and darker
            const float r = now[i], other = (static_cast<float>(now[i + 1]) + now[i + 2]) / 2, k = std::clamp((r / std::max(1.0f, other) - 1.55f) / 0.6f, 0.0f, 1.0f), to = other * 0.55f;
            for (size_t c = 0; c < 3; ++c) now[i + c] = static_cast<uint8_t>(now[i + c] + (to - now[i + c]) * k + 0.5f);
        }
    } else {
        Rect room = nearby(p.at, f, all);
        if (!f.found) {  // with the place that was chosen in it too
            const int l = std::min(room.x, p.at.x + f.byX - 4), t = std::min(room.y, p.at.y + f.byY - 4);
            room = intersect(Rect{l, t, std::max(room.right(), p.at.right() + f.byX + 4) - l, std::max(room.bottom(), p.at.bottom() + f.byY + 4) - t}, all);
        }
        Raster on;
        on.write(room, cut(px, all, room).data());
        if (f.kind != "remove" || !f.found || !remade(on, p.at, p.whole, room)) {
            const auto [bx, by] = found(f, p, on, room);
            if (bx == 0 && by == 0) return;
            if (f.kind == "clone") {
                now = on.read(Rect{p.at.x + bx, p.at.y + by, p.at.w, p.at.h});
                for (int y = 0; y < p.at.h; ++y) for (int x = 0; x < p.at.w; ++x) if (const int sx = p.at.x + x + bx, sy = p.at.y + y + by; sx < all.x || sy < all.y || sx >= all.right() || sy >= all.bottom()) { const size_t i = (static_cast<size_t>(y) * w + static_cast<size_t>(x)) * 4; std::copy_n(px.begin() + static_cast<std::ptrdiff_t>((static_cast<size_t>(p.at.y - all.y + y) * all.w + static_cast<size_t>(p.at.x - all.x + x)) * 4), 4, now.begin() + static_cast<std::ptrdiff_t>(i)); }
            } else mend(on, p.at, p.whole, bx, by);
        }
        if (now.empty()) now = on.read(p.at);
    }
    for (int y = 0; y < p.at.h; ++y)
        for (size_t x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            const float k = p.soft[i] / 255.0f * f.opacity;
            if (k <= 0) continue;
            uint8_t* o = px.data() + (static_cast<size_t>(p.at.y - all.y + y) * all.w + static_cast<size_t>(p.at.x - all.x) + x) * 4;
            for (size_t c = 0; c < 4; ++c) o[c] = static_cast<uint8_t>(o[c] + (now[i * 4 + c] - o[c]) * k + 0.5f);
        }
}
}  // namespace

#ifdef __wasm__  // the browser's build has one thread, a library without locks, and no files
namespace { struct Lock { explicit Lock(int&) {} }; int g_guard = 0; std::shared_ptr<const Cube> fromFile(const std::string&) { return nullptr; } }
#else
namespace {
using Lock = std::lock_guard<std::mutex>;
std::mutex g_guard;
std::shared_ptr<const Cube> fromFile(const std::string& file) {
    std::error_code e;
    const std::filesystem::path at(std::u8string(file.begin(), file.end()));
    if (std::filesystem::file_size(at, e) > (64u << 20) || e) return nullptr;
    std::ifstream in(at, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto c = cubeFromText(text);
    return c && c->size > 1 ? std::make_shared<const Cube>(std::move(*c)) : nullptr;
}
}  // namespace
#endif

std::span<const RawProfile> rawLooks() {
    static const std::vector<RawProfile> all = [] { std::vector<RawProfile> v; for (const Recipe& r : kRecipes) v.push_back(r.is); return v; }();
    return all;
}
std::shared_ptr<const Cube> rawTable(const RawLook& look) {
    static std::map<std::string, std::shared_ptr<const Cube>> known;
    const std::string key = look.file.empty() ? "look:" + look.name : look.file;
    { const Lock lock(g_guard); if (const auto it = known.find(key); it != known.end()) return it->second; }
    std::shared_ptr<const Cube> made;
    if (look.file.empty()) {
        const auto it = std::ranges::find_if(kRecipes, [&](const Recipe& r) { return r.is.name == look.name; });
        if (it == kRecipes.end()) return nullptr;
        made = baked(*it);
    } else if (!(made = fromFile(look.file))) return nullptr;
    const Lock lock(g_guard);
    return known.insert_or_assign(key, std::move(made)).first->second;
}

std::array<int, 2> rawPlace(const RawFix& f, const RawSource& from) {
    const Rect all = from.area();
    const Place p = placeOf(f, all);
    if (p.at.empty()) return {};
    const Rect room = nearby(p.at, f, all);
    Raster on;
    on.write(room, cut(from.pixels(), all, room).data());
    return found(f, p, on, room);
}
const RawSource& RawFixed::of(const Raw& raw, const RawSource& from) {
    if (raw.fixes.empty()) { m_done.clear(); m_px.clear(); m_source = {}; return from; }
    std::vector<std::string> want;
    for (const RawFix& f : raw.fixes) { Raw one; one.fixes.push_back(f); want.push_back(rawToJson(one).dump(0)); }
    if (want == m_done && !m_source.empty()) return m_source;
    size_t go = m_done.size();
    if (go == 0 || go > want.size() || !std::equal(m_done.begin(), m_done.end(), want.begin())) { go = 0; m_px.assign(from.pixels().begin(), from.pixels().end()); }
    for (; go < want.size(); ++go) mended(raw.fixes[go], m_px, from.area());
    m_done = std::move(want);
    m_source = RawSource(m_px, from.area());
    return m_source;
}

}  // namespace qd::photo
