#pragma once

#include "document/document.hpp"

namespace ps {

class Compositor {
public:
    static ColorRGBA blend(const ColorRGBA& dst, const ColorRGBA& src, BlendMode mode);
    static TiledCanvas compositeDocument(const Document& doc);
    static void flattenDocument(Document& doc);
};

} // namespace ps
