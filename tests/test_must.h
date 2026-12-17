#pragma once
// MUST(expr): a setup step whose result the test does not otherwise look at (adding a clip or an effect, writing a
// frame...). When it fails the test fails, naming the step; when it succeeds nothing is counted, so a test's
// checks stay the checks it makes on purpose. Without it a failed setup step was ignored and the test went on with
// a project that was not what it meant to test.
#include <utility>

void qdTestCheck(bool ok, const char* expr, const char* file, int line);

template <class R>
decltype(auto) qdMust(R&& result, const char* expr, const char* file, int line) {
    if (!result) qdTestCheck(false, expr, file, line);
    return std::forward<R>(result);
}
#define MUST(expr) qdMust((expr), #expr, __FILE__, __LINE__)
