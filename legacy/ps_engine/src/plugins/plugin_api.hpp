#pragma once

#include "document/document.hpp"
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace ps {

enum class PluginPermission {
    ReadDocument,
    ModifyPixels,
    RegisterTool,
    RegisterPanel
};

struct PluginManifest {
    std::string id;
    std::string name;
    std::string version = "1.0.0";
    std::vector<PluginPermission> permissions;
};

struct PluginEntry {
    PluginManifest manifest;
    bool loaded = false;
    std::function<void(Document&)> onExecute;
};

class PluginHost {
public:
    bool registerPlugin(const PluginManifest& manifest, std::function<void(Document&)> onExecute);
    bool unloadPlugin(const std::string& id);
    bool executePlugin(const std::string& id, Document& doc, std::string& outError);
    bool hasPermission(const std::string& id, PluginPermission perm) const;
    size_t loadedCount() const;

private:
    std::unordered_map<std::string, PluginEntry> plugins_;
};

} // namespace ps
