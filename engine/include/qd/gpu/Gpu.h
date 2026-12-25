#pragma once
// Draft Core engine (EffectDraft Suite) - GPU compute abstraction.
//
// One code path for every GPU vendor:
//   NVIDIA / AMD / Intel / Qualcomm  -> Vulkan 1.1+ (Windows, Linux, Android)
//   Apple Silicon / Intel Macs       -> Vulkan via MoltenVK (translates to Metal)
// The CPU implementation in ImageOps stays the reference: every GPU kernel is
// tested against it pixel by pixel (see tests/test_gpu.cpp).
//
// Images live on the GPU as float RGBA, linear, premultiplied - the exact same
// memory layout as qd::Image - so a node can move between CPU and GPU freely.
#include <functional>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "qd/image/ImageOps.h"

namespace qd::gpu {

struct AdapterInfo {
    int index = 0;
    std::string name;      // "NVIDIA GeForce RTX 4080", "Apple M3 Max", "AMD Radeon RX 7900"...
    std::string vendor;    // NVIDIA, AMD, Intel, Apple, Qualcomm, Software
    std::string api;       // "Vulkan 1.3"
    std::string driver;
    bool discrete = false;
    bool software = false; // CPU emulation (llvmpipe/lavapipe/SwiftShader)
    uint64_t memoryBytes = 0;
};

class Texture {
public:
    virtual ~Texture() = default;
    int width() const { return m_w; }
    int height() const { return m_h; }

protected:
    int m_w = 0, m_h = 0;
};
using TexturePtr = std::shared_ptr<Texture>;

// Generic kernel launch: up to 4 textures (binding 0..3) + up to 128 bytes of push constants
// + an optional float table (binding 4: LUTs, curve tables, blur weights).
struct Dispatch {
    std::string kernel;
    std::vector<Texture*> textures;
    const void* params = nullptr;
    size_t paramsSize = 0;
    std::span<const float> table{};
    int groupsX = 1, groupsY = 1;
};

// The card said no: the driver was reset or the card went away (lost: this Device is of no more use), or the picture is
// larger than it can bind. A card that is out of memory throws std::bad_alloc, as memory does everywhere.
class DeviceError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class Device {
public:
    virtual ~Device() = default;
    virtual bool lost() const { return false; }
    // Gives back the memory kept for the next frame. For a program that has stopped playing, or that nobody looks at.
    virtual void releaseIdleMemory() {}
    virtual const AdapterInfo& info() const = 0;

    virtual TexturePtr create(int w, int h) = 0;
    virtual TexturePtr upload(const Image& img) = 0;
    virtual Image download(Texture& tex) = 0; // waits for queued work
    virtual void dispatch(const Dispatch& d) = 0;
    virtual void finish() = 0;                // submit queued work and wait
    // The kernels are compiled for this card when each is first used, which is where a first effect hesitates. A program
    // that is still starting has them compiled ahead, one at a time, so work that is already going is let through between.
    virtual int kernelCount() const { return 0; }
    virtual void prepareKernel([[maybe_unused]] int index) {}
    virtual std::string kernelName([[maybe_unused]] int index) const { return {}; }
    // Raw bytes on the device, for compact transfers (the texture's size is nominal: bytes / 16 x 1).
    virtual TexturePtr uploadBytes(const void* data, size_t bytes) = 0;
    virtual TexturePtr createBytes(size_t bytes) = 0;
    // The same as uploadBytes, for what does not lie in one piece: `fill` writes all of it, in order.
    virtual TexturePtr uploadFilled(size_t bytes, const std::function<void(uint8_t*)>& fill);
    // Waits for queued work, then hands the first `bytes` of tex to `consume` straight from transfer memory.
    virtual void downloadBytes(Texture& tex, size_t bytes, const std::function<void(const uint8_t*)>& consume) = 0;

    // ---- compact transfers (a quarter / half of the float traffic; results within float rounding)
    // An image: its 8-bit source when it still has one (expanded on the card with rgba8ToFloatTable,
    // identical to the CPU), else its float pixels.
    TexturePtr uploadImage(const Image& img);
    // A frame back as half floats (8 bytes per pixel), unpacked on the CPU from transfer memory.
    Image downloadHalf(Texture& tex);
    // As a window shows it: straight sRGB, 8 bits a channel, a quarter of the traffic of floats.
    Image downloadSrgb8(Texture& tex);
    // The same picture left on the card for a window to draw (Image::onCard); fetched as above where that cannot be.
    Image forWindow(Texture& tex);
    // Whether forWindow has a way to leave it there: Windows, and a driver that shares with Direct3D 11.
    virtual bool sharesWithWindows() const { return false; }

    // ---- built-in operations (mirror ImageOps 1:1)
    void fill(Texture& dst, Color premultiplied);
    void composite(Texture& dst, Texture& src, const Mat3& transform, float opacity, BlendMode mode);
    TexturePtr gaussianBlur(Texture& src, float radius);
    void colorAdjust(Texture& img, const ColorAdjust& adj);
    TexturePtr mix(Texture& a, Texture& b, float t);
    // Per-pixel effect kernel ("pixel_ops" uber shader). op = PixelOp code, p = up to 16 floats.
    void pixelOp(Texture& img, int op, std::span<const float> p, std::span<const float> table = {});
    TexturePtr copy(Texture& src);

protected:
    // `packed` holds w x h pixels of 4 bytes, row after row. Null: no room left for it, or it cannot be shared.
    virtual std::shared_ptr<const Image::OnCard> share([[maybe_unused]] Texture& packed, [[maybe_unused]] int w, [[maybe_unused]] int h) { return nullptr; }

private:
    TexturePtr uploadPlanes(const Image::Planes& frame, int w, int h);
    TexturePtr packSrgb8(Texture& tex);
    Image fetchSrgb8(Texture& packed, int w, int h);
};
using DevicePtr = std::shared_ptr<Device>;

// Codes understood by the pixel_ops kernel (shared with shaders/pixel_ops.comp).
enum PixelOp : int {
    OpInvert = 1, OpThreshold = 2, OpPosterize = 3, OpHueSatLight = 4, OpTint = 5,
    OpBlackWhite = 6, OpBrightContrast = 7, OpLevels = 8, OpCurvesLut = 9, OpChromaKey = 10,
    OpLumaKey = 11, OpOpacity = 12, OpVignette = 13, OpExtractHighlights = 14, OpSolarize = 15,
    OpChannelMixer = 16, OpLumetriBasic = 17, OpColorBalance = 18, OpVibrance = 19, OpLut3D = 20,
    OpGammaCorrection = 21, OpExtract = 22, OpProcAmp = 23, OpColorPass = 24, OpChangeToColor = 25,
    OpGradeCurves = 26, OpHslSecondary = 27, OpColorMode = 28, OpDetailMoments = 29, OpDetailLine = 30,
    OpCreative = 31, OpLensVignette = 32,
};

std::vector<AdapterInfo> enumerateAdapters();
// Which to try first: a card of its own before one built into the processor, of two alike the one with more memory, and a
// card drawn in software last. Each entry is an AdapterInfo::index.
std::vector<int> adapterOrder(std::vector<AdapterInfo> adapters);
// index < 0: pick best (discrete > integrated > software). Returns null if no GPU/driver.
DevicePtr createDevice(int index = -1);
// Shared engine-wide device (lazily created; null when unavailable).
DevicePtr defaultDevice();
// The device to go on with after `lost` was lost: a new one, or none when the card does not come back or keeps being
// lost (three in one run), and everything is rendered on the processor from then on.
DevicePtr replaceLostDevice(const DevicePtr& lost);
// The shared device only if it has already been created. Never creates one, so a caller that must not block on a
// driver - the interface thread, inside a paint - can ask whether the GPU is ready and carry on without it.
DevicePtr defaultDeviceIfReady();
// How many times this process has created a device on a caller's thread by asking for one (defaultDevice). It exists so
// a test can prove that a path which must not block - opening a clip, painting a frame - never does it. Diagnostic only.
int synchronousDeviceCreations();
void setDefaultDevice(DevicePtr d);

} // namespace qd::gpu
