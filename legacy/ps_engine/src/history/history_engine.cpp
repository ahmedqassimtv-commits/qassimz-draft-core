#include "history/history_engine.hpp"

#include <algorithm>

namespace ps {

HistoryEngine::HistoryEngine(size_t maxStates) : maxStates_(std::max<size_t>(2, maxStates)) {}

void HistoryEngine::initialize(const Document& initialDoc, const std::string& label) {
    states_.clear();
    states_.push_back(HistoryState{label, initialDoc});
    currentIndex_ = 0;
}

void HistoryEngine::pushState(const Document& doc, const std::string& label) {
    if (states_.empty()) {
        initialize(doc, label);
        return;
    }
    if (currentIndex_ + 1 < states_.size()) {
        states_.erase(states_.begin() + static_cast<ptrdiff_t>(currentIndex_ + 1), states_.end());
    }
    states_.push_back(HistoryState{label, doc});
    if (states_.size() > maxStates_) {
        states_.erase(states_.begin());
    }
    currentIndex_ = states_.size() - 1;
}

bool HistoryEngine::undo(Document& doc) {
    if (!canUndo()) return false;
    --currentIndex_;
    doc = states_[currentIndex_].snapshot;
    return true;
}

bool HistoryEngine::redo(Document& doc) {
    if (!canRedo()) return false;
    ++currentIndex_;
    doc = states_[currentIndex_].snapshot;
    return true;
}

bool HistoryEngine::jumpToState(size_t index, Document& doc) {
    if (index >= states_.size()) return false;
    currentIndex_ = index;
    doc = states_[currentIndex_].snapshot;
    return true;
}

void HistoryEngine::createSnapshot(const Document& doc, const std::string& name) {
    snapshots_.push_back(HistoryState{name, doc});
}

bool HistoryEngine::restoreSnapshot(const std::string& name, Document& doc) const {
    for (const auto& s : snapshots_) {
        if (s.label == name) {
            doc = s.snapshot;
            return true;
        }
    }
    return false;
}

} // namespace ps
