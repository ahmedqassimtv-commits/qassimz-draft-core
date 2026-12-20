#include "ui/ui_state.hpp"

namespace ps {

UiStateController::UiStateController() {
    WorkspaceLayout essentials{"Essentials", {
        {"layers", "Layers", true, true, 0, 0, 280, 420},
        {"properties", "Properties", true, true, 0, 0, 280, 320},
        {"color", "Color", true, true, 0, 0, 280, 220},
        {"history", "History", false, true, 0, 0, 260, 300},
        {"channels", "Channels", true, true, 0, 0, 280, 240},
        {"paths", "Paths", true, true, 0, 0, 280, 240},
    }};
    WorkspaceLayout photography{"Photography", {
        {"histogram", "Histogram", true, true, 0, 0, 280, 200},
        {"navigator", "Navigator", true, true, 0, 0, 280, 180},
        {"layers", "Layers", true, true, 0, 0, 280, 420},
        {"adjustments", "Adjustments", true, true, 0, 0, 280, 240},
    }};
    WorkspaceLayout painting{"Painting", {
        {"swatches", "Swatches", true, true, 0, 0, 280, 240},
        {"brushes", "Brushes", true, true, 0, 0, 280, 320},
        {"brush_settings", "Brush Settings", true, true, 0, 0, 280, 340},
        {"layers", "Layers", true, true, 0, 0, 280, 400},
    }};
    workspaces_["Essentials"] = essentials;
    workspaces_["Photography"] = photography;
    workspaces_["Painting"] = painting;
    panels_ = essentials.panels;
}

void UiStateController::switchWorkspace(const std::string& name) {
    auto it = workspaces_.find(name);
    if (it != workspaces_.end()) {
        activeWorkspace_ = name;
        panels_ = it->second.panels;
    }
}

void UiStateController::saveCustomWorkspace(const std::string& name) {
    workspaces_[name] = WorkspaceLayout{name, panels_};
    activeWorkspace_ = name;
}

PanelState* UiStateController::findPanel(const std::string& id) {
    for (auto& p : panels_) if (p.id == id) return &p;
    return nullptr;
}

} // namespace ps
