#pragma once
// Draft Core engine (EffectDraft Suite) - what is being loaded, by name, for a program's opening screen. A listener hears
// only what its own thread loads, so it may paint from it.
#include <functional>
#include <string>
#include <utility>

namespace qd {

using LoadingListener = std::function<void(const std::string& name)>;

inline LoadingListener& loadingListener() {
    static thread_local LoadingListener listener;
    return listener;
}
inline void loading(const std::string& name) {
    if (const auto& told = loadingListener(); told && !name.empty()) told(name);
}

}  // namespace qd
