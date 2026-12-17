// Finding installed effect plugins: the folders exist only on Windows.
#include <algorithm>
#include <functional>
#include <string>

#include "qd/plugins/Aex.h"

using namespace qd::plugins;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define PDTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define PDCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

PDTEST(discovery_lists_only_existing_folders) {
    const auto folders = installedPluginFolders();  // one check: the number of folders differs between machines
#ifndef _WIN32
    PDCHECK(folders.empty() && scanInstalledAdobe().ok());
#else
    PDCHECK(std::ranges::none_of(folders, [](const std::string& f) { return f.empty(); }));
#endif
}
