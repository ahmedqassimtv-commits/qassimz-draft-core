// Draft Core engine (EffectDraft Suite) - OS font lookup used by the text engine.
// One implementation per platform: fontconfig (Linux/macOS) and DirectWrite (Windows).
// Callers hold the text engine's lock; implementations need not be thread-safe.
#pragma once
#include <string>
#include <vector>

namespace qd::text::fonts_os {

void init();
// Path of the installed font closest to family/weight(100..900)/italic. Never empty while any
// font is installed: a missing family falls back to the platform's default UI font.
std::string match(const std::string& family, int weight, bool italic);
// Installed family names (unsorted, may contain duplicates).
std::vector<std::string> families();
// Path of a font that contains `c`, close to the requested style; empty if none does.
std::string fallback(char32_t c, int weight, bool italic);

} // namespace qd::text::fonts_os
