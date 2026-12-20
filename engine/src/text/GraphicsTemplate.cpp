// Draft Core engine (Qassimz Draft) - graphics templates (Essential Graphics) implementation.
#include "qd/text/GraphicsTemplate.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "qd/core/Math.h"

namespace qd {

namespace {

namespace fs = std::filesystem;

constexpr double kKeyScaleEps = 1e-6;

Time timeFromSec(double s) { return Time(static_cast<int64_t>(std::llround(s * 1000000.0)), 1000000); }

std::string strOr(const Json& j, const char* key, const std::string& def) {
    if (!j.isObject() || !j.contains(key) || !j.at(key).isString()) return def;
    const std::string& s = j.at(key).asString();
    return s.empty() ? def : s;
}

void linkNode(NodeGraph& g, ObjectId from, ObjectId to, int input = 0) { (void)g.connect(from, to, input); }

bool isSafeRelativePath(const fs::path& p) {
    if (p.is_absolute()) return false;
    for (const auto& part : p) {
        if (part == "..") return false;
    }
    return true;
}

Result<Color> jsonToColor(const Json& v) {
    if (v.isArray()) {
        const auto& a = v.asArray();
        if (a.size() < 3 || a.size() > 4) return makeError("color array must have 3 or 4 components");
        Color c;
        c.r = static_cast<float>(a[0].asNumber());
        c.g = static_cast<float>(a[1].asNumber());
        c.b = static_cast<float>(a[2].asNumber());
        c.a = a.size() == 4 ? static_cast<float>(a[3].asNumber()) : 1.0f;
        return c;
    }
    if (v.isString()) {
        std::string s = v.asString();
        if (!s.empty() && s[0] == '#') s.erase(0, 1);
        if (s.size() != 6 && s.size() != 8) return makeError("hex color must be #RRGGBB or #RRGGBBAA");
        auto hexByte = [&](size_t pos) -> int {
            auto nib = [](char ch) -> int {
                if (ch >= '0' && ch <= '9') return ch - '0';
                if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
                if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
                return -1;
            };
            int hi = nib(s[pos]), lo = nib(s[pos + 1]);
            return (hi < 0 || lo < 0) ? -1 : (hi << 4) | lo;
        };
        int r = hexByte(0), g = hexByte(2), b = hexByte(4);
        int a = s.size() == 8 ? hexByte(6) : 255;
        if (r < 0 || g < 0 || b < 0 || a < 0) return makeError("invalid hex color '" + v.asString() + "'");
        return Color(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
    }
    return makeError("expected color as [r,g,b,a] or #RRGGBB");
}

Json colorToJson(Color c) { return Json(Json::Array{c.r, c.g, c.b, c.a}); }

Result<Vec2> jsonToVec2(const Json& v) {
    if (!v.isArray() || v.asArray().size() != 2) return makeError("vec2 must be [x, y]");
    return Vec2{static_cast<float>(v.asArray()[0].asNumber()), static_cast<float>(v.asArray()[1].asNumber())};
}

NodePtr findNodeByNameOrId(const NodeGraph& g, const std::string& ref) {
    for (const auto& [id, n] : g.nodes()) {
        if (n->name() == ref) return n;
    }
    try {
        if (!ref.empty() && std::all_of(ref.begin(), ref.end(), [](unsigned char c) { return c >= '0' && c <= '9'; })) {
            ObjectId id = std::stoull(ref);
            if (auto n = g.find(id)) return n;
        }
    } catch (...) {
    }
    return nullptr;
}

template <typename T>
void scaleAnimated(AnimatedProperty<T>& prop, double scale) {
    if (!prop.isAnimated()) return;
    std::vector<Keyframe<T>> copy = prop.keyframes();
    prop.clearKeyframes();
    for (const auto& k : copy) {
        double nt = std::max(0.0, k.time.toDouble() * scale);
        prop.setKeyframe(timeFromSec(nt), k.value, k.interp, k.easing);
    }
}

Json slotToJson(const TemplateSlot& s) {
    Json j = Json::object();
    j["id"] = s.id;
    j["label"] = s.label;
    j["labelAr"] = s.labelAr;
    j["type"] = s.type;
    j["default"] = s.defaultValue;
    if (s.type == "float" || s.type == "duration") {
        j["min"] = s.minValue;
        j["max"] = s.maxValue;
    }
    if (!s.choices.empty()) {
        Json ch = Json::array();
        for (const auto& c : s.choices) ch.push(c);
        j["choices"] = std::move(ch);
    }
    Json tgts = Json::array();
    for (const auto& t : s.targets) {
        Json tj = Json::object();
        tj["node"] = t.node;
        tj["param"] = t.param;
        tgts.push(std::move(tj));
    }
    j["targets"] = std::move(tgts);
    return j;
}

Result<TemplateSlot> slotFromJson(const Json& j) {
    if (!j.isObject()) return makeError("template slot must be an object");
    TemplateSlot s;
    s.id = j.at("id").asString();
    if (s.id.empty()) return makeError("template slot missing 'id'");
    s.label = strOr(j, "label", s.id);
    s.labelAr = strOr(j, "labelAr", s.label);
    s.type = strOr(j, "type", "string");
    if (j.contains("default")) s.defaultValue = j.at("default");
    s.minValue = static_cast<float>(j.at("min").asNumber(0.0));
    s.maxValue = static_cast<float>(j.at("max").asNumber(0.0));
    if (j.contains("choices")) {
        for (const auto& c : j.at("choices").asArray()) s.choices.push_back(c.asString());
    }
    if (j.contains("targets")) {
        for (const auto& tj : j.at("targets").asArray()) {
            SlotTarget t;
            t.node = tj.at("node").asString();
            t.param = tj.at("param").asString();
            if (!t.node.empty()) s.targets.push_back(std::move(t));
        }
    }
    return s;
}

Result<void> applyOneSlot(NodeGraph& graph, const TemplateSlot& slot, const Json& value, double* currentDuration,
                          Time* clipDuration) {
    for (const auto& target : slot.targets) {
        if (target.node == "$duration" || slot.type == "duration") {
            double nd = value.asNumber(0.0);
            if (nd <= 0.05 || nd > 3600.0) return makeError("template duration must be between 0.05 and 3600 seconds");
            double oldDur = currentDuration && *currentDuration > 0.0 ? *currentDuration : 5.0;
            if (std::abs(nd - oldDur) > kKeyScaleEps) {
                scaleGraphKeyframes(graph, nd / oldDur);
                if (currentDuration) *currentDuration = nd;
                if (clipDuration) *clipDuration = timeFromSec(nd);
            }
            continue;
        }
        NodePtr node = findNodeByNameOrId(graph, target.node);
        if (!node) return makeError("template slot '" + slot.id + "': node '" + target.node + "' not found");
        const Param* p = node->findParam(target.param);
        if (!p) return makeError("template slot '" + slot.id + "': param '" + target.param + "' not found");

        if (slot.type == "string" || slot.type == "font" || p->type == Param::Type::String) {
            if (!value.isString()) return makeError("template slot '" + slot.id + "' expects a string");
            node->setString(target.param, value.asString());
        } else if (slot.type == "color" || p->type == Param::Type::Color) {
            auto col = jsonToColor(value);
            if (!col) return col.error();
            Param& mp = node->param(target.param);
            mp.c.set(col.value());
            if (mp.c.isAnimated()) {
                std::vector<Keyframe<Color>> ks = mp.c.keyframes();
                mp.c.clearKeyframes();
                for (const auto& k : ks) {
                    Color kc = col.value();
                    kc.a *= k.value.a;
                    mp.c.setKeyframe(k.time, kc, k.interp, k.easing);
                }
            }
        } else if (slot.type == "vec2" || p->type == Param::Type::Vec2) {
            auto v2 = jsonToVec2(value);
            if (!v2) return v2.error();
            node->setVec2(target.param, v2.value());
        } else if (slot.type == "choice" || p->type == Param::Type::Choice) {
            int idx = 0;
            if (value.isString()) {
                const std::string& wanted = value.asString();
                const auto& list = !slot.choices.empty() ? slot.choices : p->choices;
                auto it = std::find(list.begin(), list.end(), wanted);
                if (it == list.end()) return makeError("template slot '" + slot.id + "': unknown choice '" + wanted + "'");
                idx = static_cast<int>(it - list.begin());
            } else if (value.isNumber()) {
                idx = static_cast<int>(std::lround(value.asNumber()));
            } else {
                return makeError("template slot '" + slot.id + "' expects choice string or index");
            }
            node->setFloat(target.param, static_cast<float>(idx));
        } else if (slot.type == "bool" || p->type == Param::Type::Bool) {
            bool on = value.isBool() ? value.asBool() : value.asNumber(0.0) > 0.5;
            node->setFloat(target.param, on ? 1.0f : 0.0f);
        } else {
            if (!value.isNumber()) return makeError("template slot '" + slot.id + "' expects a number");
            float fv = static_cast<float>(value.asNumber());
            if (slot.maxValue > slot.minValue) fv = std::clamp(fv, slot.minValue, slot.maxValue);
            node->setFloat(target.param, fv);
        }
    }
    return {};
}

// ---------------------------------------------------------------------------
// Helpers for authoring the 10 built-in Arabic/RTL-ready templates
// ---------------------------------------------------------------------------

NodePtr makeNode(NodeGraph& g, const std::string& type, const std::string& name) {
    NodePtr n = NodeRegistry::instance().create(type);
    n->setName(name);
    g.add(n);
    return n;
}

NodePtr addTextNode(NodeGraph& g, const std::string& name, const std::string& text, Vec2 pos, float size, Color fill,
                    int weight = 4, int align = 0, int dir = 0, float maxWidth = 0.0f) {
    auto n = makeNode(g, "fx.generate.text", name);
    n->setString("text", text);
    n->setString("font", "Noto Sans Arabic");
    n->setFloat("weight", static_cast<float>(weight)); // 4 = Bold, 1 = Regular
    n->setFloat("size", size);
    n->setColor("fill", fill);
    n->setVec2("position", pos);
    n->setFloat("align", static_cast<float>(align));     // 0 Center, 1 Start, 2 End
    n->setFloat("direction", static_cast<float>(dir));   // 0 Auto, 1 RTL, 2 LTR
    n->setFloat("max_width", maxWidth);
    return n;
}

NodePtr addRectNode(NodeGraph& g, const std::string& name, Vec2 pos, Vec2 size, Color fill) {
    auto n = makeNode(g, "shape.rect", name);
    n->setVec2("position", pos);
    n->setVec2("size", size);
    n->setColor("color", fill);
    return n;
}

NodePtr addCircleNode(NodeGraph& g, const std::string& name, Vec2 center, float radius, Color fill) {
    auto n = makeNode(g, "shape.circle", name);
    n->setVec2("center", center);
    n->setFloat("radius", radius);
    n->setColor("color", fill);
    return n;
}

NodePtr addFadeInOut(NodeGraph& g, const std::string& name, ObjectId src, double dur, double fadeIn = 0.45,
                     double fadeOut = 0.45) {
    auto op = makeNode(g, "filter.opacity", name);
    auto& p = op->param("opacity").f;
    p.setKeyframe(timeFromSec(0.0), 0.0f, Interpolation::Bezier, Easing::easeOut());
    p.setKeyframe(timeFromSec(fadeIn), 1.0f, Interpolation::Linear);
    p.setKeyframe(timeFromSec(std::max(fadeIn + 0.1, dur - fadeOut)), 1.0f, Interpolation::Bezier,
                  Easing::easeIn());
    p.setKeyframe(timeFromSec(dur), 0.0f, Interpolation::Hold);
    linkNode(g, src, op->id(), 0);
    return op;
}

TemplateSlot textSlot(std::string id, std::string label, std::string labelAr, std::string def,
                      std::vector<SlotTarget> targets) {
    TemplateSlot s;
    s.id = std::move(id);
    s.label = std::move(label);
    s.labelAr = std::move(labelAr);
    s.type = "string";
    s.defaultValue = Json(std::move(def));
    s.targets = std::move(targets);
    return s;
}

TemplateSlot fontSlot(std::vector<SlotTarget> targets) {
    TemplateSlot s;
    s.id = "font";
    s.label = "Font";
    s.labelAr = "الخط";
    s.type = "font";
    s.defaultValue = Json("Noto Sans Arabic");
    s.targets = std::move(targets);
    return s;
}

TemplateSlot colorSlot(std::string id, std::string label, std::string labelAr, Color def,
                       std::vector<SlotTarget> targets) {
    TemplateSlot s;
    s.id = std::move(id);
    s.label = std::move(label);
    s.labelAr = std::move(labelAr);
    s.type = "color";
    s.defaultValue = colorToJson(def);
    s.targets = std::move(targets);
    return s;
}

TemplateSlot floatSlot(std::string id, std::string label, std::string labelAr, float def, float mn, float mx,
                       std::vector<SlotTarget> targets) {
    TemplateSlot s;
    s.id = std::move(id);
    s.label = std::move(label);
    s.labelAr = std::move(labelAr);
    s.type = "float";
    s.defaultValue = Json(def);
    s.minValue = mn;
    s.maxValue = mx;
    s.targets = std::move(targets);
    return s;
}

TemplateSlot directionSlot(std::vector<SlotTarget> targets, const std::string& def = "Auto") {
    TemplateSlot s;
    s.id = "direction";
    s.label = "Text Direction";
    s.labelAr = "اتجاه النص";
    s.type = "choice";
    s.defaultValue = Json(def);
    s.choices = {"Auto", "Right-to-Left", "Left-to-Right"};
    s.targets = std::move(targets);
    return s;
}

TemplateSlot durationSlot(double def) {
    TemplateSlot s;
    s.id = "duration";
    s.label = "Duration (s)";
    s.labelAr = "المدة (ث)";
    s.type = "duration";
    s.defaultValue = Json(def);
    s.minValue = 0.5f;
    s.maxValue = 300.0f;
    s.targets = {{"$duration", ""}};
    return s;
}

// 1. Lower Third (شريط سفلي)
GraphicsTemplate buildLowerThird() {
    GraphicsTemplate t;
    t.id = "builtin.lower_third";
    t.name = "Lower Third";
    t.nameAr = "شريط سفلي";
    t.category = "Lower Thirds";
    t.description = "Animated accent bar with title and subtitle, ready for Arabic RTL and Latin.";
    t.defaultDuration = 5.0;

    auto bg = addRectNode(t.graph, "bg_bar", {1120, 820}, {680, 150}, {0.06f, 0.08f, 0.12f, 0.88f});
    auto accent = addRectNode(t.graph, "accent_bar", {1786, 820}, {14, 150}, {0.94f, 0.64f, 0.29f, 1.0f});
    linkNode(t.graph, bg->id(), accent->id(), 0);

    auto title = addTextNode(t.graph, "title_text", "أحمد قاسم", {1450, 868}, 52.0f, {1, 1, 1, 1}, 4, 0, 0, 620.0f);
    linkNode(t.graph, accent->id(), title->id(), 0);

    auto sub = addTextNode(t.graph, "subtitle_text", "مخرج ومونتير — EffectDraft", {1450, 932}, 30.0f,
                           {0.82f, 0.86f, 0.92f, 1}, 1, 0, 0, 620.0f);
    linkNode(t.graph, title->id(), sub->id(), 0);

    auto xf = makeNode(t.graph, "filter.transform", "slide_xf");
    xf->setVec2("anchor", {960, 540});
    auto& pos = xf->param("position").v2;
    pos.setKeyframe(timeFromSec(0.0), {1040, 540}, Interpolation::Bezier, Easing::easeOut());
    pos.setKeyframe(timeFromSec(0.55), {960, 540}, Interpolation::Linear);
    pos.setKeyframe(timeFromSec(4.45), {960, 540}, Interpolation::Bezier, Easing::easeIn());
    pos.setKeyframe(timeFromSec(5.0), {1040, 540}, Interpolation::Hold);
    auto& op = xf->param("opacity").f;
    op.setKeyframe(timeFromSec(0.0), 0.0f, Interpolation::Bezier, Easing::easeOut());
    op.setKeyframe(timeFromSec(0.45), 1.0f, Interpolation::Linear);
    op.setKeyframe(timeFromSec(4.55), 1.0f, Interpolation::Bezier, Easing::easeIn());
    op.setKeyframe(timeFromSec(5.0), 0.0f, Interpolation::Hold);
    linkNode(t.graph, sub->id(), xf->id(), 0);
    t.graph.setOutput(xf->id());

    t.slots = {
        textSlot("title", "Title", "العنوان", "أحمد قاسم", {{"title_text", "text"}}),
        textSlot("subtitle", "Subtitle", "العنوان الفرعي", "مخرج ومونتير — EffectDraft", {{"subtitle_text", "text"}}),
        fontSlot({{"title_text", "font"}, {"subtitle_text", "font"}}),
        floatSlot("font_size", "Title Size", "حجم العنوان", 52.0f, 16.0f, 180.0f, {{"title_text", "size"}}),
        colorSlot("text_color", "Text Color", "لون النص", {1, 1, 1, 1}, {{"title_text", "fill"}}),
        colorSlot("accent_color", "Accent Color", "لون الشريط", {0.94f, 0.64f, 0.29f, 1.0f}, {{"accent_bar", "color"}}),
        colorSlot("bg_color", "Background Color", "لون الخلفية", {0.06f, 0.08f, 0.12f, 0.88f}, {{"bg_bar", "color"}}),
        directionSlot({{"title_text", "direction"}, {"subtitle_text", "direction"}}),
        durationSlot(5.0),
    };
    return t;
}

// 2. Main Title (عنوان رئيسي)
GraphicsTemplate buildMainTitle() {
    GraphicsTemplate t;
    t.id = "builtin.main_title";
    t.name = "Main Title";
    t.nameAr = "عنوان رئيسي";
    t.category = "Titles";
    t.description = "Centered hero headline with animated divider bar and subtitle.";
    t.defaultDuration = 5.0;

    auto bar = addRectNode(t.graph, "divider", {760, 560}, {400, 6}, {0.94f, 0.64f, 0.29f, 1.0f});
    auto title = addTextNode(t.graph, "title_text", "عنوان الفيلم الرئيسي", {960, 480}, 104.0f, {1, 1, 1, 1}, 4, 0, 0,
                             1600.0f);
    title->setColor("shadow", {0, 0, 0, 0.65f});
    title->setVec2("shadow_offset", {0, 6});
    title->setFloat("shadow_blur", 12.0f);
    linkNode(t.graph, bar->id(), title->id(), 0);

    auto sub = addTextNode(t.graph, "subtitle_text", "إنتاج FilmDraft Pro 2027", {960, 622}, 42.0f,
                           {0.85f, 0.88f, 0.94f, 1}, 1, 0, 0, 1400.0f);
    linkNode(t.graph, title->id(), sub->id(), 0);

    auto xf = makeNode(t.graph, "filter.transform", "hero_xf");
    xf->setVec2("anchor", {960, 540});
    xf->setVec2("position", {960, 540});
    auto& sc = xf->param("scale").v2;
    sc.setKeyframe(timeFromSec(0.0), {0.92f, 0.92f}, Interpolation::Bezier, Easing::easeOut());
    sc.setKeyframe(timeFromSec(0.7), {1.0f, 1.0f}, Interpolation::Linear);
    sc.setKeyframe(timeFromSec(5.0), {1.03f, 1.03f}, Interpolation::Hold);
    auto& op = xf->param("opacity").f;
    op.setKeyframe(timeFromSec(0.0), 0.0f, Interpolation::Bezier, Easing::easeOut());
    op.setKeyframe(timeFromSec(0.6), 1.0f, Interpolation::Linear);
    op.setKeyframe(timeFromSec(4.3), 1.0f, Interpolation::Bezier, Easing::easeIn());
    op.setKeyframe(timeFromSec(5.0), 0.0f, Interpolation::Hold);
    linkNode(t.graph, sub->id(), xf->id(), 0);
    t.graph.setOutput(xf->id());

    t.slots = {
        textSlot("title", "Title", "العنوان الرئيسي", "عنوان الفيلم الرئيسي", {{"title_text", "text"}}),
        textSlot("subtitle", "Subtitle", "العنوان الفرعي", "إنتاج FilmDraft Pro 2027", {{"subtitle_text", "text"}}),
        fontSlot({{"title_text", "font"}, {"subtitle_text", "font"}}),
        floatSlot("font_size", "Title Size", "حجم العنوان", 104.0f, 24.0f, 260.0f, {{"title_text", "size"}}),
        colorSlot("text_color", "Text Color", "لون النص", {1, 1, 1, 1}, {{"title_text", "fill"}}),
        colorSlot("accent_color", "Divider Color", "لون الفاصل", {0.94f, 0.64f, 0.29f, 1.0f}, {{"divider", "color"}}),
        directionSlot({{"title_text", "direction"}, {"subtitle_text", "direction"}}),
        durationSlot(5.0),
    };
    return t;
}

// 3. End Credits (تترات النهاية)
GraphicsTemplate buildEndCredits() {
    GraphicsTemplate t;
    t.id = "builtin.end_credits";
    t.name = "End Credits";
    t.nameAr = "تترات النهاية";
    t.category = "Credits";
    t.description = "Vertical scrolling credit roll with Arabic and English support.";
    t.defaultDuration = 10.0;

    auto bg = makeNode(t.graph, "source.solid", "bg_solid");
    bg->setColor("color", {0.03f, 0.03f, 0.05f, 0.92f});

    auto credits = addTextNode(
        t.graph, "credits_text",
        "إخراج\nأحمد قاسم\n\nمونتاج وتلوين\nفريق EffectDraft\n\nالصوت والموسيقى\nSoundDraft Studio\n\nشكراً للمشاهدة",
        {960, 1280}, 48.0f, {1, 1, 1, 1}, 2, 0, 0, 1200.0f);
    credits->setFloat("line_spacing", 1.45f);
    auto& pos = credits->param("position").v2;
    pos.setKeyframe(timeFromSec(0.0), {960, 1280}, Interpolation::Linear);
    pos.setKeyframe(timeFromSec(10.0), {960, -240}, Interpolation::Hold);
    linkNode(t.graph, bg->id(), credits->id(), 0);
    t.graph.setOutput(credits->id());

    t.slots = {
        textSlot("credits", "Credits Text", "نص التترات",
                 "إخراج\nأحمد قاسم\n\nمونتاج وتلوين\nفريق EffectDraft\n\nالصوت والموسيقى\nSoundDraft Studio\n\nشكراً للمشاهدة",
                 {{"credits_text", "text"}}),
        fontSlot({{"credits_text", "font"}}),
        floatSlot("font_size", "Font Size", "حجم الخط", 48.0f, 18.0f, 140.0f, {{"credits_text", "size"}}),
        colorSlot("text_color", "Text Color", "لون النص", {1, 1, 1, 1}, {{"credits_text", "fill"}}),
        colorSlot("bg_color", "Background Color", "لون الخلفية", {0.03f, 0.03f, 0.05f, 0.92f}, {{"bg_solid", "color"}}),
        directionSlot({{"credits_text", "direction"}}),
        durationSlot(10.0),
    };
    return t;
}

// 4. Caption / Subtitle (ترجمة وتعليق)
GraphicsTemplate buildCaption() {
    GraphicsTemplate t;
    t.id = "builtin.caption";
    t.name = "Caption";
    t.nameAr = "ترجمة وتعليق";
    t.category = "Captions";
    t.description = "Broadcast-ready bottom caption box with high-contrast Arabic/English text.";
    t.defaultDuration = 4.0;

    auto pill = addRectNode(t.graph, "caption_bg", {260, 885}, {1400, 118}, {0.02f, 0.02f, 0.03f, 0.78f});
    auto cap = addTextNode(t.graph, "caption_text", "هذه ترجمة تجريبية واضحة تدعم العربية والإنجليزية 2027", {960, 944},
                           44.0f, {1, 1, 1, 1}, 2, 0, 0, 1320.0f);
    cap->setFloat("stroke_width", 2.0f);
    cap->setColor("stroke", {0, 0, 0, 0.9f});
    linkNode(t.graph, pill->id(), cap->id(), 0);

    auto op = addFadeInOut(t.graph, "caption_fade", cap->id(), 4.0, 0.15, 0.15);
    t.graph.setOutput(op->id());

    t.slots = {
        textSlot("text", "Caption Text", "نص الترجمة", "هذه ترجمة تجريبية واضحة تدعم العربية والإنجليزية 2027",
                 {{"caption_text", "text"}}),
        fontSlot({{"caption_text", "font"}}),
        floatSlot("font_size", "Font Size", "حجم الخط", 44.0f, 18.0f, 120.0f, {{"caption_text", "size"}}),
        colorSlot("text_color", "Text Color", "لون النص", {1, 1, 1, 1}, {{"caption_text", "fill"}}),
        colorSlot("bg_color", "Box Color", "لون الصندوق", {0.02f, 0.02f, 0.03f, 0.78f}, {{"caption_bg", "color"}}),
        directionSlot({{"caption_text", "direction"}}),
        durationSlot(4.0),
    };
    return t;
}

// 5. Speaker Name Badge (بطاقة متحدث)
GraphicsTemplate buildNameBadge() {
    GraphicsTemplate t;
    t.id = "builtin.name_badge";
    t.name = "Speaker Badge";
    t.nameAr = "بطاقة متحدث";
    t.category = "Lower Thirds";
    t.description = "Corner speaker card with circular accent emblem, name, and role.";
    t.defaultDuration = 5.0;

    auto card = addRectNode(t.graph, "badge_card", {120, 780}, {560, 140}, {0.09f, 0.11f, 0.16f, 0.90f});
    auto dot = addCircleNode(t.graph, "badge_emblem", {190, 850}, 40.0f, {0.20f, 0.68f, 0.95f, 1.0f});
    linkNode(t.graph, card->id(), dot->id(), 0);

    auto name = addTextNode(t.graph, "speaker_name", "سارة محمود", {450, 826}, 44.0f, {1, 1, 1, 1}, 4, 0, 0, 390.0f);
    linkNode(t.graph, dot->id(), name->id(), 0);

    auto role = addTextNode(t.graph, "speaker_role", "مهندسة صوتيات", {450, 882}, 28.0f, {0.72f, 0.84f, 0.96f, 1}, 1,
                            0, 0, 390.0f);
    linkNode(t.graph, name->id(), role->id(), 0);

    auto op = addFadeInOut(t.graph, "badge_fade", role->id(), 5.0, 0.4, 0.4);
    t.graph.setOutput(op->id());

    t.slots = {
        textSlot("name", "Speaker Name", "اسم المتحدث", "سارة محمود", {{"speaker_name", "text"}}),
        textSlot("role", "Role / Title", "الصفة الوظيفية", "مهندسة صوتيات", {{"speaker_role", "text"}}),
        fontSlot({{"speaker_name", "font"}, {"speaker_role", "font"}}),
        floatSlot("font_size", "Name Size", "حجم الاسم", 44.0f, 18.0f, 120.0f, {{"speaker_name", "size"}}),
        colorSlot("text_color", "Text Color", "لون النص", {1, 1, 1, 1}, {{"speaker_name", "fill"}}),
        colorSlot("accent_color", "Emblem Color", "لون الشعار", {0.20f, 0.68f, 0.95f, 1.0f}, {{"badge_emblem", "color"}}),
        colorSlot("bg_color", "Card Color", "لون البطاقة", {0.09f, 0.11f, 0.16f, 0.90f}, {{"badge_card", "color"}}),
        directionSlot({{"speaker_name", "direction"}, {"speaker_role", "direction"}}),
        durationSlot(5.0),
    };
    return t;
}

// 6. News Ticker (شريط أخبار)
GraphicsTemplate buildNewsTicker() {
    GraphicsTemplate t;
    t.id = "builtin.news_ticker";
    t.name = "News Ticker";
    t.nameAr = "شريط أخبار";
    t.category = "Broadcast";
    t.description = "Full-width broadcast bar with badge label and animated horizontal ticker.";
    t.defaultDuration = 8.0;

    auto bar = addRectNode(t.graph, "ticker_bg", {0, 960}, {1920, 88}, {0.05f, 0.06f, 0.10f, 0.94f});
    auto headline = addTextNode(t.graph, "ticker_text",
                                "إطلاق النسخة الجديدة من FilmDraft Pro 2027 بدعم كامل للغة العربية وتسريع Vulkan GPU",
                                {220, 1004}, 38.0f, {1, 1, 1, 1}, 2, 0, 0, 0.0f);
    auto& pos = headline->param("position").v2;
    pos.setKeyframe(timeFromSec(0.0), {-240, 1004}, Interpolation::Linear);
    pos.setKeyframe(timeFromSec(8.0), {1960, 1004}, Interpolation::Hold);
    linkNode(t.graph, bar->id(), headline->id(), 0);

    auto tagBg = addRectNode(t.graph, "tag_bg", {1660, 960}, {260, 88}, {0.84f, 0.16f, 0.18f, 1.0f});
    linkNode(t.graph, headline->id(), tagBg->id(), 0);

    auto tagTxt = addTextNode(t.graph, "tag_text", "عاجل", {1790, 1004}, 40.0f, {1, 1, 1, 1}, 4, 0, 1, 220.0f);
    linkNode(t.graph, tagBg->id(), tagTxt->id(), 0);
    t.graph.setOutput(tagTxt->id());

    t.slots = {
        textSlot("tag", "Badge Label", "شارة الخبر", "عاجل", {{"tag_text", "text"}}),
        textSlot("headline", "Headline", "نص الشريط",
                 "إطلاق النسخة الجديدة من FilmDraft Pro 2027 بدعم كامل للغة العربية وتسريع Vulkan GPU",
                 {{"ticker_text", "text"}}),
        fontSlot({{"tag_text", "font"}, {"ticker_text", "font"}}),
        floatSlot("font_size", "Text Size", "حجم النص", 38.0f, 18.0f, 80.0f, {{"ticker_text", "size"}}),
        colorSlot("text_color", "Text Color", "لون النص", {1, 1, 1, 1}, {{"ticker_text", "fill"}, {"tag_text", "fill"}}),
        colorSlot("accent_color", "Badge Color", "لون الشارة", {0.84f, 0.16f, 0.18f, 1.0f}, {{"tag_bg", "color"}}),
        colorSlot("bg_color", "Bar Color", "لون الشريط", {0.05f, 0.06f, 0.10f, 0.94f}, {{"ticker_bg", "color"}}),
        directionSlot({{"ticker_text", "direction"}, {"tag_text", "direction"}}),
        durationSlot(8.0),
    };
    return t;
}

// 7. Quote Card (بطاقة اقتباس)
GraphicsTemplate buildQuoteCard() {
    GraphicsTemplate t;
    t.id = "builtin.quote_card";
    t.name = "Quote Card";
    t.nameAr = "بطاقة اقتباس";
    t.category = "Social";
    t.description = "Editorial quote panel with accent bar, typewriter reveal, and attribution.";
    t.defaultDuration = 6.0;

    auto bg = addRectNode(t.graph, "card_bg", {220, 220}, {1480, 640}, {0.07f, 0.08f, 0.11f, 0.90f});
    auto accent = addRectNode(t.graph, "quote_bar", {1640, 290}, {12, 490}, {0.94f, 0.64f, 0.29f, 1.0f});
    linkNode(t.graph, bg->id(), accent->id(), 0);

    auto quote = addTextNode(t.graph, "quote_text", "«المونتاج هو الفن الذي يجمع الصورة والصوت ليصنع الإحساس»",
                             {940, 480}, 62.0f, {1, 1, 1, 1}, 3, 0, 0, 1260.0f);
    auto& rev = quote->param("reveal").f;
    rev.setKeyframe(timeFromSec(0.0), 0.0f, Interpolation::Linear);
    rev.setKeyframe(timeFromSec(1.8), 1.0f, Interpolation::Hold);
    linkNode(t.graph, accent->id(), quote->id(), 0);

    auto author = addTextNode(t.graph, "author_text", "— استوديو EffectDraft", {940, 710}, 36.0f,
                              {0.94f, 0.64f, 0.29f, 1.0f}, 2, 0, 0, 1000.0f);
    linkNode(t.graph, quote->id(), author->id(), 0);

    auto op = addFadeInOut(t.graph, "quote_fade", author->id(), 6.0, 0.4, 0.4);
    t.graph.setOutput(op->id());

    t.slots = {
        textSlot("quote", "Quote", "نص الاقتباس", "«المونتاج هو الفن الذي يجمع الصورة والصوت ليصنع الإحساس»",
                 {{"quote_text", "text"}}),
        textSlot("author", "Author", "القائل", "— استوديو EffectDraft", {{"author_text", "text"}}),
        fontSlot({{"quote_text", "font"}, {"author_text", "font"}}),
        floatSlot("font_size", "Quote Size", "حجم الاقتباس", 62.0f, 20.0f, 140.0f, {{"quote_text", "size"}}),
        colorSlot("text_color", "Quote Color", "لون النص", {1, 1, 1, 1}, {{"quote_text", "fill"}}),
        colorSlot("accent_color", "Accent Color", "لون التمييز", {0.94f, 0.64f, 0.29f, 1.0f},
                  {{"quote_bar", "color"}, {"author_text", "fill"}}),
        colorSlot("bg_color", "Card Color", "لون البطاقة", {0.07f, 0.08f, 0.11f, 0.90f}, {{"card_bg", "color"}}),
        directionSlot({{"quote_text", "direction"}, {"author_text", "direction"}}),
        durationSlot(6.0),
    };
    return t;
}

// 8. Chapter Card (فاصل فصل)
GraphicsTemplate buildChapterCard() {
    GraphicsTemplate t;
    t.id = "builtin.chapter_card";
    t.name = "Chapter Card";
    t.nameAr = "فاصل فصل";
    t.category = "Titles";
    t.description = "Numbered chapter divider with bold heading and subtle scale animation.";
    t.defaultDuration = 4.0;

    auto bg = makeNode(t.graph, "source.solid", "chapter_bg");
    bg->setColor("color", {0.05f, 0.06f, 0.09f, 1.0f});

    auto pill = addRectNode(t.graph, "num_pill", {870, 340}, {180, 96}, {0.94f, 0.64f, 0.29f, 1.0f});
    linkNode(t.graph, bg->id(), pill->id(), 0);

    auto num = addTextNode(t.graph, "chapter_num", "01", {960, 388}, 56.0f, {0.05f, 0.06f, 0.09f, 1.0f}, 4, 0, 2, 160.0f);
    linkNode(t.graph, pill->id(), num->id(), 0);

    auto heading = addTextNode(t.graph, "chapter_title", "الفصل الأول: البداية", {960, 560}, 86.0f, {1, 1, 1, 1}, 4, 0, 0,
                               1500.0f);
    linkNode(t.graph, num->id(), heading->id(), 0);

    auto rule = addRectNode(t.graph, "chapter_rule", {710, 640}, {500, 5}, {0.94f, 0.64f, 0.29f, 0.85f});
    linkNode(t.graph, heading->id(), rule->id(), 0);

    auto op = addFadeInOut(t.graph, "chapter_fade", rule->id(), 4.0, 0.45, 0.45);
    t.graph.setOutput(op->id());

    t.slots = {
        textSlot("number", "Chapter Number", "رقم الفصل", "01", {{"chapter_num", "text"}}),
        textSlot("title", "Chapter Title", "عنوان الفصل", "الفصل الأول: البداية", {{"chapter_title", "text"}}),
        fontSlot({{"chapter_num", "font"}, {"chapter_title", "font"}}),
        floatSlot("font_size", "Title Size", "حجم العنوان", 86.0f, 24.0f, 200.0f, {{"chapter_title", "size"}}),
        colorSlot("text_color", "Text Color", "لون النص", {1, 1, 1, 1}, {{"chapter_title", "fill"}}),
        colorSlot("accent_color", "Accent Color", "لون التمييز", {0.94f, 0.64f, 0.29f, 1.0f},
                  {{"num_pill", "color"}, {"chapter_rule", "color"}}),
        colorSlot("bg_color", "Background Color", "لون الخلفية", {0.05f, 0.06f, 0.09f, 1.0f}, {{"chapter_bg", "color"}}),
        directionSlot({{"chapter_title", "direction"}}),
        durationSlot(4.0),
    };
    return t;
}

// 9. Callout / Subscribe (دعوة للمتابعة)
GraphicsTemplate buildCallout() {
    GraphicsTemplate t;
    t.id = "builtin.callout";
    t.name = "Callout";
    t.nameAr = "دعوة للمتابعة";
    t.category = "Social";
    t.description = "Animated social call-to-action pill with pop-in scale keyframes.";
    t.defaultDuration = 4.5;

    auto pill = addRectNode(t.graph, "cta_bg", {560, 820}, {800, 124}, {0.10f, 0.12f, 0.18f, 0.92f});
    auto btn = addRectNode(t.graph, "cta_btn", {584, 840}, {240, 84}, {0.88f, 0.20f, 0.22f, 1.0f});
    linkNode(t.graph, pill->id(), btn->id(), 0);

    auto btnTxt = addTextNode(t.graph, "cta_button_text", "اشترك الآن", {704, 882}, 36.0f, {1, 1, 1, 1}, 4, 0, 0, 220.0f);
    linkNode(t.graph, btn->id(), btnTxt->id(), 0);

    auto handle = addTextNode(t.graph, "cta_handle", "@EffectDraft · فعّل الجرس", {1096, 882}, 38.0f, {1, 1, 1, 1}, 2, 0,
                              0, 490.0f);
    linkNode(t.graph, btnTxt->id(), handle->id(), 0);

    auto xf = makeNode(t.graph, "filter.transform", "cta_xf");
    xf->setVec2("anchor", {960, 882});
    xf->setVec2("position", {960, 882});
    auto& sc = xf->param("scale").v2;
    sc.setKeyframe(timeFromSec(0.0), {0.75f, 0.75f}, Interpolation::Bezier, Easing::easeOut());
    sc.setKeyframe(timeFromSec(0.35), {1.03f, 1.03f}, Interpolation::Linear);
    sc.setKeyframe(timeFromSec(0.5), {1.0f, 1.0f}, Interpolation::Linear);
    sc.setKeyframe(timeFromSec(4.1), {1.0f, 1.0f}, Interpolation::Bezier, Easing::easeIn());
    sc.setKeyframe(timeFromSec(4.5), {0.85f, 0.85f}, Interpolation::Hold);
    auto& op = xf->param("opacity").f;
    op.setKeyframe(timeFromSec(0.0), 0.0f, Interpolation::Linear);
    op.setKeyframe(timeFromSec(0.3), 1.0f, Interpolation::Linear);
    op.setKeyframe(timeFromSec(4.15), 1.0f, Interpolation::Linear);
    op.setKeyframe(timeFromSec(4.5), 0.0f, Interpolation::Hold);
    linkNode(t.graph, handle->id(), xf->id(), 0);
    t.graph.setOutput(xf->id());

    t.slots = {
        textSlot("action", "Button Text", "نص الزر", "اشترك الآن", {{"cta_button_text", "text"}}),
        textSlot("handle", "Channel / Handle", "اسم القناة", "@EffectDraft · فعّل الجرس", {{"cta_handle", "text"}}),
        fontSlot({{"cta_button_text", "font"}, {"cta_handle", "font"}}),
        floatSlot("font_size", "Text Size", "حجم النص", 38.0f, 18.0f, 90.0f, {{"cta_handle", "size"}}),
        colorSlot("text_color", "Text Color", "لون النص", {1, 1, 1, 1},
                  {{"cta_button_text", "fill"}, {"cta_handle", "fill"}}),
        colorSlot("accent_color", "Button Color", "لون الزر", {0.88f, 0.20f, 0.22f, 1.0f}, {{"cta_btn", "color"}}),
        colorSlot("bg_color", "Pill Color", "لون الخلفية", {0.10f, 0.12f, 0.18f, 0.92f}, {{"cta_bg", "color"}}),
        directionSlot({{"cta_button_text", "direction"}, {"cta_handle", "direction"}}),
        durationSlot(4.5),
    };
    return t;
}

// 10. Intro Opener (شاشة افتتاحية)
GraphicsTemplate buildIntroOpener() {
    GraphicsTemplate t;
    t.id = "builtin.intro_opener";
    t.name = "Intro Opener";
    t.nameAr = "شاشة افتتاحية";
    t.category = "Openers";
    t.description = "Full-frame stylized intro opener with geometric frame bars, brand title, and tagline.";
    t.defaultDuration = 6.0;

    auto bg = makeNode(t.graph, "source.solid", "opener_bg");
    bg->setColor("color", {0.04f, 0.05f, 0.08f, 1.0f});

    auto topBar = addRectNode(t.graph, "frame_top", {260, 260}, {1400, 8}, {0.94f, 0.64f, 0.29f, 1.0f});
    linkNode(t.graph, bg->id(), topBar->id(), 0);

    auto botBar = addRectNode(t.graph, "frame_bot", {260, 812}, {1400, 8}, {0.94f, 0.64f, 0.29f, 1.0f});
    linkNode(t.graph, topBar->id(), botBar->id(), 0);

    auto brand = addTextNode(t.graph, "brand_text", "EFFECTDRAFT", {960, 480}, 120.0f, {1, 1, 1, 1}, 5, 0, 0, 1500.0f);
    brand->setFloat("tracking", 8.0f);
    linkNode(t.graph, botBar->id(), brand->id(), 0);

    auto tag = addTextNode(t.graph, "tagline_text", "صناعة سينمائية احترافية — FilmDraft Pro 2027", {960, 620}, 44.0f,
                           {0.82f, 0.87f, 0.94f, 1.0f}, 2, 0, 0, 1300.0f);
    auto& rev = tag->param("reveal").f;
    rev.setKeyframe(timeFromSec(0.5), 0.0f, Interpolation::Linear);
    rev.setKeyframe(timeFromSec(2.2), 1.0f, Interpolation::Hold);
    linkNode(t.graph, brand->id(), tag->id(), 0);

    auto op = addFadeInOut(t.graph, "opener_fade", tag->id(), 6.0, 0.6, 0.6);
    t.graph.setOutput(op->id());

    t.slots = {
        textSlot("title", "Brand / Title", "العنوان الرئيسي", "EFFECTDRAFT", {{"brand_text", "text"}}),
        textSlot("tagline", "Tagline", "الشعار الوصفي", "صناعة سينمائية احترافية — FilmDraft Pro 2027",
                 {{"tagline_text", "text"}}),
        fontSlot({{"brand_text", "font"}, {"tagline_text", "font"}}),
        floatSlot("font_size", "Title Size", "حجم العنوان", 120.0f, 32.0f, 260.0f, {{"brand_text", "size"}}),
        colorSlot("text_color", "Title Color", "لون العنوان", {1, 1, 1, 1}, {{"brand_text", "fill"}}),
        colorSlot("accent_color", "Frame Color", "لون الإطار", {0.94f, 0.64f, 0.29f, 1.0f},
                  {{"frame_top", "color"}, {"frame_bot", "color"}}),
        colorSlot("bg_color", "Background Color", "لون الخلفية", {0.04f, 0.05f, 0.08f, 1.0f}, {{"opener_bg", "color"}}),
        directionSlot({{"brand_text", "direction"}, {"tagline_text", "direction"}}),
        durationSlot(6.0),
    };
    return t;
}

} // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

void scaleGraphKeyframes(NodeGraph& graph, double scale) {
    if (!(scale > 0.0) || std::abs(scale - 1.0) <= kKeyScaleEps) return;
    for (const auto& [id, node] : graph.nodes()) {
        for (const auto& [key, _] : node->params()) {
            Param& p = node->param(key);
            scaleAnimated(p.f, scale);
            scaleAnimated(p.v2, scale);
            scaleAnimated(p.c, scale);
        }
    }
}

Json GraphicsTemplate::metadataJson() const {
    Json j = Json::object();
    j["schemaVersion"] = schemaVersion;
    j["id"] = id;
    j["name"] = name;
    j["nameAr"] = nameAr;
    j["category"] = category;
    j["description"] = description;
    j["defaultDuration"] = defaultDuration;
    j["authorWidth"] = authorWidth;
    j["authorHeight"] = authorHeight;
    j["rtlReady"] = rtlReady;
    Json aj = Json::array();
    for (const auto& a : assets) {
        Json item = Json::object();
        item["id"] = a.id;
        item["kind"] = a.kind;
        item["path"] = a.path;
        aj.push(std::move(item));
    }
    j["assets"] = std::move(aj);
    Json sj = Json::array();
    for (const auto& s : slots) sj.push(slotToJson(s));
    j["slots"] = std::move(sj);
    return j;
}

Json GraphicsTemplate::toJson() const {
    Json j = metadataJson();
    j["graph"] = graph.toJson();
    return j;
}

Result<GraphicsTemplate> GraphicsTemplate::fromJson(const Json& j, const std::string& baseDir) {
    if (!j.isObject()) return makeError("graphics template must be a JSON object");
    GraphicsTemplate t;
    t.schemaVersion = static_cast<int>(j.at("schemaVersion").asInt(1));
    if (t.schemaVersion < 1 || t.schemaVersion > 1)
        return makeError("unsupported graphics template schemaVersion " + std::to_string(t.schemaVersion));
    t.id = j.at("id").asString();
    t.name = strOr(j, "name", t.id.empty() ? "Untitled Template" : t.id);
    if (t.id.empty()) t.id = t.name;
    t.nameAr = strOr(j, "nameAr", t.name);
    t.category = strOr(j, "category", "Titles");
    t.description = j.at("description").asString();
    t.defaultDuration = j.at("defaultDuration").asNumber(5.0);
    if (t.defaultDuration <= 0.05 || t.defaultDuration > 3600.0)
        return makeError("graphics template defaultDuration out of range");
    t.authorWidth = static_cast<int>(j.at("authorWidth").asInt(1920));
    t.authorHeight = static_cast<int>(j.at("authorHeight").asInt(1080));
    t.rtlReady = j.at("rtlReady").asBool(true);

    if (j.contains("assets")) {
        for (const auto& aj : j.at("assets").asArray()) {
            TemplateAsset a;
            a.id = aj.at("id").asString();
            a.kind = strOr(aj, "kind", "image");
            a.path = aj.at("path").asString();
            if (!a.path.empty() && !baseDir.empty()) {
                fs::path ap(a.path);
                if (!ap.is_absolute()) {
                    if (!isSafeRelativePath(ap))
                        return makeError("template asset path must not escape template directory: " + a.path);
                    a.path = (fs::path(baseDir) / ap).lexically_normal().string();
                }
            }
            t.assets.push_back(std::move(a));
        }
    }

    if (j.contains("slots")) {
        for (const auto& sj : j.at("slots").asArray()) {
            auto s = slotFromJson(sj);
            if (!s) return s.error();
            t.slots.push_back(std::move(s.value()));
        }
    }

    if (!j.contains("graph") || !j.at("graph").isObject())
        return makeError("graphics template missing 'graph' object");
    auto g = NodeGraph::fromJson(j.at("graph"));
    if (!g) return g.error();
    t.graph = std::move(g.value());
    return t;
}

Result<GraphicsTemplate> GraphicsTemplate::loadFromFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return makeError("cannot open template file: " + path);
    std::ostringstream ss;
    ss << in.rdbuf();
    auto j = Json::parse(ss.str());
    if (!j) return j.error();
    std::string baseDir = fs::path(path).parent_path().string();
    return fromJson(j.value(), baseDir);
}

Result<void> GraphicsTemplate::saveToFile(const std::string& path) const {
    if (path.empty()) return makeError("template save path is empty");
    std::error_code ec;
    fs::path p(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    fs::path tmp = p;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return makeError("cannot write template file: " + path);
        out << toJson().dump(2);
        out.flush();
        if (!out.good()) return makeError("failed writing template file: " + path);
    }
    fs::rename(tmp, p, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return makeError("cannot commit template file: " + path);
    }
    return {};
}

namespace {
void scaleVec2Param(AnimatedProperty<Vec2>& prop, float sx, float sy) {
    Vec2 v = prop.staticValue();
    prop.set({v.x * sx, v.y * sy});
    if (prop.isAnimated()) {
        auto ks = prop.keyframes();
        prop.clearKeyframes();
        for (const auto& k : ks) prop.setKeyframe(k.time, {k.value.x * sx, k.value.y * sy}, k.interp, k.easing);
    }
}

void scaleFloatParam(AnimatedProperty<float>& prop, float s) {
    prop.set(prop.staticValue() * s);
    if (prop.isAnimated()) {
        auto ks = prop.keyframes();
        prop.clearKeyframes();
        for (const auto& k : ks) prop.setKeyframe(k.time, k.value * s, k.interp, k.easing);
    }
}

void scaleGraphResolution(NodeGraph& graph, float sx, float sy) {
    if (std::abs(sx - 1.0f) < 1e-4f && std::abs(sy - 1.0f) < 1e-4f) return;
    const float su = std::min(sx, sy);
    for (const auto& [id, node] : graph.nodes()) {
        for (const auto& [key, _] : node->params()) {
            Param& p = node->param(key);
            if (p.type == Param::Type::Vec2 &&
                (key == "position" || key == "size" || key == "center" || key == "anchor" || key == "shadow_offset")) {
                scaleVec2Param(p.v2, sx, sy);
            } else if (p.type == Param::Type::Float &&
                       (key == "size" || key == "radius" || key == "max_width" || key == "stroke_width" ||
                        key == "shadow_blur" || key == "tracking")) {
                scaleFloatParam(p.f, key == "max_width" ? sx : su);
            }
        }
    }
}
} // namespace

Result<GraphicsTemplate::Instance> GraphicsTemplate::instantiate(const Json& overrides, double requestedDuration,
                                                                 int targetWidth, int targetHeight) const {
    auto g = NodeGraph::fromJson(graph.toJson());
    if (!g) return g.error();
    Instance inst;
    inst.graph = std::make_shared<NodeGraph>(std::move(g.value()));
    inst.duration = defaultDuration;

    Json state = Json::object();
    state["id"] = id;
    state["name"] = name;
    state["nameAr"] = nameAr;
    state["duration"] = defaultDuration;
    Json sj = Json::array();
    Json vals = Json::object();
    for (const auto& s : slots) {
        sj.push(slotToJson(s));
        vals[s.id] = s.defaultValue;
    }
    state["slots"] = std::move(sj);
    state["values"] = std::move(vals);

    if (requestedDuration > 0.0) {
        Json durOv = Json::object();
        durOv["duration"] = requestedDuration;
        Time d = timeFromSec(inst.duration);
        auto r = applyTemplateSlots(*inst.graph, state, durOv, &d);
        if (!r) return r.error();
        inst.duration = d.toDouble();
    }
    if (overrides.isObject() && !overrides.asObject().empty()) {
        Time d = timeFromSec(inst.duration);
        auto r = applyTemplateSlots(*inst.graph, state, overrides, &d);
        if (!r) return r.error();
        inst.duration = d.toDouble();
    }
    if (targetWidth > 0 && targetHeight > 0 && authorWidth > 0 && authorHeight > 0) {
        scaleGraphResolution(*inst.graph, static_cast<float>(targetWidth) / static_cast<float>(authorWidth),
                             static_cast<float>(targetHeight) / static_cast<float>(authorHeight));
    }
    inst.state = std::move(state);
    return inst;
}

const std::vector<GraphicsTemplate>& builtinGraphicsTemplates() {
    static const std::vector<GraphicsTemplate> kCatalog = [] {
        std::vector<GraphicsTemplate> v;
        v.reserve(10);
        v.push_back(buildLowerThird());
        v.push_back(buildMainTitle());
        v.push_back(buildEndCredits());
        v.push_back(buildCaption());
        v.push_back(buildNameBadge());
        v.push_back(buildNewsTicker());
        v.push_back(buildQuoteCard());
        v.push_back(buildChapterCard());
        v.push_back(buildCallout());
        v.push_back(buildIntroOpener());
        return v;
    }();
    return kCatalog;
}

const GraphicsTemplate* findBuiltinGraphicsTemplate(const std::string& id) {
    for (const auto& t : builtinGraphicsTemplates()) {
        if (t.id == id) return &t;
    }
    return nullptr;
}

Result<GraphicsTemplate> resolveGraphicsTemplate(const std::string& idOrJsonOrPath) {
    if (idOrJsonOrPath.empty()) return makeError("template identifier is empty");
    if (const auto* b = findBuiltinGraphicsTemplate(idOrJsonOrPath)) {
        auto copy = GraphicsTemplate::fromJson(b->toJson());
        return copy;
    }
    // Check if raw JSON object
    size_t first = idOrJsonOrPath.find_first_not_of(" \t\r\n");
    if (first != std::string::npos && idOrJsonOrPath[first] == '{') {
        auto j = Json::parse(idOrJsonOrPath);
        if (!j) return j.error();
        return GraphicsTemplate::fromJson(j.value());
    }
    // Otherwise try loading from disk
    if (fs::exists(idOrJsonOrPath)) return GraphicsTemplate::loadFromFile(idOrJsonOrPath);
    return makeError("unknown graphics template: '" + idOrJsonOrPath + "'");
}

Result<void> applyTemplateSlots(NodeGraph& graph, Json& templateState, const Json& overrides, Time* clipDuration) {
    if (!templateState.isObject()) return makeError("clip has no graphics template state");
    if (!overrides.isObject()) return makeError("slot overrides must be a JSON object");

    std::vector<TemplateSlot> slots;
    for (const auto& sj : templateState.at("slots").asArray()) {
        auto s = slotFromJson(sj);
        if (!s) return s.error();
        slots.push_back(std::move(s.value()));
    }

    double curDur = templateState.at("duration").asNumber(clipDuration ? clipDuration->toDouble() : 5.0);
    if (!templateState.contains("values") || !templateState.at("values").isObject())
        templateState["values"] = Json::object();

    for (const auto& [slotId, val] : overrides.asObject()) {
        auto it = std::find_if(slots.begin(), slots.end(), [&](const TemplateSlot& s) { return s.id == slotId; });
        if (it == slots.end()) {
            // Allow setting "duration" even if a custom template did not declare an explicit duration slot.
            if (slotId == "duration") {
                TemplateSlot dur = durationSlot(curDur);
                auto r = applyOneSlot(graph, dur, val, &curDur, clipDuration);
                if (!r) return r.error();
                templateState["duration"] = curDur;
                templateState["values"][slotId] = val;
                continue;
            }
            return makeError("unknown template slot '" + slotId + "'");
        }
        auto r = applyOneSlot(graph, *it, val, &curDur, clipDuration);
        if (!r) return r.error();
        templateState["values"][slotId] = val;
        if (it->type == "duration") templateState["duration"] = curDur;
    }
    return {};
}

} // namespace qd
