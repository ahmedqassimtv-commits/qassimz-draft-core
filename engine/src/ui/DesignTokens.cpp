// Draft Core engine (EffectDraft Space) - design tokens: reads the built-in md_tokens.json and resolves references.
#include "qd/ui/DesignTokens.h"

#include <functional>
#include <map>
#include <mutex>

namespace qd::ui {

// Generated at configure time from ui/tokens/md_tokens.json (see CMakeLists.txt).
extern const unsigned char kDesignTokensData[];
extern const unsigned long kDesignTokensSize;

namespace {

const Json& parsedTokens() {
    static Json j = [] {
        auto r = Json::parse(tokensSource());
        return r ? r.value() : Json::object();
    }();
    return j;
}

// Metric sections shared by every theme. "other" is left out: it holds colours already resolved for one theme.
const char* const kMetricSections[] = {"typography", "sizing", "spacing", "radii", "borders", "opacity"};

} // namespace

const std::string& tokensSource() {
    static const std::string s(reinterpret_cast<const char*>(kDesignTokensData), kDesignTokensSize);
    return s;
}

std::vector<std::string> tokenThemes() {
    std::vector<std::string> out;
    const Json& j = parsedTokens();
    if (j.contains("themes"))
        for (const auto& [name, v] : j.at("themes").asObject()) out.push_back(name);
    return out;
}

Result<Json> resolvedTokens(const std::string& theme) {
    static std::mutex m;
    static std::map<std::string, Json> cache;
    std::lock_guard lock(m);
    if (auto it = cache.find(theme); it != cache.end()) return it->second;

    const Json& j = parsedTokens();
    if (!j.contains("themes") || !j.at("themes").contains(theme)) return makeError("no design theme named " + theme);

    // raw = metrics, then the theme's colours on top
    std::map<std::string, Json> raw;
    if (j.contains("metrics"))
        for (const char* sec : kMetricSections)
            if (j.at("metrics").contains(sec))
                for (const auto& [k, v] : j.at("metrics").at(sec).asObject()) raw[k] = v;
    for (const auto& [k, v] : j.at("themes").at(theme).asObject()) raw[k] = v;

    // resolve "{name}" references (a whole value is one reference), guarding against loops
    std::function<Json(const Json&, int)> resolve = [&](const Json& v, int depth) -> Json {
        if (depth > 16) return v;
        if (v.isString()) {
            const std::string& s = v.asString();
            if (s.size() > 2 && s.front() == '{' && s.back() == '}') {
                auto it = raw.find(s.substr(1, s.size() - 2));
                return it == raw.end() ? v : resolve(it->second, depth + 1);
            }
            return v;
        }
        if (v.isObject()) {
            Json o = Json::object();
            for (const auto& [k, x] : v.asObject()) o[k] = resolve(x, depth + 1);
            return o;
        }
        return v;
    };
    Json out = Json::object();
    for (const auto& [k, v] : raw) out[k] = resolve(v, 0);
    out["theme"] = theme;
    cache[theme] = out;
    return out;
}

} // namespace qd::ui
