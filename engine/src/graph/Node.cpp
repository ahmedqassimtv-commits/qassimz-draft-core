#include "qd/graph/Node.h"

#include "qd/gpu/Gpu.h"

#include "qd/core/Log.h"

namespace qd {

void registerBuiltinNodes(NodeRegistry& reg);  // BuiltinNodes.cpp
void registerVideoEffects(NodeRegistry& reg);  // effects/VideoEffects.cpp
void registerVideoEffectsBatch2(NodeRegistry& reg);  // effects/VideoEffectsBatch2.cpp
void registerTransitions(NodeRegistry& reg);   // effects/Transitions.cpp
void registerGraphicShapes(NodeRegistry& reg);  // effects/GraphicShapes.cpp
void registerSceneTransitions(NodeRegistry& reg);  // effects/SceneTransitions.cpp
void registerTextTransitions(NodeRegistry& reg);   // effects/TextTransitions.cpp
void registerPictureEffects(NodeRegistry& reg);  // effects/PictureEffects.cpp
void registerContractEffects(NodeRegistry& reg);  // effects/ContractEffects.cpp
void registerTextColorEffects(NodeRegistry& reg);  // effects/TextColorFx.cpp

Node::Node(std::string typeName, int inputCount)
    : m_type(std::move(typeName)), m_name(m_type), m_inputCount(inputCount) {}

Param& Node::param(const std::string& key) { return m_params[key]; }

const Param* Node::findParam(const std::string& key) const {
    auto it = m_params.find(key);
    return it == m_params.end() ? nullptr : &it->second;
}

float Node::getFloat(const std::string& key, Time t) const {
    const Param* p = findParam(key);
    return p ? p->f.valueAt(t) : 0.0f;
}
Vec2 Node::getVec2(const std::string& key, Time t) const {
    const Param* p = findParam(key);
    return p ? p->v2.valueAt(t) : Vec2{};
}
Color Node::getColor(const std::string& key, Time t) const {
    const Param* p = findParam(key);
    return p ? p->c.valueAt(t) : Color{};
}

// A setting by its key; a new one takes the next place in the order they are declared in.
Param& Node::declared(const std::string& key) {
    Param& p = m_params[key];
    if (p.order == 0) p.order = static_cast<int>(m_params.size());
    return p;
}

Param& Node::addFloat(const std::string& key, std::string label, float def, float mn, float mx) {
    Param& p = declared(key);
    p.type = Param::Type::Float; p.label = std::move(label); p.f.set(def); p.minValue = mn; p.maxValue = mx;
    return p;
}
Param& Node::addVec2(const std::string& key, std::string label, Vec2 def) {
    Param& p = declared(key);
    p.type = Param::Type::Vec2; p.label = std::move(label); p.v2.set(def);
    return p;
}
Param& Node::addColor(const std::string& key, std::string label, Color def) {
    Param& p = declared(key);
    p.type = Param::Type::Color; p.label = std::move(label); p.c.set(def);
    return p;
}
Param& Node::addChoice(const std::string& key, std::string label, std::vector<std::string> choices, int def) {
    Param& p = declared(key);
    p.type = Param::Type::Choice; p.label = std::move(label); p.choices = std::move(choices);
    p.f.set(static_cast<float>(def)); p.minValue = 0; p.maxValue = static_cast<float>(p.choices.size() - 1);
    return p;
}
Param& Node::addBool(const std::string& key, std::string label, bool def) {
    Param& p = declared(key);
    p.type = Param::Type::Bool; p.label = std::move(label); p.f.set(def ? 1.f : 0.f);
    return p;
}

Param& Node::addString(const std::string& key, std::string label, std::string def) {
    Param& p = declared(key);
    p.type = Param::Type::String; p.label = std::move(label); p.s = std::move(def);
    return p;
}

std::string Node::getString(const std::string& key) const {
    const Param* p = findParam(key);
    return p ? p->s : std::string();
}

Json Node::toJson() const {
    Json j = Json::object();
    j["id"] = Json(m_id);
    j["type"] = m_type;
    j["name"] = m_name;
    j["enabled"] = m_enabled;
    Json params = Json::object();
    for (const auto& [key, p] : m_params) {
        switch (p.type) {
            case Param::Type::Vec2: params[key] = p.v2.toJson(); break;
            case Param::Type::Color: params[key] = p.c.toJson(); break;
            case Param::Type::String: params[key] = p.s; break;
            default: params[key] = p.f.toJson(); break;
        }
    }
    j["params"] = std::move(params);
    if (!m_masks.empty()) {
        Json list = Json::array();
        for (const auto& m : m_masks) list.push(m.toJson());
        j["masks"] = std::move(list);
    }
    return j;
}

void Node::paramsFromJson(const Json& j) {
    if (j.contains("id")) m_id = j.at("id").asU64(m_id);
    if (j.contains("name")) m_name = j.at("name").asString();
    m_enabled = j.at("enabled").asBool(true);
    m_masks.clear();
    for (const auto& m : j.at("masks").asArray()) m_masks.push_back(mask::Mask::fromJson(m));
    for (const auto& [key, pj] : j.at("params").asObject()) {
        auto it = m_params.find(key);
        if (it == m_params.end()) {
            QD_WARN("node {}: unknown param '{}' ignored", m_type, key);
            continue;
        }
        Param& p = it->second;
        switch (p.type) {
            case Param::Type::Vec2: p.v2.fromJson(pj); break;
            case Param::Type::Color: p.c.fromJson(pj); break;
            case Param::Type::String: p.s = pj.asString(); break;
            default: p.f.fromJson(pj); break;
        }
    }
}

namespace {
// Where the picture starts inside `w` x `h`, when an effect before this one let it grow past its edges.
Vec2 grown(const RenderContext& ctx, int w, int h) { return {float(w - ctx.outWidth()) / 2, float(h - ctx.outHeight()) / 2}; }
}  // namespace

bool plays(const Node& fx) { return fx.enabled() && (fx.typeName() != kOpacityMask || mask::any(fx.masks())); }

ImagePtr runMasked(Node& fx, const RenderContext& ctx, const ConstImagePtr& in) {
    ConstImagePtr one[1] = {in};
    if (!in || !mask::any(fx.masks())) return fx.process(ctx, one);
    RenderContext same = ctx;
    same.maxGrow = 0;  // before and after are laid over each other
    const ImagePtr out = fx.process(same, one);
    if (!out || out->width() != in->width() || out->height() != in->height()) return out;
    if (fx.typeName() == kOpacityMask) return mask::apply(fx.masks(), ctx.time, ctx.quality, *out, *in, grown(ctx, in->width(), in->height()));
    return mask::apply(fx.masks(), ctx.time, ctx.quality, *in, *out, grown(ctx, in->width(), in->height()));
}

gpu::TexturePtr runMaskedGpu(gpu::Device& dev, Node& fx, const RenderContext& ctx, gpu::Texture& in, gpu::Texture* extra) {
    if (!fx.supportsGpu()) return nullptr;
    gpu::Texture* all[2] = {&in, extra};
    const std::span<gpu::Texture* const> given(all, extra ? 2 : 1);
    if (!mask::any(fx.masks())) return fx.processGpu(dev, ctx, given);
    RenderContext same = ctx;
    same.maxGrow = 0;
    auto out = fx.processGpu(dev, same, given);
    if (!out || out->width() != in.width() || out->height() != in.height()) return out;
    if (fx.typeName() == kOpacityMask) return mask::apply(dev, fx.masks(), ctx.time, ctx.quality, *out, in, grown(ctx, in.width(), in.height()));
    return mask::apply(dev, fx.masks(), ctx.time, ctx.quality, in, *out, grown(ctx, in.width(), in.height()));
}

NodeRegistry& NodeRegistry::instance() {
    static NodeRegistry reg;
    return reg;
}

NodeRegistry::NodeRegistry() {
    registerBuiltinNodes(*this);
    registerVideoEffects(*this);
    registerVideoEffectsBatch2(*this);
    registerTransitions(*this);
    registerSceneTransitions(*this);
    registerTextTransitions(*this);
    registerGraphicShapes(*this);
    registerPictureEffects(*this);
    registerContractEffects(*this);
    registerTextColorEffects(*this);
}

void NodeRegistry::add(std::string type, std::string displayName, std::string category, Factory f,
                       std::string adobeMatch, std::string kind) {
    m_entries.push_back({std::move(type), std::move(displayName), std::move(category), std::move(f),
                         std::move(adobeMatch), std::move(kind)});
}

std::string NodeRegistry::typeForAdobe(const std::string& adobeName) const {
    for (const auto& e : m_entries)
        if (!e.adobeMatch.empty() && e.adobeMatch == adobeName) return e.type;
    return {};
}

NodePtr NodeRegistry::create(const std::string& type) const {
    for (const auto& e : m_entries)
        if (e.type == type) return e.factory();
    QD_ERROR("unknown node type '{}'", type);
    return nullptr;
}

NodePtr nodeFromJson(const Json& j) {
    NodePtr n = NodeRegistry::instance().create(j.at("type").asString());
    if (n) n->paramsFromJson(j);
    return n;
}

} // namespace qd
