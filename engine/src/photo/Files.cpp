#include "qd/photo/Files.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>

#include "qd/core/SafeFile.h"
#include "qd/image/Image.h"
#include "qd/interop/Psd.h"
#include "qd/media/Media.h"
#include "qd/photo/Commands.h"
#include "qd/project/Package.h"
#include "qd/text/Text.h"

namespace qd::photo {
namespace {

std::string extensionOf(const std::string& path) {
    const std::string name = path.substr(path.find_last_of("/\\") + 1);
    const size_t dot = name.rfind('.');
    std::string e = dot == std::string::npos ? std::string() : name.substr(dot);
    std::ranges::transform(e, e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return e;
}
std::string stemOf(const std::string& path) {
    const std::string name = path.substr(path.find_last_of("/\\") + 1);
    return name.substr(0, name.rfind('.'));
}

std::vector<uint8_t> bytesOf(const Image& img) {
    std::vector<uint8_t> px(img.pixelCount() * 4);
    if (!px.empty()) img.toRGBA8(px.data(), img.width() * 4);
    return px;
}
std::shared_ptr<const Raster> rasterOf(const Image& img) {
    auto r = std::make_shared<Raster>(4);
    if (!img.empty()) {
        r->write({0, 0, img.width(), img.height()}, bytesOf(img).data());
        r->prune();
    }
    return r;
}

// ---------------------------------------------------------------- .ftd: the ZIP of docs/FILE_FORMAT.md

constexpr const char* kMime = "application/x-effectdraft-fotodraft";

Result<void> saveFtd(const Document& doc, const std::string& path) {
    std::vector<std::shared_ptr<const Raster>> rasters;
    const Json tree = treeToJson(doc.state(), rasters);
    ZipArchive zip;
    zip.add("mimetype", std::string(kMime), false);
    Json manifest = Json::object();
    manifest["format"] = Json("effectdraft");
    manifest["version"] = Json(1);
    manifest["kind"] = Json("photo");
    manifest["app"] = Json("FotoDraft");
    zip.add("manifest.json", manifest.dump());
    zip.add("project.json", tree.dump());
    for (size_t i = 0; i < rasters.size(); ++i) zip.add("layers/" + std::to_string(i) + ".ftimg", pack(*rasters[i]));
    return zip.write(path);
}

Result<Opened> openFtd(const std::string& path) {
    auto zip = ZipArchive::read(path);
    if (!zip) return zip.error();
    const auto* text = zip->find("project.json");
    if (!text) return makeError("not a FotoDraft document");
    auto tree = Json::parse(std::string_view(reinterpret_cast<const char*>(text->data()), text->size()));
    if (!tree) return makeError("the document is damaged: " + tree.error().message);
    std::vector<std::shared_ptr<const Raster>> rasters;
    while (const auto* part = zip->find("layers/" + std::to_string(rasters.size()) + ".ftimg")) {
        auto r = unpack(*part);
        if (!r) return r.error();
        rasters.push_back(std::make_shared<const Raster>(std::move(*r)));
    }
    auto state = treeFromJson(*tree, rasters);
    if (!state) return state.error();
    return Opened{std::move(*state), {}};
}

// ---------------------------------------------------------------- .psd adjustments: the ones whose block says it all

struct Bytes {
    const std::vector<uint8_t>& b;
    size_t at = 0;
    bool has(size_t n) const { return at + n <= b.size(); }
    int u8() { return has(1) ? b[at++] : 0; }
    int u16() { const int a = u8(); return a << 8 | u8(); }
    int i16() { return static_cast<int16_t>(u16()); }
    float f32() { const uint32_t a = static_cast<uint32_t>(u16()) << 16; return std::bit_cast<float>(a | static_cast<uint32_t>(u16())); }
};
struct Writer {
    std::vector<uint8_t> b;
    void u8(int v) { b.push_back(static_cast<uint8_t>(v)); }
    void u16(int v) { u8(v >> 8); u8(v); }
    void f32(float v) { const auto u = std::bit_cast<uint32_t>(v); u16(static_cast<int>(u >> 16)); u16(static_cast<int>(u & 0xFFFF)); }
};

// False when the block says something our adjustment cannot.
bool adjustFromPsd(const std::string& key, const std::vector<uint8_t>& data, Adjustment& a) {
    Bytes r{data};
    if (key == "nvrt") { a.type = "invert"; return true; }
    if (key == "post") { a.type = "posterize"; a.set("levels", r.u16()); return true; }
    if (key == "thrs") { a.type = "threshold"; a.set("level", r.u16()); return true; }
    if (key == "expA") {
        a.type = "exposure";
        r.u16();
        a.set("exposure", r.f32());
        a.set("offset", r.f32());
        a.set("gamma", r.f32());
        return true;
    }
    if (key == "levl") {
        a.type = "levels";
        r.u16();
        const int lo = r.u16(), hi = r.u16(), o0 = r.u16(), o1 = r.u16(), g = r.u16();
        a.set("black", lo); a.set("white", hi); a.set("outBlack", o0); a.set("outWhite", o1); a.set("gamma", g / 100.0);
        for (int c = 0; c < 3 && r.has(10); ++c)  // red, green and blue by themselves
            for (const int plain : {0, 255, 0, 255, 100})
                if (r.u16() != plain) return false;
        return true;
    }
    if (key == "hue2") {
        a.type = "hue";
        r.u16();
        const bool colorize = r.u8() != 0;
        r.u8();
        const int ch = r.i16(), cs = r.i16(), cl = r.i16(), h = r.i16(), s = r.i16(), l = r.i16();
        a.set("colorize", colorize);
        a.set("hue", colorize ? (ch > 180 ? ch - 360 : ch) : h);
        a.set("saturation", colorize ? (cs - 25) * 1.34 : s);
        a.set("lightness", colorize ? cl : l);
        for (int range = 0; range < 6 && r.has(14); ++range) {  // the six colour ranges
            for (int i = 0; i < 4; ++i) r.u16();
            if (r.i16() | r.i16() | r.i16()) return false;
        }
        return true;
    }
    if (key == "curv") {
        a.type = "curves";
        a.points = {{0, 0}, {255, 255}};
        r.u8();
        r.u16();
        const unsigned which = static_cast<unsigned>(r.u16()) << 16 | static_cast<unsigned>(r.u16());
        for (int c = 0; c < 4; ++c) {
            if (!(which >> c & 1)) continue;
            std::vector<std::pair<float, float>> p;
            const int n = r.u16();
            for (int i = 0; i < n && i < 64; ++i) {
                const int out = r.u16(), in = r.u16();
                p.emplace_back(static_cast<float>(std::min(in, 255)), static_cast<float>(std::min(out, 255)));
            }
            std::ranges::sort(p);
            if (c == 0 && p.size() >= 2) a.points = std::move(p);
            else if (c > 0 && std::ranges::any_of(p, [](const auto& q) { return q.first != q.second; })) return false;
        }
        return true;
    }
    return false;
}

bool adjustToPsd(const Adjustment& a, std::string& key, std::vector<uint8_t>& data) {
    Writer w;
    const auto n = [&](std::string_view name) { return static_cast<int>(std::lround(a.value(name))); };
    if (a.type == "invert") key = "nvrt";
    else if (a.type == "posterize") { key = "post"; w.u16(n("levels")); w.u16(0); }
    else if (a.type == "threshold") { key = "thrs"; w.u16(n("level")); w.u16(0); }
    else if (a.type == "exposure") {
        key = "expA";
        w.u16(1);
        for (const auto* v : {"exposure", "offset", "gamma"}) w.f32(static_cast<float>(a.value(v)));
    } else if (a.type == "levels") {
        key = "levl";
        w.u16(2);
        for (int i = 0; i < 29; ++i) {
            const bool all = i == 0;
            w.u16(all ? n("black") : 0); w.u16(all ? n("white") : 255); w.u16(all ? n("outBlack") : 0); w.u16(all ? n("outWhite") : 255);
            w.u16(all ? static_cast<int>(std::lround(a.value("gamma") * 100)) : 100);
        }
    } else if (a.type == "hue") {
        key = "hue2";
        const bool colorize = a.value("colorize") >= 0.5;
        w.u16(2); w.u8(colorize); w.u8(0);
        const int h = n("hue"), s = n("saturation"), l = n("lightness");
        w.u16(colorize ? (h + 360) % 360 : 0); w.u16(colorize ? static_cast<int>(std::lround(std::clamp(25 + s / 1.34, 0.0, 100.0))) : 25); w.u16(colorize ? l : 0);
        w.u16(colorize ? 0 : h); w.u16(colorize ? 0 : s); w.u16(colorize ? 0 : l);
        constexpr int range[6][4] = {{315, 345, 15, 45}, {15, 45, 75, 105}, {75, 105, 135, 165}, {135, 165, 195, 225}, {195, 225, 255, 285}, {255, 285, 315, 345}};
        for (const auto& r : range) {
            for (const int v : r) w.u16(v);
            w.u16(0); w.u16(0); w.u16(0);
        }
    } else if (a.type == "curves") {
        if (a.points.size() > 19) return false;
        key = "curv";
        w.u8(0); w.u16(1); w.u16(0); w.u16(1);
        w.u16(static_cast<int>(a.points.size()));
        for (const auto& [in, out] : a.points) { w.u16(static_cast<int>(std::lround(out))); w.u16(static_cast<int>(std::lround(in))); }
    } else return false;
    data = std::move(w.b);
    return true;
}

// ---------------------------------------------------------------- .psd

void addNote(std::vector<std::string>& notes, const std::string& n) {
    if (std::ranges::find(notes, n) == notes.end()) notes.push_back(n);
}

Result<Opened> openPsd(const std::string& path) {
    auto doc = psd::load(path);
    if (!doc) return doc.error();
    Opened out;
    out.state.width = doc->width;
    out.state.height = doc->height;
    if (doc->depth == 16) addNote(out.notes, "The file is 16-bit; it was opened as 8-bit.");
    std::vector<std::vector<Layer>> levels(1);  // the groups being read, innermost last
    for (psd::Layer& in : doc->layers) {
        using Group = psd::Layer::Group;
        if (in.group == Group::End) { levels.emplace_back(); continue; }
        Layer l;
        l.name = in.name;
        l.visible = in.visible;
        l.locked = in.locked;
        l.lockAlpha = in.lockAlpha;
        l.clipped = in.clipped;
        l.opacity = in.opacity;
        l.fill = in.fill;
        l.blend = blendFromPsdKey(in.blendKey);
        if (in.isGroupMarker) {
            if (levels.size() < 2) continue;  // closes a group that never began
            l.kind = Kind::Group;
            l.open = in.group == Group::Open;
            l.children = std::move(levels.back());
            levels.pop_back();
        } else {
            if (l.blend == Blend::PassThrough) l.blend = Blend::Normal;
            l.x = in.left;
            l.y = in.top;
            if (!in.adjustKey.empty()) {
                if (Adjustment a; adjustFromPsd(in.adjustKey, in.adjustData, a)) {
                    l.kind = Kind::Adjustment;
                    l.adjust = std::move(a);
                } else {
                    addNote(out.notes, "\"" + in.name + "\" uses an adjustment that is not supported yet; it was left without effect.");
                }
            }
            if (l.kind == Kind::Pixel) l.pixels = rasterOf(in.pixels);
        }
        if (in.mask.present) {
            auto g = std::make_shared<Raster>(1, in.mask.outside);
            if (!in.mask.grey.empty()) g->write({0, 0, in.mask.width, in.mask.height}, in.mask.grey.data());
            LayerMask m;
            m.grey = std::move(g);
            m.x = in.mask.left;
            m.y = in.mask.top;
            m.enabled = in.mask.enabled;
            m.linked = in.mask.linked;
            l.mask = std::move(m);
        }
        in.pixels = Image();  // one copy at a time
        levels.back().push_back(std::move(l));
    }
    // Groups the file never closed: their layers stay, outside.
    while (levels.size() > 1) {
        auto lost = std::move(levels.back());
        levels.pop_back();
        std::ranges::move(lost, std::back_inserter(levels.back()));
    }
    out.state.layers = std::move(levels.front());
    if (out.state.layers.empty()) {
        if (doc->composite.empty()) return makeError("the file holds no picture");
        Layer l;
        l.name = "Background";
        l.pixels = rasterOf(doc->composite);
        out.state.layers.push_back(std::move(l));
    }
    return out;
}

Result<std::vector<std::string>> savePsd(const Document& doc, const std::string& path) {
    psd::Document out;
    out.width = doc.width();
    out.height = doc.height();
    std::vector<std::string> notes;
    const auto list = [&](const auto& self, const std::vector<Layer>& layers) -> void {
        for (const Layer& l : layers) {
            psd::Layer p;
            p.name = l.name;
            p.visible = l.visible;
            p.locked = l.locked;
            p.lockAlpha = l.lockAlpha;
            p.clipped = l.clipped;
            p.opacity = l.opacity;
            p.fill = l.fill;
            p.blendKey = std::string(blendPsdKey(l.blend));
            if (l.kind == Kind::Group) {
                psd::Layer floor;
                floor.name = "</Layer group>";
                floor.isGroupMarker = true;
                floor.group = psd::Layer::Group::End;
                out.layers.push_back(std::move(floor));
                self(self, l.children);
                p.isGroupMarker = true;
                p.group = l.open ? psd::Layer::Group::Open : psd::Layer::Group::Closed;
            } else if (l.kind == Kind::Adjustment) {
                if (!adjustToPsd(l.adjust, p.adjustKey, p.adjustData)) {
                    addNote(notes, "\"" + l.name + "\" has no equal in .psd and was saved as an empty layer. Save as .ftd to keep it.");
                }
            } else if (l.pixels) {
                if (l.kind != Kind::Pixel) addNote(notes, "Text and shapes were saved as pixels. Save as .ftd to keep them editable.");
                const Rect r = l.pixels->inked();
                if (!r.empty()) {
                    const std::vector<uint8_t> px = l.pixels->read(r);
                    p.pixels = Image::fromRGBA8(px.data(), r.w, r.h, r.w * 4);
                    p.left = l.x + r.x;
                    p.top = l.y + r.y;
                }
            }
            if (l.mask) {
                const Rect r = l.mask->grey->inked();
                p.mask.present = true;
                p.mask.outside = l.mask->grey->outside();
                p.mask.enabled = l.mask->enabled;
                p.mask.linked = l.mask->linked;
                p.mask.left = l.mask->x + r.x;
                p.mask.top = l.mask->y + r.y;
                p.mask.width = r.w;
                p.mask.height = r.h;
                p.mask.grey = l.mask->grey->read(r);
                if (l.mask->density < 1) addNote(notes, "Mask density is not kept in .psd yet.");
            }
            out.layers.push_back(std::move(p));
        }
    };
    list(list, doc.state().layers);
    const std::vector<uint8_t> flat = doc.flat(doc.area());
    out.composite = Image::fromRGBA8(flat.data(), out.width, out.height, out.width * 4);
    if (auto r = psd::save(path, out); !r) return r.error();
    return notes;
}

} // namespace

// ---------------------------------------------------------------- any file

Result<Opened> openFile(const std::string& path) {
    const std::string e = extensionOf(path);
    if (e == ".ftd") return openFtd(path);
    if (e == ".psd" || e == ".psb") return openPsd(path);
    auto reader = openMediaReader(path);
    if (!reader) return reader.error();
    auto frame = (*reader)->videoFrame(Rational(0, 1));
    if (!frame) return frame.error();
    Opened out;
    out.state.width = (*frame)->width();
    out.state.height = (*frame)->height();
    Layer l;
    l.name = stemOf(path);
    l.pixels = rasterOf(**frame);
    out.state.layers.push_back(std::move(l));
    return out;
}

Result<std::vector<std::string>> saveFile(const Document& doc, const std::string& path, const SaveOptions& options) {
    const std::string e = extensionOf(path);
    if (e == ".ftd") {
        if (auto r = saveFtd(doc, path); !r) return r.error();
        return std::vector<std::string>{};
    }
    if (e == ".psd") return savePsd(doc, path);
    if (e == ".psb") return makeError("saving .psb is not available yet; save as .ftd or .psd");
    std::vector<uint8_t> px = doc.flat(doc.area());
    if (e == ".jpg" || e == ".jpeg")  // no transparency there: clear becomes white
        for (size_t i = 0; i < px.size(); i += 4) {
            const int a = px[i + 3];
            for (size_t c = 0; c < 3; ++c) px[i + c] = static_cast<uint8_t>((px[i + c] * a + 255 * (255 - a) + 127) / 255);
            px[i + 3] = 255;
        }
    ImageWriteOptions o;
    o.quality = std::clamp(options.quality, 1, 100);
    if (auto r = writeImage(Image::fromRGBA8(px.data(), doc.width(), doc.height(), doc.width() * 4), path, o); !r) return r.error();
    return std::vector<std::string>{};
}

TextPainter engineText() {
    return [](const TextSpec& spec, float scale) -> Result<Raster> {
        Raster out(4);
        if (spec.text.empty()) return out;
        text::TextStyle s;
        s.text = spec.text;
        s.family = spec.family;
        s.weight = spec.weight;
        s.italic = spec.italic;
        s.size = std::clamp(spec.size * scale, 1.0f, 5000.0f);
        s.lineSpacing = spec.leading;
        s.tracking = spec.tracking / 1000 * s.size;
        s.maxWidth = spec.boxWidth * scale;
        s.align = spec.align == "center" ? text::Align::Center : spec.align == "end" ? text::Align::End : text::Align::Start;
        s.fill = Color(srgbToLinear(spec.colour[0] / 255.0f), srgbToLinear(spec.colour[1] / 255.0f), srgbToLinear(spec.colour[2] / 255.0f), spec.colour[3] / 255.0f);
        s.shadow = Color(0, 0, 0, 0);
        Vec2 origin;
        auto img = text::render(s, &origin);
        if (!img) return img.error();
        std::vector<uint8_t> px = bytesOf(*img);
        for (size_t i = 0; i < px.size(); i += 4) {  // the colour as it was asked for, whatever the edge rounded it to
            if (!px[i + 3]) continue;
            px[i] = spec.colour[0]; px[i + 1] = spec.colour[1]; px[i + 2] = spec.colour[2];
        }
        out.write({static_cast<int>(-std::lround(origin.x)), static_cast<int>(-std::lround(origin.y)), img->width(), img->height()}, px.data());
        out.prune();
        return out;
    };
}

} // namespace qd::photo
