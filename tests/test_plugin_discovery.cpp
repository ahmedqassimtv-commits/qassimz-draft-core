// Finding installed effect plugins: which files are Adobe's own built-in effects (never run) and which are made by
// someone else (run in qd-aex-host). The rule itself is the same on every system; reading a file's publisher and
// the plug-in folders exist only on Windows.
#include <algorithm>
#include <functional>
#include <string>

#include "qd/plugins/Aex.h"

using namespace qd::plugins;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define PDTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define PDCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
const char* kShared = R"(C:\Program Files\Common Files\Adobe\Common\Plug-ins\7.0\MediaCore)";
const char* kAeFolder = R"(C:\Program Files\Adobe\Adobe After Effects 2025\Support Files\Plug-ins)";
} // namespace

PDTEST(discovery_adobe_company_or_signer_means_adobe_own_effect) {
    const std::string file = std::string(kAeFolder) + R"(\Effects\Shatter.aex)";
    PDCHECK(isAdobeOwnEffect(file, {"Adobe Systems Incorporated", ""}));
    PDCHECK(isAdobeOwnEffect(file, {"", "Adobe Inc."}));
    // Wherever the file was copied to: an Adobe effect stays Adobe's.
    PDCHECK(isAdobeOwnEffect(R"(D:\Downloads\Shatter.aex)", {"Adobe Systems Incorporated", ""}));
    PDCHECK(isAdobeOwnEffect("/home/u/Shatter.aex", {"", "ADOBE INC."}));
}

PDTEST(discovery_another_maker_runs_even_inside_an_adobe_folder) {
    // Plugin makers often install into After Effects' own Plug-ins folder.
    PDCHECK(!isAdobeOwnEffect(std::string(kAeFolder) + R"(\VideoCopilot\Saber.aex)", {"Video Copilot", "Video Copilot, LLC"}));
    PDCHECK(!isAdobeOwnEffect(std::string(kShared) + R"(\VideoCopilot\Saber.aex)", {"Video Copilot", ""}));
    PDCHECK(!isAdobeOwnEffect(std::string(kShared) + R"(\RedGiant\Universe.aex)", {"", "Maxon Computer GmbH"}));
}

PDTEST(discovery_no_publisher_inside_an_adobe_program_is_treated_as_adobe) {
    PDCHECK(isAdobeOwnEffect(std::string(kAeFolder) + R"(\Effects\Unnamed.aex)", {}));
    PDCHECK(isAdobeOwnEffect(R"(C:\Program Files\Adobe\Adobe Premiere Pro 2025\Plug-ins\Common\x.prm)", {}));
    PDCHECK(isAdobeOwnEffect("C:/Program Files/Adobe/Adobe After Effects 2025/Support Files/Plug-ins/y.aex", {}));
    // The shared folder or the user's own folders: a file without a publisher is somebody else's.
    PDCHECK(!isAdobeOwnEffect(std::string(kShared) + R"(\Free\Glow.aex)", {}));
    PDCHECK(!isAdobeOwnEffect(R"(D:\Plugins\Glow.aex)", {}));
}

PDTEST(discovery_has_no_folders_and_scans_cleanly_off_windows) {
#ifndef _WIN32
    PDCHECK(installedPluginFolders().empty());
    PDCHECK(scanInstalledAdobe().ok());
    const PluginFileOrigin o = readPluginFileOrigin("/nonexistent.aex");
    PDCHECK(o.company.empty() && o.signer.empty());
#else
    // On Windows every folder listed exists (the list is what start-up scans).
    const auto folders = installedPluginFolders();  // one check: the number of folders differs between machines
    PDCHECK(std::ranges::none_of(folders, [](const std::string& f) { return f.empty(); }));
    PDCHECK(readPluginFileOrigin(R"(C:\nonexistent\x.aex)").company.empty());
    // A real file: Windows' own kernel32.dll names its maker in its version info.
    const PluginFileOrigin k = readPluginFileOrigin(R"(C:\Windows\System32\kernel32.dll)");
    PDCHECK(k.company.find("Microsoft") != std::string::npos);
    PDCHECK(!isAdobeOwnEffect(R"(C:\Windows\System32\kernel32.dll)", k));
#endif
}
