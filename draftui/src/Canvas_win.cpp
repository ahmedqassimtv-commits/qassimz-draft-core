// DraftUI - Canvas on Direct2D (WIC bitmap target) and DirectWrite (fonts loaded from files, Arabic falling back to
// Vazirmatn). The software target is used so a test draws the same pixels on any machine, GPU or not.
#include "draftui/Recolour.h"
#include "draftui/Assets.h"
#include "draftui/Canvas.h"

#include <windows.h>
#include <d2d1_3.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <shlwapi.h>
#include <dwrite_3.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>
#include <array>
#include <string_view>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace draftui {
namespace {
using Microsoft::WRL::ComPtr;

std::wstring widen(std::string_view s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring out(std::size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n);
    return out;
}

D2D1_COLOR_F toD2D(Color c) {
    return D2D1::ColorF(c.r() / 255.0f, c.g() / 255.0f, c.b() / 255.0f, c.a() / 255.0f);
}

std::string hr(const char* what, HRESULT h) {
    char buf[64];
    std::snprintf(buf, sizeof buf, " (0x%08lX)", static_cast<unsigned long>(h));
    return std::string(what) + buf;
}

// Arabic script blocks (Arabic, Supplement, Extended-A, Presentation Forms A and B).
constexpr DWRITE_UNICODE_RANGE kArabic[] = {
    {0x0600, 0x06FF}, {0x0750, 0x077F}, {0x08A0, 0x08FF}, {0xFB50, 0xFDFF}, {0xFE70, 0xFEFF}};

// Left to choose, DirectWrite smooths small text sideways only: the tops and bottoms of round letters stay stepped,
// which shows most in Arabic and reads as drawn, not set. Symmetric smooths both ways. The screen's own gamma, contrast
// and ClearType strength stay as the person tuned them in Windows. A failure leaves the target's own choice.
void smoothText(ID2D1RenderTarget* target, IDWriteFactory5* dwrite, HWND window) {
    ComPtr<IDWriteRenderingParams> own, smooth;
    HRESULT h = window ? dwrite->CreateMonitorRenderingParams(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &own)
                       : dwrite->CreateRenderingParams(&own);
    if (SUCCEEDED(h))
        h = static_cast<IDWriteFactory*>(dwrite)->CreateCustomRenderingParams(
            own->GetGamma(), own->GetEnhancedContrast(), own->GetClearTypeLevel(), own->GetPixelGeometry(),
            DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC, &smooth);
    if (SUCCEEDED(h)) target->SetTextRenderingParams(smooth.Get());
}
}  // namespace

struct Canvas::Impl {
    // First, so it goes last: everything below is COM, and with the last user of COM on this thread gone Windows may
    // unload the code those objects are released through.
    struct Com {
        bool up = false;
        Com() = default;
        Com(const Com&) = delete;
        Com& operator=(const Com&) = delete;
        ~Com() { if (up) CoUninitialize(); }
    } com;
    int width = 0, height = 0;
    Scale scale;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<ID2D1Factory> d2d;
    ComPtr<ID2D1RenderTarget> target;
    ComPtr<ID2D1HwndRenderTarget> window;  // set when the Canvas draws into a window
    // A window that shows moving pictures: Direct2D on a Direct3D 11 device of its own, which can open what the engine left
    // on the card. The chain has one buffer that keeps what was drawn, as the plain window target does.
    ComPtr<ID3D11Device> d3d;
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<ID2D1DeviceContext> direct;
    bool openDirect();
    bool aimAtChain();
    struct OnCard { ComPtr<ID2D1Bitmap1> bitmap; std::uint64_t seen = 0; };
    std::unordered_map<std::uint64_t, OnCard> onCard;
    HWND hwnd = nullptr;
    std::vector<std::uint8_t> frame;       // BGRA copy of the last image handed to drawImage
    // Text formats by family / size / weight / alignment: creating one per draw made every repaint slow.
    std::map<std::string, ComPtr<IDWriteTextFormat>> formats;
    std::map<std::uint32_t, ComPtr<ID2D1SolidColorBrush>> brushes;
    std::map<std::string, ComPtr<ID2D1Bitmap>> images;  // drawImageFile, by path
    std::set<std::string> undecodable;                   // drawImageFile: paths that failed, so each is logged once
    std::map<std::string, std::string> svgText;           // drawSvg: file contents, by path
    std::map<std::string, ComPtr<ID2D1SvgDocument>> svgs; // drawSvg: documents by path, colour and pixel size
    ComPtr<ID2D1DeviceContext5> dc5;                      // SVG drawing (Windows 10 1703+); null when missing
    bool dc5Asked = false;
    ComPtr<IDWriteFactory5> dwrite;
    ComPtr<IDWriteFontCollection1> fonts;
    ComPtr<IDWriteFontFallback> fallback;
    std::vector<std::uint8_t> pixels;  // premultiplied BGRA, filled by end()

    ComPtr<ID2D1SolidColorBrush> brush(Color c) {
        if (brushes.size() > 2048) brushes.clear();  // a colour on its way to another passes through many
        auto& b = brushes[c.rgba];
        if (!b) target->CreateSolidColorBrush(toD2D(c), &b);
        return b;
    }
    ComPtr<ID2D1Bitmap> piece;  // keep()
    struct Before { D2D1_MATRIX_3X2_F transform{}; bool layer = false; };
    std::vector<Before> moved;  // pushMoved
    bool mirror = false;  // right-to-left layout: setMirror
    float designWidth() const { return scale.factor() > 0 ? float(width) / scale.factor() : float(width); }
    // A design-px x mirrored about the middle. Left-to-right is the identity, so nothing pays for the switch.
    float mx(float x) const { return mirror ? designWidth() - x : x; }
    // Mirroring happens on the snapped device rectangle, not on the design rectangle: snapping first and mirroring
    // after keeps every edge on the same whole pixel it lands on when the layout is not mirrored. Mirroring the design
    // rectangle first leaves a half-pixel whenever the design width does not divide the device width, and a text box
    // that starts on a half pixel is drawn with soft glyphs - which is what made the Arabic look blurred next to the
    // English on the same screen.
    PixelRect mirrorPixels(PixelRect p) const {
        if (!mirror) return p;
        p.x = width - (p.x + p.w);
        return p;
    }
    ComPtr<IDWriteTextFormat> format(const TextStyle& style);
    std::map<std::string, std::array<float, 10>, std::less<>> digits;  // the figures' own widths, by font, weight and size
    void evenDigits(IDWriteTextLayout* layout, IDWriteTextFormat* format, std::wstring_view text, const TextStyle& style);
    Color accent{0};  // setPictureAccent
    ComPtr<ID2D1Bitmap> picture(const std::string& path, Color as = {0});
    HRESULT recoloured(IWICBitmapSource* from, Color as, ComPtr<ID2D1Bitmap>& to);
    // Pixels as a bitmap of this target, into the one given when it has the same size.
    ComPtr<ID2D1Bitmap> upload(const std::uint8_t* rgba, int width, int height, int stride, ComPtr<ID2D1Bitmap> into);
    ID2D1Bitmap* stamped(const std::uint8_t* rgba, int width, int height, int stride, std::string_view slot, std::uint64_t stamp);
    void fillPhoto(ID2D1Bitmap* bmp, const Rect& r, float radius, float zoom, Point focus, float opacity);
    void drawFitted(ID2D1Bitmap* bmp, int width, int height, const Rect& r);  // whole, in the middle of r
    struct Kept {
        ComPtr<ID2D1Bitmap> bitmap;
        std::uint64_t stamp = 0;
        int width = 0, height = 0;
        std::uint64_t seen = 0;  // the frame it was last drawn in
    };
    std::uint64_t paintNo = 0;
    // Lines of text as they were laid out: nearly all of them are the same in the next paint, and laying one out is what
    // a paint of text costs.
    struct Line {
        ComPtr<IDWriteTextLayout> layout;
        float dy = 0, width = 0;
        std::uint64_t seen = 0;
    };
    std::unordered_map<std::string, Line> lines;
    std::string lineKey(std::string_view utf8, const TextStyle& st, float wide, float high) const {
        char head[96];
        std::snprintf(head, sizeof head, "|%.3f|%d|%d|%d%d%d%d|%.3f|%.2f|%.2f|", double(st.size * scale.factor()), int(st.weight), int(st.align), int(st.wrap), int(st.ellipsis),
                      int(st.fromRight), int(st.evenDigits), double(st.lineHeight), double(wide), double(high));
        std::string key(st.family);
        return key.append(head).append(utf8);
    }
    std::unordered_map<std::string, Kept> pictures;  // the monitors' pictures, by the place they are shown in
    D2D1_RECT_F pixelRect(const Rect& r) const {
        const PixelRect p = mirrorPixels(scale.snap(r));
        return D2D1::RectF(float(p.x), float(p.y), float(p.x + p.w), float(p.y + p.h));
    }
};

// Room on both sides of the narrow figures, so all ten are as wide as the widest.
void Canvas::Impl::evenDigits(IDWriteTextLayout* layout, IDWriteTextFormat* with, std::wstring_view text, const TextStyle& style) {
    ComPtr<IDWriteTextLayout1> spaced;
    if (!style.evenDigits || FAILED(layout->QueryInterface(IID_PPV_ARGS(&spaced)))) return;
    const std::string key = std::string(style.family) + '|' + std::to_string(int(style.weight)) + '|' + std::to_string(style.size * scale.factor());
    const auto [at, fresh] = digits.try_emplace(key);
    if (fresh)
        for (int d = 0; d < 10; ++d) {
            const wchar_t c = wchar_t(L'0' + d);
            ComPtr<IDWriteTextLayout> one;
            DWRITE_TEXT_METRICS metrics{};
            if (SUCCEEDED(dwrite->CreateTextLayout(&c, 1, with, 1000.0f, 1000.0f, &one)) && SUCCEEDED(one->GetMetrics(&metrics)))
                at->second[std::size_t(d)] = metrics.widthIncludingTrailingWhitespace;
        }
    const float cell = *std::ranges::max_element(at->second);
    for (UINT32 i = 0; i < UINT32(text.size()); ++i)
        if (text[i] >= L'0' && text[i] <= L'9') {
            const float side = (cell - at->second[std::size_t(text[i] - L'0')]) / 2;
            spaced->SetCharacterSpacing(side, side, 0, {i, 1});
        }
}

Canvas::Canvas(std::unique_ptr<Impl> impl) : m(std::move(impl)) {}
Canvas::~Canvas() = default;

qd::Result<std::unique_ptr<Canvas>> Canvas::create(int widthPx, int heightPx, Scale scale) {
    if (widthPx <= 0 || heightPx <= 0) return qd::makeError("draftui: canvas size must be positive");
    auto impl = std::make_unique<Impl>();
    impl->width = widthPx;
    impl->height = heightPx;
    impl->scale = scale;
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    impl->com.up = SUCCEEDED(co);  // RPC_E_CHANGED_MODE: COM is already up on this thread, which is fine
    HRESULT h = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&impl->wic));
    if (FAILED(h)) return qd::makeError(hr("draftui: WIC is not available", h));
    h = impl->wic->CreateBitmap(UINT(widthPx), UINT(heightPx), GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad,
                                &impl->bitmap);
    if (FAILED(h)) return qd::makeError(hr("draftui: the canvas bitmap could not be created", h));
    h = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, impl->d2d.GetAddressOf());
    if (FAILED(h)) return qd::makeError(hr("draftui: Direct2D is not available", h));
    const auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f);  // one DIP per device pixel: the Canvas applies the Scale itself and snaps to pixels
    h = impl->d2d->CreateWicBitmapRenderTarget(impl->bitmap.Get(), props, &impl->target);
    if (FAILED(h)) return qd::makeError(hr("draftui: the Direct2D target could not be created", h));
    impl->target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);  // the bitmap has alpha: no ClearType
    h = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5),
                            reinterpret_cast<IUnknown**>(impl->dwrite.GetAddressOf()));
    if (FAILED(h)) return qd::makeError(hr("draftui: DirectWrite 5 is not available (Windows 10 1703 or later)", h));
    smoothText(impl->target.Get(), impl->dwrite.Get(), nullptr);
    return std::unique_ptr<Canvas>(new Canvas(std::move(impl)));
}

qd::Result<std::unique_ptr<Canvas>> Canvas::createForWindow(void* hwndPtr, Scale scale, bool monitors) {
    HWND hwnd = static_cast<HWND>(hwndPtr);
    RECT rc{};
    if (!hwnd || !GetClientRect(hwnd, &rc)) return qd::makeError("draftui: no window to draw into");
    auto impl = std::make_unique<Impl>();
    impl->hwnd = hwnd;
    impl->width = std::max(1L, rc.right - rc.left);
    impl->height = std::max(1L, rc.bottom - rc.top);
    impl->scale = scale;
    HRESULT h = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, impl->d2d.GetAddressOf());
    if (FAILED(h)) return qd::makeError(hr("draftui: Direct2D is not available", h));
    if (monitors && impl->openDirect()) {
        impl->target = impl->direct;
    } else {
    const auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
        96.0f, 96.0f);
    h = impl->d2d->CreateHwndRenderTarget(
        props, D2D1::HwndRenderTargetProperties(hwnd, D2D1::SizeU(UINT32(impl->width), UINT32(impl->height)),
                                                D2D1_PRESENT_OPTIONS_RETAIN_CONTENTS),  // a paint may leave parts as they were
        &impl->window);
    if (FAILED(h)) return qd::makeError(hr("draftui: the window target could not be created", h));
    impl->target = impl->window;
    }
    // The window target is opaque (ALPHA_MODE_IGNORE), so ClearType is available and is what keeps small text sharp:
    // greyscale antialiasing on a dark background is what made every label look blurred. The off-screen bitmap keeps
    // greyscale because it has an alpha channel, where ClearType cannot be used.
    impl->target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    h = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5),
                            reinterpret_cast<IUnknown**>(impl->dwrite.GetAddressOf()));
    if (FAILED(h)) return qd::makeError(hr("draftui: DirectWrite 5 is not available (Windows 10 1703 or later)", h));
    smoothText(impl->target.Get(), impl->dwrite.Get(), hwnd);
    return std::unique_ptr<Canvas>(new Canvas(std::move(impl)));
}

void Canvas::resize(int widthPx, int heightPx) {
    m->width = std::max(1, widthPx);
    m->height = std::max(1, heightPx);
    if (m->chain) {  // the buffer can be made again only when nothing holds it
        m->direct->SetTarget(nullptr);
        if (SUCCEEDED(m->chain->ResizeBuffers(0, UINT(m->width), UINT(m->height), DXGI_FORMAT_UNKNOWN, 0))) (void)m->aimAtChain();
    }
    if (m->window) m->window->Resize(D2D1::SizeU(UINT32(m->width), UINT32(m->height)));
}

void Canvas::setScale(Scale scale) {
    m->lines.clear();
    m->scale = scale;
    m->formats.clear();
}

void Canvas::setMirror(bool on) { m->mirror = on; }
bool Canvas::mirror() const { return m->mirror; }

namespace {
// RGBA -> BGRA, a whole pixel at a time (opaque video: nothing to premultiply), in a form the compiler vectorises.
void swapRedAndBlue(const std::uint8_t* from, std::uint8_t* to, int width) {
    for (int x = 0; x < width; ++x) {
        std::uint32_t v;
        std::memcpy(&v, from + std::size_t(x) * 4, 4);
        v = (v & 0xFF00FF00u) | ((v >> 16) & 0xFFu) | ((v & 0xFFu) << 16);
        std::memcpy(to + std::size_t(x) * 4, &v, 4);
    }
}
}  // namespace

ComPtr<ID2D1Bitmap> Canvas::Impl::upload(const std::uint8_t* rgba, int width, int height, int stride, ComPtr<ID2D1Bitmap> into) {
    frame.resize(std::size_t(width) * std::size_t(height) * 4);
    for (int y = 0; y < height; ++y)
        swapRedAndBlue(rgba + std::size_t(y) * std::size_t(stride), &frame[std::size_t(y) * std::size_t(width) * 4], width);
    if (into) {
        const D2D1_SIZE_U had = into->GetPixelSize();
        if (had.width == UINT32(width) && had.height == UINT32(height) &&
            SUCCEEDED(into->CopyFromMemory(nullptr, frame.data(), UINT32(width) * 4)))
            return into;
    }
    ComPtr<ID2D1Bitmap> bmp;
    const auto props = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(target->CreateBitmap(D2D1::SizeU(UINT32(width), UINT32(height)), frame.data(), UINT32(width) * 4, props, &bmp))) return {};
    return bmp;
}

void Canvas::Impl::drawFitted(ID2D1Bitmap* bmp, int width, int height, const Rect& r) {
    const D2D1_RECT_F box = pixelRect(r);
    const float bw = box.right - box.left, bh = box.bottom - box.top;
    const float k = std::min(bw / float(width), bh / float(height));
    const float w = float(width) * k, h = float(height) * k;
    const float x = std::round(box.left + (bw - w) / 2), y = std::round(box.top + (bh - h) / 2);
    const float rw = std::max(1.0f, std::round(w)), rh = std::max(1.0f, std::round(h));
    const D2D1_RECT_F dest = D2D1::RectF(x, y, x + rw, y + rh);
    if (!dc5Asked) {
        dc5Asked = true;
        target.As(&dc5);
    }
    if (dc5 && (int(rw) != width || int(rh) != height)) {
        dc5->DrawBitmap(bmp, &dest, 1.0f, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, nullptr, nullptr);
        return;
    }
    target->DrawBitmap(bmp, dest, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}

void Canvas::drawImage(const std::uint8_t* rgba, int width, int height, int stride, const Rect& r) {
    if (!rgba || width <= 0 || height <= 0) return;
    if (const auto bmp = m->upload(rgba, width, height, stride, {})) m->drawFitted(bmp.Get(), width, height, r);
}

void Canvas::drawImage(const std::uint8_t* rgba, int width, int height, int stride, const Rect& r, std::string_view slot, std::uint64_t stamp) {
    if (!rgba || width <= 0 || height <= 0) return;
    if (ID2D1Bitmap* bmp = m->stamped(rgba, width, height, stride, slot, stamp)) m->drawFitted(bmp, width, height, r);
}

ID2D1Bitmap* Canvas::Impl::stamped(const std::uint8_t* rgba, int width, int height, int stride, std::string_view slot, std::uint64_t stamp) {
    if (pictures.size() > 512) {
        std::unordered_map<std::string, Kept> keep;
        for (const char* hot : {"program", "source"})
            if (auto it = pictures.find(hot); it != pictures.end()) keep.emplace(hot, std::move(it->second));
        pictures.swap(keep);
    }
    auto& kept = pictures[std::string(slot)];
    if (!(kept.bitmap && kept.stamp == stamp && kept.width == width && kept.height == height)) {
        kept.bitmap = upload(rgba, width, height, stride, kept.bitmap);
        kept.stamp = stamp;
        kept.width = width;
        kept.height = height;
    }
    kept.seen = paintNo;
    return kept.bitmap.Get();
}

bool Canvas::drawKept(const Rect& r, std::string_view slot, std::uint64_t stamp) {
    const auto it = m->pictures.find(std::string(slot));
    if (it == m->pictures.end() || !it->second.bitmap || it->second.stamp != stamp) return false;
    it->second.seen = m->paintNo;
    m->drawFitted(it->second.bitmap.Get(), it->second.width, it->second.height, r);
    return true;
}

bool Canvas::Impl::openDirect() {
    ComPtr<IDXGIDevice1> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    ComPtr<ID2D1Factory1> d2d1;
    ComPtr<ID2D1Device> device;
    // A card of its own, not Windows' software one: with that there is nothing on a card to draw from.
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &d3d, nullptr, nullptr)) ||
        FAILED(d3d.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))) || FAILED(d2d.As(&d2d1)) ||
        FAILED(d2d1->CreateDevice(dxgi.Get(), &device)) || FAILED(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &direct)))
        return false;
    DXGI_SWAP_CHAIN_DESC1 d{};
    d.Width = UINT(width);
    d.Height = UINT(height);
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 1;
    d.SwapEffect = DXGI_SWAP_EFFECT_SEQUENTIAL;  // what was drawn stays: a paint may leave parts as they were
    if (FAILED(factory->CreateSwapChainForHwnd(d3d.Get(), hwnd, &d, nullptr, nullptr, &chain))) return false;
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
    dxgi->SetMaximumFrameLatency(1);
    direct->SetDpi(96.0f, 96.0f);
    if (aimAtChain()) return true;
    chain.Reset();
    return false;
}

bool Canvas::Impl::aimAtChain() {
    ComPtr<IDXGISurface> surface;
    ComPtr<ID2D1Bitmap1> into;
    const auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                                               D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
    if (FAILED(chain->GetBuffer(0, IID_PPV_ARGS(&surface))) || FAILED(direct->CreateBitmapFromDxgiSurface(surface.Get(), &props, &into))) return false;
    direct->SetTarget(into.Get());
    return true;
}

bool Canvas::drawsFromCard() const { return m->chain != nullptr; }

bool Canvas::drawCard(void* handle, std::uint64_t serial, const Rect& r) {
    if (!m->chain || !handle) return false;
    Impl::OnCard& kept = m->onCard[serial];
    if (!kept.bitmap) {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<IDXGISurface> surface;
        const auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_R8G8B8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
        if (FAILED(m->d3d->OpenSharedResource(static_cast<HANDLE>(handle), IID_PPV_ARGS(&texture))) || FAILED(texture.As(&surface)) ||
            FAILED(m->direct->CreateBitmapFromDxgiSurface(surface.Get(), &props, &kept.bitmap))) {
            m->onCard.erase(serial);
            return false;
        }
    }
    kept.seen = m->paintNo;
    const D2D1_SIZE_U size = kept.bitmap->GetPixelSize();
    m->drawFitted(kept.bitmap.Get(), int(size.width), int(size.height), r);
    return true;
}

// The decoded picture with its amber in another accent.
HRESULT Canvas::Impl::recoloured(IWICBitmapSource* from, Color as, ComPtr<ID2D1Bitmap>& to) {
    UINT w = 0, h = 0;
    if (const HRESULT hr = from->GetSize(&w, &h); FAILED(hr)) return hr;
    if (w == 0 || h == 0 || w > 16384 || h > 16384) return E_INVALIDARG;
    std::vector<BYTE> px(std::size_t(w) * h * 4);
    if (const HRESULT hr = from->CopyPixels(nullptr, w * 4, UINT(px.size()), px.data()); FAILED(hr)) return hr;
    recolourAmber(px.data(), std::size_t(w) * h, as, true);
    return target->CreateBitmap(D2D1::SizeU(w, h), px.data(), w * 4,
                                D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &to);
}

// A picture file as a bitmap of this target, decoded once and kept; null when it cannot be read.
ComPtr<ID2D1Bitmap> Canvas::Impl::picture(const std::string& path, Color as) {
    auto& bmp = images[as.a() ? path + "#" + std::to_string(as.rgba) : path];
    if (!bmp) {
        if (!wic) CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
        ComPtr<IWICBitmapDecoder> dec;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> conv;
        // From the sealed pack when the program has one, else from disk (assets::read decides).
        const auto bytes = assets::read(path);
        ComPtr<IWICStream> stream;
        if (!bytes || bytes->empty() || !wic || FAILED(wic->CreateStream(&stream)) ||
            FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes->data()), DWORD(bytes->size()))) ||
            FAILED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &dec)) ||
            FAILED(dec->GetFrame(0, &frame)) || FAILED(wic->CreateFormatConverter(&conv)) ||
            FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                    WICBitmapPaletteTypeCustom)) ||
            FAILED(as.a() ? recoloured(conv.Get(), as, bmp) : target->CreateBitmapFromWicBitmap(conv.Get(), nullptr, &bmp))) {
            // A picture that cannot be decoded draws a placeholder, not nothing. An empty rectangle reads as a design
            // choice, which is how 231 .webp board assets drew as nothing on every machine without the Store's WebP
            // package and reached the owner's screen before anyone saw it. The line in the log is the part that makes
            // the next one ours to find: written once per path, not once per frame.
            if (undecodable.insert(path).second)
                std::fprintf(stderr, "drawImageFile: %s could not be decoded; drawing a placeholder\n", path.c_str());
        }
    }
    return bmp;
}

void Canvas::setPictureAccent(Color accent) { m->accent = accent; }

void Canvas::drawImageFile(const std::string& path, const Rect& r, float opacity) {
    const auto bmp = m->picture(path, m->accent);
    if (!bmp) {
        const Color back = rgba(0x2A2A2AFF), mark = rgba(0xFFFFFF33);
        fillRect(r, back);
        strokeRect(r, 1, mark);
        const float ix = std::max(2.f, r.w * 0.25f), iy = std::max(2.f, r.h * 0.25f);
        line({r.x + ix, r.y + iy}, {r.right() - ix, r.bottom() - iy}, 1, mark);
        line({r.right() - ix, r.y + iy}, {r.x + ix, r.bottom() - iy}, 1, mark);
        return;
    }
    // Exact edges: the picture covers the same device pixels its rectangle would.
    m->target->DrawBitmap(bmp.Get(), m->pixelRect(r), std::clamp(opacity, 0.0f, 1.0f),
                          D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}

void Canvas::Impl::fillPhoto(ID2D1Bitmap* bmp, const Rect& r, float radius, float zoom, Point focus, float opacity) {
    const D2D1_RECT_F px = pixelRect(r);
    const D2D1_SIZE_F size = bmp->GetSize();
    if (size.width <= 0 || size.height <= 0 || px.right <= px.left) return;
    const float w = px.right - px.left, h = px.bottom - px.top;
    const float k = std::max(w / size.width, h / size.height) * std::max(1.0f, zoom);
    ComPtr<ID2D1BitmapBrush> b;
    const auto how = D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    if (FAILED(target->CreateBitmapBrush(bmp, how, D2D1::BrushProperties(std::clamp(opacity, 0.0f, 1.0f)), &b))) return;
    b->SetTransform(D2D1::Matrix3x2F::Scale(k, k) *
                    D2D1::Matrix3x2F::Translation(px.left - (size.width * k - w) * focus.x, px.top - (size.height * k - h) * focus.y));
    const float rad = radius * scale.factor();
    target->FillRoundedRectangle(D2D1::RoundedRect(px, rad, rad), b.Get());
}

void Canvas::drawPhoto(const std::string& path, const Rect& r, float radius, float zoom, Point focus, float opacity) {
    if (const auto bmp = m->picture(path)) m->fillPhoto(bmp.Get(), r, radius, zoom, focus, opacity);
    else drawImageFile(path, r, opacity);  // the placeholder
}

void Canvas::drawPhoto(const std::uint8_t* rgba, int width, int height, int stride, const Rect& r, float radius, float zoom, Point focus, float opacity,
                       std::string_view slot, std::uint64_t stamp) {
    if (!rgba || width <= 0 || height <= 0) return;
    if (ID2D1Bitmap* bmp = m->stamped(rgba, width, height, stride, slot, stamp)) m->fillPhoto(bmp, r, radius, zoom, focus, opacity);
}

void Canvas::fillFade(const Rect& r, float radius, Color top, Color bottom) {
    const D2D1_RECT_F px = m->pixelRect(r);
    const D2D1_GRADIENT_STOP stops[2] = {{0.0f, toD2D(top)}, {1.0f, toD2D(bottom)}};
    ComPtr<ID2D1GradientStopCollection> list;
    ComPtr<ID2D1LinearGradientBrush> b;
    if (FAILED(m->target->CreateGradientStopCollection(stops, 2, &list)) ||
        FAILED(m->target->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(px.left, px.top), D2D1::Point2F(px.left, px.bottom)), list.Get(), &b)))
        return;
    const float rad = radius * m->scale.factor();
    m->target->FillRoundedRectangle(D2D1::RoundedRect(px, rad, rad), b.Get());
}

void Canvas::fillPolygon(const std::vector<Point>& points, Color c) {
    if (points.size() < 3) return;
    ComPtr<ID2D1PathGeometry> path;
    if (FAILED(m->d2d->CreatePathGeometry(&path))) return;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(path->Open(&sink))) return;
    const float f = m->scale.factor();
    sink->BeginFigure(D2D1::Point2F(m->mx(points[0].x) * f, points[0].y * f), D2D1_FIGURE_BEGIN_FILLED);
    for (std::size_t i = 1; i < points.size(); ++i)
        sink->AddLine(D2D1::Point2F(m->mx(points[i].x) * f, points[i].y * f));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (FAILED(sink->Close())) return;
    if (auto b = m->brush(c)) m->target->FillGeometry(path.Get(), b.Get());
}

void Canvas::line(Point a, Point b, float width, Color c) {
    const int w = m->scale.stroke(width);
    const int x0 = m->scale.edge(m->mx(a.x)), y0 = m->scale.edge(a.y);
    const int x1 = m->scale.edge(m->mx(b.x)), y1 = m->scale.edge(b.y);
    auto br = m->brush(c);
    if (!br) return;
    if (x0 == x1)
        m->target->FillRectangle(D2D1::RectF(float(x0), float(std::min(y0, y1)), float(x0 + w), float(std::max(y0, y1))), br.Get());
    else if (y0 == y1)
        m->target->FillRectangle(D2D1::RectF(float(std::min(x0, x1)), float(y0), float(std::max(x0, x1)), float(y0 + w)), br.Get());
    else
        m->target->DrawLine(D2D1::Point2F(float(x0), float(y0)), D2D1::Point2F(float(x1), float(y1)), br.Get(), float(w));
}

bool Canvas::drawSvg(const std::string& path, const Rect& r, Color c) {
    if (!m->dc5Asked) {
        m->dc5Asked = true;
        m->target.As(&m->dc5);
    }
    if (!m->dc5) return false;
    const PixelRect p = m->mirrorPixels(m->scale.snap(r));
    if (p.w <= 0 || p.h <= 0) return false;
    char key[64];
    std::snprintf(key, sizeof key, "|%08X|%dx%d", unsigned(c.rgba), p.w, p.h);
    auto& doc = m->svgs[path + key];
    if (!doc) {
        auto& text = m->svgText[path];
        if (text.empty()) {
            auto t = assets::readText(path);
            if (!t || t->empty()) return false;
            text = std::move(*t);
        }
        // The icon's colour and size: currentColor becomes the colour, the root fills the viewport (its viewBox
        // scales the drawing), and a translucent colour becomes the root's opacity.
        std::string svg = text;
        char hex[16];
        std::snprintf(hex, sizeof hex, "#%02X%02X%02X", c.r(), c.g(), c.b());
        for (std::size_t at; (at = svg.find("currentColor")) != std::string::npos;) svg.replace(at, 12, hex);
        const std::size_t open = svg.find("<svg");
        if (open == std::string::npos) return false;
        const std::size_t close = svg.find('>', open);
        std::string head = svg.substr(open, close - open);
        for (const char* attr : {" width=\"", " height=\""}) {
            const std::size_t a = head.find(attr);
            if (a == std::string::npos) continue;
            const std::size_t e = head.find('"', a + std::strlen(attr));
            head.erase(a, e + 1 - a);
        }
        char extra[96];
        std::snprintf(extra, sizeof extra, " width=\"%d\" height=\"%d\" opacity=\"%.3f\"", p.w, p.h, c.a() / 255.0);
        svg = svg.substr(0, open) + head + extra + svg.substr(close);
        ComPtr<IStream> stream;
        stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(svg.data()), UINT(svg.size())));
        if (!stream || FAILED(m->dc5->CreateSvgDocument(stream.Get(), D2D1::SizeF(float(p.w), float(p.h)), &doc))) {
            m->svgs.erase(path + key);
            return false;
        }
    }
    D2D1_MATRIX_3X2_F old;
    m->dc5->GetTransform(&old);
    m->dc5->SetTransform(D2D1::Matrix3x2F::Translation(float(p.x), float(p.y)) * old);
    m->dc5->DrawSvgDocument(doc.Get());
    m->dc5->SetTransform(old);
    return true;
}

void Canvas::pushClip(const Rect& r) { m->target->PushAxisAlignedClip(m->pixelRect(r), D2D1_ANTIALIAS_MODE_ALIASED); }
void Canvas::popClip() { m->target->PopAxisAlignedClip(); }

void Canvas::pushMoved(const Moved& how) {
    auto& before = m->moved.emplace_back();
    m->target->GetTransform(&before.transform);
    const D2D1_RECT_F at = m->pixelRect(how.about);
    const D2D1_POINT_2F middle{(at.left + at.right) / 2, (at.top + at.bottom) / 2};
    const float k = m->scale.factor(), side = m->mirror ? -1.0f : 1.0f;
    m->target->SetTransform(D2D1::Matrix3x2F::Scale(how.scale, how.scale, middle) * D2D1::Matrix3x2F::Rotation(how.turn * side, middle) *
                            D2D1::Matrix3x2F::Translation(how.dx * k * side, how.dy * k) * before.transform);
    if (how.opacity >= 1.0f) return;
    // No layer object is handed over: the target keeps its own, and uses them again.
    m->target->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_ALIASED, D2D1::IdentityMatrix(),
                                               std::max(0.0f, how.opacity)), nullptr);
    before.layer = true;
}
void Canvas::popMoved() {
    if (m->moved.empty()) return;
    if (m->moved.back().layer) m->target->PopLayer();
    m->target->SetTransform(m->moved.back().transform);
    m->moved.pop_back();
}

bool Canvas::keep(const Rect& r) {
    m->piece.Reset();
    const D2D1_RECT_F at = m->pixelRect(r);
    const D2D1_RECT_U from{UINT32(std::max(0.0f, at.left)), UINT32(std::max(0.0f, at.top)), UINT32(std::clamp(at.right, 0.0f, float(m->width))), UINT32(std::clamp(at.bottom, 0.0f, float(m->height)))};
    if (from.right <= from.left || from.bottom <= from.top) return false;
    const auto props = D2D1::BitmapProperties(m->target->GetPixelFormat(), 96.0f, 96.0f);
    if (FAILED(m->target->CreateBitmap(D2D1::SizeU(from.right - from.left, from.bottom - from.top), nullptr, 0, props, &m->piece))) return false;
    if (SUCCEEDED(m->piece->CopyFromRenderTarget(nullptr, m->target.Get(), &from))) return true;
    m->piece.Reset();
    return false;
}
void Canvas::drawKept(const Rect& r) {
    if (m->piece) m->target->DrawBitmap(m->piece.Get(), m->pixelRect(r));
}

qd::Result<void> Canvas::loadFonts(const std::string& folder) {
    // Read once for the program: every menu and window has a canvas of its own, and reading, unsealing and parsing the
    // fonts again at each opening was time the person waited. The start screen loads them on its own thread.
    struct Loaded {
        ComPtr<IDWriteFontCollection1> fonts;
        ComPtr<IDWriteFontFallback> fallback;
    };
    static std::mutex guard;
    static std::map<std::string, Loaded> loaded;
    const std::lock_guard lock(guard);
    const auto fresh = [this] {
        m->formats.clear();
        m->digits.clear();
        m->lines.clear();
    };
    if (const auto it = loaded.find(folder); it != loaded.end()) {
        m->fonts = it->second.fonts;
        m->fallback = it->second.fallback;
        fresh();
        return {};
    }
    ComPtr<IDWriteFontSetBuilder1> builder;
    HRESULT h = m->dwrite->CreateFontSetBuilder(&builder);
    if (FAILED(h)) return qd::makeError(hr("draftui: font set builder", h));
    // Fonts come as bytes (from the sealed pack, or from the loose folder in a development build) and are handed to
    // DirectWrite from memory, so an installed program never has its fonts as files on disk. One in-memory loader
    // for the process, registered once on the shared factory.
    static ComPtr<IDWriteInMemoryFontFileLoader> memory;
    if (!memory) {
        if (FAILED(h = m->dwrite->CreateInMemoryFontFileLoader(&memory))) return qd::makeError(hr("draftui: font loader", h));
        if (FAILED(h = m->dwrite->RegisterFontFileLoader(memory.Get()))) return qd::makeError(hr("draftui: font loader", h));
    }
    int added = 0;
    for (const std::string& path : assets::filesIn(folder)) {
        std::string ext = std::filesystem::path(path).extension().string();
        for (auto& ch : ext) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        if (ext != ".ttf" && ext != ".otf") continue;
        const auto bytes = assets::read(path);
        if (!bytes || bytes->empty()) continue;
        ComPtr<IDWriteFontFile> file;
        // A null owner makes DirectWrite keep its own copy of the bytes.
        if (FAILED(memory->CreateInMemoryFontFileReference(m->dwrite.Get(), bytes->data(), UINT32(bytes->size()), nullptr, &file)))
            continue;
        if (SUCCEEDED(builder->AddFontFile(file.Get()))) ++added;
    }
    if (added == 0) return qd::makeError("draftui: no .ttf or .otf font in " + folder);
    ComPtr<IDWriteFontSet> set;
    if (FAILED(h = builder->CreateFontSet(&set))) return qd::makeError(hr("draftui: font set", h));
    if (FAILED(h = m->dwrite->CreateFontCollectionFromFontSet(set.Get(), &m->fonts)))
        return qd::makeError(hr("draftui: font collection", h));

    // Arabic in any interface font is drawn with Vazirmatn; everything else falls back as Windows would.
    ComPtr<IDWriteFontFallbackBuilder> fb;
    if (FAILED(h = m->dwrite->CreateFontFallbackBuilder(&fb))) return qd::makeError(hr("draftui: font fallback", h));
    const std::wstring arabic = widen(Fonts::arabic);
    const wchar_t* names[] = {arabic.c_str()};
    fb->AddMapping(kArabic, UINT32(std::size(kArabic)), names, 1, m->fonts.Get());
    ComPtr<IDWriteFontFallback> system;
    if (SUCCEEDED(m->dwrite->GetSystemFontFallback(&system))) fb->AddMappings(system.Get());
    if (FAILED(h = fb->CreateFontFallback(&m->fallback))) return qd::makeError(hr("draftui: font fallback", h));
    loaded[folder] = {m->fonts, m->fallback};
    fresh();
    return {};
}

bool Canvas::hasFont(std::string_view family) const {
    if (!m->fonts) return false;
    UINT32 index = 0;
    BOOL exists = FALSE;
    m->fonts->FindFamilyName(widen(family).c_str(), &index, &exists);
    return exists != FALSE;
}

void Canvas::begin() {
    if (++m->paintNo % 240 == 0) {
        const auto old = [now = m->paintNo](const auto& p) { return p.second.seen + 600 < now; };
        std::erase_if(m->pictures, old);
        std::erase_if(m->lines, old);
        std::erase_if(m->onCard, [now = m->paintNo](const auto& p) { return p.second.seen + 240 < now; });
    }
    m->target->BeginDraw();
}

qd::Result<void> Canvas::end() {
    const HRESULT h = m->target->EndDraw();
    if (FAILED(h)) return qd::makeError(hr("draftui: drawing failed", h));
    if (m->chain)
        if (const HRESULT shown = m->chain->Present(0, 0); FAILED(shown)) return qd::makeError(hr("draftui: showing the window failed", shown));
    if (!m->bitmap) return {};  // a window: presented by EndDraw, or just now
    const UINT stride = UINT(m->width) * 4;
    m->pixels.resize(std::size_t(stride) * std::size_t(m->height));
    const HRESULT c = m->bitmap->CopyPixels(nullptr, stride, UINT(m->pixels.size()), m->pixels.data());
    if (FAILED(c)) return qd::makeError(hr("draftui: reading the canvas failed", c));
    return {};
}

void Canvas::clear(Color c) { m->target->Clear(toD2D(c)); }

void Canvas::fillRect(const Rect& r, Color c) {
    if (auto b = m->brush(c)) m->target->FillRectangle(m->pixelRect(r), b.Get());
}

void Canvas::fillRoundRect(const Rect& r, float radius, Color c) {
    const float px = radius * m->scale.factor();
    if (auto b = m->brush(c)) m->target->FillRoundedRectangle(D2D1::RoundedRect(m->pixelRect(r), px, px), b.Get());
}

void Canvas::strokeRect(const Rect& r, float width, Color c) {
    // Four filled bands of whole pixels: a frame stays sharp at every scale (a centred stroke would blur).
    const PixelRect p = m->mirrorPixels(m->scale.snap(r));
    const int s = std::min({m->scale.stroke(width), p.w / 2, p.h / 2});
    if (s <= 0) return;
    auto b = m->brush(c);
    if (!b) return;
    auto band = [&](int x, int y, int w, int h) {
        m->target->FillRectangle(D2D1::RectF(float(x), float(y), float(x + w), float(y + h)), b.Get());
    };
    band(p.x, p.y, p.w, s);
    band(p.x, p.y + p.h - s, p.w, s);
    band(p.x, p.y + s, s, p.h - 2 * s);
    band(p.x + p.w - s, p.y + s, s, p.h - 2 * s);
}

namespace {
ComPtr<IDWriteTextFormat> makeFormat(IDWriteFactory5* dw, IDWriteFontCollection1* fonts, IDWriteFontFallback* fallback,
                                     const TextStyle& style, float scale) {
    ComPtr<IDWriteTextFormat> format;
    if (FAILED(dw->CreateTextFormat(widen(style.family).c_str(), fonts, DWRITE_FONT_WEIGHT(int(style.weight)),
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, style.size * scale, L"",
                                    &format)))
        return nullptr;
    // Align says the side of the box; DirectWrite's leading side is the right one when the line reads from the right.
    const bool right = (style.align == Align::Trailing) != style.fromRight;
    format->SetTextAlignment(style.align == Align::Center ? DWRITE_TEXT_ALIGNMENT_CENTER
                             : right                      ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                                          : DWRITE_TEXT_ALIGNMENT_LEADING);
    if (style.fromRight) format->SetReadingDirection(DWRITE_READING_DIRECTION_RIGHT_TO_LEFT);
    format->SetParagraphAlignment(style.wrap ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    format->SetWordWrapping(style.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    if (style.ellipsis) {
        ComPtr<IDWriteInlineObject> dots;
        if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(format.Get(), &dots))) {
            const DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            format->SetTrimming(&trim, dots.Get());
        }
    }
    if (style.lineHeight > 0)
        format->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, style.lineHeight * scale, style.lineHeight * scale * 0.8f);
    if (fallback) {
        ComPtr<IDWriteTextFormat1> f1;
        if (SUCCEEDED(format.As(&f1))) f1->SetFontFallback(fallback);
    }
    return format;
}
}  // namespace

ComPtr<IDWriteTextFormat> Canvas::Impl::format(const TextStyle& style) {
    const std::string key = std::string(style.family) + "|" + std::to_string(style.size * scale.factor()) + "|" +
                            std::to_string(int(style.weight)) + "|" + std::to_string(int(style.align)) + "|" +
                            std::to_string(style.wrap) + "|" + std::to_string(style.lineHeight) + "|" + std::to_string(style.ellipsis) +
                            "|" + std::to_string(style.fromRight);
    auto& f = formats[key];
    if (!f) f = makeFormat(dwrite.Get(), fonts.Get(), fallback.Get(), style, scale.factor());
    return f;
}

namespace {
// True when a string holds a letter the Arabic script uses. Numbers, file paths and media names are Latin.
bool hasArabicScript(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) { ++i; continue; }
        unsigned cp = 0;
        int n = 0;
        if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; n = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; n = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; n = 3; }
        else { ++i; continue; }
        if (i + std::size_t(n) >= s.size()) break;
        for (int k = 1; k <= n; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + std::size_t(k)]) & 0x3F);
        i += std::size_t(n) + 1;
        if ((cp >= 0x0600 && cp <= 0x06FF) || (cp >= 0x0750 && cp <= 0x077F) || (cp >= 0xFB50 && cp <= 0xFDFF) ||
            (cp >= 0xFE70 && cp <= 0xFEFF))
            return true;
    }
    return false;
}
}  // namespace

qd::Result<void> Canvas::text(std::string_view utf8, const Rect& box, const TextStyle& style) {
    TextStyle st = style;
    // The box is mirrored by pixelRect; the alignment has to follow it, or a left-aligned label would sit at the
    // right edge of its mirrored box and read backwards.
    if (m->mirror) st.align = style.align == Align::Leading ? Align::Trailing
                             : style.align == Align::Trailing ? Align::Leading
                                                              : Align::Center;
    st.fromRight = readsFromRight(utf8);
    ComPtr<IDWriteTextFormat> format = m->format(st);
    if (!format) return qd::makeError("draftui: text format");
    HRESULT h = S_OK;
    // Text is never clipped to its own box. A box is a layout slot a screen measured for the Latin metrics, and a
    // letter whose marks or descenders fall outside that slot must be seen overflowing it, never silently cut: a box
    // that is too small is a layout bug to look at, and a clipped letter is one nobody can see. The only clip that
    // applies is the one the caller has already pushed around the surface it is drawing into - a panel, a dialog, a
    // row - which is where a boundary actually belongs.
    //
    // Two things follow from that and are done here, in the one place every screen draws text through:
    //  - a single line is laid out in the height its font asks for when that is taller than the slot, so the layout
    //    never drops part of a line, and
    //  - the ink is centred in the slot the screen asked for, using the metrics DirectWrite reports for this exact
    //    string, rather than the line box being centred and the ink landing wherever the font's ascent and descent
    //    put it. Vazirmatn's are not symmetric the way the Latin font's are, which is why Arabic sat low in its
    //    buttons.
    const D2D1_RECT_F px = m->pixelRect(box);
    D2D1_RECT_F box2 = px;
    float lineSpacing = 0;
    {
        FLOAT spacing = 0, baseline = 0;
        DWRITE_LINE_SPACING_METHOD method = DWRITE_LINE_SPACING_METHOD_DEFAULT;
        if (SUCCEEDED(format->GetLineSpacing(&method, &spacing, &baseline)) && spacing > 0) lineSpacing = float(spacing);
    }
    // One device pixel more than the line: in a box of exactly its height, rounding inside the layout trims it (#202).
    if (!st.wrap && lineSpacing > 0 && lineSpacing + 1.0f > box2.bottom - box2.top) {
        const float grow = (lineSpacing + 1.0f - (box2.bottom - box2.top)) / 2.0f;
        box2.top -= grow;
        box2.bottom += grow;
    }
    auto& line = m->lines[m->lineKey(utf8, st, box2.right - box2.left, box2.bottom - box2.top)];
    line.seen = m->paintNo;
    const bool fresh = !line.layout;
    if (fresh) {
        const std::wstring w = widen(utf8);
        h = m->dwrite->CreateTextLayout(w.c_str(), UINT32(w.size()), format.Get(), box2.right - box2.left, box2.bottom - box2.top, &line.layout);
        if (FAILED(h)) return qd::makeError(hr("draftui: text layout", h));
        m->evenDigits(line.layout.Get(), format.Get(), w, st);
    }
    const auto& layout = line.layout;
    auto b = m->brush(st.color);
    if (!b) return qd::makeError("draftui: text brush");
    // Where the ink actually sits in the layout, from the layout's own metrics, and how far to move it so its centre
    // lands on the centre of the slot. A wrapped paragraph keeps its top, because the slot decides how many lines fit.
    float& dy = line.dy;
    if (fresh && !st.wrap) {
        DWRITE_TEXT_METRICS metrics{};
        if (SUCCEEDED(layout->GetMetrics(&metrics)) && metrics.height > 0) {
            const float inkCentre = metrics.top + metrics.height / 2.0f;
            const float slotCentre = (px.bottom - px.top) / 2.0f;
            dy = slotCentre - inkCentre;
        }
    }
    // No NO_SNAP: that option puts every stem on a fractional pixel, which blurs text at any scale. Letting Direct2D
    // snap the glyphs to the device pixel grid is what makes it read as crisp at 100 %, 125 % and 150 %.
    m->target->DrawTextLayout(D2D1::Point2F(box2.left, box2.top + dy), layout.Get(), b.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE);
    return {};
}

float Canvas::measureText(std::string_view utf8, const TextStyle& style) {
    ComPtr<IDWriteTextFormat> format = m->format(style);
    if (!format) return 0;
    auto& line = m->lines[m->lineKey(utf8, style, 100000.0f, 1000.0f)];
    line.seen = m->paintNo;
    if (line.layout) return line.width;
    const std::wstring w = widen(utf8);
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(m->dwrite->CreateTextLayout(w.c_str(), UINT32(w.size()), format.Get(), 100000.0f, 1000.0f, &layout)))
        return 0;
    m->evenDigits(layout.Get(), format.Get(), w, style);
    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(layout->GetMetrics(&metrics))) return 0;
    line.width = metrics.widthIncludingTrailingWhitespace / m->scale.factor();
    line.layout = layout;
    return line.width;
}

std::vector<Canvas::Letter> Canvas::letters(std::string_view utf8, const TextStyle& style) {
    TextStyle st = style;
    st.align = Align::Leading;
    st.ellipsis = st.wrap = st.evenDigits = false;
    st.fromRight = readsFromRight(utf8);
    const ComPtr<IDWriteTextFormat> format = m->format(st);
    const std::wstring w = widen(utf8);
    ComPtr<IDWriteTextLayout> layout;
    if (!format || w.empty() || FAILED(m->dwrite->CreateTextLayout(w.c_str(), UINT32(w.size()), format.Get(), 100000.0f, 1000.0f, &layout))) return {};
    std::vector<Letter> out;
    float left = 1e9f;
    UINT32 at16 = 0;
    for (std::size_t i = 0; i < utf8.size() && at16 < w.size();) {
        std::size_t next = i + 1;
        while (next < utf8.size() && (static_cast<unsigned char>(utf8[next]) & 0xC0) == 0x80) ++next;
        Letter l{i, next, 0, 0};
        float y = 0;
        DWRITE_HIT_TEST_METRICS metrics{};
        if (FAILED(layout->HitTestTextPosition(at16, FALSE, &l.first, &y, &metrics)) || FAILED(layout->HitTestTextPosition(at16, TRUE, &l.second, &y, &metrics))) return {};
        left = std::min({left, l.first, l.second});
        out.push_back(l);
        at16 += IS_HIGH_SURROGATE(w[at16]) ? 2 : 1;
        i = next;
    }
    for (Letter& l : out) {
        l.first = (l.first - left) / m->scale.factor();
        l.second = (l.second - left) / m->scale.factor();
    }
    return out;
}

void Canvas::strokeRoundRect(const Rect& r, float radius, float width, Color c) {
    // Inset like the boards' box-shadow rings: the stroke's outer edge sits on the rectangle's edge.
    const D2D1_RECT_F px = m->pixelRect(r);
    const float w = std::max(1.0f, width * m->scale.factor());
    const float half = w / 2;
    const float rad = std::max(0.0f, radius * m->scale.factor() - half);
    auto b = m->brush(c);
    if (!b) return;
    m->target->DrawRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(px.left + half, px.top + half, px.right - half, px.bottom - half), rad, rad),
        b.Get(), w);
}

void Canvas::polyline(const std::vector<Point>& points, float width, Color c) {
    if (points.size() < 2) return;
    ComPtr<ID2D1PathGeometry> path;
    if (FAILED(m->d2d->CreatePathGeometry(&path))) return;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(path->Open(&sink))) return;
    const float f = m->scale.factor();
    sink->BeginFigure(D2D1::Point2F(m->mx(points[0].x) * f, points[0].y * f), D2D1_FIGURE_BEGIN_HOLLOW);
    for (std::size_t i = 1; i < points.size(); ++i)
        sink->AddLine(D2D1::Point2F(m->mx(points[i].x) * f, points[i].y * f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    if (FAILED(sink->Close())) return;
    ComPtr<ID2D1StrokeStyle> round;
    m->d2d->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                          D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND),
                              nullptr, 0, &round);
    if (auto b = m->brush(c)) m->target->DrawGeometry(path.Get(), b.Get(), width * f, round.Get());
}

Scale Canvas::scale() const { return m->scale; }
int Canvas::widthPx() const { return m->width; }
int Canvas::heightPx() const { return m->height; }

Color Canvas::pixel(int x, int y) const {
    if (x < 0 || y < 0 || x >= m->width || y >= m->height || m->pixels.empty()) return {0};
    const std::uint8_t* p = &m->pixels[(std::size_t(y) * std::size_t(m->width) + std::size_t(x)) * 4];
    const unsigned a = p[3];
    auto un = [a](unsigned v) { return a == 0 ? 0u : std::min(255u, (v * 255u + a / 2) / a); };
    return {(un(p[2]) << 24) | (un(p[1]) << 16) | (un(p[0]) << 8) | a};
}

}  // namespace draftui
