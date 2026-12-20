#pragma once

#include "document/document.hpp"
#include <string>
#include <vector>

namespace ps {

struct HistoryState {
    std::string label;
    Document snapshot;
};

class HistoryEngine {
public:
    explicit HistoryEngine(size_t maxStates = 50);

    void initialize(const Document& initialDoc, const std::string& label = "Open");
    void pushState(const Document& doc, const std::string& label);

    bool canUndo() const { return currentIndex_ > 0; }
    bool canRedo() const { return currentIndex_ + 1 < states_.size(); }

    bool undo(Document& doc);
    bool redo(Document& doc);
    bool jumpToState(size_t index, Document& doc);

    void createSnapshot(const Document& doc, const std::string& name);
    bool restoreSnapshot(const std::string& name, Document& doc) const;

    size_t stateCount() const { return states_.size(); }
    size_t currentIndex() const { return currentIndex_; }
    size_t snapshotCount() const { return snapshots_.size(); }

private:
    size_t maxStates_;
    size_t currentIndex_ = 0;
    std::vector<HistoryState> states_;
    std::vector<HistoryState> snapshots_;
};

} // namespace ps
