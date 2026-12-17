#pragma once
// Draft Core engine - Adobe After Effects effect plugins (.aex), the owner's personal-use experiment.
//
// Each plugin runs in qd-aex-host.exe, a process of its own built against the After Effects SDK on the owner's
// machine (apps/qd-aex-host). The engine never loads an .aex itself: it starts one host per plugin, asks it what
// the effect is (name, parameters, bit depths) and sends it frames. A plugin that crashes or hangs (30 s) takes
// only its host down; that frame passes through unchanged and the next frame starts a fresh host.
//
// Each effect becomes a node "aex.<name>" in the Effects panel under "Adobe: <category>", registered with its
// Adobe name too, so a Premiere project that used it maps onto it on import. Parameters: float and integer
// sliders, angles, checkboxes, colours and pop-ups; other kinds keep the plugin's defaults for now.
// What does not work yet: SmartFX (smart render), 32-bit float, custom UI, AEGP services - the host reports what
// a plugin asked for and did not get.
//
// Windows only; elsewhere scanAdobe() fails with a clear message. Call it at start-up, before rendering.
#include <string>
#include <vector>

#include "qd/core/Result.h"

namespace qd::plugins {

struct AdobeEffectInfo {
    std::string path;
    std::string name, category;
    std::string nodeType;                    // empty when the plugin could not be set up
    bool deep = false, smartRender = false, floatColor = false;
    std::vector<std::string> parameters;     // display names of the parameters exposed as node parameters
    std::vector<std::string> missingSuites;  // services the plugin asked for and this host does not provide
    std::string error;                       // why it could not be set up
};

// Starts a host for every .aex / .prm under `directory` (sub-folders included), registers the effects that set
// up and records why the others did not. Adobe's own effects are listed with the reason and never started. hostExe: empty = qd-aex-host.exe beside the running program.
Result<void> scanAdobe(const std::string& directory, const std::string& hostExe = {});

// Finding installed plugins. Effect plugins are installed by their makers into Adobe's shared plug-ins folder
// (Common Files\Adobe\Common\Plug-ins\<version>\MediaCore), or into an After Effects / Premiere Plug-ins folder;
// Draft Core also has its own (Common\Plug-ins beside the programs). Adobe's own built-in effects live in the same
// places and are never run: Draft Core has its own versions of them. A file is Adobe's own when its version info
// or its signing certificate names Adobe (whether or not the signature still verifies), or when it carries no
// publisher at all and sits inside an Adobe program's folder.
struct PluginFileOrigin {
    std::string company;  // CompanyName from the file's version info
    std::string signer;   // subject of the certificate it is signed with
};
PluginFileOrigin readPluginFileOrigin(const std::string& path);  // Windows; empty elsewhere
bool isAdobeOwnEffect(const std::string& path, const PluginFileOrigin& origin);

// The plug-in folders that exist on this machine, in the order they are scanned. Windows; empty elsewhere.
std::vector<std::string> installedPluginFolders();

// scanAdobe() over every folder installedPluginFolders() returns.
Result<void> scanInstalledAdobe(const std::string& hostExe = {});

std::vector<AdobeEffectInfo> adobeEffects();
std::string adobeStatusJson();

} // namespace qd::plugins
