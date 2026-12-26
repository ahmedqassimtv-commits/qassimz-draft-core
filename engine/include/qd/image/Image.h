#pragma once
#include <array>
// Draft Core engine (EffectDraft Suite) - image buffer.
// Internal working format: 32-bit float RGBA, linear light, premultiplied alpha.
// This is the same convention used by professional compositors (Nuke, After Effects 32bpc):
// blending and blurring in linear premultiplied space avoids dark fringes and banding.
#include <cstdint>
#include <atomic>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "qd/core/Math.h"
#include "qd/core/Result.h"

namespace qd {

namespace detail {
// Frame-sized blocks are recycled: a fresh 33-133 MB block comes from the OS as untouched pages, and
// faulting them in on every frame cost more than decoding it. Blocks under 4 MB use the normal heap.
void* frameAlloc(size_t bytes);
void frameFree(void* p, size_t bytes) noexcept;
// Most bytes kept for reuse (by default what suits this computer: memory::recycledLimitFor). 0 disables reuse.
void setFramePoolLimit(size_t bytes);
size_t framePoolBytes();
void releaseFramePool();  // the blocks waiting now; the limit stays
} // namespace detail

// Allocator for pixels: leaves new elements uninitialised (a UHD float frame is 133 MB, and zeroing it
// on one thread before the real, parallel write cost more than decoding the frame) and recycles
// frame-sized blocks.
template <typename T>
struct DefaultInitAllocator : std::allocator<T> {
    using value_type = T;
    template <typename U> struct rebind { using other = DefaultInitAllocator<U>; };
    DefaultInitAllocator() = default;
    template <typename U> DefaultInitAllocator(const DefaultInitAllocator<U>&) noexcept {}
    T* allocate(size_t n) { return static_cast<T*>(detail::frameAlloc(n * sizeof(T))); }
    void deallocate(T* p, size_t n) noexcept { detail::frameFree(p, n * sizeof(T)); }
    template <typename U> bool operator==(const DefaultInitAllocator<U>&) const noexcept { return true; }
    template <typename U> void construct(U* p) noexcept { ::new (static_cast<void*>(p)) U; }
    template <typename U, typename... A> void construct(U* p, A&&... a) { ::new (static_cast<void*>(p)) U(std::forward<A>(a)...); }
};

class Image {
public:
    Image() = default;
    Image(const Image& other);
    Image& operator=(const Image& other);
    Image(Image&&) noexcept = default;
    Image& operator=(Image&&) noexcept = default;
    ~Image() = default;
    Image(int width, int height, Color fill = Color(0, 0, 0, 0));
    // Pixels left uninitialised: only for code that writes every pixel right away.
    static Image uninitialized(int width, int height);

    int width() const { return m_width; }
    int height() const { return m_height; }
    bool empty() const { return m_width <= 0 || m_height <= 0; }
    // What it takes in memory now: an 8-bit picture that nobody has asked the floats of takes a quarter.
    size_t memoryBytes() const {
        if (m_elsewhere.get()) return m_planes ? pixelCount() * 3 / 2 : pixelCount() * 4;
        return (m_unexpanded.get() ? 0 : pixelCount() * 4 * sizeof(float)) + (m_srgb8 ? m_srgb8->bytes.size() : 0);
    }
    size_t pixelCount() const { return static_cast<size_t>(m_width) * static_cast<size_t>(m_height); }

    // Writable access marks the 8-bit source below as stale (the pixels may change). Only an atomic flag is
    // written, so worker threads may each take rows of the same image at once (parallelFor fills do).
    float* data() { expanded(); m_srgb8Stale.set(); return m_pixels.data(); }
    const float* data() const { expanded(); return m_pixels.data(); }
    float* row(int y) { return data() + static_cast<size_t>(y) * m_width * 4; }
    const float* row(int y) const { return data() + static_cast<size_t>(y) * m_width * 4; }

    Color pixel(int x, int y) const;
    void setPixel(int x, int y, Color c);
    void fill(Color c);

    // Bilinear sample at continuous coords (pixel centers at +0.5). Outside -> transparent.
    Color sample(float x, float y) const;

    // Conversions to/from 8-bit sRGB, straight (non-premultiplied) alpha.
    static Image fromRGBA8(const uint8_t* src, int width, int height, int strideBytes);
    // The same, keeping the 8-bit pixels (decoded 8-bit video): GPU uploads send those 4 bytes per pixel
    // and expand them on the card with the same table, instead of 16 bytes of float. The floats themselves are made
    // when something first asks for them: a frame that only goes to the card and back to a window never needs them.
    static Image fromRGBA8(std::vector<uint8_t>&& src, int width, int height, int strideBytes);
    struct Srgb8 {
        std::vector<uint8_t> bytes;  // straight sRGB RGBA, rows `stride` bytes apart
        int stride = 0;
    };
    // The 8-bit pixels this image was made from, while nothing has written to it since (else null).
    std::shared_ptr<const Srgb8> srgb8Source() const {
        if (m_srgb8Stale.get()) return nullptr;
        if (m_elsewhere.get()) fetch();
        return m_srgb8;
    }

    // A picture as a window shows it, kept on the graphics card: straight sRGB, 8 bits a channel. A window on the same
    // card draws it from there, and the pixels come to memory only when somebody asks this image for them.
    // Where the pixels come from when they are not here yet.
    class Source {
    public:
        virtual ~Source() = default;
        virtual std::vector<std::uint8_t> pixels() const = 0;  // rows of width * 4 bytes; empty when they are lost
    };
    class OnCard : public Source {
    public:
        virtual void* handle() const = 0;            // a Direct3D 11 shared handle, good for as long as this lives
        virtual std::uint64_t serial() const = 0;    // one for each texture of this run, never used again
    };
    // A decoded 8-bit 4:2:0 frame as its file codes it. The graphics card turns it into colour in no time; turned into
    // colour here it cost more than decoding it, and then went up at nearly three times the size.
    class Planes : public Source {
    public:
        std::array<const std::uint8_t*, 3> data{};  // brightness; the two colours, or both in data[1] with data[2] null
        std::array<int, 3> stride{};
        float yFrom = 16, yScale = 1, rv = 0, gu = 0, gv = 0, bu = 0;  // codes to 8-bit R'G'B': y' = (y - yFrom) yScale
    };
    static Image fromPlanes(std::shared_ptr<const Planes> frame, int width, int height);
    std::shared_ptr<const Planes> planes() const { return m_srgb8Stale.get() ? nullptr : m_planes; }
    static Image fromCard(std::shared_ptr<const OnCard> picture, int width, int height);
    std::shared_ptr<const OnCard> onCard() const { return m_srgb8Stale.get() ? nullptr : m_card; }
    void toRGBA8(uint8_t* dst, int strideBytes) const;

    // Debug I/O: binary PPM/PAM (no external dependencies).
    Result<void> writePPM(const std::string& path) const;

private:
    int m_width = 0;
    int m_height = 0;
    void expanded() const { if (m_unexpanded.get()) expand(); }
    void expand() const;
    mutable std::vector<float, DefaultInitAllocator<float>> m_pixels;  // empty while m_unexpanded
    // Set once anything writes to the pixels. The pointer itself is only assigned while one thread owns the
    // image (construction, fromRGBA8, copies); the flag is what concurrent writers touch.
    struct StaleFlag {
        std::atomic<bool> v{false};
        StaleFlag() = default;
        StaleFlag(const StaleFlag& o) : v(o.v.load(std::memory_order_relaxed)) {}
        StaleFlag& operator=(const StaleFlag& o) { v.store(o.v.load(std::memory_order_relaxed), std::memory_order_relaxed); return *this; }
        void set() { v.store(true, std::memory_order_relaxed); }
        void clear() { v.store(false, std::memory_order_release); }
        bool get() const { return v.load(std::memory_order_acquire); }
    };
    void fetch() const;
    void fetchLocked() const;
    std::shared_ptr<const OnCard> m_card;
    std::shared_ptr<const Planes> m_planes;
    mutable std::shared_ptr<const Srgb8> m_srgb8;
    StaleFlag m_srgb8Stale;
    mutable StaleFlag m_unexpanded;  // only m_srgb8 holds the picture so far
    mutable StaleFlag m_elsewhere;   // and not even that: only m_card or m_planes does
};

using ImagePtr = std::shared_ptr<Image>;
using ConstImagePtr = std::shared_ptr<const Image>;

// Color space helpers.
float srgbToLinear(float v);
float linearToSrgb(float v);
// The exact tables fromRGBA8 uses: [0..255] 8-bit sRGB code -> linear, [256..511] 8-bit alpha -> 0..1.
const std::array<float, 512>& rgba8ToFloatTable();

} // namespace qd
