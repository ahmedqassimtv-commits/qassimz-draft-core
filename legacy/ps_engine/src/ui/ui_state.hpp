#pragma once

#include <string>
#include <unordered_map>
#include <vector>

namespace ps {

struct PanelState {
    std::string id;
    std::string title;
    bool visible = true;
    bool docked = true;
    int x = 0, y = 0, width = 280, height = 400;
};

struct WorkspaceLayout {
    std::string name;
    std::vector<PanelState> panels;
};

class UiStateController {
public:
    UiStateController();

    void switchWorkspace(const std::string& name);
    const std::string& activeWorkspace() const { return activeWorkspace_; }
    void saveCustomWorkspace(const std::string& name);

    void setActiveTool(const std::string& toolId) { activeToolId_ = toolId; }
    const std::string& activeTool() const { return activeToolId_; }

    PanelState* findPanel(const std::string& id);
    const std::vector<PanelState>& panels() const { return panels_; }

private:
    std::string activeWorkspace_ = "Essentials";
    std::string activeToolId_ = "tool.move";
    std::vector<PanelState> panels_;
    std::unordered_map<std::string, WorkspaceLayout> workspaces_;
};

} // namespace ps
