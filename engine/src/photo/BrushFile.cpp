// Photoshop's brush files (.abr), old and new. The old ones are a list of tips; the new ones hold the tips' pixels, the
// patterns their textures use, every setting as a descriptor, and the folders of the Brushes panel.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "PsdOut.h"
#include "qd/interop/Psd.h"
#include "qd/interop/PsdDescriptor.h"
#include "qd/photo/Brush.h"
#include "qd/photo/Pattern.h"

namespace qd::photo {
namespace {

constexpr int kLargest = 10000;  // of a tip, across; Photoshop's are 5000 at most

class Bytes {  // big-endian numbers, never past the end
public:
    explicit Bytes(std::span<const uint8_t> b) : m_b(b) {}
    bool ok() const { return m_ok; }
    size_t at() const { return m_at; }
    size_t left() const { return m_b.size() - m_at; }
    void skip(size_t n) { if (n > left()) { m_ok = false; m_at = m_b.size(); } else m_at += n; }
    std::span<const uint8_t> take(size_t n) {
        if (n > left()) { m_ok = false; m_at = m_b.size(); return {}; }
        const auto s = m_b.subspan(m_at, n);
        m_at += n;
        return s;
    }
    uint32_t number(size_t bytes) { uint32_t v = 0; for (const uint8_t c : take(bytes)) v = v << 8 | c; return v; }
    int u8() { return static_cast<int>(number(1)); }
    int u16() { return static_cast<int>(number(2)); }
    int i16() { return static_cast<int16_t>(number(2)); }
    uint32_t u32() { return number(4); }
    int32_t i32() { return static_cast<int32_t>(number(4)); }
    std::string letters(size_t n) { const auto s = take(n); return {s.begin(), s.end()}; }

private:
    std::span<const uint8_t> m_b;
    size_t m_at = 0;
    bool m_ok = true;
};

std::string utf8(Bytes& b, size_t units) {
    std::string out;
    for (size_t i = 0; i < units && b.ok(); ++i) {
        const auto c = static_cast<uint32_t>(b.u16());
        if (!c) continue;
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) { out += static_cast<char>(0xC0 | c >> 6); out += static_cast<char>(0x80 | (c & 63)); }
        else { out += static_cast<char>(0xE0 | c >> 12); out += static_cast<char>(0x80 | (c >> 6 & 63)); out += static_cast<char>(0x80 | (c & 63)); }
    }
    return out;
}

// Where it lies, how deep it is and how it is packed, then its rows.
std::optional<BrushTip> tipIn(Bytes& b, std::string id, std::string name) {
    const int32_t top = b.i32(), left = b.i32(), bottom = b.i32(), right = b.i32();
    const int depth = b.u16(), how = b.u8();
    const int64_t w = int64_t{right} - left, h = int64_t{bottom} - top;
    if (!b.ok() || w < 1 || h < 1 || w > kLargest || h > kLargest || (depth != 8 && depth != 16) || how > 1) return std::nullopt;
    const size_t deep = static_cast<size_t>(depth) / 8, row = static_cast<size_t>(w) * deep;
    if (how == 0 ? row * static_cast<size_t>(h) > b.left() : static_cast<size_t>(h) * (2 + (row + 127) / 128 * 2) > b.left()) return std::nullopt;
    std::vector<size_t> counts(static_cast<size_t>(h), row);
    if (how == 1) for (size_t& c : counts) c = static_cast<size_t>(b.u16());
    BrushTip t{std::move(id), std::move(name), static_cast<int>(w), static_cast<int>(h), std::vector<uint8_t>(static_cast<size_t>(w * h))};
    std::vector<uint8_t> line(row);
    std::vector<uint16_t> fine(deep == 2 ? t.grey.size() : 0);
    uint16_t most = 0;
    for (size_t y = 0; y < counts.size() && b.ok(); ++y) {
        const auto in = b.take(counts[y]);
        if (how == 0) std::ranges::copy(in, line.begin());
        else
            for (size_t i = 0, o = 0; i < in.size() && o < row;) {
                const uint8_t c = in[i++];
                if (c < 128) { const size_t n = std::min({size_t{c} + 1, in.size() - i, row - o}); std::copy_n(in.begin() + static_cast<std::ptrdiff_t>(i), n, line.begin() + static_cast<std::ptrdiff_t>(o)); i += n; o += n; }
                else if (c > 128 && i < in.size()) { const size_t n = std::min(size_t{257} - c, row - o); std::fill_n(line.begin() + static_cast<std::ptrdiff_t>(o), n, in[i++]); o += n; }
            }
        const size_t from = y * static_cast<size_t>(w);
        if (deep == 1) std::ranges::copy(line, t.grey.begin() + static_cast<std::ptrdiff_t>(from));
        else for (size_t x = 0; x < static_cast<size_t>(w); ++x) { const auto v = static_cast<uint16_t>(line[x * 2] << 8 | line[x * 2 + 1]); fine[from + x] = v; most = std::max(most, v); }
    }
    const float all = most > 32768 ? 65535.0f : 32768.0f;  // Photoshop's own 16 bits end at 32768
    for (size_t i = 0; i < fine.size(); ++i) t.grey[i] = static_cast<uint8_t>(std::lround(std::min(1.0f, static_cast<float>(fine[i]) / all) * 255));
    return t;
}

// ---- settings
float part(const Json& j, const char* k, float otherwise) { return j.contains(k) ? static_cast<float>(j.at(k).asNumber(otherwise * 100.0) / 100) : otherwise; }
Sway swayIn(const Json& j) {
    using By = Sway::By;
    constexpr std::array<By, 9> kBy{By::Off, By::Fade, By::Pressure, By::Tilt, By::Wheel, By::FirstWay, By::Way, By::FirstTurn, By::Turn};
    Sway s;
    const auto by = static_cast<size_t>(std::clamp(j.at("bVTy").asNumber(), 0.0, 8.0));
    s.by = kBy[by];
    s.steps = std::clamp(static_cast<int>(std::clamp(j.at("fStp").asNumber(25), 1.0, 9999.0)), 1, 9999);
    s.jitter = part(j, "jitter", 0);
    s.least = part(j, "Mnm", 0);
    return s;
}
constexpr std::array<std::pair<std::string_view, Grain>, 17> kGrains{{{"Mltp", Grain::Multiply}, {"multiply", Grain::Multiply}, {"blendSubtraction", Grain::Subtract}, {"Sbtr", Grain::Subtract}, {"Drkn", Grain::Darken}, {"darken", Grain::Darken},
    {"Ovrl", Grain::Overlay}, {"overlay", Grain::Overlay}, {"CDdg", Grain::ColorDodge}, {"colorDodge", Grain::ColorDodge}, {"CBrn", Grain::ColorBurn}, {"colorBurn", Grain::ColorBurn}, {"linearBurn", Grain::LinearBurn}, {"hardMix", Grain::HardMix},
    {"linearHeight", Grain::LinearHeight}, {"Hght", Grain::Height}, {"height", Grain::Height}}};
Grain grainIn(const Json& j) {
    const std::string& s = j.asString();
    const auto it = std::ranges::find(kGrains, std::string_view(s), [](const auto& g) { return g.first; });
    return it == kGrains.end() ? Grain::Multiply : it->second;
}
std::string grainName(Grain g) { return std::string(std::ranges::find(kGrains, g, [](const auto& k) { return k.second; })->first); }

struct Shape {
    std::string tip;
    float size = 30, hardness = 1, angle = 0, roundness = 1, spacing = 0;
    bool flipX = false, flipY = false;
};
Shape shapeIn(const Json& j, const std::string& of, const auto& say) {
    Shape s;
    s.size = std::clamp(static_cast<float>(j.at("Dmtr").asNumber(30)), 1.0f, 5000.0f);
    s.angle = static_cast<float>(j.at("Angl").asNumber());
    s.roundness = std::clamp(part(j, "Rndn", 1), 0.01f, 1.0f);
    s.hardness = std::clamp(part(j, "Hrdn", 1), 0.0f, 1.0f);
    s.spacing = j.at("Intr").asBool(true) ? std::clamp(part(j, "Spcn", 0.25f), 0.01f, 10.0f) : 0;
    s.flipX = j.at("flipX").asBool();
    s.flipY = j.at("flipY").asBool();
    const std::string& cls = j.at("_class").asString();
    if (cls == "sampledBrush") {
        s.tip = j.at("sampledData").asString();
        while (!s.tip.empty() && s.tip.back() == '\0') s.tip.pop_back();
        if (!tipOf(s.tip)) { say("\"" + of + "\": the picture of its tip is not in the file; it paints with a round one"); s.tip.clear(); }
    } else if (cls == "dBrush") {
        s.tip = j.at("Shp").asNumber() >= 5 ? "effectdraft-flat" : "effectdraft-bristles";
        s.spacing = std::max(s.spacing, 0.03f);
        say("\"" + of + "\" is a bristle brush; it paints with a still picture of bristles");
    } else if (cls == "dTips") {
        s.hardness = std::clamp(part(j, "dtipsHardness", 0.5f), 0.0f, 1.0f);
        say("\"" + of + "\" is a tip that wears down; it paints as if it were always new");
    }
    return s;
}

Brush brushIn(const Json& j, const std::string& name, const auto& say) {
    Brush b;
    const Shape s = shapeIn(j.at("Brsh"), name, say);
    b.tip = s.tip;
    b.size = s.size;
    b.hardness = s.hardness;
    b.angle = s.angle;
    b.roundness = s.roundness;
    b.spacing = s.spacing;
    b.flipX = s.flipX;
    b.flipY = s.flipY;
    b.shapes = j.at("useTipDynamics").asBool();
    if (b.shapes) {
        b.sizes = swayIn(j.at("szVr"));
        b.sizes.least = std::clamp(part(j, "minimumDiameter", b.sizes.least), 0.0f, 1.0f);
        b.angles = swayIn(j.at("angleDynamics"));
        b.rounds = swayIn(j.at("roundnessDynamics"));
        b.rounds.least = std::clamp(part(j, "minimumRoundness", 0.25f), 0.0f, 1.0f);
        b.tiltScale = part(j, "tiltScale", 2);
        b.flipsX = j.at("flipX").asBool();
        b.flipsY = j.at("flipY").asBool();
        b.projected = j.at("brushProjection").asBool();
    }
    b.scatters = j.at("useScatter").asBool();
    if (b.scatters) {
        b.count = std::clamp(static_cast<int>(std::clamp(j.at("Cnt").asNumber(1), 1.0, 16.0)), 1, 16);
        b.bothWays = j.at("bothAxes").asBool();
        b.scatter = swayIn(j.at("scatterDynamics"));
        b.counts = swayIn(j.at("countDynamics"));
    }
    b.textured = j.at("useTexture").asBool() && j.contains("Txtr");
    if (b.textured) {
        b.texture = j.at("Txtr").at("Idnt").asString();
        while (!b.texture.empty() && b.texture.back() == '\0') b.texture.pop_back();
        if (!patternOf(b.texture)) { say("\"" + name + "\": the pattern of its texture is not in the file, so it has none"); b.textured = false; }
        b.grain = grainIn(j.at("textureBlendMode"));
        b.depth = part(j, "textureDepth", 1);
        b.depths = swayIn(j.at("textureDepthDynamics"));
        b.depths.least = part(j, "minimumDepth", 0);
        b.textureScale = part(j, "textureScale", 1);
        b.textureInvert = j.at("InvT").asBool();
        b.textureEach = j.at("TxtC").asBool();
        b.textureBright = std::clamp(static_cast<float>(j.at("textureBrightness").asNumber() / 150), -1.0f, 1.0f);
        b.textureContrast = std::clamp(static_cast<float>(j.at("textureContrast").asNumber() / 100), -1.0f, 1.0f);
    }
    if (const Json& d = j.at("dualBrush"); d.at("useDualBrush").asBool()) {
        const Shape t = shapeIn(d.at("Brsh"), name, say);
        b.dual = true;
        Brush::Second& o = b.second;
        o.tip = t.tip; o.size = t.size; o.hardness = t.hardness; o.angle = t.angle; o.roundness = t.roundness; o.flipX = t.flipX; o.flipY = t.flipY;
        o.spacing = std::clamp(part(d, "Spcn", t.spacing > 0 ? t.spacing : 0.25f), 0.01f, 10.0f);
        o.flips = d.at("Flip").asBool();
        o.grain = grainIn(d.at("BlnM"));
        if (d.at("useScatter").asBool()) {
            o.count = std::clamp(static_cast<int>(std::clamp(d.at("Cnt").asNumber(1), 1.0, 16.0)), 1, 16);
            o.bothWays = d.at("bothAxes").asBool();
            o.scatter = swayIn(d.at("scatterDynamics"));
            o.counts = swayIn(d.at("countDynamics"));
        }
    }
    b.transfers = j.at("usePaintDynamics").asBool();
    if (b.transfers) { b.flows = swayIn(j.at("prVr")); b.opacities = swayIn(j.at("opVr")); }
    b.colours = j.at("useColorDynamics").asBool();
    if (b.colours) {
        b.inks = swayIn(j.at("clVr"));
        b.hue = part(j, "H", 0);
        b.saturation = part(j, "Strt", 0);
        b.brightness = part(j, "Brgh", 0);
        b.purity = part(j, "purity", 0);
        b.coloursEach = j.at("colorDynamicsPerTip").asBool(true);
    }
    if (j.at("useBrushPose").asBool()) {
        b.posed = true;
        b.posePressure = j.at("overridePosePressure").asBool();
        b.poseTurn = j.at("overridePoseAngle").asBool();
        b.poseTilt = j.at("overridePoseTiltX").asBool() || j.at("overridePoseTiltY").asBool();
        const double tx = j.at("brushPoseTiltX").asNumber() / 100, ty = j.at("brushPoseTiltY").asNumber() / 100;
        b.pose.pressure = std::clamp(part(j, "brushPosePressure", 1), 0.0f, 1.0f);
        b.pose.tilt = static_cast<float>(std::min(1.0, std::hypot(tx, ty)));
        b.pose.leaning = static_cast<float>(std::atan2(-ty, tx) * 180 / 3.14159265358979);
        b.pose.turn = static_cast<float>(j.at("brushPoseAngle").asNumber());
    }
    b.wetEdges = j.at("Wtdg").asBool();
    b.noise = j.at("Nose").asBool();
    b.buildUp = j.at("Rpt").asBool();
    b.keepsTexture = j.at("protectTexture").asBool();
    b.smooth = true;
    if (const Json& t = j.at("toolOptions"); t.isObject()) {
        if (t.contains("Opct")) b.opacity = std::clamp(part(t, "Opct", 1), 0.0f, 1.0f);
        if (t.contains("flow")) b.flow = std::clamp(part(t, "flow", 1), 0.01f, 1.0f);
        if (t.contains("Md")) b.mode = blendFromPsdWord(t.at("Md").asString());
        b.smooth = t.at("smoothing").asBool(true);
        if (t.contains("smoothingValue")) { const double v = t.at("smoothingValue").asNumber(); b.smoothing = static_cast<float>(std::clamp(v > 100 ? v / 255 : v / 100, 0.0, 1.0)); }
        b.pulled = t.at("smoothingRadiusMode").asBool();
        b.catchesUp = t.at("smoothingCatchup").asBool(true);
        b.catchesUpAtEnd = t.at("smoothingCatchupAtEnd").asBool(true);
    }
    return b;
}

// An id for a tip that came without one: the same pixels always give the same.
std::string named(const BrushTip& t) {
    uint64_t h = 1469598103934665603ull;
    for (const uint8_t v : t.grey) h = (h ^ v) * 1099511628211ull;
    std::array<char, 48> s{};
    std::snprintf(s.data(), s.size(), "abr-%dx%d-%016llx", t.width, t.height, static_cast<unsigned long long>(h));
    return s.data();
}

}  // namespace

Result<std::vector<BrushPreset>> readAbr(std::span<const uint8_t> bytes, std::vector<std::string>* notes) {
    const auto say = [&](std::string s) { if (notes) notes->push_back(std::move(s)); };
    Bytes b(bytes);
    const int version = b.u16();
    std::vector<BrushPreset> out;
    if (!b.ok()) return makeError("this is not a brush file");

    if (version == 1 || version == 2) {
        const int count = b.u16();
        for (int i = 0; i < count && b.left() >= 6; ++i) {
            const int type = b.u16();
            const uint32_t size = b.u32();
            if (size > b.left()) { say("the file ends in the middle of a brush"); break; }
            Bytes one(b.take(size));
            BrushPreset p{"Brush " + std::to_string(i + 1), {}, {}};
            one.skip(4);
            p.brush.spacing = static_cast<float>(one.u16()) / 100;
            p.brush.smooth = true;
            if (type == 1) {
                p.brush.size = std::clamp(static_cast<float>(one.u16()), 1.0f, 5000.0f);
                p.brush.roundness = std::clamp(static_cast<float>(one.u16()) / 100, 0.01f, 1.0f);
                p.brush.angle = static_cast<float>(one.i16());
                p.brush.hardness = std::clamp(static_cast<float>(one.u16()) / 100, 0.0f, 1.0f);
                if (one.ok()) out.push_back(std::move(p));
            } else if (type == 2) {
                if (version == 2) { const uint32_t n = one.u32(); if (n <= one.left() / 2) if (std::string name = utf8(one, n); !name.empty()) p.name = std::move(name); }
                one.skip(9);  // whether its edge is smooth, and where it lies in short numbers
                auto tip = tipIn(one, {}, p.name);
                if (!tip) { say("\"" + p.name + "\" is damaged and was left out"); continue; }
                tip->id = named(*tip);
                p.brush.tip = tip->id;
                p.brush.size = static_cast<float>(std::max(tip->width, tip->height));
                p.brush.hardness = 1;
                keepTip(std::make_shared<const BrushTip>(std::move(*tip)));
                out.push_back(std::move(p));
            } else {
                say("one brush is of a kind this program does not know");
            }
        }
        if (out.empty()) return makeError("there is no brush in this file");
        return out;
    }

    const int minor = b.u16();
    if (version < 6 || version > 10 || (minor != 1 && minor != 2)) return makeError("this is not a brush file, or one from a newer Photoshop than is known");
    // Sections in any order: the tips and patterns are needed before the settings that name them.
    std::vector<std::pair<std::string, std::span<const uint8_t>>> sections;
    while (b.left() >= 12) {
        if (b.letters(4) != "8BIM") break;
        std::string key = b.letters(4);
        const size_t size = std::min<size_t>(b.u32(), b.left());
        sections.emplace_back(std::move(key), b.take(size));
        b.skip(std::min(b.left(), (4 - b.at() % 4) % 4));
    }
    std::vector<std::string> tips;
    for (const auto& [key, data] : sections) {
        if (key == "samp") {
            Bytes s(data);
            while (s.left() >= 4) {
                const size_t size = s.u32(), whole = std::min(s.left(), (size + 3) / 4 * 4);
                Bytes one(s.take(whole));
                std::string id = one.letters(static_cast<size_t>(one.u8()));
                one.skip(minor == 1 ? 10 : 264);
                if (auto tip = tipIn(one, id, {}); tip && !id.empty()) { tips.push_back(id); keepTip(std::make_shared<const BrushTip>(std::move(*tip))); }
                else say("the picture of one tip is damaged and was left out");
            }
        } else if (key == "patt") {
            for (psd::Document::Pattern& p : psd::readPatterns(data)) keepPattern(std::make_shared<const Pattern>(Pattern{p.id, p.name, p.width, p.height, std::move(p.rgba)}));
        }
    }
    std::vector<std::optional<size_t>> places;  // the settings' order is the folders' order too
    for (const auto& [key, data] : sections) {
        if (key != "desc" || data.size() < 4) continue;
        Result<Json> d = psd::readDescriptor(data.subspan(4), true);
        if (!d) { say("the settings of the brushes are damaged; only their tips were taken"); continue; }
        for (const Json& j : d->at("Brsh").asArray()) {
            BrushPreset p{j.at("Nm").asString(), {}, {}};
            if (p.name.empty()) p.name = "Brush " + std::to_string(out.size() + 1);
            if (p.name.starts_with("$$$")) if (const size_t cut = p.name.find('='); cut != std::string::npos) p.name.erase(0, cut + 1);
            if (!j.at("Brsh").isObject()) { places.emplace_back(); continue; }
            p.brush = brushIn(j, p.name, say);
            places.emplace_back(out.size());
            out.push_back(std::move(p));
        }
    }
    for (const auto& [key, data] : sections) {
        if (key != "phry" || data.size() < 4) continue;
        Result<Json> d = psd::readDescriptor(data.subspan(4), true);
        if (!d) continue;
        std::vector<std::string> open;
        size_t next = 0;
        for (const Json& j : d->at("hierarchy").asArray()) {
            const std::string& cls = j.at("_class").asString();
            if (cls == "Grup") open.push_back(j.at("Nm").asString());
            else if (cls == "groupEnd") { if (!open.empty()) open.pop_back(); }
            else if (cls == "preset") {
                if (next < places.size() && places[next]) for (const std::string& g : open) { std::string& to = out[*places[next]].group; to += (to.empty() ? "" : "/") + g; }
                ++next;
            }
        }
    }
    if (out.empty())  // a file of tips alone
        for (const std::string& id : tips) {
            const BrushTipPtr t = tipOf(id);
            BrushPreset p{"Brush " + std::to_string(out.size() + 1), {}, {}};
            p.brush.tip = id;
            p.brush.size = static_cast<float>(std::max(t->width, t->height));
            p.brush.spacing = 0.25f;
            p.brush.smooth = true;
            out.push_back(std::move(p));
        }
    if (out.empty()) return makeError("there is no brush in this file");
    return out;
}

// ---------------------------------------------------------------- writing

std::vector<uint8_t> writeAbr(std::span<const BrushPreset> brushes) {
    PsdOut o;
    o.u16(6);
    o.u16(1);
    const auto section = [&](const char* key, const std::vector<uint8_t>& body) {
        o.raw("8BIM");
        o.raw(key);
        o.u32(static_cast<uint32_t>(body.size()));
        o.b.insert(o.b.end(), body.begin(), body.end());
        while (o.b.size() % 4) o.u8(0);
    };

    std::set<std::string> tips, textures;
    for (const BrushPreset& p : brushes) {
        if (tipOf(p.brush.tip)) tips.insert(p.brush.tip);
        if (p.brush.dual && tipOf(p.brush.second.tip)) tips.insert(p.brush.second.tip);
        if (p.brush.textured && patternOf(p.brush.texture)) textures.insert(p.brush.texture);
    }
    PsdOut samples;
    for (const std::string& id : tips) {
        const BrushTipPtr t = tipOf(id);
        PsdOut one;
        one.u8(static_cast<uint8_t>(std::min<size_t>(255, id.size())));
        one.raw(std::string_view(id).substr(0, 255));
        for (const int v : {0, 0, t->height, t->width, 0}) one.u16(static_cast<uint32_t>(v));
        for (const int v : {0, 0, t->height, t->width}) one.u32(static_cast<uint32_t>(v));
        one.u16(8);
        one.u8(0);
        one.b.insert(one.b.end(), t->grey.begin(), t->grey.end());
        samples.u32(static_cast<uint32_t>(one.b.size()));
        samples.b.insert(samples.b.end(), one.b.begin(), one.b.end());
        while (samples.b.size() % 4) samples.u8(0);
    }
    if (!tips.empty()) section("samp", samples.b);
    if (!textures.empty()) {
        std::vector<psd::Document::Pattern> list;
        for (const std::string& id : textures) { const PatternPtr p = patternOf(id); list.push_back({p->id, p->name, p->width, p->height, p->rgba}); }
        section("patt", psd::writePatterns(list));
    }

    // An object says how many values it holds before the first, so each is counted as it is written.
    struct Counted {
        PsdOut& o;
        size_t at;
        uint32_t n = 0;
        explicit Counted(PsdOut& to) : o(to), at(to.b.size() - 4) {}
        ~Counted() { for (size_t i = 0; i < 4; ++i) o.b[at + i] = static_cast<uint8_t>(n >> (24 - 8 * i)); }
        Counted(const Counted&) = delete;
        Counted& operator=(const Counted&) = delete;
        void yes(const char* k, bool v) { ++n; o.flag(k, v); }
        void whole(const char* k, int v) { ++n; o.whole(k, v); }
        void part(const char* k, float v) { ++n; o.unit(k, "#Prc", static_cast<double>(v) * 100); }
        void angle(const char* k, float v) { ++n; o.unit(k, "#Ang", v); }
        void words(const char* k, std::string_view v) { ++n; o.words(k, v); }
        void sway(const char* k, const Sway& s) {
            ++n;
            o.object(k, "brVr", 4);
            o.whole("bVTy", static_cast<int>(s.by));
            o.whole("fStp", s.steps);
            o.unit("jitter", "#Prc", static_cast<double>(s.jitter) * 100);
            o.unit("Mnm", "#Prc", static_cast<double>(s.least) * 100);
        }
        void tip(const std::string& id, float size, float hardness, float turned, float round, float spacing, bool fx, bool fy) {
            const BrushTipPtr t = id.empty() ? nullptr : tipOf(id);
            ++n;
            o.object("Brsh", t ? "sampledBrush" : "computedBrush", 0);
            Counted c(o);
            c.n = 1;
            o.unit("Dmtr", "#Pxl", size);
            if (!t) c.part("Hrdn", hardness);
            c.angle("Angl", turned);
            c.part("Rndn", round);
            if (t) c.words("Nm", t->name);
            c.part("Spcn", spacing > 0 ? spacing : 0.25f);
            c.yes("Intr", spacing > 0);
            c.yes("flipX", fx);
            c.yes("flipY", fy);
            if (t) c.words("sampledData", id);
        }
    };
    PsdOut d;
    d.u32(16);
    d.open("null", 1);
    d.list("Brsh", static_cast<uint32_t>(brushes.size()));
    for (const BrushPreset& p : brushes) {
        const Brush& b = p.brush;
        d.item("brushPreset", 0);
        Counted c(d);
        c.words("Nm", p.name);
        c.tip(b.tip, b.size, b.hardness, b.angle, b.roundness, b.spacing, b.flipX, b.flipY);
        c.yes("useTipDynamics", b.shapes);
        c.yes("flipX", b.flipsX);
        c.yes("flipY", b.flipsY);
        c.yes("brushProjection", b.projected);
        c.part("minimumDiameter", b.sizes.least);
        c.part("minimumRoundness", b.rounds.least);
        c.part("tiltScale", b.tiltScale);
        c.sway("szVr", b.sizes);
        c.sway("angleDynamics", b.angles);
        c.sway("roundnessDynamics", b.rounds);
        c.yes("useScatter", b.scatters);
        c.part("Spcn", b.spacing > 0 ? b.spacing : 0.25f);
        c.whole("Cnt", b.count);
        c.yes("bothAxes", b.bothWays);
        c.sway("countDynamics", b.counts);
        c.sway("scatterDynamics", b.scatter);
        ++c.n;
        d.object("dualBrush", "dualBrush", 0);
        {
            Counted s(d);
            s.yes("useDualBrush", b.dual);
            if (b.dual) {
                const Brush::Second& q = b.second;
                s.yes("Flip", q.flips);
                s.tip(q.tip, q.size, q.hardness, q.angle, q.roundness, q.spacing, q.flipX, q.flipY);
                ++s.n;
                d.choice("BlnM", "BlnM", grainName(q.grain));
                s.yes("useScatter", true);
                s.part("Spcn", q.spacing);
                s.whole("Cnt", q.count);
                s.yes("bothAxes", q.bothWays);
                s.sway("countDynamics", q.counts);
                s.sway("scatterDynamics", q.scatter);
            }
        }
        const bool textured = b.textured && textures.contains(b.texture);
        c.yes("useTexture", textured);
        if (textured) {
            c.yes("TxtC", b.textureEach);
            c.yes("interpretation", true);
            ++c.n;
            d.choice("textureBlendMode", "BlnM", grainName(b.grain));
            c.part("textureDepth", b.depth);
            c.part("minimumDepth", b.depths.least);
            c.sway("textureDepthDynamics", b.depths);
            ++c.n;
            d.object("Txtr", "Ptrn", 2);
            d.words("Nm", patternOf(b.texture)->name);
            d.words("Idnt", b.texture);
            c.part("textureScale", b.textureScale);
            c.yes("InvT", b.textureInvert);
            c.yes("protectTexture", b.keepsTexture);
            c.whole("textureBrightness", static_cast<int>(std::lround(b.textureBright * 150)));
            c.whole("textureContrast", static_cast<int>(std::lround(b.textureContrast * 100)));
        }
        c.yes("usePaintDynamics", b.transfers);
        if (b.transfers) { c.sway("prVr", b.flows); c.sway("opVr", b.opacities); }
        c.yes("useColorDynamics", b.colours);
        if (b.colours) {
            c.sway("clVr", b.inks);
            c.part("H", b.hue);
            c.part("Strt", b.saturation);
            c.part("Brgh", b.brightness);
            c.part("purity", b.purity);
            c.yes("colorDynamicsPerTip", b.coloursEach);
        }
        c.yes("Wtdg", b.wetEdges);
        c.yes("Nose", b.noise);
        c.yes("Rpt", b.buildUp);
        c.yes("useBrushSize", true);
        c.yes("useBrushPose", false);
        ++c.n;
        d.object("toolOptions", "PbTl", 0);
        {
            Counted t(d);
            t.yes("brushPreset", true);
            t.whole("flow", static_cast<int>(std::lround(b.flow * 100)));
            ++t.n;
            d.choice("Md", "BlnM", blendPsdWord(b.mode));
            t.whole("Opct", static_cast<int>(std::lround(b.opacity * 100)));
            t.yes("smoothing", b.smooth);
            t.whole("smoothingValue", static_cast<int>(std::lround(b.smoothing * 100)));
            t.yes("smoothingRadiusMode", b.pulled);
            t.yes("smoothingCatchup", b.catchesUp);
            t.yes("smoothingCatchupAtEnd", b.catchesUpAtEnd);
        }
    }
    section("desc", d.b);

    // The folders: starts and ends of groups, and the brushes between them in the order above.
    PsdOut h;
    uint32_t n = 0;
    std::vector<std::string> open;
    const auto split = [](const std::string& s) { std::vector<std::string> v; for (size_t at = 0; at < s.size();) { const size_t cut = std::min(s.find('/', at), s.size()); v.push_back(s.substr(at, cut - at)); at = cut + 1; } return v; };
    const auto to = [&](const std::vector<std::string>& want) {
        size_t same = 0;
        while (same < open.size() && same < want.size() && open[same] == want[same]) ++same;
        while (open.size() > same) { h.item("groupEnd", 0); ++n; open.pop_back(); }
        while (open.size() < want.size()) { h.item("Grup", 1); h.words("Nm", want[open.size()]); ++n; open.push_back(want[open.size()]); }
    };
    for (const BrushPreset& p : brushes) { to(split(p.group)); h.item("preset", 0); ++n; }
    to({});
    PsdOut head;
    head.u32(16);
    head.open("null", 1);
    head.list("hierarchy", n);
    head.b.insert(head.b.end(), h.b.begin(), h.b.end());
    section("phry", head.b);
    return std::move(o.b);
}

} // namespace qd::photo
