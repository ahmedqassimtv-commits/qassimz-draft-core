#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace vfx {

// Target object representing an encoding sequence.
struct EncodeSequenceTarget {
    std::function<void(const std::string& outputPath)> onEncodeFinished;
    std::function<void(const std::string& errorMessage)> onEncodeError;
    std::function<void()> onEncodeCancelled;
};

struct EncodeEvent {
    std::string type;                           // e.g. "Sequence.onEncodeFinished"
    std::shared_ptr<EncodeSequenceTarget> target;
    std::string outputPath;
    std::string errorMessage;
};

// Thread-safe event bus supporting capture and bubble phases.
class EventDispatcher {
public:
    using Listener = std::function<void(const EncodeEvent&)>;
    using ListenerId = uint64_t;

    ListenerId addEventListener(const std::string& eventType, Listener listener, bool capture = false);
    void removeEventListener(ListenerId id);
    void dispatch(const EncodeEvent& event) const;

private:
    struct Entry {
        ListenerId id;
        std::string eventType;
        Listener listener;
        bool capture;
    };

    mutable std::mutex mutex_;
    ListenerId nextId_ = 1;
    std::vector<Entry> listeners_;
};

// Maps global encode lifecycle events to per-sequence callbacks (RAII).
class EncodeCallbackBridge {
public:
    static constexpr const char* kEventEncodeFinished  = "Sequence.onEncodeFinished";
    static constexpr const char* kEventEncodeError     = "Sequence.onEncodeError";
    static constexpr const char* kEventEncodeCancelled = "Sequence.onEncodeCancelled";

    explicit EncodeCallbackBridge(EventDispatcher& dispatcher);
    ~EncodeCallbackBridge();

    EncodeCallbackBridge(const EncodeCallbackBridge&) = delete;
    EncodeCallbackBridge& operator=(const EncodeCallbackBridge&) = delete;

private:
    EventDispatcher& dispatcher_;
    std::vector<EventDispatcher::ListenerId> subscriptions_;
};

} // namespace vfx
