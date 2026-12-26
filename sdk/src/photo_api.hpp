#pragma once
// Shared by the photo API's two halves: the part that runs everywhere and the desktop's files.
#include <exception>
#include <string>
#include <utility>

#include "qassimz/draft_photo.h"
#include "qd/core/Json.h"
#include "qd/photo/Document.h"

struct qd_photo {
    explicit qd_photo(qd::photo::Document d) : doc(std::move(d)) {}
    qd::photo::Document doc;
    std::string notes = "[]";
};

namespace qd::photo::api {
int failed(std::string why);
void setPlatformText(Document& doc);
inline qd::Json parsed(const char* text) { auto j = qd::Json::parse(text && *text ? text : "{}"); return j ? std::move(*j) : qd::Json::object(); }
const char* keep(std::string text);  // valid until the next call on this thread

// Nothing thrown inside the engine may cross into the program that called it. The browser build has no exceptions.
template <typename Fn>
auto guarded(Fn&& fn, decltype(fn()) otherwise) -> decltype(fn()) {
#if defined(__cpp_exceptions)
    try {
        return fn();
    } catch (const std::exception& e) {
        failed(e.what());
    } catch (...) {
        failed("unexpected error");
    }
    return otherwise;
#else
    (void)otherwise;
    return fn();
#endif
}
} // namespace qd::photo::api
