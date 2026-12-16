#pragma once
// Draft Core engine - third-party plugins (stage 7 of the qassimz-core merge).
//
// Video effect plugins built against the qcore plugin ABI (qcore/engine/qcore-plugin/include/qcore/plugin/api.h,
// a plain C header a plugin author compiles against, with no qcore library linked) become effect nodes:
// type "plugin.<id>", in the Effects panel's "Plugins" folder, one slider per declared parameter.
//
// Loading follows qcore's loader, whose order of operations is the defence: the module is loaded with its own
// directory first on the search path (never the program's directory or PATH); its metadata export is read first
// and a missing export, a different ABI major, an empty id or no class refuses the file before any other export is
// looked up; only then are the class entry points resolved. Every load and every refusal is recorded with the
// file's SHA-256. A refused file never registers a node.
//
// What this does not do yet: a loaded plugin runs in the editor's process. A plugin that crashes takes the
// program with it; running plugin effects in the isolated worker is future work. Load only plugins you trust.
//
// Adobe After Effects / Premiere effect modules (.aex, .prm) are never loaded or run (that needs Adobe's SDK).
// describeAdobeEffect reads one statically - names, category, family, declared parameters, version - so imports
// and the compatibility report can name what a project used.
//
// Call scan() at start-up, before any render thread runs: node types are registered once and never removed,
// and loaded modules stay loaded for the life of the process.
#include <string>
#include <vector>

#include "qd/core/Result.h"

namespace qd::plugins {

struct PluginInfo {
    std::string id, name, version;
    std::string path;       // empty for a built-in
    std::string fileHash;   // SHA-256 of the file; empty for a built-in
    std::string nodeType;   // "plugin.<id>" when it is a video effect, else empty
    std::vector<std::string> parameters;  // display names, in the plugin's order
    bool builtin = false;
};

struct Refusal {
    std::string path;
    std::string reason;
};

// Loads the plugins in `directory` (sorted by file name) and registers their video effects. A missing directory
// is an empty scan. Scanning the same directory again does nothing.
Result<void> scan(const std::string& directory);

std::vector<PluginInfo> loaded();
std::vector<Refusal> refusals();
// {"plugins":[{id,name,version,path,sha256,nodeType,parameters}], "refused":[{path,reason}]}
std::string statusJson();

// Static description of an Adobe effect module, as JSON:
// {"name","category","family","is64bit","parameters":[{"name","type"}],"parametersNote","version":{...}}
Result<std::string> describeAdobeEffect(const std::string& path);

} // namespace qd::plugins
