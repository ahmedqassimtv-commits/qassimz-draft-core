#pragma once
// Draft Core engine (EffectDraft Suite) - error handling without exceptions on hot paths
#include <cassert>
#include <string>
#include <utility>
#include <variant>

namespace qd {

struct Error {
    std::string message;
};

template <typename T>
class [[nodiscard]] Result {
public:
    Result(T value) : m_data(std::move(value)) {}
    Result(Error error) : m_data(std::move(error)) {}

    bool ok() const { return std::holds_alternative<T>(m_data); }
    explicit operator bool() const { return ok(); }

    T& value() & { assert(ok()); return std::get<T>(m_data); }
    T value() && { assert(ok()); return std::move(std::get<T>(m_data)); }  // a part of what is about to go is handed over
    const T& value() const& { assert(ok()); return std::get<T>(m_data); }
    T* operator->() { return &value(); }
    T& operator*() { return value(); }

    const Error& error() const { assert(!ok()); return std::get<Error>(m_data); }

private:
    std::variant<T, Error> m_data;
};

template <>
class [[nodiscard]] Result<void> {
public:
    Result() = default;
    Result(Error error) : m_error(std::move(error)), m_ok(false) {}
    bool ok() const { return m_ok; }
    explicit operator bool() const { return m_ok; }
    const Error& error() const { assert(!m_ok); return m_error; }

private:
    Error m_error;
    bool m_ok = true;
};

inline Error makeError(std::string msg) { return Error{std::move(msg)}; }

} // namespace qd
