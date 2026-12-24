#pragma once
// What Canvas_pictures.cpp (developer's machine only) knows beyond Canvas: the words it drew, and the picture as a file.
#include <string>
#include <vector>

#include "draftui/Canvas.h"

namespace draftui {

struct DrawnText {
    std::string text;
    PixelRect box, ink, clip;  // where it was to go, where it went, what of it can be seen
    bool wrap = false, shortened = false;
};
struct TextLog {
    std::vector<DrawnText> texts;  // still on the screen: words painted over are gone
};
struct Pictures {
    static const TextLog& log(const Canvas& c);
    static bool save(const Canvas& c, const std::string& path);
};

}  // namespace draftui
