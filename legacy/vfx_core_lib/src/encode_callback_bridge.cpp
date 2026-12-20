#include "vfx/encode_callback_bridge.hpp"

#include <algorithm>

namespace vfx {

EventDispatcher::ListenerId EventDispatcher::addEventListener(
    const std::string& eventType, Listener listener, bool capture) {
    std::lock_guard<std::mutex> lock(mutex_);
    ListenerId id = nextId_++;
    listeners_.push_back(Entry{id, eventType, std::move(listener), capture});
    return id;
}

void EventDispatcher::removeEventListener(ListenerId id) {
    std::lock_guard<std::mutex> lock(mutex_);
    listeners_.erase(
        std::remove_if(listeners_.begin(), listeners_.end(),
                       [id](const Entry& e) { return e.id == id; }),
        listeners_.end());
}

void EventDispatcher::dispatch(const EncodeEvent& event) const {
    std::vector<Listener> capturePhase;
    std::vector<Listener> bubblePhase;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& entry : listeners_) {
            if (entry.eventType == event.type) {
                if (entry.capture) {
                    capturePhase.push_back(entry.listener);
                } else {
                    bubblePhase.push_back(entry.listener);
                }
            }
        }
    }
    for (const auto& fn : capturePhase) {
        if (fn) fn(event);
    }
    for (const auto& fn : bubblePhase) {
        if (fn) fn(event);
    }
}

EncodeCallbackBridge::EncodeCallbackBridge(EventDispatcher& dispatcher)
    : dispatcher_(dispatcher) {
    subscriptions_.push_back(dispatcher_.addEventListener(
        kEventEncodeFinished,
        [](const EncodeEvent& ev) {
            if (ev.target && ev.target->onEncodeFinished) {
                ev.target->onEncodeFinished(ev.outputPath);
            }
        },
        true));

    subscriptions_.push_back(dispatcher_.addEventListener(
        kEventEncodeError,
        [](const EncodeEvent& ev) {
            if (ev.target && ev.target->onEncodeError) {
                ev.target->onEncodeError(ev.errorMessage);
            }
        },
        true));

    subscriptions_.push_back(dispatcher_.addEventListener(
        kEventEncodeCancelled,
        [](const EncodeEvent& ev) {
            if (ev.target && ev.target->onEncodeCancelled) {
                ev.target->onEncodeCancelled();
            }
        },
        true));
}

EncodeCallbackBridge::~EncodeCallbackBridge() {
    for (auto id : subscriptions_) {
        dispatcher_.removeEventListener(id);
    }
}

} // namespace vfx
