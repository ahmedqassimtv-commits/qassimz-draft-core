#pragma once

#include "document/document.hpp"
#include <string>

namespace ps {

class ImageImporter {
public:
    static bool importPPM(const std::string& path, Document& outDoc);
    static bool importPSD(const std::string& path, Document& outDoc);
};

} // namespace ps
