#pragma once

#include "document/document.hpp"
#include <string>

namespace ps {

class ImageExporter {
public:
    static bool exportPPM(const Document& doc, const std::string& path);
    static bool exportBMP(const Document& doc, const std::string& path);
    static bool exportPSD(const Document& doc, const std::string& path, bool psb = false);
};

} // namespace ps
