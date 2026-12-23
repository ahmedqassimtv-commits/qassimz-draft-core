#pragma once

#include "document/document.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace ps {

struct PsdHeader {
    uint16_t version = 1;       // 1 = PSD, 2 = PSB (Large Document)
    uint16_t channels = 4;
    uint32_t height = 0;
    uint32_t width = 0;
    uint16_t depth = 8;         // 8 or 16
    uint16_t colorMode = 3;     // 1=Grayscale, 3=RGB, 4=CMYK
};

struct PsdReadResult {
    bool success = false;
    std::string error;
    PsdHeader header;
    Document document;
    std::vector<std::string> unsupportedWarnings;
};

class PsdCodec {
public:
    // Independent clean-room PSD (v1) & PSB (v2) binary writer (with layers + composite)
    static bool write(const Document& doc, const std::string& path, bool largeDocumentPsb = false);

    // Independent clean-room PSD (v1) & PSB (v2) binary reader (header + layers + composite)
    static PsdReadResult read(const std::string& path);

    // PackBits RLE codec (compression mode 1 in PSD/PSB)
    static std::vector<uint8_t> compressPackBits(const uint8_t* data, size_t len);
    static std::vector<uint8_t> decompressPackBits(const uint8_t* data, size_t len, size_t expectedOut);
};

} // namespace ps
