// qd-aex-host - runs one Adobe After Effects effect plugin (.aex) in a process of its own, for Draft Core.
//
// Personal-use experiment of the owner. Built only on a machine that has the After Effects SDK installed
// (QD_AE_SDK_DIR): this file includes the SDK's headers at build time; no SDK file is part of this repository.
//
// The engine starts this program with the plugin's path, sends requests on stdin and reads replies on stdout
// (engine/src/plugins/AexProtocol.h). A plugin that crashes takes only this process down: the engine sees the pipe
// close, reports the effect as failed for that frame and starts a fresh host.
//
// What a v1 host gives a plugin: the effect entry point called with ABOUT/GLOBAL_SETUP/PARAMS_SETUP/
// SEQUENCE_SETUP/FRAME_SETUP/RENDER/FRAME_SETDOWN/SEQUENCE_SETDOWN/GLOBAL_SETDOWN; 8- and 16-bit worlds; the
// utility callbacks plugins use most (iterate, copy, fill, worlds, handles, ANSI maths, premultiply); the PICA
// suites built on them (ANSI, Handle, Iterate8/16, World 1/2, Pixel Data, Fill Matte, World Transform, Param
// Utils). Everything else answers "not available" rather than crashing: an effect that needs SmartFX, 32-bit float
// or AEGP services reports it.
#ifndef NOMINMAX
#define NOMINMAX  // windows.h must not turn std::min / std::max into macros
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <io.h>

#include "AEConfig.h"
#include "entry.h"
#include "AE_Effect.h"
#include "AE_EffectCB.h"
#include "AE_EffectCBSuites.h"
#include "AE_EffectSuites.h"
#include "AE_EffectVers.h"
#include "AE_GeneralPlug.h"
#include "PrSDKAESupport.h"
#include "SPBasic.h"

#include "../../engine/src/plugins/AexProtocol.h"

namespace {

namespace proto = qd::aexproto;

using EffectMainFn = PF_Err (*)(PF_Cmd, PF_InData*, PF_OutData*, PF_ParamDef* [], PF_LayerDef*, void*);

// ---------------------------------------------------------------- tracing (QD_AEX_TRACE=1)
// With QD_AEX_TRACE=1 in the environment the host writes to stderr every suite a plugin asks for and, once each,
// every service it calls that we only stub, so what a real plugin needs is visible line by line.
bool tracing() {
    static const bool on = [] {
        const char* e = std::getenv("QD_AEX_TRACE");
        return e && e[0] == '1';
    }();
    return on;
}
void trace(const std::string& line) {
    if (tracing()) std::fprintf(stderr, "qd-aex-host trace: %s\n", line.c_str());
}
void traceOnce(const char* what) {
    static std::set<std::string> seen;
    if (tracing() && seen.insert(what).second) trace(std::string("called stub ") + what);
}

// ---------------------------------------------------------------- stubs for every service we do not provide
template <size_t N> struct StubName {
    char text[N];
    constexpr StubName(const char (&v)[N]) { std::copy_n(v, N, text); }
};
template <StubName Tag, class F> struct Stub;
template <StubName Tag, class R, class... A> struct Stub<Tag, R (*)(A...)> {
    static R fn(A...) {
        traceOnce(Tag.text);
        if constexpr (std::is_void_v<R>) return;
        else if constexpr (std::is_pointer_v<R>) return nullptr;
        else return static_cast<R>(PF_Err_BAD_CALLBACK_PARAM);
    }
};
template <StubName Tag, class R, class... A> struct Stub<Tag, R (*)(A..., ...)> {
    static R fn(A..., ...) {
        traceOnce(Tag.text);
        if constexpr (std::is_void_v<R>) return;
        else if constexpr (std::is_pointer_v<R>) return nullptr;
        else return static_cast<R>(PF_Err_BAD_CALLBACK_PARAM);
    }
};
#define QD_STUB(obj, field) (obj).field = &Stub<#field, decltype((obj).field)>::fn

// ---------------------------------------------------------------- handles
// A PF_Handle points at the data pointer, so plugins that dereference a handle directly still work.
struct HandleRec {
    void* data;
    A_u_longlong size;
};
PF_Handle newHandle(A_u_longlong size) {
    auto* r = new HandleRec{std::calloc(size ? size : 1, 1), size};
    if (!r->data) { delete r; return nullptr; }
    return reinterpret_cast<PF_Handle>(r);
}
void* lockHandle(PF_Handle h) { return h ? reinterpret_cast<HandleRec*>(h)->data : nullptr; }
void unlockHandle(PF_Handle) {}
void disposeHandle(PF_Handle h) {
    if (!h) return;
    auto* r = reinterpret_cast<HandleRec*>(h);
    std::free(r->data);
    delete r;
}
A_u_longlong handleSize(PF_Handle h) { return h ? reinterpret_cast<HandleRec*>(h)->size : 0; }
PF_Err resizeHandle(A_u_longlong size, PF_Handle* hP) {
    if (!hP || !*hP) return PF_Err_BAD_CALLBACK_PARAM;
    auto* r = reinterpret_cast<HandleRec*>(*hP);
    void* p = std::realloc(r->data, size ? size : 1);
    if (!p) return PF_Err_OUT_OF_MEMORY;
    if (size > r->size) std::memset(static_cast<char*>(p) + r->size, 0, size - r->size);
    r->data = p;
    r->size = size;
    return PF_Err_NONE;
}

// ---------------------------------------------------------------- worlds
// Every world this host makes is remembered with its pixel format: 8-bit (ARGB32), 16-bit (ARGB64, flagged
// DEEP as After Effects does) or 32-bit float (ARGB128, which plugins learn through PF_GetPixelFormat).
std::map<const void*, PF_PixelFormat>& worldFormats() {
    static std::map<const void*, PF_PixelFormat> m;
    return m;
}
PF_PixelFormat formatOf(const PF_EffectWorld* w) {
    if (!w) return PF_PixelFormat_ARGB32;
    const auto it = worldFormats().find(w->data);
    if (it != worldFormats().end()) return it->second;
    return (w->world_flags & PF_WorldFlag_DEEP) ? PF_PixelFormat_ARGB64 : PF_PixelFormat_ARGB32;
}
bool isDeep(const PF_EffectWorld* w) { return formatOf(w) == PF_PixelFormat_ARGB64; }
bool isFloat(const PF_EffectWorld* w) { return formatOf(w) == PF_PixelFormat_ARGB128; }
size_t bytesPerPixel(PF_PixelFormat f) {
    return f == PF_PixelFormat_ARGB128 ? sizeof(PF_PixelFloat) : f == PF_PixelFormat_ARGB64 ? sizeof(PF_Pixel16) : sizeof(PF_Pixel);
}

bool initWorld(PF_EffectWorld* w, A_long width, A_long height, PF_PixelFormat fmt, bool clear) {
    std::memset(w, 0, sizeof(*w));
    if (width < 0 || height < 0 || width > A_long(proto::kMaxSide) || height > A_long(proto::kMaxSide)) return false;
    w->rowbytes = A_long(size_t(width) * bytesPerPixel(fmt));
    w->width = width;
    w->height = height;
    w->world_flags = PF_WorldFlag_WRITEABLE | (fmt == PF_PixelFormat_ARGB64 ? PF_WorldFlag_DEEP : 0);
    const size_t bytes = std::max<size_t>(1, size_t(w->rowbytes) * size_t(height));
    w->data = static_cast<PF_PixelPtr>(clear ? std::calloc(bytes, 1) : std::malloc(bytes));
    w->extent_hint = {0, 0, width, height};
    w->pix_aspect_ratio.num = 1;
    w->pix_aspect_ratio.den = 1;
    if (w->data) worldFormats()[w->data] = fmt;
    return w->data != nullptr;
}
void freeWorld(PF_EffectWorld* w) {
    if (!w || !w->data) return;
    worldFormats().erase(w->data);
    std::free(w->data);
    w->data = nullptr;
}

PF_Err newWorld(PF_ProgPtr, A_long width, A_long height, PF_NewWorldFlags flags, PF_EffectWorld* world) {
    if (!world) return PF_Err_BAD_CALLBACK_PARAM;
    const PF_PixelFormat fmt = (flags & PF_NewWorldFlag_DEEP_PIXELS) ? PF_PixelFormat_ARGB64 : PF_PixelFormat_ARGB32;
    return initWorld(world, width, height, fmt, (flags & PF_NewWorldFlag_CLEAR_PIXELS) != 0) ? PF_Err_NONE
                                                                                            : PF_Err_OUT_OF_MEMORY;
}
PF_Err disposeWorld(PF_ProgPtr, PF_EffectWorld* world) {
    if (!world) return PF_Err_BAD_CALLBACK_PARAM;
    freeWorld(world);
    return PF_Err_NONE;
}

template <class P> P* pixelAt(const PF_EffectWorld* w, A_long x, A_long y) {
    return reinterpret_cast<P*>(reinterpret_cast<char*>(w->data) + size_t(y) * size_t(w->rowbytes)) + x;
}

PF_Rect clipRect(const PF_Rect* area, const PF_EffectWorld* w) {
    PF_Rect r{0, 0, w->width, w->height};
    if (area) {
        r.left = std::max<A_long>(0, area->left);
        r.top = std::max<A_long>(0, area->top);
        r.right = std::min<A_long>(w->width, area->right);
        r.bottom = std::min<A_long>(w->height, area->bottom);
    }
    return r;
}

// Channel ranges: 8-bit 0..255, 16-bit 0..32768, float 0..1.
template <class P> constexpr float channelMax() {
    if constexpr (std::is_same_v<P, PF_Pixel>) return float(PF_MAX_CHAN8);
    else if constexpr (std::is_same_v<P, PF_Pixel16>) return float(PF_MAX_CHAN16);
    else return 1.0f;
}
template <class C> C fromFloat(float v, float max) {
    if constexpr (std::is_floating_point_v<C>) return C(v);
    else return C(std::lround(std::clamp(v, 0.0f, max)));
}

template <class P, class Fn>
PF_Err iterateImpl(PF_EffectWorld* src, const PF_Rect* area, const PF_Point* origin, void* refcon, Fn fn,
                   PF_EffectWorld* dst) {
    if (!dst || !fn) return PF_Err_BAD_CALLBACK_PARAM;
    const PF_Rect r = clipRect(area, dst);
    for (A_long y = r.top; y < r.bottom; ++y)
        for (A_long x = r.left; x < r.right; ++x) {
            P outside{};
            P* in = &outside;
            if (src) {
                const A_long sx = x + (origin ? origin->h : 0), sy = y + (origin ? origin->v : 0);
                if (sx >= 0 && sy >= 0 && sx < src->width && sy < src->height) in = pixelAt<P>(src, sx, sy);
            }
            if (PF_Err e = fn(refcon, x, y, in, pixelAt<P>(dst, x, y))) return e;
        }
    return PF_Err_NONE;
}

PF_Err iterate8(PF_InData*, A_long, A_long, PF_EffectWorld* src, const PF_Rect* area, void* refcon,
                PF_Err (*fn)(void*, A_long, A_long, PF_Pixel*, PF_Pixel*), PF_EffectWorld* dst) {
    return iterateImpl<PF_Pixel>(src, area, nullptr, refcon, fn, dst);
}
PF_Err iterateOrigin8(PF_InData*, A_long, A_long, PF_EffectWorld* src, const PF_Rect* area, const PF_Point* origin,
                      void* refcon, PF_Err (*fn)(void*, A_long, A_long, PF_Pixel*, PF_Pixel*), PF_EffectWorld* dst) {
    return iterateImpl<PF_Pixel>(src, area, origin, refcon, fn, dst);
}
PF_Err iterate16(PF_InData*, A_long, A_long, PF_EffectWorld* src, const PF_Rect* area, void* refcon,
                 PF_Err (*fn)(void*, A_long, A_long, PF_Pixel16*, PF_Pixel16*), PF_EffectWorld* dst) {
    return iterateImpl<PF_Pixel16>(src, area, nullptr, refcon, fn, dst);
}
PF_Err iterateOrigin16(PF_InData*, A_long, A_long, PF_EffectWorld* src, const PF_Rect* area, const PF_Point* origin,
                       void* refcon, PF_Err (*fn)(void*, A_long, A_long, PF_Pixel16*, PF_Pixel16*),
                       PF_EffectWorld* dst) {
    return iterateImpl<PF_Pixel16>(src, area, origin, refcon, fn, dst);
}
PF_Err iterateFloat(PF_InData*, A_long, A_long, PF_EffectWorld* src, const PF_Rect* area, void* refcon,
                    PF_IteratePixelFloatFunc fn, PF_EffectWorld* dst) {
    return iterateImpl<PF_PixelFloat>(src, area, nullptr, refcon, fn, dst);
}
PF_Err iterateOriginFloat(PF_InData*, A_long, A_long, PF_EffectWorld* src, const PF_Rect* area,
                          const PF_Point* origin, void* refcon, PF_IteratePixelFloatFunc fn, PF_EffectWorld* dst) {
    return iterateImpl<PF_PixelFloat>(src, area, origin, refcon, fn, dst);
}
PF_Err iterateGeneric(A_long iterations, void* refcon, PF_Err (*fn)(void*, A_long, A_long, A_long)) {
    if (!fn) return PF_Err_BAD_CALLBACK_PARAM;
    if (iterations == PF_Iterations_ONCE_PER_PROCESSOR) iterations = 1;
    for (A_long i = 0; i < iterations; ++i)
        if (PF_Err e = fn(refcon, 0, i, iterations)) return e;
    return PF_Err_NONE;
}

PF_Err copyWorld(PF_ProgPtr, PF_EffectWorld* src, PF_EffectWorld* dst, PF_Rect* srcR, PF_Rect* dstR) {
    if (!src || !dst || formatOf(src) != formatOf(dst)) return PF_Err_BAD_CALLBACK_PARAM;
    const PF_Rect s = clipRect(srcR, src), d = clipRect(dstR, dst);
    const A_long sw = s.right - s.left, sh = s.bottom - s.top, dw = d.right - d.left, dh = d.bottom - d.top;
    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return PF_Err_NONE;
    const size_t bpp = bytesPerPixel(formatOf(src));
    for (A_long y = 0; y < dh; ++y) {
        const A_long sy = s.top + (sh == dh ? y : y * sh / dh);
        char* out = reinterpret_cast<char*>(dst->data) + size_t(d.top + y) * size_t(dst->rowbytes) + size_t(d.left) * bpp;
        const char* in = reinterpret_cast<const char*>(src->data) + size_t(sy) * size_t(src->rowbytes);
        if (sw == dw) {
            std::memcpy(out, in + size_t(s.left) * bpp, size_t(dw) * bpp);
        } else {
            for (A_long x = 0; x < dw; ++x)
                std::memcpy(out + size_t(x) * bpp, in + size_t(s.left + x * sw / dw) * bpp, bpp);
        }
    }
    return PF_Err_NONE;
}

template <class P> PF_Err fillImpl(const P* color, const PF_Rect* rect, PF_EffectWorld* w) {
    if (!w) return PF_Err_BAD_CALLBACK_PARAM;
    const P c = color ? *color : P{};
    const PF_Rect r = clipRect(rect, w);
    for (A_long y = r.top; y < r.bottom; ++y)
        for (A_long x = r.left; x < r.right; ++x) *pixelAt<P>(w, x, y) = c;
    return PF_Err_NONE;
}
PF_Err fill8(PF_ProgPtr, const PF_Pixel* color, const PF_Rect* rect, PF_EffectWorld* w) {
    return w && formatOf(w) == PF_PixelFormat_ARGB32 ? fillImpl(color, rect, w) : PF_Err_BAD_CALLBACK_PARAM;
}
PF_Err fill16(PF_ProgPtr, const PF_Pixel16* color, const PF_Rect* rect, PF_EffectWorld* w) {
    return w && isDeep(w) ? fillImpl(color, rect, w) : PF_Err_BAD_CALLBACK_PARAM;
}
PF_Err fillFloat(PF_ProgPtr, const PF_PixelFloat* color, const PF_Rect* rect, PF_EffectWorld* w) {
    return w && isFloat(w) ? fillImpl(color, rect, w) : PF_Err_BAD_CALLBACK_PARAM;
}

template <class P> void premultiplyImpl(bool forward, PF_EffectWorld* w) {
    const float max = channelMax<P>();
    for (A_long y = 0; y < w->height; ++y)
        for (A_long x = 0; x < w->width; ++x) {
            P* p = pixelAt<P>(w, x, y);
            const float a = float(p->alpha) / max;
            for (auto* c : {&p->red, &p->green, &p->blue}) {
                const float v = forward ? float(*c) * a : (a > 0 ? float(*c) / a : 0.0f);
                *c = fromFloat<std::remove_reference_t<decltype(*c)>>(v, max);
            }
        }
}
PF_Err premultiply(PF_ProgPtr, A_long forward, PF_EffectWorld* w) {
    if (!w) return PF_Err_BAD_CALLBACK_PARAM;
    if (isFloat(w)) premultiplyImpl<PF_PixelFloat>(forward != 0, w);
    else if (isDeep(w)) premultiplyImpl<PF_Pixel16>(forward != 0, w);
    else premultiplyImpl<PF_Pixel>(forward != 0, w);
    return PF_Err_NONE;
}

// blend: 0 = all src1, 0x10000 = all src2.
template <class P> void blendImpl(const PF_EffectWorld* a, const PF_EffectWorld* b, float t, PF_EffectWorld* d) {
    const float max = channelMax<P>();
    const A_long w = std::min({a->width, b->width, d->width}), h = std::min({a->height, b->height, d->height});
    for (A_long y = 0; y < h; ++y)
        for (A_long x = 0; x < w; ++x) {
            const P* p = pixelAt<P>(a, x, y);
            const P* q = pixelAt<P>(b, x, y);
            P* o = pixelAt<P>(d, x, y);
            using C = std::remove_reference_t<decltype(o->red)>;
            o->alpha = fromFloat<C>(float(p->alpha) + (float(q->alpha) - float(p->alpha)) * t, max);
            o->red = fromFloat<C>(float(p->red) + (float(q->red) - float(p->red)) * t, max);
            o->green = fromFloat<C>(float(p->green) + (float(q->green) - float(p->green)) * t, max);
            o->blue = fromFloat<C>(float(p->blue) + (float(q->blue) - float(p->blue)) * t, max);
        }
}
PF_Err blend(PF_ProgPtr, const PF_EffectWorld* a, const PF_EffectWorld* b, PF_Fixed ratio, PF_EffectWorld* d) {
    if (!a || !b || !d || formatOf(a) != formatOf(d) || formatOf(b) != formatOf(d)) return PF_Err_BAD_CALLBACK_PARAM;
    const float t = std::clamp(float(ratio) / 65536.0f, 0.0f, 1.0f);
    if (isFloat(d)) blendImpl<PF_PixelFloat>(a, b, t, d);
    else if (isDeep(d)) blendImpl<PF_Pixel16>(a, b, t, d);
    else blendImpl<PF_Pixel>(a, b, t, d);
    return PF_Err_NONE;
}

// Sampling at 16.16 fixed-point coordinates. Pixel centres sit at integers (After Effects' convention);
// outside the image is transparent (PF_SampleEdgeBehav_ZERO, the only behaviour After Effects defines).
template <class P> P fetch(const PF_EffectWorld* w, A_long x, A_long y, bool repeat) {
    if (repeat) {
        x = std::clamp<A_long>(x, 0, w->width - 1);
        y = std::clamp<A_long>(y, 0, w->height - 1);
    } else if (x < 0 || y < 0 || x >= w->width || y >= w->height) {
        return P{};
    }
    return *pixelAt<P>(w, x, y);
}
template <class P> PF_Err sampleImpl(PF_Fixed fx, PF_Fixed fy, const PF_SampPB* pb, P* dst, bool bilinear) {
    if (!pb || !pb->src || !dst || pb->src->width <= 0 || pb->src->height <= 0) return PF_Err_BAD_CALLBACK_PARAM;
    const bool repeat = false;  // After Effects supports only PF_SampleEdgeBehav_ZERO: transparent outside
    const double x = fx / 65536.0, y = fy / 65536.0;
    if (!bilinear) {
        *dst = fetch<P>(pb->src, A_long(std::floor(x + 0.5)), A_long(std::floor(y + 0.5)), repeat);
        return PF_Err_NONE;
    }
    const A_long x0 = A_long(std::floor(x)), y0 = A_long(std::floor(y));
    const float tx = float(x - x0), ty = float(y - y0);
    const P a = fetch<P>(pb->src, x0, y0, repeat), b = fetch<P>(pb->src, x0 + 1, y0, repeat);
    const P c = fetch<P>(pb->src, x0, y0 + 1, repeat), d = fetch<P>(pb->src, x0 + 1, y0 + 1, repeat);
    const float max = channelMax<P>();
    auto mix = [&](float pa, float pb2, float pc, float pd) {
        return (pa * (1 - tx) + pb2 * tx) * (1 - ty) + (pc * (1 - tx) + pd * tx) * ty;
    };
    using C = std::remove_reference_t<decltype(dst->red)>;
    dst->alpha = fromFloat<C>(mix(float(a.alpha), float(b.alpha), float(c.alpha), float(d.alpha)), max);
    dst->red = fromFloat<C>(mix(float(a.red), float(b.red), float(c.red), float(d.red)), max);
    dst->green = fromFloat<C>(mix(float(a.green), float(b.green), float(c.green), float(d.green)), max);
    dst->blue = fromFloat<C>(mix(float(a.blue), float(b.blue), float(c.blue), float(d.blue)), max);
    return PF_Err_NONE;
}
PF_Err nnSample8(PF_ProgPtr, PF_Fixed x, PF_Fixed y, const PF_SampPB* pb, PF_Pixel* d) { return sampleImpl(x, y, pb, d, false); }
PF_Err subSample8(PF_ProgPtr, PF_Fixed x, PF_Fixed y, const PF_SampPB* pb, PF_Pixel* d) { return sampleImpl(x, y, pb, d, true); }
PF_Err nnSample16(PF_ProgPtr, PF_Fixed x, PF_Fixed y, const PF_SampPB* pb, PF_Pixel16* d) { return sampleImpl(x, y, pb, d, false); }
PF_Err subSample16(PF_ProgPtr, PF_Fixed x, PF_Fixed y, const PF_SampPB* pb, PF_Pixel16* d) { return sampleImpl(x, y, pb, d, true); }
PF_Err nnSampleF(PF_ProgPtr, PF_Fixed x, PF_Fixed y, const PF_SampPB* pb, PF_PixelFloat* d) { return sampleImpl(x, y, pb, d, false); }
PF_Err subSampleF(PF_ProgPtr, PF_Fixed x, PF_Fixed y, const PF_SampPB* pb, PF_PixelFloat* d) { return sampleImpl(x, y, pb, d, true); }

// ---------------------------------------------------------------- ANSI block
A_FpLong mAtan(A_FpLong v) { return std::atan(v); }
A_FpLong mAtan2(A_FpLong y, A_FpLong x) { return std::atan2(y, x); }
A_FpLong mCeil(A_FpLong v) { return std::ceil(v); }
A_FpLong mCos(A_FpLong v) { return std::cos(v); }
A_FpLong mExp(A_FpLong v) { return std::exp(v); }
A_FpLong mFabs(A_FpLong v) { return std::fabs(v); }
A_FpLong mFloor(A_FpLong v) { return std::floor(v); }
A_FpLong mFmod(A_FpLong a, A_FpLong b) { return std::fmod(a, b); }
A_FpLong mHypot(A_FpLong a, A_FpLong b) { return std::hypot(a, b); }
A_FpLong mLog(A_FpLong v) { return std::log(v); }
A_FpLong mLog10(A_FpLong v) { return std::log10(v); }
A_FpLong mPow(A_FpLong a, A_FpLong b) { return std::pow(a, b); }
A_FpLong mSin(A_FpLong v) { return std::sin(v); }
A_FpLong mSqrt(A_FpLong v) { return std::sqrt(v); }
A_FpLong mTan(A_FpLong v) { return std::tan(v); }
A_FpLong mAsin(A_FpLong v) { return std::asin(v); }
A_FpLong mAcos(A_FpLong v) { return std::acos(v); }
A_long mSprintf(A_char* buf, const A_char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    // The ANSI block carries no buffer size; plugins write into their own name/message buffers (at most 256 bytes).
    const int n = std::vsnprintf(buf, 256, fmt, ap);
    va_end(ap);
    return n;
}
A_char* mStrcpy(A_char* dst, const A_char* src) { return std::strcpy(dst, src); }

template <class Block> void fillAnsi(Block& a) {
    a.atan = &mAtan; a.atan2 = &mAtan2; a.ceil = &mCeil; a.cos = &mCos; a.exp = &mExp; a.fabs = &mFabs;
    a.floor = &mFloor; a.fmod = &mFmod; a.hypot = &mHypot; a.log = &mLog; a.log10 = &mLog10; a.pow = &mPow;
    a.sin = &mSin; a.sqrt = &mSqrt; a.tan = &mTan; a.sprintf = &mSprintf; a.strcpy = &mStrcpy; a.asin = &mAsin;
    a.acos = &mAcos;
}

PF_Err platformData(PF_ProgPtr, PF_PlatDataID which, void* data) {
    if (which == PF_PlatData_MAIN_WND && data) {
        *static_cast<HWND*>(data) = nullptr;
        return PF_Err_NONE;
    }
    return PF_Err_BAD_CALLBACK_PARAM;
}

// ---------------------------------------------------------------- the one plugin this process runs
struct Host {
    HMODULE module = nullptr;
    EffectMainFn entry = nullptr;
    std::string path;
    PF_InData in{};
    PF_OutData out{};
    PF_UtilCallbacks utils{};
    SPBasicSuite basic{};
    std::vector<PF_ParamDef> defs;  // [0] = the input layer
    std::string lastError;
};
Host g;

PF_Err addParam(PF_ProgPtr, PF_ParamIndex, PF_ParamDefPtr def) {
    if (!def || g.defs.size() >= proto::kMaxParams) return PF_Err_BAD_CALLBACK_PARAM;
    g.defs.push_back(*def);
    return PF_Err_NONE;
}
// The parameter values of the frame being rendered: SmartFX effects read them through checkout_param, not from
// the params array. Outside a render, the set-up defaults.
const std::vector<PF_ParamDef>* gCurrentParams = nullptr;

PF_Err checkoutParam(PF_ProgPtr, PF_ParamIndex index, A_long, A_long, A_u_long, PF_ParamDef* param) {
    const std::vector<PF_ParamDef>& set = gCurrentParams ? *gCurrentParams : g.defs;
    if (!param || index < 0 || size_t(index) >= set.size()) return PF_Err_BAD_CALLBACK_PARAM;
    *param = set[size_t(index)];
    return PF_Err_NONE;
}
PF_Err checkinParam(PF_ProgPtr, PF_ParamDef*) { return PF_Err_NONE; }
PF_Err abortCb(PF_ProgPtr) { return PF_Err_NONE; }
PF_Err progressCb(PF_ProgPtr, A_long, A_long) { return PF_Err_NONE; }
PF_Err registerUi(PF_ProgPtr, PF_CustomUIInfo*) { return PF_Err_NONE; }

// ---------------------------------------------------------------- PICA suites
PF_ANSICallbacksSuite1 sAnsi{};
PF_HandleSuite1 sHandle{};
PF_Iterate8Suite1 sIter8v1{};
PF_Iterate8Suite2 sIter8v2{};
PF_Iterate16Suite1 sIter16v1{};
PF_Iterate16Suite2 sIter16v2{};
PF_WorldSuite1 sWorld1{};
PF_WorldSuite2 sWorld2{};
PF_PixelDataSuite1 sPixData1{};
PF_PixelDataSuite2 sPixData2{};
PF_FillMatteSuite2 sFill{};
PF_WorldTransformSuite1 sTransform{};
PF_ParamUtilsSuite3 sParamUtils{};
PF_IterateFloatSuite1 sIterFv1{};
PF_IterateFloatSuite2 sIterFv2{};
PF_Sampling8Suite1 sSamp8{};
PF_Sampling16Suite1 sSamp16{};
PF_SamplingFloatSuite1 sSampF{};
PF_PixelFormatSuite1 sPrFormat{};  // Premiere's pixel-format suite: formats are noted, never required

PF_Err world2New(PF_ProgPtr, A_long w, A_long h, PF_Boolean clear, PF_PixelFormat fmt, PF_EffectWorld* world) {
    if (!world || (fmt != PF_PixelFormat_ARGB32 && fmt != PF_PixelFormat_ARGB64 && fmt != PF_PixelFormat_ARGB128))
        return PF_Err_BAD_CALLBACK_PARAM;
    return initWorld(world, w, h, fmt, clear != 0) ? PF_Err_NONE : PF_Err_OUT_OF_MEMORY;
}
PF_Err world2Dispose(PF_ProgPtr ref, PF_EffectWorld* world) { return disposeWorld(ref, world); }
PF_Err world2Format(const PF_EffectWorld* world, PF_PixelFormat* fmt) {
    if (!world || !fmt) return PF_Err_BAD_CALLBACK_PARAM;
    *fmt = formatOf(world);
    return PF_Err_NONE;
}
PF_Err pixelData8(PF_EffectWorld* w, PF_PixelPtr, PF_Pixel8** out) {
    if (!w || !out) return PF_Err_BAD_CALLBACK_PARAM;
    *out = formatOf(w) == PF_PixelFormat_ARGB32 ? reinterpret_cast<PF_Pixel8*>(w->data) : nullptr;
    return *out ? PF_Err_NONE : PF_Err_BAD_CALLBACK_PARAM;
}
PF_Err pixelData16(PF_EffectWorld* w, PF_PixelPtr, PF_Pixel16** out) {
    if (!w || !out) return PF_Err_BAD_CALLBACK_PARAM;
    *out = isDeep(w) ? reinterpret_cast<PF_Pixel16*>(w->data) : nullptr;
    return *out ? PF_Err_NONE : PF_Err_BAD_CALLBACK_PARAM;
}
PF_Err pixelDataFloat(PF_EffectWorld* w, PF_PixelPtr, PF_PixelFloat** out) {
    if (!w || !out) return PF_Err_BAD_CALLBACK_PARAM;
    *out = isFloat(w) ? reinterpret_cast<PF_PixelFloat*>(w->data) : nullptr;
    return *out ? PF_Err_NONE : PF_Err_BAD_CALLBACK_PARAM;
}
SPAPI PF_Err prAddFormat(PF_ProgPtr, PrPixelFormat) { return PF_Err_NONE; }
SPAPI PF_Err prClearFormats(PF_ProgPtr) { return PF_Err_NONE; }
SPAPI PF_Err prFormatOf(PF_EffectWorld* w, PrPixelFormat* f) {
    if (!w || !f) return PF_Err_BAD_CALLBACK_PARAM;
    *f = PrPixelFormat(formatOf(w));
    return PF_Err_NONE;
}
PF_Err updateParamUi(PF_ProgPtr, PF_ParamIndex, const PF_ParamDef*) { return PF_Err_NONE; }

struct SuiteEntry {
    const char* name;
    int32 version;
    const void* suite;
};
std::vector<SuiteEntry> gSuites;
std::vector<std::string> gMissingSuites;

// ---------------------------------------------------------------- probe mode (QD_AEX_PROBE=1, for development)
// Normally a suite we do not provide is refused, as After Effects refuses a suite it does not have. In probe mode
// the plugin instead gets a table of stand-in functions for it: each one only records "suite S, function #i was
// called" and returns an error. A plugin then goes further in one run, and the trace names every function of every
// suite it uses, so they can be written together instead of one failed run per suite. On Windows x64 every call
// uses the same convention and the caller cleans up, so a stand-in that takes no arguments is safe to call.
constexpr int kProbeSuites = 24, kProbeFunctions = 96;
std::string gProbeNames[kProbeSuites];
int gProbeCount = 0;
bool probing() {
    static const bool on = [] {
        const char* e = std::getenv("QD_AEX_PROBE");
        return e && e[0] == '1';
    }();
    return on;
}
template <int S, int I> SPAPI A_Err probeFn() {
    static bool seen = false;
    if (!seen) {
        seen = true;
        trace("probe: " + gProbeNames[S] + " function #" + std::to_string(I) + " called");
    }
    return A_Err_GENERIC;
}
template <int S, int... I> const void* probeTable(std::integer_sequence<int, I...>) {
    static void* const table[] = {reinterpret_cast<void*>(&probeFn<S, I>)...};
    return table;
}
template <int... S> const void* probeTableFor(int slot, std::integer_sequence<int, S...>) {
    const void* found = nullptr;
    ((S == slot ? (found = probeTable<S>(std::make_integer_sequence<int, kProbeFunctions>{})) : nullptr), ...);
    return found;
}

int probeSlot(const std::string& name) {
    int slot = 0;
    while (slot < gProbeCount && gProbeNames[slot] != name) ++slot;
    if (slot == gProbeCount && gProbeCount < kProbeSuites) gProbeNames[gProbeCount++] = name;
    return slot < gProbeCount ? slot : -1;
}
template <class S> void fillWithRecorders(S& suite, const std::string& name) {
    static_assert(sizeof(S) % sizeof(void*) == 0 && sizeof(S) / sizeof(void*) <= kProbeFunctions);
    const int slot = probeSlot(name);
    if (slot < 0) return;
    std::memcpy(&suite, probeTableFor(slot, std::make_integer_sequence<int, kProbeSuites>{}), sizeof(S));
}

SPAPI SPErr acquireSuite(const char* name, int32 version, const void** suite) {
    if (!name || !suite) return kSPBadParameterError;
    for (const auto& s : gSuites)
        if (std::strcmp(s.name, name) == 0 && s.version == version) {
            *suite = s.suite;
            trace(std::string("suite ") + name + " v" + std::to_string(version));
            return kSPNoError;
        }
    *suite = nullptr;
    const std::string what = std::string(name) + " v" + std::to_string(version);
    trace("suite " + what + ": NOT PROVIDED");
    if (std::find(gMissingSuites.begin(), gMissingSuites.end(), what) == gMissingSuites.end()) gMissingSuites.push_back(what);
    if (probing()) {
        if (const int slot = probeSlot(what); slot >= 0) {
            *suite = probeTableFor(slot, std::make_integer_sequence<int, kProbeSuites>{});
            return kSPNoError;
        }
    }
    return kSPSuiteNotFoundError;
}
SPAPI SPErr releaseSuite(const char*, int32) { return kSPNoError; }
SPAPI SPBoolean isEqual(const char* a, const char* b) { return a && b && std::strcmp(a, b) == 0; }
SPAPI SPErr allocateBlock(size_t size, void** block) {
    if (!block) return kSPBadParameterError;
    *block = std::malloc(size ? size : 1);
    return *block ? kSPNoError : kSPOutOfMemoryError;
}
SPAPI SPErr freeBlock(void* block) {
    std::free(block);
    return kSPNoError;
}
SPAPI SPErr reallocateBlock(void* block, size_t size, void** out) {
    if (!out) return kSPBadParameterError;
    *out = std::realloc(block, size ? size : 1);
    return *out ? kSPNoError : kSPOutOfMemoryError;
}
SPAPI SPErr undefinedFn() { return kSPNoError; }

// ---------------------------------------------------------------- AEGP Utility Suite (v4 = version 10, v6 = version 13)
// The host side of After Effects' utility services that effects ask for while they start: plugin registration,
// version queries, quiet errors, undo groups (no-ops: there is no After Effects project here), palette colours,
// ratio conversions. The host runs without a user interface: plugins are told so (GetSuppressInteractiveUI), and
// what they would show in a dialog or console goes to the trace.
AEGP_PluginID gNextPluginId = 1;
HWND gHiddenWindow = nullptr;
HWND hiddenWindow() {
    // Some effects create their own OpenGL context and want a window from the host for it; this one is never shown.
    if (!gHiddenWindow) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"QdAexHostWindow";
        RegisterClassW(&wc);
        gHiddenWindow = CreateWindowExW(0, wc.lpszClassName, L"MotionDraft Pro", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64,
                                        nullptr, nullptr, wc.hInstance, nullptr);
    }
    return gHiddenWindow;
}
std::string utf16ToUtf8(const A_UTF16Char* s) {
    if (!s) return {};
    std::wstring w;
    for (; *s; ++s) w += wchar_t(*s);
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string out(size_t(n > 0 ? n - 1 : 0), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), n, nullptr, nullptr);
    return out;
}
SPAPI A_Err aegpReportInfo(AEGP_PluginID, const A_char* info) {
    trace(std::string("plugin reports: ") + (info ? info : ""));
    return A_Err_NONE;
}
SPAPI A_Err aegpReportInfoUnicode(AEGP_PluginID, const A_UTF16Char* info) {
    trace("plugin reports: " + utf16ToUtf8(info));
    return A_Err_NONE;
}
SPAPI A_Err aegpVersions(A_short* major, A_short* minor) {
    if (major) *major = PF_AE_PLUG_IN_VERSION;
    if (minor) *minor = PF_AE_PLUG_IN_SUBVERS;
    return A_Err_NONE;
}
SPAPI A_Err aegpStartQuiet(AEGP_ErrReportState* state) {
    if (state) std::memset(state, 0, sizeof(*state));
    return A_Err_NONE;
}
SPAPI A_Err aegpEndQuiet(A_Boolean, AEGP_ErrReportState*) { return A_Err_NONE; }
SPAPI A_Err aegpLastError(A_long size, A_char* text, A_Err* num) {
    if (text && size > 0) text[0] = '\0';
    if (num) *num = A_Err_NONE;
    return A_Err_NONE;
}
SPAPI A_Err aegpStartUndo(const A_char*) { return A_Err_NONE; }
SPAPI A_Err aegpEndUndo() { return A_Err_NONE; }
SPAPI A_Err aegpRegister(AEGP_GlobalRefcon, const A_char* name, AEGP_PluginID* id) {
    if (!id) return A_Err_PARAMETER;
    *id = gNextPluginId++;
    trace(std::string("registered with AEGP: ") + (name ? name : ""));
    return A_Err_NONE;
}
SPAPI A_Err aegpMainWindow(void* hwnd) {
    if (!hwnd) return A_Err_PARAMETER;
    *static_cast<HWND*>(hwnd) = hiddenWindow();
    return A_Err_NONE;
}
SPAPI A_Err aegpFloaters(A_Boolean) { return A_Err_NONE; }
SPAPI A_Err aegpForeColor(AEGP_ColorVal* c) {
    if (!c) return A_Err_PARAMETER;
    *c = AEGP_ColorVal{1, 1, 1, 1};
    return A_Err_NONE;
}
SPAPI A_Err aegpBackColor(AEGP_ColorVal* c) {
    if (!c) return A_Err_PARAMETER;
    *c = AEGP_ColorVal{1, 0, 0, 0};
    return A_Err_NONE;
}
SPAPI A_Err aegpSetColor(const AEGP_ColorVal*) { return A_Err_NONE; }
SPAPI A_Err aegpCharColor(A_Boolean* defined, AEGP_ColorVal* c) {
    if (defined) *defined = FALSE;
    if (c) *c = AEGP_ColorVal{1, 1, 1, 1};
    return A_Err_NONE;
}
SPAPI A_Err aegpFillFront(A_Boolean* fill) {
    if (fill) *fill = TRUE;
    return A_Err_NONE;
}
SPAPI A_Err aegpToRatio(A_FpLong v, A_Ratio* r) {
    if (!r) return A_Err_PARAMETER;
    // The closest fraction with a denominator up to 1000, as After Effects' HSF ratios are written.
    A_u_long bestDen = 1;
    double bestErr = 1e300;
    for (A_u_long d = 1; d <= 1000; ++d) {
        const double e = std::fabs(std::round(v * d) / d - v);
        if (e < bestErr - 1e-12) { bestErr = e; bestDen = d; }
        if (e == 0) break;
    }
    r->num = A_long(std::lround(v * bestDen));
    r->den = bestDen;
    return A_Err_NONE;
}
SPAPI A_Err aegpFromRatio(A_Ratio r, A_FpLong* v) {
    if (!v) return A_Err_PARAMETER;
    *v = r.den ? double(r.num) / double(r.den) : 0.0;
    return A_Err_NONE;
}
SPAPI A_Err aegpIdle() { return A_Err_NONE; }
SPAPI A_Err aegpNoUi(A_Boolean* suppressed) {
    if (!suppressed) return A_Err_PARAMETER;
    *suppressed = TRUE;
    return A_Err_NONE;
}
SPAPI A_Err aegpConsole(const A_char* text) {
    trace(std::string("plugin console: ") + (text ? text : ""));
    return A_Err_NONE;
}
SPAPI A_Err aegpDebugLog(const A_char* sub, const A_char* type, const A_char* info) {
    trace(std::string("plugin log: ") + (sub ? sub : "") + " / " + (type ? type : "") + ": " + (info ? info : ""));
    return A_Err_NONE;
}
SPAPI A_Err aegpScripting(A_Boolean* available) {
    if (available) *available = FALSE;
    return A_Err_NONE;
}
SPAPI A_Err aegpActivated(A_Boolean* activated) {
    if (activated) *activated = TRUE;
    return A_Err_NONE;
}
SPAPI A_Err aegpPlatformRef(AEGP_PluginID, void** ref) {
    if (ref) *ref = nullptr;
    return A_Err_NONE;
}

template <class S> void fillUtilityCommon(S& u) {
    u.AEGP_GetDriverPluginInitFuncVersion = &aegpVersions;
    u.AEGP_GetDriverImplementationVersion = &aegpVersions;
    u.AEGP_StartQuietErrors = &aegpStartQuiet;
    u.AEGP_EndQuietErrors = &aegpEndQuiet;
    u.AEGP_GetLastErrorMessage = &aegpLastError;
    u.AEGP_StartUndoGroup = &aegpStartUndo;
    u.AEGP_EndUndoGroup = &aegpEndUndo;
    u.AEGP_RegisterWithAEGP = &aegpRegister;
    u.AEGP_GetMainHWND = &aegpMainWindow;
    u.AEGP_ShowHideAllFloaters = &aegpFloaters;
    u.AEGP_PaintPalGetForeColor = &aegpForeColor;
    u.AEGP_PaintPalGetBackColor = &aegpBackColor;
    u.AEGP_PaintPalSetForeColor = &aegpSetColor;
    u.AEGP_PaintPalSetBackColor = &aegpSetColor;
    u.AEGP_CharPalGetFillColor = &aegpCharColor;
    u.AEGP_CharPalGetStrokeColor = &aegpCharColor;
    u.AEGP_CharPalSetFillColor = &aegpSetColor;
    u.AEGP_CharPalSetStrokeColor = &aegpSetColor;
    u.AEGP_CharPalIsFillColorUIFrontmost = &aegpFillFront;
    u.AEGP_ConvertFpLongToHSFRatio = &aegpToRatio;
    u.AEGP_ConvertHSFRatioToFpLong = &aegpFromRatio;
    u.AEGP_CauseIdleRoutinesToBeCalled = &aegpIdle;
    u.AEGP_GetSuppressInteractiveUI = &aegpNoUi;
    u.AEGP_WriteToOSConsole = &aegpConsole;
    u.AEGP_WriteToDebugLog = &aegpDebugLog;
    u.AEGP_IsScriptingAvailable = &aegpScripting;
    QD_STUB(u, AEGP_ExecuteScript);
    u.AEGP_HostIsActivated = &aegpActivated;
    u.AEGP_GetPluginPlatformRef = &aegpPlatformRef;
}
AEGP_UtilitySuite4 sUtil4{};
AEGP_UtilitySuite6 sUtil6{};
void setUpUtilitySuites() {
    fillUtilityCommon(sUtil4);
    sUtil4.AEGP_ReportInfo = &aegpReportInfo;
    fillUtilityCommon(sUtil6);
    sUtil6.AEGP_ReportInfoUnicode = &aegpReportInfoUnicode;
    QD_STUB(sUtil6, AEGP_UpdateFontList); QD_STUB(sUtil6, AEGP_GetPluginPaths);
}

// ---------------------------------------------------------------- PF AE App Suite v6 (version 1)
// What the application looks like and how it runs: colours and fonts for an effect's own drawing, the interface
// language, and that the host is a render engine with no user interface (dialogs are cancelled, progress dialogs
// are never shown). Personal information is left empty: nothing about the user or a licence is invented.
SPAPI PF_Err appBgColor(PF_App_Color* c) {
    if (!c) return PF_Err_BAD_CALLBACK_PARAM;
    *c = PF_App_Color{0x2323, 0x2323, 0x2323};
    return PF_Err_NONE;
}
SPAPI PF_Err appColor(PF_App_ColorType, PF_App_Color* c) {
    if (!c) return PF_Err_BAD_CALLBACK_PARAM;
    *c = PF_App_Color{0x8080, 0x8080, 0x8080};
    return PF_Err_NONE;
}
SPAPI PF_Err appLanguage(A_char* tag) {
    if (!tag) return PF_Err_BAD_CALLBACK_PARAM;
    std::snprintf(tag, PF_APP_LANG_TAG_SIZE, "%s", "en_US");
    return PF_Err_NONE;
}
SPAPI PF_Err appPersonalInfo(PF_AppPersonalTextInfo* info) {
    if (!info) return PF_Err_BAD_CALLBACK_PARAM;
    std::memset(info, 0, sizeof(*info));
    return PF_Err_NONE;
}
SPAPI PF_Err appFontSheet(PF_FontStyleSheet, PF_FontName* name, A_short* num, A_short* size, A_short* style) {
    if (name) std::snprintf(name->font_nameAC, sizeof(name->font_nameAC), "%s", "Segoe UI");
    if (num) *num = 0;
    if (size) *size = 12;
    if (style) *style = 0;
    return PF_Err_NONE;
}
SPAPI PF_Err appSetCursor(PF_CursorType) { return PF_Err_NONE; }
SPAPI PF_Err appRenderEngine(PF_Boolean* engine) {
    if (!engine) return PF_Err_BAD_CALLBACK_PARAM;
    *engine = TRUE;
    return PF_Err_NONE;
}
SPAPI PF_Err appColorPicker(const A_char*, const PF_PixelFloat*, PF_Boolean, PF_PixelFloat*) { return PF_Interrupt_CANCEL; }
SPAPI PF_Err appMouse(PF_Point* p) {
    if (p) *p = PF_Point{0, 0};
    return PF_Err_NONE;
}
SPAPI PF_Err appInvalidate(const PF_ContextH, const PF_Rect*) { return PF_Err_NONE; }
SPAPI PF_Err appToGlobal(const PF_Point* local, PF_Point* global) {
    if (!local || !global) return PF_Err_BAD_CALLBACK_PARAM;
    *global = *local;
    return PF_Err_NONE;
}
SPAPI PF_Err appColorAt(const PF_Point*, A_short, PF_EyeDropperSampleMode, PF_PixelFloat* c) {
    if (c) *c = PF_PixelFloat{1, 0, 0, 0};
    return PF_Err_NONE;
}
struct ProgressDialog {};
ProgressDialog gProgressDialog;
SPAPI PF_Err appProgressNew(const A_UTF16Char*, const A_UTF16Char*, PF_Boolean, PF_AppProgressDialogP* dlg) {
    if (!dlg) return PF_Err_BAD_CALLBACK_PARAM;
    *dlg = reinterpret_cast<PF_AppProgressDialogP>(&gProgressDialog);
    return PF_Err_NONE;
}
SPAPI PF_Err appProgressUpdate(PF_AppProgressDialogP, A_long, A_long) { return PF_Err_NONE; }
SPAPI PF_Err appProgressDispose(PF_AppProgressDialogP) { return PF_Err_NONE; }
// Every version of the suite gets the functions its layout has (After Effects 10, 12 and 13.1 layouts).
template <class S> void fillAppSuite(S& u) {
    u.PF_AppGetBgColor = &appBgColor;
    u.PF_AppGetColor = &appColor;
    if constexpr (requires { u.PF_AppGetLanguage; }) u.PF_AppGetLanguage = &appLanguage;
    u.PF_GetPersonalInfo = &appPersonalInfo;
    u.PF_GetFontStyleSheet = &appFontSheet;
    u.PF_SetCursor = &appSetCursor;
    u.PF_IsRenderEngine = &appRenderEngine;
    u.PF_AppColorPickerDialog = &appColorPicker;
    u.PF_GetMouse = &appMouse;
    u.PF_InvalidateRect = &appInvalidate;
    u.PF_ConvertLocalToGlobal = &appToGlobal;
    u.PF_GetColorAtGlobalPoint = &appColorAt;
    if constexpr (requires { u.PF_CreateNewAppProgressDialog; }) {
        u.PF_CreateNewAppProgressDialog = &appProgressNew;
        u.PF_AppProgressDialogUpdate = &appProgressUpdate;
        u.PF_DisposeAppProgressDialog = &appProgressDispose;
    }
}
PFAppSuite4 sApp4{};
PFAppSuite5 sApp5{};
PFAppSuite6 sApp6{};
void setUpAppSuite() {
    fillAppSuite(sApp4);
    fillAppSuite(sApp5);
    fillAppSuite(sApp6);
}

// ---------------------------------------------------------------- the effect's layer and comp (AEGP)
// After Effects runs every effect on a layer inside a composition. Here there is one of each: the comp is the
// frame being rendered (its size, rate and shutter), the layer is the picture the effect receives, at the comp's
// size and in its middle, 2D, with no camera or lights. Functions not written yet return an error and, through
// the recorders, show up in the trace by name and number.
struct VirtualScene {
    char comp = 0, item = 0, layer = 0;  // addresses serve as the handles' targets
    void* compPtr = &comp;
    void* itemPtr = &item;
    void* layerPtr = &layer;
    AEGP_CompH compH() { return reinterpret_cast<AEGP_CompH>(&compPtr); }
    AEGP_ItemH itemH() { return reinterpret_cast<AEGP_ItemH>(&itemPtr); }
    AEGP_LayerH layerH() { return reinterpret_cast<AEGP_LayerH>(&layerPtr); }
};
VirtualScene gScene;
A_Time sceneTime(A_long value) { return A_Time{value, A_u_long(std::max<A_u_long>(1, g.in.time_scale))}; }
double sceneFps() {
    return g.in.time_step > 0 ? double(g.in.time_scale) / double(g.in.time_step) : 25.0;
}

// Fills every function of a suite with a recorder (see probe mode), so the ones not written below are traced.
template <class S> void fillWithRecorders(S& suite, const std::string& name);

SPAPI A_Err pfiEffectLayer(PF_ProgPtr, AEGP_LayerH* layer) {
    if (!layer) return A_Err_PARAMETER;
    *layer = gScene.layerH();
    return A_Err_NONE;
}
SPAPI A_Err pfiToCompTime(PF_ProgPtr, A_long t, A_u_long scale, A_Time* out) {
    if (!out) return A_Err_PARAMETER;
    *out = A_Time{t, scale ? scale : 1};
    return A_Err_NONE;
}
SPAPI A_Err pfiCamera(PF_ProgPtr, const A_Time*, AEGP_LayerH* camera) {
    if (camera) *camera = nullptr;  // no camera in the scene
    return A_Err_NONE;
}

SPAPI A_Err layNum(AEGP_CompH, A_long* n) {
    if (!n) return A_Err_PARAMETER;
    *n = 1;
    return A_Err_NONE;
}
SPAPI A_Err layByIndex(AEGP_CompH, A_long i, AEGP_LayerH* l) {
    if (!l || i != 0) return A_Err_PARAMETER;
    *l = gScene.layerH();
    return A_Err_NONE;
}
SPAPI A_Err layActive(AEGP_LayerH* l) {
    if (l) *l = nullptr;
    return A_Err_NONE;
}
SPAPI A_Err layIndex(AEGP_LayerH, A_long* i) {
    if (!i) return A_Err_PARAMETER;
    *i = 0;
    return A_Err_NONE;
}
SPAPI A_Err laySource(AEGP_LayerH, AEGP_ItemH* item) {
    if (!item) return A_Err_PARAMETER;
    *item = nullptr;  // the layer's footage is not an After Effects item
    return A_Err_NONE;
}
SPAPI A_Err layParent(AEGP_LayerH, AEGP_CompH* comp) {
    if (!comp) return A_Err_PARAMETER;
    *comp = gScene.compH();
    return A_Err_NONE;
}
SPAPI A_Err layName(AEGP_LayerH, A_char* name, A_char* source) {
    if (name) std::snprintf(name, AEGP_MAX_LAYER_NAME_SIZE, "%s", "Layer 1");
    if (source) std::snprintf(source, AEGP_MAX_LAYER_NAME_SIZE, "%s", "Layer 1");
    return A_Err_NONE;
}
SPAPI A_Err layFlags(AEGP_LayerH, AEGP_LayerFlags* f) {
    if (!f) return A_Err_PARAMETER;
    *f = AEGP_LayerFlag_VIDEO_ACTIVE;
    return A_Err_NONE;
}
SPAPI A_Err layTime(AEGP_LayerH, AEGP_LTimeMode, A_Time* t) {
    if (!t) return A_Err_PARAMETER;
    *t = sceneTime(g.in.current_time);
    return A_Err_NONE;
}
SPAPI A_Err layZero(AEGP_LayerH, AEGP_LTimeMode, A_Time* t) {
    if (!t) return A_Err_PARAMETER;
    *t = sceneTime(0);
    return A_Err_NONE;
}
SPAPI A_Err layDuration(AEGP_LayerH, AEGP_LTimeMode, A_Time* t) {
    if (!t) return A_Err_PARAMETER;
    *t = sceneTime(std::max<A_long>(g.in.total_time, g.in.current_time + g.in.time_step));
    return A_Err_NONE;
}
SPAPI A_Err layObjectType(AEGP_LayerH, AEGP_ObjectType* t) {
    if (!t) return A_Err_PARAMETER;
    *t = AEGP_ObjectType_AV;
    return A_Err_NONE;
}
SPAPI A_Err layIs3D(AEGP_LayerH, A_Boolean* b) {
    if (!b) return A_Err_PARAMETER;
    *b = FALSE;
    return A_Err_NONE;
}
SPAPI A_Err layIs2D(AEGP_LayerH, A_Boolean* b) {
    if (!b) return A_Err_PARAMETER;
    *b = TRUE;
    return A_Err_NONE;
}
SPAPI A_Err layId(AEGP_LayerH, AEGP_LayerIDVal* id) {
    if (!id) return A_Err_PARAMETER;
    *id = 1;
    return A_Err_NONE;
}
SPAPI A_Err layToWorld(AEGP_LayerH, const A_Time*, A_Matrix4* m) {
    if (!m) return A_Err_PARAMETER;
    std::memset(m, 0, sizeof(*m));
    for (int i = 0; i < 4; ++i) m->mat[i][i] = 1.0;
    return A_Err_NONE;
}

SPAPI A_Err compFromItem(AEGP_ItemH, AEGP_CompH* c) {
    if (!c) return A_Err_PARAMETER;
    *c = gScene.compH();
    return A_Err_NONE;
}
SPAPI A_Err compItem(AEGP_CompH, AEGP_ItemH* i) {
    if (!i) return A_Err_PARAMETER;
    *i = gScene.itemH();
    return A_Err_NONE;
}
SPAPI A_Err compDownsample(AEGP_CompH, AEGP_DownsampleFactor* d) {
    if (!d) return A_Err_PARAMETER;
    d->xS = d->yS = 1;
    return A_Err_NONE;
}
SPAPI A_Err compBg(AEGP_CompH, AEGP_ColorVal* c) {
    if (!c) return A_Err_PARAMETER;
    *c = AEGP_ColorVal{1, 0, 0, 0};
    return A_Err_NONE;
}
SPAPI A_Err compFlags(AEGP_CompH, AEGP_CompFlags* f) {
    if (!f) return A_Err_PARAMETER;
    *f = 0;
    return A_Err_NONE;
}
SPAPI A_Err compFps(AEGP_CompH, A_FpLong* fps) {
    if (!fps) return A_Err_PARAMETER;
    *fps = sceneFps();
    return A_Err_NONE;
}
SPAPI A_Err compShutter(AEGP_CompH, A_Ratio* angle, A_Ratio* phase) {
    // After Effects' defaults: a 180 degree shutter opening at -90 degrees.
    if (angle) *angle = A_Ratio{180, 1};
    if (phase) *phase = A_Ratio{-90, 1};
    return A_Err_NONE;
}
SPAPI A_Err compShutterRange(AEGP_CompH, const A_Time* t, A_Time* start, A_Time* duration) {
    // Open for half a frame, starting a quarter frame before the frame's time.
    const A_long step = std::max<A_long>(1, g.in.time_step);
    const A_Time at = t ? *t : sceneTime(g.in.current_time);
    if (start) *start = A_Time{at.value - A_long(step * at.scale / std::max<A_u_long>(1, g.in.time_scale)) / 4, at.scale};
    if (duration) *duration = A_Time{A_long(step * at.scale / std::max<A_u_long>(1, g.in.time_scale)) / 2, at.scale};
    return A_Err_NONE;
}
SPAPI A_Err compWorkStart(AEGP_CompH, A_Time* t) {
    if (!t) return A_Err_PARAMETER;
    *t = sceneTime(0);
    return A_Err_NONE;
}
SPAPI A_Err compWorkDuration(AEGP_CompH, A_Time* t) {
    if (!t) return A_Err_PARAMETER;
    *t = sceneTime(std::max<A_long>(g.in.total_time, g.in.current_time + g.in.time_step));
    return A_Err_NONE;
}

template <class S> void fillLayerSuite(S& u) {
    u.AEGP_GetCompNumLayers = &layNum;
    u.AEGP_GetCompLayerByIndex = &layByIndex;
    u.AEGP_GetActiveLayer = &layActive;
    u.AEGP_GetLayerIndex = &layIndex;
    u.AEGP_GetLayerSourceItem = &laySource;
    u.AEGP_GetLayerParentComp = &layParent;
    u.AEGP_GetLayerName = &layName;
    u.AEGP_GetLayerFlags = &layFlags;
    u.AEGP_GetLayerCurrentTime = &layTime;
    u.AEGP_GetLayerInPoint = &layZero;
    u.AEGP_GetLayerDuration = &layDuration;
    u.AEGP_GetLayerObjectType = &layObjectType;
    u.AEGP_IsLayer3D = &layIs3D;
    u.AEGP_IsLayer2D = &layIs2D;
    u.AEGP_GetLayerID = &layId;
    u.AEGP_GetLayerToWorldXform = &layToWorld;
}
template <class S> void fillCompSuite(S& u) {
    u.AEGP_GetCompFromItem = &compFromItem;
    u.AEGP_GetItemFromComp = &compItem;
    u.AEGP_GetCompDownsampleFactor = &compDownsample;
    u.AEGP_GetCompBGColor = &compBg;
    u.AEGP_GetCompFlags = &compFlags;
    u.AEGP_GetCompFramerate = &compFps;
    u.AEGP_GetCompShutterAnglePhase = &compShutter;
    u.AEGP_GetCompShutterFrameRange = &compShutterRange;
    u.AEGP_GetCompWorkAreaStart = &compWorkStart;
    u.AEGP_GetCompWorkAreaDuration = &compWorkDuration;
}
AEGP_PFInterfaceSuite1 sPfi{};
AEGP_LayerSuite5 sLayer5{};
AEGP_CompSuite5 sComp5{};
void setUpSceneSuites() {
    fillWithRecorders(sPfi, "AEGP PF Interface Suite v1");
    sPfi.AEGP_GetEffectLayer = &pfiEffectLayer;
    sPfi.AEGP_ConvertEffectToCompTime = &pfiToCompTime;
    sPfi.AEGP_GetEffectCamera = &pfiCamera;
    fillWithRecorders(sLayer5, "AEGP Layer Suite v11");
    fillLayerSuite(sLayer5);
    fillWithRecorders(sComp5, "AEGP Comp Suite v11");
    fillCompSuite(sComp5);
}

void setUpServices() {
    PF_UtilCallbacks& u = g.utils;
    QD_STUB(u, begin_sampling); QD_STUB(u, end_sampling);
    QD_STUB(u, composite_rect); QD_STUB(u, convolve); QD_STUB(u, gaussian_kernel);
    u.subpixel_sample = &subSample8; u.area_sample = &subSample8;
    u.subpixel_sample16 = &subSample16; u.area_sample16 = &subSample16;
    u.blend = &blend;
    QD_STUB(u, premultiply_color); QD_STUB(u, iterate_lut); QD_STUB(u, transfer_rect); QD_STUB(u, transform_world);
    QD_STUB(u, get_callback_addr); QD_STUB(u, app); QD_STUB(u, iterate_origin_non_clip_src);
    QD_STUB(u, premultiply_color16);
    QD_STUB(u, iterate_origin_non_clip_src16); QD_STUB(u, get_pixel_data8); QD_STUB(u, get_pixel_data16);
    QD_STUB(u.colorCB, RGBtoHLS); QD_STUB(u.colorCB, HLStoRGB); QD_STUB(u.colorCB, RGBtoYIQ);
    QD_STUB(u.colorCB, YIQtoRGB); QD_STUB(u.colorCB, Luminance); QD_STUB(u.colorCB, Hue);
    QD_STUB(u.colorCB, Lightness); QD_STUB(u.colorCB, Saturation);
    u.copy = &copyWorld;
    u.fill = &fill8;
    u.fill16 = &fill16;
    u.iterate = &iterate8;
    u.iterate_origin = &iterateOrigin8;
    u.iterate16 = &iterate16;
    u.iterate_origin16 = &iterateOrigin16;
    u.iterate_generic = &iterateGeneric;
    u.premultiply = &premultiply;
    u.new_world = &newWorld;
    u.dispose_world = &disposeWorld;
    u.host_new_handle = &newHandle;
    u.host_lock_handle = &lockHandle;
    u.host_unlock_handle = &unlockHandle;
    u.host_dispose_handle = &disposeHandle;
    u.host_get_handle_size = &handleSize;
    u.host_resize_handle = &resizeHandle;
    u.get_platform_data = &platformData;
    fillAnsi(u.ansi);

    PF_InteractCallbacks& i = g.in.inter;
    QD_STUB(i, checkout_layer_audio); QD_STUB(i, checkin_layer_audio); QD_STUB(i, get_audio_data);
    i.checkout_param = &checkoutParam;
    i.checkin_param = &checkinParam;
    i.add_param = &addParam;
    i.abort = &abortCb;
    i.progress = &progressCb;
    i.register_ui = &registerUi;

    fillAnsi(sAnsi);
    sHandle.host_new_handle = &newHandle; sHandle.host_lock_handle = &lockHandle;
    sHandle.host_unlock_handle = &unlockHandle; sHandle.host_dispose_handle = &disposeHandle;
    sHandle.host_get_handle_size = &handleSize; sHandle.host_resize_handle = &resizeHandle;
    for (auto* s : {&sIter8v1}) {
        QD_STUB(*s, iterate_lut); QD_STUB(*s, iterate_origin_non_clip_src);
        s->iterate = &iterate8; s->iterate_origin = &iterateOrigin8; s->iterate_generic = &iterateGeneric;
    }
    QD_STUB(sIter8v2, iterate_lut); QD_STUB(sIter8v2, iterate_origin_non_clip_src);
    sIter8v2.iterate = &iterate8; sIter8v2.iterate_origin = &iterateOrigin8; sIter8v2.iterate_generic = &iterateGeneric;
    QD_STUB(sIter16v1, iterate_origin_non_clip_src);
    sIter16v1.iterate = &iterate16; sIter16v1.iterate_origin = &iterateOrigin16;
    QD_STUB(sIter16v2, iterate_origin_non_clip_src);
    sIter16v2.iterate = &iterate16; sIter16v2.iterate_origin = &iterateOrigin16;
    sWorld1.new_world = &newWorld; sWorld1.dispose_world = &disposeWorld;
    sWorld2.PF_NewWorld = &world2New; sWorld2.PF_DisposeWorld = &world2Dispose; sWorld2.PF_GetPixelFormat = &world2Format;
    sPixData1.get_pixel_data8 = &pixelData8; sPixData1.get_pixel_data16 = &pixelData16; sPixData1.get_pixel_data_float = &pixelDataFloat;
    sPixData2.get_pixel_data8 = &pixelData8; sPixData2.get_pixel_data16 = &pixelData16; sPixData2.get_pixel_data_float = &pixelDataFloat;
    QD_STUB(sPixData2, get_pixel_data_float_gpu);
    QD_STUB(sFill, premultiply_color); QD_STUB(sFill, premultiply_color16); sFill.fill_float = &fillFloat;
    QD_STUB(sFill, premultiply_color_float);
    sFill.fill = &fill8; sFill.fill16 = &fill16; sFill.premultiply = &premultiply;
    QD_STUB(sTransform, composite_rect); QD_STUB(sTransform, convolve); sTransform.blend = &blend;
    QD_STUB(sTransform, transfer_rect); QD_STUB(sTransform, transform_world);
    sTransform.copy = &copyWorld; sTransform.copy_hq = &copyWorld;
    QD_STUB(sParamUtils, PF_GetCurrentState); QD_STUB(sParamUtils, PF_AreStatesIdentical);
    QD_STUB(sParamUtils, PF_IsIdenticalCheckout); QD_STUB(sParamUtils, PF_FindKeyframeTime);
    QD_STUB(sParamUtils, PF_GetKeyframeCount); QD_STUB(sParamUtils, PF_CheckoutKeyframe);
    QD_STUB(sParamUtils, PF_CheckinKeyframe); QD_STUB(sParamUtils, PF_KeyIndexToTime);
    sParamUtils.PF_UpdateParamUI = &updateParamUi;
    for (auto* f : {&sIterFv1}) {
        QD_STUB(*f, iterate_origin_non_clip_src);
        f->iterate = &iterateFloat; f->iterate_origin = &iterateOriginFloat;
    }
    QD_STUB(sIterFv2, iterate_origin_non_clip_src);
    sIterFv2.iterate = &iterateFloat; sIterFv2.iterate_origin = &iterateOriginFloat;
    sSamp8.nn_sample = &nnSample8; sSamp8.subpixel_sample = &subSample8; sSamp8.area_sample = &subSample8;
    sSamp16.nn_sample16 = &nnSample16; sSamp16.subpixel_sample16 = &subSample16; sSamp16.area_sample16 = &subSample16;
    sSampF.nn_sample_float = &nnSampleF; sSampF.subpixel_sample_float = &subSampleF; sSampF.area_sample_float = &subSampleF;
    QD_STUB(sPrFormat, NewWorldOfPixelFormat); QD_STUB(sPrFormat, DisposeWorld); QD_STUB(sPrFormat, GetBlackForPixelFormat);
    QD_STUB(sPrFormat, GetWhiteForPixelFormat); QD_STUB(sPrFormat, ConvertColorToPixelFormattedData);
    sPrFormat.AddSupportedPixelFormat = &prAddFormat; sPrFormat.ClearSupportedPixelFormats = &prClearFormats;
    sPrFormat.GetPixelFormat = &prFormatOf;

    gSuites = {
        {kPFANSISuite, kPFANSISuiteVersion1, &sAnsi},
        {kPFHandleSuite, kPFHandleSuiteVersion1, &sHandle},
        {kPFIterate8Suite, kPFIterate8SuiteVersion1, &sIter8v1},
        {kPFIterate8Suite, kPFIterate8SuiteVersion2, &sIter8v2},
        {kPFIterate16Suite, kPFIterate16SuiteVersion1, &sIter16v1},
        {kPFIterate16Suite, kPFIterate16SuiteVersion2, &sIter16v2},
        {kPFWorldSuite, kPFWorldSuiteVersion1, &sWorld1},
        {kPFWorldSuite, kPFWorldSuiteVersion2, &sWorld2},
        {kPFPixelDataSuite, kPFPixelDataSuiteVersion1, &sPixData1},
        {kPFPixelDataSuite, kPFPixelDataSuiteVersion2, &sPixData2},
        {kPFFillMatteSuite, kPFFillMatteSuiteVersion2, &sFill},
        {kPFWorldTransformSuite, kPFWorldTransformSuiteVersion1, &sTransform},
        {kPFParamUtilsSuite, kPFParamUtilsSuiteVersion3, &sParamUtils},
        {kPFIterateFloatSuite, kPFIterateFloatSuiteVersion1, &sIterFv1},
        {kPFIterateFloatSuite, kPFIterateFloatSuiteVersion2, &sIterFv2},
        {kPFSampling8Suite, kPFSampling8SuiteVersion1, &sSamp8},
        {kPFSampling16Suite, kPFSampling16SuiteVersion1, &sSamp16},
        {kPFSamplingFloatSuite, kPFSamplingFloatSuiteVersion1, &sSampF},
        {kPFPixelFormatSuite, kPFPixelFormatSuiteVersion1, &sPrFormat},
        {kAEGPUtilitySuite, kAEGPUtilitySuiteVersion4, &sUtil4},
        {kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6, &sUtil6},
        {kPFAppSuite, kPFAppSuiteVersion4, &sApp4},
        {kPFAppSuite, kPFAppSuiteVersion5, &sApp5},
        {kPFAppSuite, kPFAppSuiteVersion6, &sApp6},
        {kAEGPPFInterfaceSuite, kAEGPPFInterfaceSuiteVersion1, &sPfi},
        {kAEGPLayerSuite, kAEGPLayerSuiteVersion5, &sLayer5},
        {kAEGPCompSuite, kAEGPCompSuiteVersion5, &sComp5},
    };
    setUpSceneSuites();
    setUpUtilitySuites();
    setUpAppSuite();
    g.basic.AcquireSuite = &acquireSuite;
    g.basic.ReleaseSuite = &releaseSuite;
    g.basic.IsEqual = &isEqual;
    g.basic.AllocateBlock = &allocateBlock;
    g.basic.FreeBlock = &freeBlock;
    g.basic.ReallocateBlock = &reallocateBlock;
    g.basic.Undefined = &undefinedFn;

    PF_InData& in = g.in;
    in.utils = &g.utils;
    in.effect_ref = reinterpret_cast<PF_ProgPtr>(&g);
    in.quality = PF_Quality_HI;
    in.version.major = PF_PLUG_IN_VERSION;
    in.version.minor = PF_PLUG_IN_SUBVERS;
    in.appl_id = 'FXTC';
    in.time_scale = 1;
    in.downsample_x = {1, 1};
    in.downsample_y = {1, 1};
    in.pixel_aspect_ratio = {1, 1};
    in.pica_basicP = &g.basic;
}

// ---------------------------------------------------------------- calling the plugin
#if defined(_MSC_VER)
PF_Err callRaw(PF_Cmd cmd, PF_ParamDef** params, PF_LayerDef* output, void* extra, unsigned long* crash) {
    __try {
        return g.entry(cmd, &g.in, &g.out, params, output, extra);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *crash = GetExceptionCode();
        return PF_Err_INTERNAL_STRUCT_DAMAGED;
    }
}
#else
PF_Err callRaw(PF_Cmd cmd, PF_ParamDef** params, PF_LayerDef* output, void* extra, unsigned long*) {
    return g.entry(cmd, &g.in, &g.out, params, output, extra);
}
#endif

bool gCrashed = false;

PF_Err call(PF_Cmd cmd, const char* what, PF_ParamDef** params = nullptr, PF_LayerDef* output = nullptr) {
    trace(std::string("command ") + what);
    unsigned long crash = 0;
    PF_Err err = PF_Err_NONE;
    try {
        err = callRaw(cmd, params, output, nullptr, &crash);
    } catch (...) {
        err = PF_Err_INTERNAL_STRUCT_DAMAGED;
        g.lastError = std::string("the plugin threw an exception in ") + what;
        return err;
    }
    // Carry what the plugin handed back into the next call, as After Effects does.
    g.in.global_data = g.out.global_data;
    g.in.sequence_data = g.out.sequence_data;
    g.in.frame_data = g.out.frame_data;
    if (crash) {
        gCrashed = true;
        char buf[96];
        std::snprintf(buf, sizeof buf, "the plugin crashed in %s (exception 0x%08lX)", what, crash);
        g.lastError = buf;
    } else if (err) {
        std::string msg(g.out.return_msg, strnlen(g.out.return_msg, sizeof(g.out.return_msg)));
        g.lastError = std::string(what) + " failed (error " + std::to_string(err) + ")" + (msg.empty() ? "" : ": " + msg);
    }
    return err;
}

bool loadPlugin(const std::string& path) {
    g.path = path;
    const int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    std::wstring wide(size_t(n > 0 ? n : 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wide.data(), n);
    // The plugin's own folder first, then the system: never the current directory or PATH.
    g.module = LoadLibraryExW(wide.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!g.module) {
        g.lastError = "could not load the plugin (Windows error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    for (const char* name : {"EffectMain", "EntryPointFunc", "PluginMain", "EffectMainExtra"}) {
        if (FARPROC p = GetProcAddress(g.module, name)) {
            g.entry = reinterpret_cast<EffectMainFn>(reinterpret_cast<void*>(p));
            break;
        }
    }
    if (!g.entry) {
        g.lastError = "no effect entry point (EffectMain) in this module";
        return false;
    }
    PF_LayerDef layer{};
    PF_ParamDef input{};
    input.param_type = PF_Param_LAYER;
    g.defs.assign(1, input);
    (void)layer;
    if (call(PF_Cmd_GLOBAL_SETUP, "GLOBAL_SETUP")) return false;
    g.in.num_params = 1;
    if (call(PF_Cmd_PARAMS_SETUP, "PARAMS_SETUP")) return false;
    g.in.num_params = A_long(g.defs.size());
    if (call(PF_Cmd_SEQUENCE_SETUP, "SEQUENCE_SETUP")) return false;
    return true;
}

// ---------------------------------------------------------------- describe
void jsonString(std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { out += '\\'; out += char(c); }
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); out += b; }
        else out += char(c);
    }
    out += '"';
}
std::string num(double v) {
    char b[48];
    std::snprintf(b, sizeof b, "%.10g", std::isfinite(v) ? v : 0.0);
    return b;
}

std::string describe() {
    std::string j = "{\"name\":";
    jsonString(j, std::string(g.out.name, strnlen(g.out.name, sizeof(g.out.name))));
    j += ",\"outFlags\":" + std::to_string(g.out.out_flags) + ",\"outFlags2\":" + std::to_string(g.out.out_flags2);
    j += std::string(",\"deep\":") + ((g.out.out_flags & PF_OutFlag_DEEP_COLOR_AWARE) ? "true" : "false");
    j += std::string(",\"smartRender\":") + ((g.out.out_flags2 & PF_OutFlag2_SUPPORTS_SMART_RENDER) ? "true" : "false");
    j += std::string(",\"float\":") + ((g.out.out_flags2 & PF_OutFlag2_FLOAT_COLOR_AWARE) ? "true" : "false");
    j += ",\"params\":[";
    for (size_t i = 1; i < g.defs.size(); ++i) {
        const PF_ParamDef& d = g.defs[i];
        if (i > 1) j += ',';
        j += "{\"index\":" + std::to_string(i) + ",\"name\":";
        jsonString(j, std::string(d.PF_DEF_NAME, strnlen(d.PF_DEF_NAME, sizeof(d.PF_DEF_NAME))));
        j += ",\"type\":";
        switch (d.param_type) {
        case PF_Param_FLOAT_SLIDER:
            j += "\"float\",\"min\":" + num(d.u.fs_d.valid_min) + ",\"max\":" + num(d.u.fs_d.valid_max) +
                 ",\"sliderMin\":" + num(d.u.fs_d.slider_min) + ",\"sliderMax\":" + num(d.u.fs_d.slider_max) +
                 ",\"default\":" + num(d.u.fs_d.dephault);
            break;
        case PF_Param_SLIDER:
            j += "\"slider\",\"min\":" + num(d.u.sd.valid_min) + ",\"max\":" + num(d.u.sd.valid_max) +
                 ",\"default\":" + num(d.u.sd.dephault);
            break;
        case PF_Param_ANGLE: j += "\"angle\",\"default\":" + num(d.u.ad.dephault / 65536.0); break;
        case PF_Param_CHECKBOX: j += "\"checkbox\",\"default\":" + num(d.u.bd.dephault ? 1 : 0); break;
        case PF_Param_COLOR: {
            const PF_Pixel& c = d.u.cd.dephault;
            j += "\"color\",\"default\":[" + num(c.red / 255.0) + "," + num(c.green / 255.0) + "," +
                 num(c.blue / 255.0) + "," + num(c.alpha / 255.0) + "]";
            break;
        }
        case PF_Param_POPUP: {
            j += "\"popup\",\"default\":" + num(d.u.pd.dephault) + ",\"choices\":[";
            std::string names = d.u.pd.u.namesptr ? d.u.pd.u.namesptr : "";
            size_t start = 0;
            for (int c = 0; c < d.u.pd.num_choices; ++c) {
                const size_t bar = names.find('|', start);
                if (c) j += ',';
                jsonString(j, names.substr(start, bar == std::string::npos ? std::string::npos : bar - start));
                start = bar == std::string::npos ? names.size() : bar + 1;
            }
            j += "]";
            break;
        }
        case PF_Param_POINT:  // defaults are percentages of the layer's size
            j += "\"point\",\"default\":[" + num(d.u.td.x_dephault / 65536.0) + "," + num(d.u.td.y_dephault / 65536.0) + "]";
            break;
        case PF_Param_GROUP_START: j += "\"groupStart\""; break;
        case PF_Param_GROUP_END: j += "\"groupEnd\""; break;
        default: j += "\"other\",\"paramType\":" + std::to_string(int(d.param_type)); break;
        }
        j += "}";
    }
    j += "],\"missingSuites\":[";
    for (size_t i = 0; i < gMissingSuites.size(); ++i) {
        if (i) j += ',';
        jsonString(j, gMissingSuites[i]);
    }
    j += "]}";
    return j;
}

// ---------------------------------------------------------------- render
void applyValue(PF_ParamDef& d, const double* v) {
    switch (d.param_type) {
    case PF_Param_FLOAT_SLIDER: d.u.fs_d.value = v[0]; break;
    case PF_Param_SLIDER: d.u.sd.value = PF_ParamValue(std::lround(v[0])); break;
    case PF_Param_ANGLE: d.u.ad.value = PF_Fixed(std::lround(v[0] * 65536.0)); break;
    case PF_Param_CHECKBOX: d.u.bd.value = v[0] != 0.0; break;
    case PF_Param_POPUP: d.u.pd.value = PF_ParamValue(std::lround(v[0])); break;
    case PF_Param_POINT:  // in the frame's pixels
        d.u.td.x_value = PF_Fixed(std::lround(v[0] * 65536.0));
        d.u.td.y_value = PF_Fixed(std::lround(v[1] * 65536.0));
        break;
    case PF_Param_COLOR:
        d.u.cd.value.red = A_u_char(std::lround(std::clamp(v[0], 0.0, 1.0) * 255));
        d.u.cd.value.green = A_u_char(std::lround(std::clamp(v[1], 0.0, 1.0) * 255));
        d.u.cd.value.blue = A_u_char(std::lround(std::clamp(v[2], 0.0, 1.0) * 255));
        d.u.cd.value.alpha = A_u_char(std::lround(std::clamp(v[3], 0.0, 1.0) * 255));
        break;
    default: break;  // other kinds keep the value they were set up with
    }
}

// SmartFX: what PRE_RENDER asked for, handed out again in SMART_RENDER.
struct SmartState {
    PF_EffectWorld* input = nullptr;
    PF_EffectWorld* output = nullptr;
    std::map<A_long, PF_ParamIndex> checkouts;  // checkout id -> layer parameter index
    PF_LRect full{};
};
SmartState gSmart;

PF_Err checkoutLayer(PF_ProgPtr, PF_ParamIndex index, A_long id, const PF_RenderRequest* req, A_long, A_long, A_u_long,
                     PF_CheckoutResult* result) {
    if (!result) return PF_Err_BAD_CALLBACK_PARAM;
    gSmart.checkouts[id] = index;
    std::memset(result, 0, sizeof(*result));
    PF_LRect r = gSmart.full;
    if (req) {
        r.left = std::max(r.left, req->rect.left);
        r.top = std::max(r.top, req->rect.top);
        r.right = std::min(r.right, req->rect.right);
        r.bottom = std::min(r.bottom, req->rect.bottom);
    }
    // Only the effect's own input layer is available; other layer parameters check out empty.
    if (index != 0) r = PF_LRect{0, 0, 0, 0};
    result->result_rect = r;
    result->max_result_rect = index == 0 ? gSmart.full : r;
    result->par = {1, 1};
    result->ref_width = gSmart.full.right;
    result->ref_height = gSmart.full.bottom;
    return PF_Err_NONE;
}
PF_Err guidMixIn(PF_ProgPtr, A_u_long, const void*) { return PF_Err_NONE; }
PF_Err checkoutLayerPixels(PF_ProgPtr, A_long id, PF_EffectWorld** pixels) {
    if (!pixels) return PF_Err_BAD_CALLBACK_PARAM;
    const auto it = gSmart.checkouts.find(id);
    *pixels = (it != gSmart.checkouts.end() && it->second == 0) ? gSmart.input : nullptr;
    return PF_Err_NONE;
}
PF_Err checkinLayerPixels(PF_ProgPtr, A_long) { return PF_Err_NONE; }
PF_Err checkoutOutput(PF_ProgPtr, PF_EffectWorld** output) {
    if (!output) return PF_Err_BAD_CALLBACK_PARAM;
    *output = gSmart.output;
    return PF_Err_NONE;
}

template <class P> void loadWorld(PF_EffectWorld& w, const float* src, size_t count) {
    const float max = channelMax<P>();
    auto* px = reinterpret_cast<P*>(w.data);
    using C = std::remove_reference_t<decltype(px->red)>;
    for (size_t i = 0; i < count; ++i, src += 4) {
        px[i].alpha = fromFloat<C>(src[0] * max, max);
        px[i].red = fromFloat<C>(src[1] * max, max);
        px[i].green = fromFloat<C>(src[2] * max, max);
        px[i].blue = fromFloat<C>(src[3] * max, max);
    }
}
// Copies a world whose top-left pixel sits at (ox, oy) of a dw x dh buffer; what falls outside is dropped.
template <class P> void storeWorld(const PF_EffectWorld& w, A_long ox, A_long oy, A_long dw, A_long dh, float* dst) {
    const float max = channelMax<P>();
    const A_long x0 = std::max<A_long>(0, -ox), x1 = std::min<A_long>(w.width, dw - ox);
    const A_long y0 = std::max<A_long>(0, -oy), y1 = std::min<A_long>(w.height, dh - oy);
    for (A_long y = y0; y < y1; ++y)
        for (A_long x = x0; x < x1; ++x) {
            const P* p = pixelAt<P>(&w, x, y);
            float* d = dst + (size_t(oy + y) * size_t(dw) + size_t(ox + x)) * 4;
            d[0] = float(p->alpha) / max;
            d[1] = float(p->red) / max;
            d[2] = float(p->green) / max;
            d[3] = float(p->blue) / max;
        }
}

// Past the frame, drops whole rows and columns that are fully transparent, so an effect that only says it
// may spill does not grow the picture. `r` is in frame pixels and always keeps the frame itself.
PF_LRect trimTransparent(const std::vector<float>& px, PF_LRect r, A_long W, A_long H) {
    const A_long rw = r.right - r.left;
    auto clear = [&](A_long x0, A_long x1, A_long y0, A_long y1) {
        for (A_long y = y0; y < y1; ++y)
            for (A_long x = x0; x < x1; ++x)
                if (px[(size_t(y - r.top) * size_t(rw) + size_t(x - r.left)) * 4] > 0.0f) return false;
        return true;
    };
    PF_LRect t = r;
    while (t.top < 0 && clear(t.left, t.right, t.top, t.top + 1)) ++t.top;
    while (t.bottom > H && clear(t.left, t.right, t.bottom - 1, t.bottom)) --t.bottom;
    while (t.left < 0 && clear(t.left, t.left + 1, t.top, t.bottom)) ++t.left;
    while (t.right > W && clear(t.right - 1, t.right, t.top, t.bottom)) --t.right;
    return t;
}

std::string render(const proto::RenderRequest& rq, const double* values, const float* pixels, proto::RenderReply& where,
                   std::vector<float>& result) {
    const bool smart = (g.out.out_flags2 & PF_OutFlag2_SUPPORTS_SMART_RENDER) != 0;
    // The deepest format the effect declares: float needs SmartFX, 16-bit needs DEEP_COLOR_AWARE.
    PF_PixelFormat fmt = PF_PixelFormat_ARGB32;
    if (smart && (g.out.out_flags2 & PF_OutFlag2_FLOAT_COLOR_AWARE)) fmt = PF_PixelFormat_ARGB128;
    else if (g.out.out_flags & PF_OutFlag_DEEP_COLOR_AWARE) fmt = PF_PixelFormat_ARGB64;
    const A_long W = A_long(rq.width), H = A_long(rq.height);
    const A_long G = A_long(std::min<std::uint32_t>(rq.maxGrow, proto::kMaxSide));
    const PF_LRect reach{-G, -G, W + G, H + G};  // the most the result may cover, in frame pixels
    const size_t count = size_t(W) * size_t(H);
    PF_EffectWorld input{}, output{};
    if (!initWorld(&input, W, H, fmt, false)) return "out of memory for the input frame";
    if (fmt == PF_PixelFormat_ARGB128) loadWorld<PF_PixelFloat>(input, pixels, count);
    else if (fmt == PF_PixelFormat_ARGB64) loadWorld<PF_Pixel16>(input, pixels, count);
    else loadWorld<PF_Pixel>(input, pixels, count);

    std::vector<PF_ParamDef> params = g.defs;
    for (size_t i = 1; i < params.size() && i - 1 < rq.paramCount; ++i) applyValue(params[i], values + (i - 1) * 4);
    params[0].param_type = PF_Param_LAYER;
    params[0].u.ld = input;
    std::vector<PF_ParamDef*> ptrs;
    for (auto& p : params) ptrs.push_back(&p);
    gCurrentParams = &params;
    struct ResetParams {
        ~ResetParams() { gCurrentParams = nullptr; }
    } resetParams;
    // Times in a 1/scale timebase that holds the frame duration exactly.
    const std::int64_t scale = std::max<std::int64_t>(1, rq.frameDen);
    g.in.time_scale = A_u_long(scale);
    g.in.time_step = A_long(rq.frameNum);
    g.in.local_time_step = g.in.time_step;
    g.in.current_time = A_long(rq.timeDen ? rq.timeNum * scale / rq.timeDen : 0);
    g.in.total_time = g.in.current_time + g.in.time_step;
    g.in.width = W;
    g.in.height = H;
    g.in.extent_hint = {0, 0, W, H};
    g.in.num_params = A_long(params.size());
    g.out.width = W;
    g.out.height = H;

    std::string error;
    PF_LRect resultRect{0, 0, W, H};  // where the output world sits, in frame pixels
    if (smart) {
        // PRE_RENDER: the effect checks out its input and says what it will produce.
        gSmart = SmartState{};
        gSmart.full = PF_LRect{0, 0, W, H};
        PF_PreRenderInput preIn{};
        preIn.output_request.rect = reach;  // the frame, and the room past it an effect may draw into
        preIn.output_request.field = PF_Field_FRAME;
        preIn.output_request.channel_mask = PF_ChannelMask_ARGB;
        preIn.bitdepth = short(fmt == PF_PixelFormat_ARGB128 ? 32 : fmt == PF_PixelFormat_ARGB64 ? 16 : 8);
        PF_PreRenderOutput preOut{};
        PF_PreRenderCallbacks preCb{};
        preCb.checkout_layer = &checkoutLayer;
        preCb.GuidMixInPtr = &guidMixIn;
        PF_PreRenderExtra pre{&preIn, &preOut, &preCb};
        unsigned long crash = 0;
        PF_Err err = callRaw(PF_Cmd_SMART_PRE_RENDER, ptrs.data(), nullptr, &pre, &crash);
        if (crash) { gCrashed = true; error = "the plugin crashed in SMART_PRE_RENDER"; }
        else if (err) error = "SMART_PRE_RENDER failed (error " + std::to_string(err) + ")";
        g.in.global_data = g.out.global_data;
        g.in.sequence_data = g.out.sequence_data;
        if (error.empty()) {
            // What the effect will produce, kept within reach (a glow's spill past the frame included).
            resultRect.left = std::clamp(preOut.result_rect.left, reach.left, reach.right);
            resultRect.top = std::clamp(preOut.result_rect.top, reach.top, reach.bottom);
            resultRect.right = std::clamp(preOut.result_rect.right, resultRect.left, reach.right);
            resultRect.bottom = std::clamp(preOut.result_rect.bottom, resultRect.top, reach.bottom);
            if (preOut.result_rect.right <= preOut.result_rect.left) resultRect = PF_LRect{0, 0, 0, 0};
            if (!initWorld(&output, std::max<A_long>(1, resultRect.right - resultRect.left),
                           std::max<A_long>(1, resultRect.bottom - resultRect.top), fmt, true))
                error = "out of memory for the output frame";
            output.origin_x = resultRect.left;
            output.origin_y = resultRect.top;
        }
        if (error.empty()) {
            gSmart.input = &input;
            gSmart.output = &output;
            PF_SmartRenderInput smIn{};
            smIn.output_request = preIn.output_request;
            smIn.bitdepth = preIn.bitdepth;
            smIn.pre_render_data = preOut.pre_render_data;
            PF_SmartRenderCallbacks smCb{};
            smCb.checkout_layer_pixels = &checkoutLayerPixels;
            smCb.checkin_layer_pixels = &checkinLayerPixels;
            smCb.checkout_output = &checkoutOutput;
            PF_SmartRenderExtra sm{&smIn, &smCb};
            crash = 0;
            err = callRaw(PF_Cmd_SMART_RENDER, ptrs.data(), nullptr, &sm, &crash);
            if (crash) { gCrashed = true; error = "the plugin crashed in SMART_RENDER"; }
            else if (err) error = "SMART_RENDER failed (error " + std::to_string(err) + ")";
            g.in.global_data = g.out.global_data;
            g.in.sequence_data = g.out.sequence_data;
        }
        if (preOut.pre_render_data && preOut.delete_pre_render_data_func && !gCrashed)
            preOut.delete_pre_render_data_func(preOut.pre_render_data);
    } else {
        // FRAME_SETUP is where an effect that expands its buffer (PF_OutFlag_I_EXPAND_BUFFER) names the output
        // size and where the input's corner lands in it; the output world is made after it.
        g.out.width = W;
        g.out.height = H;
        g.out.origin = PF_Point{0, 0};
        const bool setUp = call(PF_Cmd_FRAME_SETUP, "FRAME_SETUP", ptrs.data(), nullptr) == PF_Err_NONE;
        if (!setUp) error = g.lastError;
        A_long ow = W, oh = H, ox = 0, oy = 0;
        if (error.empty() && (g.out.out_flags & PF_OutFlag_I_EXPAND_BUFFER) && g.out.width > 0 && g.out.height > 0 &&
            g.out.width <= A_long(proto::kMaxSide) && g.out.height <= A_long(proto::kMaxSide)) {
            ow = g.out.width;
            oh = g.out.height;
            ox = g.out.origin.h;
            oy = g.out.origin.v;
        }
        if (error.empty() && !initWorld(&output, ow, oh, fmt, true)) error = "out of memory for the output frame";
        g.in.output_origin_x = A_short(ox);
        g.in.output_origin_y = A_short(oy);
        if (error.empty() && call(PF_Cmd_RENDER, "RENDER", ptrs.data(), &output)) error = g.lastError;
        g.in.output_origin_x = g.in.output_origin_y = 0;
        if (setUp && !gCrashed) call(PF_Cmd_FRAME_SETDOWN, "FRAME_SETDOWN", ptrs.data(), output.data ? &output : nullptr);
        resultRect = PF_LRect{-ox, -oy, ow - ox, oh - oy};
    }
    if (error.empty()) {
        // The result covers the frame and whatever the effect drew within reach past it; outside: transparent.
        PF_LRect d{std::max(reach.left, std::min<A_long>(0, resultRect.left)),
                   std::max(reach.top, std::min<A_long>(0, resultRect.top)),
                   std::min(reach.right, std::max(W, resultRect.right)),
                   std::min(reach.bottom, std::max(H, resultRect.bottom))};
        if (resultRect.right <= resultRect.left || resultRect.bottom <= resultRect.top) d = PF_LRect{0, 0, W, H};
        const A_long dw = d.right - d.left, dh = d.bottom - d.top;
        std::vector<float> full(size_t(dw) * size_t(dh) * 4, 0.0f);
        if (resultRect.right > resultRect.left && resultRect.bottom > resultRect.top) {
            const A_long ox = resultRect.left - d.left, oy = resultRect.top - d.top;
            if (fmt == PF_PixelFormat_ARGB128) storeWorld<PF_PixelFloat>(output, ox, oy, dw, dh, full.data());
            else if (fmt == PF_PixelFormat_ARGB64) storeWorld<PF_Pixel16>(output, ox, oy, dw, dh, full.data());
            else storeWorld<PF_Pixel>(output, ox, oy, dw, dh, full.data());
        }
        const PF_LRect t = trimTransparent(full, d, W, H);
        const A_long tw = t.right - t.left, th = t.bottom - t.top;
        result.resize(size_t(tw) * size_t(th) * 4);
        for (A_long y = 0; y < th; ++y)
            std::copy_n(full.data() + (size_t(t.top - d.top + y) * size_t(dw) + size_t(t.left - d.left)) * 4,
                        size_t(tw) * 4, result.data() + size_t(y) * size_t(tw) * 4);
        where.originX = t.left;
        where.originY = t.top;
        where.width = std::uint32_t(tw);
        where.height = std::uint32_t(th);
    }
    freeWorld(&input);
    freeWorld(&output);
    return error;
}

// ---------------------------------------------------------------- wire
HANDLE gIn = INVALID_HANDLE_VALUE, gOut = INVALID_HANDLE_VALUE;

bool readExact(void* dst, std::uint64_t n) {
    auto* p = static_cast<char*>(dst);
    while (n) {
        DWORD got = 0;
        const DWORD want = DWORD(std::min<std::uint64_t>(n, 1u << 24));
        if (!ReadFile(gIn, p, want, &got, nullptr) || got == 0) return false;
        p += got;
        n -= got;
    }
    return true;
}
bool writeExact(const void* src, std::uint64_t n) {
    auto* p = static_cast<const char*>(src);
    while (n) {
        DWORD put = 0;
        const DWORD want = DWORD(std::min<std::uint64_t>(n, 1u << 24));
        if (!WriteFile(gOut, p, want, &put, nullptr) || put == 0) return false;
        p += put;
        n -= put;
    }
    return true;
}
bool reply(std::uint32_t status, const void* data, std::uint64_t size) {
    proto::Header h;
    h.op = status;
    h.size = size;
    return writeExact(&h, sizeof h) && (size == 0 || writeExact(data, size));
}
bool replyText(std::uint32_t status, const std::string& s) { return reply(status, s.data(), s.size()); }

void note(const std::string& s) { std::fprintf(stderr, "qd-aex-host: %s\n", s.c_str()); }

} // namespace

// The host has no user interface: a dialog a plugin opens anyway (an error box, its own crash report) would wait
// forever for a click nobody can give. A watcher closes any dialog window of this process and traces its text.
BOOL CALLBACK closeDialog(HWND w, LPARAM) {
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    wchar_t cls[64]{};
    if (pid != GetCurrentProcessId() || !IsWindowVisible(w) || !GetClassNameW(w, cls, 64) || std::wcscmp(cls, L"#32770") != 0)
        return TRUE;
    std::string text;
    EnumChildWindows(
        w,
        [](HWND c, LPARAM out) -> BOOL {
            wchar_t buf[512]{};
            if (GetWindowTextW(c, buf, 512) > 0) {
                char u8[1536]{};
                WideCharToMultiByte(CP_UTF8, 0, buf, -1, u8, sizeof u8, nullptr, nullptr);
                *reinterpret_cast<std::string*>(out) += std::string(u8) + " | ";
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&text));
    note("closed a dialog the plugin opened: " + text);
    PostMessageW(w, WM_COMMAND, IDOK, 0);
    PostMessageW(w, WM_CLOSE, 0, 0);
    return TRUE;
}
DWORD WINAPI dialogWatcher(LPVOID) {
    for (;;) {
        EnumWindows(&closeDialog, 0);
        Sleep(250);
    }
}

int wmain(int argc, wchar_t** argv) {
    // Our replies go to the real stdout; anything the plugin prints goes nowhere.
    // A private duplicate of the reply pipe: redirecting the C runtime's stdout below closes the original handle.
    gIn = GetStdHandle(STD_INPUT_HANDLE);
    const HANDLE self = GetCurrentProcess();
    if (!DuplicateHandle(self, GetStdHandle(STD_OUTPUT_HANDLE), self, &gOut, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        std::fprintf(stderr, "qd-aex-host: cannot keep the reply pipe (error %lu)\n", GetLastError());
        return 5;
    }
    HANDLE nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    SetStdHandle(STD_OUTPUT_HANDLE, nul);
    if (std::FILE* f = std::freopen("NUL", "w", stdout); !f) std::fprintf(stderr, "qd-aex-host: stdout not redirected\n");
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (argc < 2) return 2;
    const int n = WideCharToMultiByte(CP_UTF8, 0, argv[1], -1, nullptr, 0, nullptr, nullptr);
    std::string path(size_t(n > 0 ? n - 1 : 0), '\0');
    WideCharToMultiByte(CP_UTF8, 0, argv[1], -1, path.data(), n, nullptr, nullptr);

    if (HANDLE t = CreateThread(nullptr, 0, &dialogWatcher, nullptr, 0, nullptr)) CloseHandle(t);
    setUpServices();
    const bool loaded = loadPlugin(path);
    if (!loaded) note(path + ": " + g.lastError);
    for (;;) {
        proto::Header h;
        if (!readExact(&h, sizeof h) || h.magic != proto::kMagic || h.size > proto::kMaxPayload) return 3;
        std::vector<char> payload(size_t(h.size));
        if (h.size && !readExact(payload.data(), h.size)) return 3;
        if (h.op == std::uint32_t(proto::Op::Quit)) break;
        if (!loaded) {
            std::string why = g.lastError;
            if (!gMissingSuites.empty()) {
                why += "; asked for and not provided:";
                for (const auto& m : gMissingSuites) why += " " + m + ",";
                why.pop_back();
            }
            replyText(1, why);
            continue;
        }
        if (h.op == std::uint32_t(proto::Op::Describe)) {
            replyText(0, describe());
        } else if (h.op == std::uint32_t(proto::Op::Render)) {
            proto::RenderRequest rq;
            if (payload.size() < sizeof rq) { replyText(2, "short render request"); continue; }
            std::memcpy(&rq, payload.data(), sizeof rq);
            const std::uint64_t valuesBytes = std::uint64_t(rq.paramCount) * 4 * sizeof(double);
            const std::uint64_t pixelBytes = std::uint64_t(rq.width) * rq.height * 4 * sizeof(float);
            if (!rq.width || !rq.height || rq.width > proto::kMaxSide || rq.height > proto::kMaxSide ||
                rq.paramCount > proto::kMaxParams || payload.size() != sizeof rq + valuesBytes + pixelBytes) {
                replyText(2, "malformed render request");
                continue;
            }
            std::vector<double> values(size_t(rq.paramCount) * 4);
            std::memcpy(values.data(), payload.data() + sizeof rq, size_t(valuesBytes));
            std::vector<float> pixels(size_t(pixelBytes / sizeof(float)));
            std::memcpy(pixels.data(), payload.data() + sizeof rq + valuesBytes, size_t(pixelBytes));
            std::vector<float> result;
            proto::RenderReply where;
            const std::string err = render(rq, values.data(), pixels.data(), where, result);
            if (err.empty()) {
                std::vector<char> out(sizeof where + result.size() * sizeof(float));
                std::memcpy(out.data(), &where, sizeof where);
                std::memcpy(out.data() + sizeof where, result.data(), result.size() * sizeof(float));
                reply(0, out.data(), out.size());
            }
            else replyText(3, err);
            if (gCrashed) return 4;  // the plugin's state cannot be trusted after a crash: start over
        } else {
            replyText(2, "unknown request");
        }
    }
    if (loaded && !gCrashed) {
        call(PF_Cmd_SEQUENCE_SETDOWN, "SEQUENCE_SETDOWN");
        call(PF_Cmd_GLOBAL_SETDOWN, "GLOBAL_SETDOWN");
    }
    return 0;
}
