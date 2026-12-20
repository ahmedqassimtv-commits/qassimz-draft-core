#pragma once

#include "document/document.hpp"
#include "gpu/gpu_backend.hpp"
#include "history/history_engine.hpp"
#include "plugins/plugin_api.hpp"
#include "ui/ui_state.hpp"
#include <memory>
#include <string>
#include <vector>

namespace ps {

struct OpenDocumentSession {
    Document doc;
    HistoryEngine history;
    std::string recoveryPath;
};

class ApplicationEngine {
public:
    size_t createDocument(const DocumentSpec& spec);
    bool closeDocument(size_t index);
    OpenDocumentSession* activeDocument();
    size_t openDocumentCount() const { return sessions_.size(); }

    // Crash recovery autosave & restore (Part 21 Category Q)
    bool writeRecoveryAutosave(size_t index, const std::string& recoveryPsdPath);
    bool recoverFromAutosave(const std::string& recoveryPsdPath);

    UiStateController& ui() { return ui_; }
    PluginHost& plugins() { return plugins_; }
    GpuBackend& gpu() { return gpu_; }

private:
    std::vector<std::unique_ptr<OpenDocumentSession>> sessions_;
    size_t activeIndex_ = 0;
    UiStateController ui_;
    PluginHost plugins_;
    GpuBackend gpu_;
};

} // namespace ps
