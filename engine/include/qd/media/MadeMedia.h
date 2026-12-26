#pragma once
// Draft Core engine (EffectDraft Suite) - items of the project that no file holds: bars and tone, black, a colour, a clear picture,
// a counting leader, an adjustment layer. Each is a path that says what it is, so it is imported, placed, shown and saved as a
// file is, and nothing is written to the disk.
#include <memory>
#include <string>

#include "qd/core/Result.h"
#include "qd/core/Time.h"
#include "qd/media/Media.h"

namespace qd {

enum class Made { Bars, Black, Matte, Clear, Leader, Adjustment };

struct MadeItem {
    Made kind = Made::Black;
    int width = 1920, height = 1080;
    FrameRate rate;
    std::uint32_t colour = 0x808080;  // Matte: 0xRRGGBB
    unsigned number = 1;              // two of a kind are two items
};

bool isMade(const std::string& path);
std::string madePath(const MadeItem& item);
Result<MadeItem> readMade(const std::string& path);
std::string madeTitle(Made kind);                   // "Color Matte"
std::string sourceTitle(const std::string& path);   // the name of the file, or the title of what is made
Result<std::unique_ptr<MediaReader>> openMade(const std::string& path);

}  // namespace qd
