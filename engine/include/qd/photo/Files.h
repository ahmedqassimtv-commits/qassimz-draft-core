#pragma once
// Draft Core engine - photo documents as files (desktop): .ftd keeps everything; .psd and .psb travel to and from
// other photo editors; pictures open as one layer and save flattened.
#include <functional>
#include <string>
#include <vector>

#include "qd/core/Result.h"
#include "qd/photo/Document.h"

namespace qd::photo {

struct Opened {
    State state;
    std::vector<std::string> notes;  // what this file holds that could not be kept, in words for the user
};
Result<Opened> openFile(const std::string& path);

struct SaveOptions {
    int quality = 92;  // JPEG, WebP
};
// By the path's extension. Returns what the format could not hold.
Result<std::vector<std::string>> saveFile(const Document& doc, const std::string& path, const SaveOptions& options = {});

TextPainter engineText();  // qd::text as a TextPainter

} // namespace qd::photo
