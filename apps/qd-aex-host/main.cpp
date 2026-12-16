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
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include <fcntl.h>
#include <io.h>

#include "AE_Effect.h"
#include "AE_EffectCB.h"
#include "AE_EffectCBSuites.h"
#include "AE_EffectSuites.h"
#include "AE_EffectVers.h"
#include "SPBasic.h"

#include "../../engine/src/plugins/AexProtocol.h"

namespace {

namespace proto = qd::aexproto;

using EffectMainFn = PF_Err (*)(PF_Cmd, PF_InData*, PF_OutData*, PF_ParamDef* [], PF_LayerDef*, void*);

// ---------------------------------------------------------------- stubs for every service we do not provide
template <class F> struct Stub;
template <class R, class... A> struct Stub<R (*)(A...)> {
    static R fn(A...) {
        if constexpr (std::is_void_v<R>) return;
        else if constexpr (std::is_pointer_v<R>) return nullptr;
        else return static_cast<R>(PF_Err_BAD_CALLBACK_PARAM);
    }
};
template <class R, class... A> struct Stub<R (*)(A..., ...)> {
    static R fn(A..., ...) {
        if constexpr (std::is_void_v<R>) return;
        else if constexpr (std::is_pointer_v<R>) return nullptr;
        else return static_cast<R>(PF_Err_BAD_CALLBACK_PARAM);
    }
};
#define QD_STUB(obj, field) (obj).field = &Stub<decltype((obj).field)>::fn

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
bool isDeep(const PF_EffectWorld* w) { return (w->world_flags & PF_WorldFlag_DEEP) != 0; }

void initWorld(PF_EffectWorld* w, A_long width, A_long height, bool deep, bool clear) {
    std::memset(w, 0, sizeof(*w));
    const A_long bpp = deep ? A_long(sizeof(PF_Pixel16)) : A_long(sizeof(PF_Pixel));
    w->rowbytes = width * bpp;
    w->width = width;
    w->height = height;
    w->world_flags = PF_WorldFlag_WRITEABLE | (deep ? PF_WorldFlag_DEEP : 0);
    const size_t bytes = size_t(w->rowbytes) * size_t(height ? height : 1);
    w->data = static_cast<PF_PixelPtr>(clear ? std::calloc(bytes ? bytes : 1, 1) : std::malloc(bytes ? bytes : 1));
    w->extent_hint.left = 0;
    w->extent_hint.top = 0;
    w->extent_hint.right = width;
    w->extent_hint.bottom = height;
    w->pix_aspect_ratio.num = 1;
    w->pix_aspect_ratio.den = 1;
}

PF_Err newWorld(PF_ProgPtr, A_long width, A_long height, PF_NewWorldFlags flags, PF_EffectWorld* world) {
    if (!world || width < 0 || height < 0 || width > A_long(proto::kMaxSide) || height > A_long(proto::kMaxSide))
        return PF_Err_BAD_CALLBACK_PARAM;
    initWorld(world, width, height, (flags & PF_NewWorldFlag_DEEP_PIXELS) != 0, (flags & PF_NewWorldFlag_CLEAR_PIXELS) != 0);
    return world->data ? PF_Err_NONE : PF_Err_OUT_OF_MEMORY;
}
PF_Err disposeWorld(PF_ProgPtr, PF_EffectWorld* world) {
    if (!world) return PF_Err_BAD_CALLBACK_PARAM;
    std::free(world->data);
    world->data = nullptr;
    return PF_Err_NONE;
}

template <class P> P* pixelAt(PF_EffectWorld* w, A_long x, A_long y) {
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

template <class P, class Fn>
PF_Err iterateImpl(PF_EffectWorld* src, const PF_Rect* area, const PF_Point* origin, void* refcon, Fn fn,
                   PF_EffectWorld* dst) {
    if (!dst || !fn) return PF_Err_BAD_CALLBACK_PARAM;
    const PF_Rect r = clipRect(area, dst);
    P zero{};
    for (A_long y = r.top; y < r.bottom; ++y)
        for (A_long x = r.left; x < r.right; ++x) {
            P inCopy = zero;
            P* in = &inCopy;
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
PF_Err iterateGeneric(A_long iterations, void* refcon, PF_Err (*fn)(void*, A_long, A_long, A_long)) {
    if (!fn) return PF_Err_BAD_CALLBACK_PARAM;
    if (iterations == PF_Iterations_ONCE_PER_PROCESSOR) iterations = 1;
    for (A_long i = 0; i < iterations; ++i)
        if (PF_Err e = fn(refcon, 0, i, iterations)) return e;
    return PF_Err_NONE;
}

PF_Err copyWorld(PF_ProgPtr, PF_EffectWorld* src, PF_EffectWorld* dst, PF_Rect* srcR, PF_Rect* dstR) {
    if (!src || !dst || isDeep(src) != isDeep(dst)) return PF_Err_BAD_CALLBACK_PARAM;
    const PF_Rect s = clipRect(srcR, src), d = clipRect(dstR, dst);
    const A_long sw = s.right - s.left, sh = s.bottom - s.top, dw = d.right - d.left, dh = d.bottom - d.top;
    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return PF_Err_NONE;
    const size_t bpp = isDeep(src) ? sizeof(PF_Pixel16) : sizeof(PF_Pixel);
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
    return isDeep(w) ? PF_Err_BAD_CALLBACK_PARAM : fillImpl(color, rect, w);
}
PF_Err fill16(PF_ProgPtr, const PF_Pixel16* color, const PF_Rect* rect, PF_EffectWorld* w) {
    return isDeep(w) ? fillImpl(color, rect, w) : PF_Err_BAD_CALLBACK_PARAM;
}

template <class P, int Max> void premultiplyImpl(bool forward, PF_EffectWorld* w) {
    for (A_long y = 0; y < w->height; ++y)
        for (A_long x = 0; x < w->width; ++x) {
            P* p = pixelAt<P>(w, x, y);
            const double a = double(p->alpha) / Max;
            for (auto* c : {&p->red, &p->green, &p->blue}) {
                const double v = forward ? *c * a : (a > 0 ? std::min<double>(Max, *c / a) : 0.0);
                *c = static_cast<std::remove_reference_t<decltype(*c)>>(std::lround(v));
            }
        }
}
PF_Err premultiply(PF_ProgPtr, A_long forward, PF_EffectWorld* w) {
    if (!w) return PF_Err_BAD_CALLBACK_PARAM;
    if (isDeep(w)) premultiplyImpl<PF_Pixel16, PF_MAX_CHAN16>(forward != 0, w);
    else premultiplyImpl<PF_Pixel, PF_MAX_CHAN8>(forward != 0, w);
    return PF_Err_NONE;
}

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
PF_Err checkoutParam(PF_ProgPtr, PF_ParamIndex index, A_long, A_long, A_u_long, PF_ParamDef* param) {
    if (!param || index < 0 || size_t(index) >= g.defs.size()) return PF_Err_BAD_CALLBACK_PARAM;
    *param = g.defs[size_t(index)];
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

PF_Err world2New(PF_ProgPtr ref, A_long w, A_long h, PF_Boolean clear, PF_PixelFormat fmt, PF_EffectWorld* world) {
    if (fmt != PF_PixelFormat_ARGB32 && fmt != PF_PixelFormat_ARGB64) return PF_Err_BAD_CALLBACK_PARAM;  // no float yet
    PF_NewWorldFlags f = clear ? PF_NewWorldFlag_CLEAR_PIXELS : PF_NewWorldFlag_NONE;
    if (fmt == PF_PixelFormat_ARGB64) f |= PF_NewWorldFlag_DEEP_PIXELS;
    return newWorld(ref, w, h, f, world);
}
PF_Err world2Dispose(PF_ProgPtr ref, PF_EffectWorld* world) { return disposeWorld(ref, world); }
PF_Err world2Format(const PF_EffectWorld* world, PF_PixelFormat* fmt) {
    if (!world || !fmt) return PF_Err_BAD_CALLBACK_PARAM;
    *fmt = isDeep(world) ? PF_PixelFormat_ARGB64 : PF_PixelFormat_ARGB32;
    return PF_Err_NONE;
}
PF_Err pixelData8(PF_EffectWorld* w, PF_PixelPtr, PF_Pixel8** out) {
    if (!w || !out) return PF_Err_BAD_CALLBACK_PARAM;
    *out = isDeep(w) ? nullptr : reinterpret_cast<PF_Pixel8*>(w->data);
    return *out ? PF_Err_NONE : PF_Err_BAD_CALLBACK_PARAM;
}
PF_Err pixelData16(PF_EffectWorld* w, PF_PixelPtr, PF_Pixel16** out) {
    if (!w || !out) return PF_Err_BAD_CALLBACK_PARAM;
    *out = isDeep(w) ? reinterpret_cast<PF_Pixel16*>(w->data) : nullptr;
    return *out ? PF_Err_NONE : PF_Err_BAD_CALLBACK_PARAM;
}
PF_Err pixelDataFloat(PF_EffectWorld*, PF_PixelPtr, PF_PixelFloat** out) {
    if (out) *out = nullptr;
    return PF_Err_BAD_CALLBACK_PARAM;
}
PF_Err updateParamUi(PF_ProgPtr, PF_ParamIndex, const PF_ParamDef*) { return PF_Err_NONE; }

struct SuiteEntry {
    const char* name;
    int32 version;
    const void* suite;
};
std::vector<SuiteEntry> gSuites;
std::vector<std::string> gMissingSuites;

SPAPI SPErr acquireSuite(const char* name, int32 version, const void** suite) {
    if (!name || !suite) return kSPBadParameterError;
    for (const auto& s : gSuites)
        if (std::strcmp(s.name, name) == 0 && s.version == version) {
            *suite = s.suite;
            return kSPNoError;
        }
    *suite = nullptr;
    const std::string what = std::string(name) + " v" + std::to_string(version);
    if (std::find(gMissingSuites.begin(), gMissingSuites.end(), what) == gMissingSuites.end()) gMissingSuites.push_back(what);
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

void setUpServices() {
    PF_UtilCallbacks& u = g.utils;
    QD_STUB(u, begin_sampling); QD_STUB(u, subpixel_sample); QD_STUB(u, area_sample); QD_STUB(u, end_sampling);
    QD_STUB(u, composite_rect); QD_STUB(u, blend); QD_STUB(u, convolve); QD_STUB(u, gaussian_kernel);
    QD_STUB(u, premultiply_color); QD_STUB(u, iterate_lut); QD_STUB(u, transfer_rect); QD_STUB(u, transform_world);
    QD_STUB(u, get_callback_addr); QD_STUB(u, app); QD_STUB(u, iterate_origin_non_clip_src);
    QD_STUB(u, subpixel_sample16); QD_STUB(u, area_sample16); QD_STUB(u, premultiply_color16);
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
    QD_STUB(sFill, fill_float); QD_STUB(sFill, premultiply_color); QD_STUB(sFill, premultiply_color16);
    QD_STUB(sFill, premultiply_color_float);
    sFill.fill = &fill8; sFill.fill16 = &fill16; sFill.premultiply = &premultiply;
    QD_STUB(sTransform, composite_rect); QD_STUB(sTransform, blend); QD_STUB(sTransform, convolve);
    QD_STUB(sTransform, transfer_rect); QD_STUB(sTransform, transform_world);
    sTransform.copy = &copyWorld; sTransform.copy_hq = &copyWorld;
    QD_STUB(sParamUtils, PF_GetCurrentState); QD_STUB(sParamUtils, PF_AreStatesIdentical);
    QD_STUB(sParamUtils, PF_IsIdenticalCheckout); QD_STUB(sParamUtils, PF_FindKeyframeTime);
    QD_STUB(sParamUtils, PF_GetKeyframeCount); QD_STUB(sParamUtils, PF_CheckoutKeyframe);
    QD_STUB(sParamUtils, PF_CheckinKeyframe); QD_STUB(sParamUtils, PF_KeyIndexToTime);
    sParamUtils.PF_UpdateParamUI = &updateParamUi;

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
    };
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
    case PF_Param_COLOR:
        d.u.cd.value.red = A_u_char(std::lround(std::clamp(v[0], 0.0, 1.0) * 255));
        d.u.cd.value.green = A_u_char(std::lround(std::clamp(v[1], 0.0, 1.0) * 255));
        d.u.cd.value.blue = A_u_char(std::lround(std::clamp(v[2], 0.0, 1.0) * 255));
        d.u.cd.value.alpha = A_u_char(std::lround(std::clamp(v[3], 0.0, 1.0) * 255));
        break;
    default: break;  // other kinds keep the value they were set up with
    }
}

std::string render(const proto::RenderRequest& rq, const double* values, const std::uint16_t* pixels,
                   std::vector<std::uint16_t>& result) {
    const bool deep = (g.out.out_flags & PF_OutFlag_DEEP_COLOR_AWARE) != 0;
    PF_EffectWorld input{}, output{};
    initWorld(&input, A_long(rq.width), A_long(rq.height), deep, false);
    initWorld(&output, A_long(rq.width), A_long(rq.height), deep, true);
    const size_t count = size_t(rq.width) * rq.height;
    for (size_t i = 0; i < count; ++i) {
        const std::uint16_t* s = pixels + i * 4;  // A R G B, 0..32768
        if (deep) {
            auto* p = reinterpret_cast<PF_Pixel16*>(input.data) + i;
            p->alpha = s[0]; p->red = s[1]; p->green = s[2]; p->blue = s[3];
        } else {
            auto* p = reinterpret_cast<PF_Pixel*>(input.data) + i;
            auto to8 = [](std::uint16_t v) { return A_u_char((unsigned(v) * 255u + 16384u) / 32768u); };
            p->alpha = to8(s[0]); p->red = to8(s[1]); p->green = to8(s[2]); p->blue = to8(s[3]);
        }
    }
    std::vector<PF_ParamDef> params = g.defs;
    for (size_t i = 1; i < params.size() && i - 1 < rq.paramCount; ++i) applyValue(params[i], values + (i - 1) * 4);
    params[0].param_type = PF_Param_LAYER;
    params[0].u.ld = input;
    std::vector<PF_ParamDef*> ptrs;
    for (auto& p : params) ptrs.push_back(&p);
    // Times in a 1/scale timebase that holds the frame duration exactly.
    const std::int64_t scale = std::max<std::int64_t>(1, rq.frameDen);
    g.in.time_scale = A_u_long(scale);
    g.in.time_step = A_long(rq.frameNum);
    g.in.local_time_step = g.in.time_step;
    g.in.current_time = A_long(rq.timeDen ? rq.timeNum * scale / rq.timeDen : 0);
    g.in.total_time = g.in.current_time + g.in.time_step;
    g.in.width = A_long(rq.width);
    g.in.height = A_long(rq.height);
    g.in.extent_hint = {0, 0, A_long(rq.width), A_long(rq.height)};
    g.in.num_params = A_long(params.size());
    g.out.width = g.in.width;
    g.out.height = g.in.height;
    std::string error;
    if (call(PF_Cmd_FRAME_SETUP, "FRAME_SETUP", ptrs.data(), &output) ||
        call(PF_Cmd_RENDER, "RENDER", ptrs.data(), &output)) {
        error = g.lastError;
        if (g.out.out_flags2 & PF_OutFlag2_SUPPORTS_SMART_RENDER) error += " (this effect may need SmartFX, not supported yet)";
    }
    if (!gCrashed) call(PF_Cmd_FRAME_SETDOWN, "FRAME_SETDOWN", ptrs.data(), &output);
    if (error.empty()) {
        result.resize(count * 4);
        for (size_t i = 0; i < count; ++i) {
            std::uint16_t* d = result.data() + i * 4;
            if (deep) {
                const auto* p = pixelAt<PF_Pixel16>(&output, A_long(i % rq.width), A_long(i / rq.width));
                d[0] = p->alpha; d[1] = p->red; d[2] = p->green; d[3] = p->blue;
            } else {
                const auto* p = pixelAt<PF_Pixel>(&output, A_long(i % rq.width), A_long(i / rq.width));
                auto to16 = [](A_u_char v) { return std::uint16_t((unsigned(v) * 32768u + 127u) / 255u); };
                d[0] = to16(p->alpha); d[1] = to16(p->red); d[2] = to16(p->green); d[3] = to16(p->blue);
            }
        }
    }
    std::free(input.data);
    std::free(output.data);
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

    setUpServices();
    const bool loaded = loadPlugin(path);
    if (!loaded) note(path + ": " + g.lastError);
    for (;;) {
        proto::Header h;
        if (!readExact(&h, sizeof h) || h.magic != proto::kMagic || h.size > proto::kMaxPayload) return 3;
        std::vector<char> payload(size_t(h.size));
        if (h.size && !readExact(payload.data(), h.size)) return 3;
        if (h.op == std::uint32_t(proto::Op::Quit)) break;
        if (!loaded) { replyText(1, g.lastError); continue; }
        if (h.op == std::uint32_t(proto::Op::Describe)) {
            replyText(0, describe());
        } else if (h.op == std::uint32_t(proto::Op::Render)) {
            proto::RenderRequest rq;
            if (payload.size() < sizeof rq) { replyText(2, "short render request"); continue; }
            std::memcpy(&rq, payload.data(), sizeof rq);
            const std::uint64_t valuesBytes = std::uint64_t(rq.paramCount) * 4 * sizeof(double);
            const std::uint64_t pixelBytes = std::uint64_t(rq.width) * rq.height * 4 * sizeof(std::uint16_t);
            if (!rq.width || !rq.height || rq.width > proto::kMaxSide || rq.height > proto::kMaxSide ||
                rq.paramCount > proto::kMaxParams || payload.size() != sizeof rq + valuesBytes + pixelBytes) {
                replyText(2, "malformed render request");
                continue;
            }
            std::vector<double> values(size_t(rq.paramCount) * 4);
            std::memcpy(values.data(), payload.data() + sizeof rq, size_t(valuesBytes));
            std::vector<std::uint16_t> pixels(size_t(pixelBytes / 2));
            std::memcpy(pixels.data(), payload.data() + sizeof rq + valuesBytes, size_t(pixelBytes));
            std::vector<std::uint16_t> result;
            const std::string err = render(rq, values.data(), pixels.data(), result);
            if (err.empty()) reply(0, result.data(), result.size() * sizeof(std::uint16_t));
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
