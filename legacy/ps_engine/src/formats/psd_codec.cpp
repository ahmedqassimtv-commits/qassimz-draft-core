#include "formats/psd_codec.hpp"
#include "compositing/compositor.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>

namespace ps {

namespace {

void writeBE16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8_t>(v & 0xFF));
}
void writeBE32(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8_t>(v & 0xFF));
}
void writeBE64(std::vector<uint8_t>& b, uint64_t v) {
    for (int s = 56; s >= 0; s -= 8) b.push_back(static_cast<uint8_t>((v >> s) & 0xFF));
}
uint16_t readBE16(const uint8_t* p) { return (static_cast<uint16_t>(p[0]) << 8) | p[1]; }
uint32_t readBE32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
}
uint64_t readBE64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | p[i];
    return v;
}

const char* blendModeTo4CC(BlendMode m) {
    switch (m) {
        case BlendMode::Multiply:   return "mul ";
        case BlendMode::Screen:     return "scrn";
        case BlendMode::Overlay:    return "over";
        case BlendMode::Darken:     return "dark";
        case BlendMode::Lighten:    return "lite";
        case BlendMode::Difference: return "diff";
        case BlendMode::SoftLight:  return "sLit";
        case BlendMode::HardLight:  return "hLit";
        case BlendMode::ColorDodge: return "div ";
        case BlendMode::ColorBurn:  return "idiv";
        case BlendMode::Exclusion:  return "smud";
        default:                    return "norm";
    }
}

BlendMode fourCCToBlendMode(const char* cc) {
    if (std::memcmp(cc, "mul ", 4) == 0) return BlendMode::Multiply;
    if (std::memcmp(cc, "scrn", 4) == 0) return BlendMode::Screen;
    if (std::memcmp(cc, "over", 4) == 0) return BlendMode::Overlay;
    if (std::memcmp(cc, "dark", 4) == 0) return BlendMode::Darken;
    if (std::memcmp(cc, "lite", 4) == 0) return BlendMode::Lighten;
    if (std::memcmp(cc, "diff", 4) == 0) return BlendMode::Difference;
    if (std::memcmp(cc, "sLit", 4) == 0) return BlendMode::SoftLight;
    if (std::memcmp(cc, "hLit", 4) == 0) return BlendMode::HardLight;
    if (std::memcmp(cc, "div ", 4) == 0) return BlendMode::ColorDodge;
    if (std::memcmp(cc, "idiv", 4) == 0) return BlendMode::ColorBurn;
    if (std::memcmp(cc, "smud", 4) == 0) return BlendMode::Exclusion;
    return BlendMode::Normal;
}

} // namespace

std::vector<uint8_t> PsdCodec::compressPackBits(const uint8_t* data, size_t len) {
    std::vector<uint8_t> out;
    size_t i = 0;
    while (i < len) {
        size_t run = 1;
        while (i + run < len && run < 128 && data[i + run] == data[i]) ++run;
        if (run >= 3) {
            out.push_back(static_cast<uint8_t>(257 - run));
            out.push_back(data[i]);
            i += run;
        } else {
            size_t litStart = i;
            size_t litLen = 0;
            while (i < len && litLen < 128) {
                if (i + 2 < len && data[i] == data[i + 1] && data[i] == data[i + 2]) break;
                ++i; ++litLen;
            }
            out.push_back(static_cast<uint8_t>(litLen - 1));
            out.insert(out.end(), data + litStart, data + litStart + litLen);
        }
    }
    return out;
}

std::vector<uint8_t> PsdCodec::decompressPackBits(const uint8_t* data, size_t len, size_t expectedOut) {
    std::vector<uint8_t> out;
    out.reserve(expectedOut);
    size_t i = 0;
    while (i < len && out.size() < expectedOut) {
        int8_t n = static_cast<int8_t>(data[i++]);
        if (n >= 0) {
            size_t count = static_cast<size_t>(n) + 1;
            for (size_t k = 0; k < count && i < len && out.size() < expectedOut; ++k) out.push_back(data[i++]);
        } else if (n != -128) {
            size_t count = static_cast<size_t>(-n) + 1;
            if (i >= len) break;
            uint8_t val = data[i++];
            for (size_t k = 0; k < count && out.size() < expectedOut; ++k) out.push_back(val);
        }
    }
    return out;
}

bool PsdCodec::write(const Document& doc, const std::string& path, bool isPsb) {
    const uint32_t w = static_cast<uint32_t>(doc.spec().width);
    const uint32_t h = static_cast<uint32_t>(doc.spec().height);
    if (w == 0 || h == 0) return false;

    std::vector<uint8_t> buf;
    // 1. Header (26 bytes)
    buf.insert(buf.end(), {'8', 'B', 'P', 'S'});
    writeBE16(buf, isPsb ? 2 : 1);
    for (int i = 0; i < 6; ++i) buf.push_back(0);
    writeBE16(buf, 4); // RGBA
    writeBE32(buf, h);
    writeBE32(buf, w);
    writeBE16(buf, 8); // 8-bit per channel
    writeBE16(buf, 3); // RGB

    // 2. Color Mode Data (empty)
    writeBE32(buf, 0);
    // 3. Image Resources (empty)
    writeBE32(buf, 0);

    // 4. Layer and Mask Information Section
    const auto& layers = doc.layerStack().layers();
    std::vector<uint8_t> layerInfo;
    writeBE16(layerInfo, static_cast<uint16_t>(layers.size()));

    std::vector<std::vector<uint8_t>> layerChannelBlobs;
    for (const auto& l : layers) {
        uint32_t lw = static_cast<uint32_t>(l.pixels.width());
        uint32_t lh = static_cast<uint32_t>(l.pixels.height());
        int32_t top = l.offsetY, left = l.offsetX;
        int32_t bottom = top + static_cast<int32_t>(lh);
        int32_t right = left + static_cast<int32_t>(lw);

        writeBE32(layerInfo, static_cast<uint32_t>(top));
        writeBE32(layerInfo, static_cast<uint32_t>(left));
        writeBE32(layerInfo, static_cast<uint32_t>(bottom));
        writeBE32(layerInfo, static_cast<uint32_t>(right));
        writeBE16(layerInfo, 4); // 4 channels: A(-1), R(0), G(1), B(2)

        auto rgba = l.pixels.toRGBA8();
        uint64_t chBytes = 2ull + static_cast<uint64_t>(lw) * lh; // 2-byte compression=0 (raw) + pixels
        int16_t chIds[4] = {-1, 0, 1, 2};
        for (int c = 0; c < 4; ++c) {
            writeBE16(layerInfo, static_cast<uint16_t>(chIds[c]));
            if (isPsb) writeBE64(layerInfo, chBytes);
            else       writeBE32(layerInfo, static_cast<uint32_t>(chBytes));
        }

        layerInfo.insert(layerInfo.end(), {'8', 'B', 'I', 'M'});
        const char* bm = blendModeTo4CC(l.blendMode);
        layerInfo.insert(layerInfo.end(), bm, bm + 4);
        layerInfo.push_back(ColorEngine::floatToU8(l.opacity));
        layerInfo.push_back(l.clippingMask ? 1 : 0);
        layerInfo.push_back(l.visible ? 0 : 2); // bit 1 = hidden
        layerInfo.push_back(0); // filler

        // Extra data: mask(0) + blending ranges(0) + Pascal layer name (padded to 4)
        std::string nm = l.name.substr(0, 255);
        size_t namePadded = ((1 + nm.size()) + 3) & ~size_t(3);
        uint32_t extraLen = static_cast<uint32_t>(4 + 4 + namePadded);
        writeBE32(layerInfo, extraLen);
        writeBE32(layerInfo, 0); // layer mask data length
        writeBE32(layerInfo, 0); // blending ranges length
        layerInfo.push_back(static_cast<uint8_t>(nm.size()));
        layerInfo.insert(layerInfo.end(), nm.begin(), nm.end());
        size_t padNeed = namePadded - (1 + nm.size());
        for (size_t p = 0; p < padNeed; ++p) layerInfo.push_back(0);

        // Channel pixel data (A, R, G, B planar raw)
        std::vector<uint8_t> chBlob;
        chBlob.reserve(static_cast<size_t>(chBytes * 4));
        int srcOff[4] = {3, 0, 1, 2};
        for (int c = 0; c < 4; ++c) {
            writeBE16(chBlob, 0); // Raw compression
            for (size_t px = 0; px < static_cast<size_t>(lw) * lh; ++px) {
                chBlob.push_back(rgba[px * 4 + srcOff[c]]);
            }
        }
        layerChannelBlobs.push_back(std::move(chBlob));
    }

    for (const auto& blob : layerChannelBlobs) {
        layerInfo.insert(layerInfo.end(), blob.begin(), blob.end());
    }
    if (layerInfo.size() % 2 != 0) layerInfo.push_back(0);

    uint64_t lmiTotal = (isPsb ? 8 : 4) + layerInfo.size() + 4;
    if (isPsb) {
        writeBE64(buf, lmiTotal);
        writeBE64(buf, layerInfo.size());
    } else {
        writeBE32(buf, static_cast<uint32_t>(lmiTotal));
        writeBE32(buf, static_cast<uint32_t>(layerInfo.size()));
    }
    buf.insert(buf.end(), layerInfo.begin(), layerInfo.end());
    writeBE32(buf, 0); // Global layer mask info

    // 5. Composite Image Data (planar raw R, G, B, A)
    TiledCanvas comp = Compositor::compositeDocument(doc);
    auto compRgba = comp.toRGBA8();
    writeBE16(buf, 0); // Raw
    for (int c = 0; c < 4; ++c) {
        for (size_t px = 0; px < static_cast<size_t>(w) * h; ++px) {
            buf.push_back(compRgba[px * 4 + c]);
        }
    }

    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    return ofs.good();
}

PsdReadResult PsdCodec::read(const std::string& path) {
    PsdReadResult res;
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) { res.error = "Cannot open file"; return res; }
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    if (data.size() < 26 || std::memcmp(data.data(), "8BPS", 4) != 0) {
        res.error = "Invalid PSD/PSB signature";
        return res;
    }

    res.header.version = readBE16(&data[4]);
    bool isPsb = (res.header.version == 2);
    if (res.header.version != 1 && res.header.version != 2) {
        res.error = "Unsupported PSD version";
        return res;
    }
    res.header.channels = readBE16(&data[12]);
    res.header.height = readBE32(&data[14]);
    res.header.width = readBE32(&data[18]);
    res.header.depth = readBE16(&data[22]);
    res.header.colorMode = readBE16(&data[24]);

    DocumentSpec spec;
    spec.width = static_cast<int>(res.header.width);
    spec.height = static_cast<int>(res.header.height);
    spec.bitDepth = (res.header.depth == 16) ? BitDepth::Bits16 : BitDepth::Bits8;
    spec.colorMode = (res.header.colorMode == 1) ? ColorMode::Grayscale
                   : (res.header.colorMode == 4) ? ColorMode::CMYK : ColorMode::RGB;
    res.document = Document(spec);
    res.document.layerStack().layers().clear();

    size_t pos = 26;
    if (pos + 4 > data.size()) { res.error = "Truncated ColorModeData"; return res; }
    uint32_t cmLen = readBE32(&data[pos]); pos += 4 + cmLen;
    if (pos + 4 > data.size()) { res.error = "Truncated ImageResources"; return res; }
    uint32_t irLen = readBE32(&data[pos]); pos += 4 + irLen;

    // Layer and Mask Info
    if (pos + (isPsb ? 8 : 4) > data.size()) { res.error = "Truncated LayerMaskInfo"; return res; }
    uint64_t lmiLen = isPsb ? readBE64(&data[pos]) : readBE32(&data[pos]);
    pos += (isPsb ? 8 : 4);
    size_t lmiEnd = pos + static_cast<size_t>(lmiLen);

    if (lmiLen > 0 && pos + (isPsb ? 8 : 4) <= data.size()) {
        uint64_t liLen = isPsb ? readBE64(&data[pos]) : readBE32(&data[pos]);
        pos += (isPsb ? 8 : 4);
        if (liLen > 0 && pos + 2 <= data.size()) {
            int16_t rawCount = static_cast<int16_t>(readBE16(&data[pos]));
            pos += 2;
            int layerCount = std::abs(rawCount);

            struct ParsedRec {
                int top, left, bottom, right;
                std::vector<std::pair<int16_t, uint64_t>> chInfo;
                BlendMode bm;
                float opacity;
                bool clipping, visible;
                std::string name;
            };
            std::vector<ParsedRec> recs;
            for (int i = 0; i < layerCount && pos + 18 <= lmiEnd; ++i) {
                ParsedRec r;
                r.top = static_cast<int32_t>(readBE32(&data[pos])); pos += 4;
                r.left = static_cast<int32_t>(readBE32(&data[pos])); pos += 4;
                r.bottom = static_cast<int32_t>(readBE32(&data[pos])); pos += 4;
                r.right = static_cast<int32_t>(readBE32(&data[pos])); pos += 4;
                uint16_t chCnt = readBE16(&data[pos]); pos += 2;
                for (uint16_t c = 0; c < chCnt && pos + (isPsb ? 10 : 6) <= lmiEnd; ++c) {
                    int16_t cid = static_cast<int16_t>(readBE16(&data[pos])); pos += 2;
                    uint64_t clen = isPsb ? readBE64(&data[pos]) : readBE32(&data[pos]); pos += (isPsb ? 8 : 4);
                    r.chInfo.push_back({cid, clen});
                }
                if (pos + 16 > lmiEnd) break;
                pos += 4; // '8BIM'
                r.bm = fourCCToBlendMode(reinterpret_cast<const char*>(&data[pos])); pos += 4;
                r.opacity = ColorEngine::u8ToFloat(data[pos++]);
                r.clipping = (data[pos++] != 0);
                uint8_t flags = data[pos++];
                r.visible = ((flags & 2) == 0);
                pos += 1; // filler
                uint32_t extraLen = readBE32(&data[pos]); pos += 4;
                size_t extraEnd = pos + extraLen;
                if (pos + 4 <= extraEnd) {
                    uint32_t maskLen = readBE32(&data[pos]); pos += 4 + maskLen;
                }
                if (pos + 4 <= extraEnd) {
                    uint32_t brLen = readBE32(&data[pos]); pos += 4 + brLen;
                }
                if (pos < extraEnd) {
                    uint8_t nlen = data[pos++];
                    if (pos + nlen <= extraEnd) {
                        r.name.assign(reinterpret_cast<const char*>(&data[pos]), nlen);
                    }
                }
                pos = extraEnd;
                recs.push_back(std::move(r));
            }

            // Read planar channel data for each layer
            for (const auto& r : recs) {
                int lw = std::max(0, r.right - r.left);
                int lh = std::max(0, r.bottom - r.top);
                auto& layer = res.document.layerStack().addLayer(LayerType::Pixel, r.name.empty() ? "Layer" : r.name, lw, lh);
                layer.offsetX = r.left;
                layer.offsetY = r.top;
                layer.blendMode = r.bm;
                layer.opacity = r.opacity;
                layer.clippingMask = r.clipping;
                layer.visible = r.visible;

                std::vector<uint8_t> rgba(static_cast<size_t>(lw) * lh * 4, 255);
                for (const auto& [cid, clen] : r.chInfo) {
                    size_t chStart = pos;
                    if (chStart + clen > data.size() || clen < 2) { pos = std::min(data.size(), chStart + static_cast<size_t>(clen)); continue; }
                    uint16_t comp = readBE16(&data[chStart]);
                    int dstCh = (cid == 0) ? 0 : (cid == 1) ? 1 : (cid == 2) ? 2 : (cid == -1) ? 3 : -1;
                    if (dstCh >= 0 && comp == 0) {
                        size_t avail = std::min(static_cast<size_t>(lw) * lh, static_cast<size_t>(clen - 2));
                        for (size_t px = 0; px < avail; ++px) rgba[px * 4 + dstCh] = data[chStart + 2 + px];
                    } else if (dstCh >= 0 && comp == 1) {
                        size_t rowBytesOff = chStart + 2;
                        size_t rleOff = rowBytesOff + static_cast<size_t>(lh) * (isPsb ? 4 : 2);
                        if (rleOff < chStart + clen) {
                            auto dec = decompressPackBits(&data[rleOff], static_cast<size_t>(chStart + clen - rleOff), static_cast<size_t>(lw) * lh);
                            for (size_t px = 0; px < dec.size(); ++px) rgba[px * 4 + dstCh] = dec[px];
                        }
                    }
                    pos = chStart + static_cast<size_t>(clen);
                }
                if (lw > 0 && lh > 0) layer.pixels.fromRGBA8(lw, lh, rgba.data());
            }
        }
    }

    res.success = true;
    return res;
}

} // namespace ps
