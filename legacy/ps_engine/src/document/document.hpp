#pragma once

#include "layers/layer_engine.hpp"
#include <string>
#include <unordered_map>
#include <vector>

namespace ps {

struct Guide {
    bool vertical = true;
    float positionPx = 0.0f;
};

struct GridConfig {
    bool visible = false;
    bool snapToGrid = true;
    float spacingPx = 32.0f;
    int subdivisions = 4;
};

struct DocumentSpec {
    std::string title = "Untitled-1";
    int width = 1920;
    int height = 1080;
    float resolutionDpi = 72.0f;
    ColorMode colorMode = ColorMode::RGB;
    BitDepth bitDepth = BitDepth::Bits8;
    WorkingProfile profile = WorkingProfile::sRGB;
    float pixelAspectRatio = 1.0f;
    ColorRGBA background{1, 1, 1, 1};
};

class Document {
public:
    explicit Document(const DocumentSpec& spec = DocumentSpec{});

    const DocumentSpec& spec() const { return spec_; }
    DocumentSpec& spec() { return spec_; }

    LayerStack& layerStack() { return layers_; }
    const LayerStack& layerStack() const { return layers_; }

    ViewportState& viewport() { return viewport_; }
    const ViewportState& viewport() const { return viewport_; }

    void addGuide(bool vertical, float posPx);
    const std::vector<Guide>& guides() const { return guides_; }
    float snapCoordinate(bool isX, float coordPx, float thresholdPx = 6.0f) const;

    GridConfig& grid() { return grid_; }
    void setMetadata(const std::string& key, const std::string& val) { metadata_[key] = val; }
    std::string getMetadata(const std::string& key) const;

    // Document geometry operations (Part 5)
    void resizeImage(int newW, int newH);
    void resizeCanvas(int newW, int newH, int anchorOffsetX = 0, int anchorOffsetY = 0);
    void crop(int x, int y, int newW, int newH);
    Document duplicate(const std::string& newTitle) const;

    bool dirty() const { return dirty_; }
    void markDirty(bool d = true) { dirty_ = d; }

private:
    DocumentSpec spec_;
    LayerStack layers_;
    ViewportState viewport_;
    std::vector<Guide> guides_;
    GridConfig grid_;
    std::unordered_map<std::string, std::string> metadata_;
    bool dirty_ = false;
};

} // namespace ps
