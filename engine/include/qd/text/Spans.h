// Draft Core engine (EffectDraft) - words inside a text that look different from the rest, as a setting keeps them: a JSON list
// of {"from", "to", and what differs}. Letters are counted as code points, '\n' among them and '\r' not. Header only: the
// interface reads and writes it too.
#pragma once
#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "qd/core/Json.h"

namespace qd::text {

struct Look {
    std::size_t from = 0, to = 0;
    Json is = Json::object();  // "font", "weight", "italic", "size", "fill", "baseline", "underline", "strikethrough": only what differs
};

inline std::vector<Look> looksFrom(const std::string& written) {
    std::vector<Look> out;
    if (written.empty()) return out;
    const auto all = Json::parse(written);
    if (!all || !all.value().isArray()) return out;
    for (const Json& j : all.value().asArray()) {
        if (!j.isObject()) continue;
        Look l{std::size_t(std::max(0.0, j.at("from").asNumber(0))), std::size_t(std::max(0.0, j.at("to").asNumber(0))), Json::object()};
        for (const auto& [key, value] : j.asObject())
            if (key != "from" && key != "to") l.is[key] = value;
        if (l.to > l.from && !l.is.asObject().empty()) out.push_back(std::move(l));
    }
    return out;
}

inline std::string lookText(std::vector<Look> all) {
    // Neighbours that look the same are one.
    std::erase_if(all, [](const Look& l) { return l.to <= l.from || l.is.asObject().empty(); });
    std::ranges::stable_sort(all, {}, &Look::from);
    std::vector<Look> out;
    for (Look& l : all) {
        if (!out.empty() && out.back().to == l.from && out.back().is.dump(0) == l.is.dump(0)) out.back().to = l.to;
        else out.push_back(std::move(l));
    }
    if (out.empty()) return {};
    Json list = Json::array();
    for (const Look& l : out) {
        Json j = l.is;
        j["from"] = double(l.from), j["to"] = double(l.to);
        list.push(std::move(j));
    }
    return list.dump(0);
}

// `key` of the letters [from, to) becomes `value`; null: as the rest of the text again.
inline std::string lookSet(const std::string& written, std::size_t from, std::size_t to, const std::string& key, const Json& value) {
    std::vector<Look> out;
    std::vector<std::pair<std::size_t, std::size_t>> bare{{from, to}};  // letters of it that had no look yet
    const auto put = [&](Look l) {
        if (value.isNull()) {
            Json less = Json::object();
            for (const auto& [k, v] : l.is.asObject())
                if (k != key) less[k] = v;
            l.is = std::move(less);
        } else l.is[key] = value;
        out.push_back(std::move(l));
    };
    for (const Look& l : looksFrom(written)) {
        const std::size_t a = std::max(l.from, from), b = std::min(l.to, to);
        if (a >= b) {
            out.push_back(l);
            continue;
        }
        if (l.from < a) out.push_back({l.from, a, l.is});
        put({a, b, l.is});
        if (b < l.to) out.push_back({b, l.to, l.is});
        std::vector<std::pair<std::size_t, std::size_t>> left;
        for (const auto& [x, y] : bare) {
            if (x < std::min(y, a)) left.emplace_back(x, std::min(y, a));
            if (std::max(x, b) < y) left.emplace_back(std::max(x, b), y);
        }
        bare = std::move(left);
    }
    if (!value.isNull())
        for (const auto& [x, y] : bare) put({x, y, Json::object()});
    return lookText(std::move(out));
}

// What the letter `at` has for `key`; null when it is as the rest.
inline Json lookAt(const std::string& written, std::size_t at, const std::string& key) {
    for (const Look& l : looksFrom(written))
        if (at >= l.from && at < l.to && l.is.contains(key)) return l.is.at(key);
    return {};
}
}  // namespace qd::text
