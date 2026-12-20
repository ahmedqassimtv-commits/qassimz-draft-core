#include "export/image_export.hpp"
#include "compositing/compositor.hpp"
#include "formats/psd_codec.hpp"

#include <cstdint>
#include <fstream>
#include <vector>

namespace ps {

bool ImageExporter::exportPPM(const Document& doc, const std::string& path) {
    TiledCanvas comp = Compositor::compositeDocument(doc);
    auto rgba = comp.toRGBA8();
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) return false;
    ofs << "P6\n" << comp.width() << " " << comp.height() << "\n255\n";
    for (size_t i = 0; i < static_cast<size_t>(comp.width()) * comp.height(); ++i) {
        ofs.write(reinterpret_cast<const char*>(&rgba[i * 4]), 3);
    }
    return ofs.good();
}

bool ImageExporter::exportBMP(const Document& doc, const std::string& path) {
    TiledCanvas comp = Compositor::compositeDocument(doc);
    auto rgba = comp.toRGBA8();
    uint32_t w = static_cast<uint32_t>(comp.width());
    uint32_t h = static_cast<uint32_t>(comp.height());
    uint32_t rowStride = ((w * 3 + 3) / 4) * 4;
    uint32_t imgSize = rowStride * h;
    uint32_t fileSize = 54 + imgSize;

    uint8_t hdr[54] = {};
    hdr[0] = 'B'; hdr[1] = 'M';
    hdr[2] = fileSize & 0xFF; hdr[3] = (fileSize >> 8) & 0xFF; hdr[4] = (fileSize >> 16) & 0xFF; hdr[5] = (fileSize >> 24) & 0xFF;
    hdr[10] = 54;
    hdr[14] = 40;
    hdr[18] = w & 0xFF; hdr[19] = (w >> 8) & 0xFF; hdr[20] = (w >> 16) & 0xFF; hdr[21] = (w >> 24) & 0xFF;
    hdr[22] = h & 0xFF; hdr[23] = (h >> 8) & 0xFF; hdr[24] = (h >> 16) & 0xFF; hdr[25] = (h >> 24) & 0xFF;
    hdr[26] = 1; hdr[28] = 24;

    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(hdr), 54);
    std::vector<uint8_t> row(rowStride, 0);
    for (int y = static_cast<int>(h) - 1; y >= 0; --y) {
        for (uint32_t x = 0; x < w; ++x) {
            size_t idx = (static_cast<size_t>(y) * w + x) * 4;
            row[x * 3 + 0] = rgba[idx + 2]; // B
            row[x * 3 + 1] = rgba[idx + 1]; // G
            row[x * 3 + 2] = rgba[idx + 0]; // R
        }
        ofs.write(reinterpret_cast<const char*>(row.data()), static_cast<std::streamsize>(rowStride));
    }
    return ofs.good();
}

bool ImageExporter::exportPSD(const Document& doc, const std::string& path, bool psb) {
    return PsdCodec::write(doc, path, psb);
}

} // namespace ps
