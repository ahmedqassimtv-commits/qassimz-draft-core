#pragma once
// Draft Core engine - the logic behind the hub app of the FilmDraft Pro family (installs, updates and launches
// every app, like a creative-cloud manager).
//
// The hub UI is HTML; this module does the trusted work: version maths, update plans,
// integrity checks (SHA-256) and the registry of installed apps and file associations.
#include <string>
#include <vector>

#include "qd/core/Json.h"

namespace qd::hub {

struct Version {
    int major = 0, minor = 0, patch = 0;
    std::string pre; // "beta.2" - pre-releases sort before the release
    static Result<Version> parse(const std::string& s);
    std::string str() const;
    friend bool operator<(const Version& a, const Version& b);
    friend bool operator==(const Version& a, const Version& b) {
        return a.major == b.major && a.minor == b.minor && a.patch == b.patch && a.pre == b.pre;
    }
};

struct AppInfo {
    std::string id;          // "filmdraft-pro"
    std::string name;        // "FilmDraft Pro"
    std::string role;        // "Video editing"
    std::string accent;      // brand colour for tiles
    std::vector<std::string> extensions; // file types it opens (its own first)
    std::string executable;  // relative to install root
    // From the suite manifest (qcore::app registry, stage 7):
    std::string adobeEquivalent;  // "Adobe Premiere Pro"
    std::string status;           // "active" | "planned" | "deferred"
    std::string maturity;         // "L0".."L5"
    int wave = 0;                 // build order: 0 = the hub, 1 = first creative app, ...
};
// The FilmDraft Pro family, from the suite manifest (engine/src/hub/SuiteManifest.cpp) as qcore::app validates it.
const std::vector<AppInfo>& apps();
const AppInfo* findApp(const std::string& id);
// The suite manifest as stored (qcore::app manifest format, schema 1.0.0).
const std::string& suiteManifest();

// Each app's own folders under the suite root: <root>/<app id>/{data,settings,cache,recovery}. Ids are checked
// (lowercase ASCII letters, digits and '-' only), so no app can reach another's folders.
struct AppFolders {
    std::string root, data, settings, cache, recovery;
};
Result<AppFolders> appFolders(const std::string& suiteRoot, const std::string& appId);

struct Release {
    std::string app;
    Version version;
    std::string channel = "stable"; // stable | beta
    std::string url;
    std::string sha256;
    uint64_t size = 0;
    Version minEngine;        // Draft Core version required
    std::vector<std::string> notes;
};

struct Installed {
    std::string app;
    Version version;
};

struct PlanStep {
    enum class Action { Install, Update, UpToDate, Blocked } action = Action::UpToDate;
    std::string app;
    std::string from, to;
    Release release;
    std::string reason; // for Blocked
};

// Parses the update feed served by the update server (see docs/HUB_AND_INSTALLER.md).
Result<std::vector<Release>> parseFeed(const Json& feed);
// Decides what to do for every app: install, update, up to date or blocked (engine too old).
std::vector<PlanStep> planUpdates(const std::vector<Installed>& installed, const std::vector<Release>& feed,
                                  const std::string& channel, const Version& engineVersion,
                                  const std::vector<std::string>& wanted /* apps the user wants installed */);
Json planToJson(const std::vector<PlanStep>& plan);

// SHA-256 for verifying downloaded packages before they are installed.
std::string sha256Hex(const void* data, size_t size);
Result<std::string> sha256File(const std::string& path);

} // namespace qd::hub
