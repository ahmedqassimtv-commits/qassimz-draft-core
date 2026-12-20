#include "plugins/plugin_api.hpp"

#include <algorithm>
#include <exception>

namespace ps {

bool PluginHost::registerPlugin(const PluginManifest& manifest, std::function<void(Document&)> onExecute) {
    if (manifest.id.empty()) return false;
    plugins_[manifest.id] = PluginEntry{manifest, true, std::move(onExecute)};
    return true;
}

bool PluginHost::unloadPlugin(const std::string& id) {
    auto it = plugins_.find(id);
    if (it == plugins_.end()) return false;
    it->second.loaded = false;
    plugins_.erase(it);
    return true;
}

bool PluginHost::hasPermission(const std::string& id, PluginPermission perm) const {
    auto it = plugins_.find(id);
    if (it == plugins_.end()) return false;
    const auto& perms = it->second.manifest.permissions;
    return std::find(perms.begin(), perms.end(), perm) != perms.end();
}

bool PluginHost::executePlugin(const std::string& id, Document& doc, std::string& outError) {
    auto it = plugins_.find(id);
    if (it == plugins_.end() || !it->second.loaded || !it->second.onExecute) {
        outError = "Plugin not loaded";
        return false;
    }
    try {
        it->second.onExecute(doc);
        return true;
    } catch (const std::exception& ex) {
        outError = std::string("Isolated plugin error: ") + ex.what();
        return false;
    } catch (...) {
        outError = "Isolated unknown plugin exception";
        return false;
    }
}

size_t PluginHost::loadedCount() const {
    return plugins_.size();
}

} // namespace ps
