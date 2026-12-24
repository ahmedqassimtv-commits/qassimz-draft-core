#pragma once
// Draft Core engine (EffectDraft Suite) - minimal dependency-free JSON value, parser and writer (for project files).
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "qd/core/Result.h"

namespace qd {

class Json {
public:
    using Array = std::vector<Json>;
    using Object = std::map<std::string, Json>;

    Json() : m_v(nullptr) {}
    Json(std::nullptr_t) : m_v(nullptr) {}
    Json(bool b) : m_v(b) {}
    Json(int v) : m_v(static_cast<double>(v)) {}
    Json(int64_t v) : m_v(static_cast<double>(v)) {}
    Json(uint64_t v) : m_v(std::to_string(v)) {} // ids: stored as string to keep 64-bit precision
    Json(double v) : m_v(v) {}
    Json(float v) : m_v(static_cast<double>(v)) {}
    Json(const char* s) : m_v(std::string(s)) {}
    Json(std::string s) : m_v(std::move(s)) {}
    Json(Array a) : m_v(std::move(a)) {}
    Json(Object o) : m_v(std::move(o)) {}

    static Json array() { return Json(Array{}); }
    static Json object() { return Json(Object{}); }

    bool isNull() const { return std::holds_alternative<std::nullptr_t>(m_v); }
    bool isBool() const { return std::holds_alternative<bool>(m_v); }
    bool isNumber() const { return std::holds_alternative<double>(m_v); }
    bool isString() const { return std::holds_alternative<std::string>(m_v); }
    bool isArray() const { return std::holds_alternative<Array>(m_v); }
    bool isObject() const { return std::holds_alternative<Object>(m_v); }

    bool asBool(bool def = false) const { return isBool() ? std::get<bool>(m_v) : def; }
    double asNumber(double def = 0) const { return isNumber() ? std::get<double>(m_v) : def; }
    int64_t asInt(int64_t def = 0) const { return isNumber() ? static_cast<int64_t>(std::get<double>(m_v)) : def; }
    uint64_t asU64(uint64_t def = 0) const;
    // A part of a value that is about to go is handed over, not referred to: `for (auto& x : parse(s).at("k").asArray())`
    // would otherwise loop over what is no longer there.
    const std::string& asString() const&;
    const Array& asArray() const&;
    const Object& asObject() const&;
    Array& asArray() &;
    Object& asObject() &;
    std::string asString() && { return std::as_const(*this).asString(); }
    Array asArray() && { return std::as_const(*this).asArray(); }
    Object asObject() && { return std::as_const(*this).asObject(); }

    // Object access: operator[] creates (converting null to object), at() returns null if absent.
    Json& operator[](const std::string& key);
    const Json& at(const std::string& key) const&;
    Json at(const std::string& key) && { return std::as_const(*this).at(key); }
    bool contains(const std::string& key) const;
    void push(Json v);
    size_t size() const;

    std::string dump(int indent = 2) const;
    static Result<Json> parse(std::string_view text);

private:
    void dumpTo(std::string& out, int indent, int depth) const;
    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> m_v;
};

} // namespace qd
