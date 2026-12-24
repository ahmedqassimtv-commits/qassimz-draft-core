// Draft Core engine - third-party plugins (stage 7 of the qassimz-core merge).
#include "qd/core/Loading.h"
#include "qd/plugins/Plugins.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>
#include <span>

#include "qcore/plugin/aex/module.hpp"
#include "qcore/plugin/api.h"
#include "qcore/plugin/registry.hpp"
#include "qd/core/Json.h"
#include "qd/core/Log.h"
#include "qd/graph/Node.h"

namespace qd::plugins {
namespace {

namespace qp = qcore::plugin;

// v1 frames are 16-bit RGBA, straight alpha, BT.709 transfer (the space the plugin ABI states for v1 frames).
float encode709(float linear) {
    if (!(linear > 0.0f)) return 0.0f;
    if (linear < 0.018f) return 4.5f * linear;
    return 1.099f * std::pow(linear, 0.45f) - 0.099f;
}
float decode709(float encoded) {
    if (!(encoded > 0.0f)) return 0.0f;
    if (encoded < 0.081f) return encoded / 4.5f;
    return std::pow((encoded + 0.099f) / 1.099f, 1.0f / 0.45f);
}

void put16(std::uint8_t* p, float v) {
    const auto u = static_cast<std::uint16_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 65535.0f));
    p[0] = static_cast<std::uint8_t>(u & 0xFF);
    p[1] = static_cast<std::uint8_t>(u >> 8);
}
float get16(const std::uint8_t* p) {
    return static_cast<float>(static_cast<std::uint16_t>(p[0] | (p[1] << 8))) / 65535.0f;
}

struct ParamDef {
    std::string key, label;
    double min = 0, max = 1, def = 0;
};

// Blocks a plugin obtains through the host allocator during one render; all are freed when the render ends.
struct Blocks {
    std::vector<std::pair<void*, std::size_t>> live;
    static void* alloc(void* user, std::size_t bytes) {
        auto* self = static_cast<Blocks*>(user);
        void* p = bytes ? std::malloc(bytes) : nullptr;
        if (p) self->live.emplace_back(p, bytes);
        return p;
    }
    static void release(void* user, void* block) {
        auto* self = static_cast<Blocks*>(user);
        auto it = std::ranges::find(self->live, block, &std::pair<void*, std::size_t>::first);
        if (it == self->live.end()) return;  // not ours: never free what we did not hand out
        std::free(it->first);
        self->live.erase(it);
    }
    std::size_t sizeOf(const void* block) const {
        for (const auto& [p, n] : live)
            if (p == block) return n;
        return 0;
    }
    ~Blocks() {
        for (const auto& [p, n] : live) std::free(p);
    }
};

class PluginFx final : public Node {
public:
    PluginFx(std::string type, const qcore_plugin_effect_v1* fx, std::shared_ptr<const std::vector<ParamDef>> defs)
        : Node(std::move(type), 1), m_fx(fx), m_defs(std::move(defs)) {
        for (const ParamDef& d : *m_defs)
            addFloat(d.key, d.label, static_cast<float>(d.def), static_cast<float>(d.min), static_cast<float>(d.max));
    }

    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Image& src = *in[0];
        const int w = src.width(), h = src.height();
        if (w <= 0 || h <= 0) return std::make_shared<Image>(src);
        const std::size_t stride = static_cast<std::size_t>(w) * 8;
        std::vector<std::uint8_t> frame(stride * static_cast<std::size_t>(h));
        for (int y = 0; y < h; ++y) {
            const float* p = src.row(y);
            std::uint8_t* d = frame.data() + static_cast<std::size_t>(y) * stride;
            for (int x = 0; x < w; ++x, p += 4, d += 8) {
                const float a = std::clamp(p[3], 0.0f, 1.0f);
                for (int c = 0; c < 3; ++c) put16(d + 2 * c, a > 0 ? encode709(std::min(1.0f, p[c] / a)) : 0.0f);
                put16(d + 6, a);
            }
        }
        qcore_plugin_frame_desc fin{static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h),
                                    static_cast<std::uint32_t>(stride), QCORE_PLUGIN_FORMAT_RGBA16, frame.data(),
                                    frame.size()};
        qcore_plugin_frame_desc fout{};
        Blocks blocks;
        const qcore_plugin_allocator_v1 allocator{sizeof(qcore_plugin_allocator_v1), &blocks, &Blocks::alloc,
                                                  &Blocks::release};
        std::vector<double> values;
        values.reserve(m_defs->size());
        for (const ParamDef& d : *m_defs) values.push_back(getFloat(d.key, ctx.time));
        const std::int32_t rc =
            m_fx->render(&allocator, &fin, &fout, values.data(), static_cast<std::uint32_t>(values.size()));
        // Everything the plugin hands back is checked before one byte of it is read.
        const std::size_t outBlock = blocks.sizeOf(fout.data);
        const bool sane = rc == QCORE_PLUGIN_OK && fout.width == fin.width && fout.height == fin.height &&
                          fout.format == QCORE_PLUGIN_FORMAT_RGBA16 && fout.stride >= stride && fout.data &&
                          outBlock >= fout.data_bytes &&
                          fout.data_bytes >= static_cast<std::size_t>(fout.stride) * static_cast<std::size_t>(h - 1) + stride;
        if (!sane) {
            QD_WARN("plugin effect {}: render failed or returned an invalid frame (code {}); passing the input through",
                    typeName(), rc);
            return std::make_shared<Image>(src);
        }
        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        for (int y = 0; y < h; ++y) {
            const std::uint8_t* s = fout.data + static_cast<std::size_t>(y) * fout.stride;
            float* p = out->row(y);
            for (int x = 0; x < w; ++x, s += 8, p += 4) {
                const float a = get16(s + 6);
                for (int c = 0; c < 3; ++c) p[c] = decode709(get16(s + 2 * c)) * a;
                p[3] = a;
            }
        }
        return out;
    }

private:
    const qcore_plugin_effect_v1* m_fx;
    std::shared_ptr<const std::vector<ParamDef>> m_defs;
};

std::shared_ptr<const std::vector<ParamDef>> describeParams(const qcore_plugin_effect_v1& fx) {
    auto defs = std::make_shared<std::vector<ParamDef>>();
    std::uint32_t count = 0;
    const std::int32_t first = fx.describe(nullptr, &count);
    if (first != QCORE_PLUGIN_OK && first != QCORE_PLUGIN_ERR_BUFFER_TOO_SMALL) return defs;
    constexpr std::uint32_t kMaxParams = 256;
    if (count == 0 || count > kMaxParams) return defs;
    std::vector<qcore_plugin_param_def> raw(count);
    std::uint32_t got = count;
    if (fx.describe(raw.data(), &got) != QCORE_PLUGIN_OK || got > count) return defs;
    for (std::uint32_t i = 0; i < got; ++i) {
        const auto& r = raw[i];
        ParamDef d;
        d.key = "p" + std::to_string(r.id);
        d.label = r.name ? std::string(r.name) : d.key;
        if (r.units && *r.units) d.label += " (" + std::string(r.units) + ")";
        const bool ordered = std::isfinite(r.min_value) && std::isfinite(r.max_value) && r.min_value <= r.max_value;
        d.min = ordered ? r.min_value : 0.0;
        d.max = ordered ? r.max_value : 1.0;
        d.def = std::isfinite(r.default_value) ? std::clamp(r.default_value, d.min, d.max) : d.min;
        defs->push_back(std::move(d));
    }
    return defs;
}

struct Host {
    std::mutex mutex;
    qp::plugin_registry registry;  // holds the loaded modules: never destroyed
    std::set<std::string> scannedDirs;
    std::vector<PluginInfo> infos;
    std::vector<Refusal> refused;
    std::size_t recordsSeen = 0, refusalsSeen = 0;
};

Host& host() {
    static Host* h = new Host();  // deliberately never freed: effect nodes point into its modules until exit
    return *h;
}

} // namespace

Result<void> scan(const std::string& directory) {
    Host& h = host();
    std::lock_guard lock(h.mutex);
    std::error_code ec;
    const std::filesystem::path dir(std::u8string(directory.begin(), directory.end()));
    const auto canonical = std::filesystem::weakly_canonical(dir, ec);
    const std::string key = (ec ? dir : canonical).generic_string();
    if (!h.scannedDirs.insert(key).second) return {};
    if (auto r = h.registry.discover(dir); !r.has_value())
        return makeError("plugin scan of " + directory + " failed: " + r.error().message);
    const auto& records = h.registry.records();
    for (std::size_t i = h.recordsSeen; i < records.size(); ++i) {
        const qp::load_record& rec = records[i];
        loading(rec.name.empty() ? rec.id : rec.name);
        PluginInfo info{rec.id, rec.name, rec.version, rec.path, rec.file_hash, {}, {}, rec.builtin};
        if (const qcore_plugin_effect_v1* fx = h.registry.effect(rec.id)) {
            auto defs = describeParams(*fx);
            info.nodeType = "plugin." + rec.id;
            for (const auto& d : *defs) info.parameters.push_back(d.label);
            const std::string type = info.nodeType;
            NodeRegistry::instance().add(type, rec.name.empty() ? rec.id : rec.name, "Plugins",
                                         [type, fx, defs] { return std::make_shared<PluginFx>(type, fx, defs); });
            QD_INFO("plugin effect {} {} ({}) registered as {}", rec.id, rec.version, rec.path, type);
        }
        h.infos.push_back(std::move(info));
    }
    h.recordsSeen = records.size();
    const auto& refusals = h.registry.refusals();
    for (std::size_t i = h.refusalsSeen; i < refusals.size(); ++i) {
        h.refused.push_back({refusals[i].path, refusals[i].error.message});
        QD_WARN("plugin refused: {}: {}", refusals[i].path, refusals[i].error.message);
    }
    h.refusalsSeen = refusals.size();
    return {};
}

std::vector<PluginInfo> loaded() {
    std::lock_guard lock(host().mutex);
    return host().infos;
}

std::vector<Refusal> refusals() {
    std::lock_guard lock(host().mutex);
    return host().refused;
}

std::string statusJson() {
    Json j = Json::object();
    Json list = Json::array();
    for (const PluginInfo& p : loaded()) {
        Json o = Json::object();
        o["id"] = p.id;
        o["name"] = p.name;
        o["version"] = p.version;
        o["path"] = p.path;
        o["sha256"] = p.fileHash;
        o["nodeType"] = p.nodeType;
        o["builtin"] = p.builtin;
        Json params = Json::array();
        for (const auto& n : p.parameters) params.push(Json(n));
        o["parameters"] = std::move(params);
        list.push(std::move(o));
    }
    Json refused = Json::array();
    for (const Refusal& r : refusals()) {
        Json o = Json::object();
        o["path"] = r.path;
        o["reason"] = r.reason;
        refused.push(std::move(o));
    }
    j["plugins"] = std::move(list);
    j["refused"] = std::move(refused);
    return j.dump(0);
}

Result<std::string> describeAdobeEffect(const std::string& path) {
    auto d = qp::aex::describe_file(path);
    if (!d.has_value()) return makeError("not a readable Adobe effect module: " + d.error().message);
    const auto& m = d.value();
    Json j = Json::object();
    j["path"] = m.path;
    j["name"] = m.effect_name;
    j["category"] = m.effect_category;
    j["family"] = std::string(qp::aex::to_string(m.family));
    j["is64bit"] = m.is_64_bit;
    Json params = Json::array();
    for (const auto& p : m.parameters) {
        Json o = Json::object();
        o["name"] = p.name;
        o["type"] = p.type;
        params.push(std::move(o));
    }
    j["parameters"] = std::move(params);
    j["parametersNote"] = m.parameters_note;
    Json version = Json::object();
    for (const auto& [k, v] : m.version_strings) version[k] = v;
    j["version"] = std::move(version);
    j["runs"] = false;  // described from the file only; Adobe modules are never loaded
    return j.dump(0);
}

} // namespace qd::plugins
