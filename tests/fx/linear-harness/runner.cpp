#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>
namespace {
std::vector<std::pair<std::string, std::function<void()>>>& reg() {
    static std::vector<std::pair<std::string, std::function<void()>>> r;
    return r;
}
int g_checks = 0, g_failed = 0;
}  // namespace
void qdTestRegister(const char* name, std::function<void()> fn) { reg().emplace_back(name, std::move(fn)); }
void qdTestCheck(bool ok, const char* expr, const char* file, int line) {
    ++g_checks;
    if (!ok) { ++g_failed; std::printf("  FAIL %s:%d: %s\n", file, line, expr); }
}
int main() {
    for (auto& entry : reg()) { std::printf("- %s\n", entry.first.c_str()); entry.second(); }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
