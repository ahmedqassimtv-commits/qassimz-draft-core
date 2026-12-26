// Filter plug-ins made for the tests, in one file as real ones often are: one that turns colours over piece by piece, one
// that asks every function of its host and says what went wrong, one that falls, one that never ends, one that refuses.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <tuple>

#include "../../apps/qd-8bf-host/Api.h"

using namespace host8bf;

namespace {
struct Kept { std::int32_t times, strength; };
void piece(Record& r, std::int16_t top) {
    const Box16 f = r.filterRect;
    const Box16 b = top >= f.bottom ? Box16{} : Box16{top, f.left, static_cast<std::int16_t>(std::min(top + 16, static_cast<int>(f.bottom))), f.right};
    r.inRect = r.outRect = b;
    r.maskRect = r.haveMask ? b : Box16{};
    r.inLoPlane = r.outLoPlane = 0;
    r.inHiPlane = r.outHiPlane = 2;
}
const char* g_what = nullptr;
bool g_ok = true;
void is(bool ok, const char* what) { if (!ok && g_ok) { g_ok = false; g_what = what; } }
bool near_(double a, double b, double by) { return std::fabs(a - b) <= by; }
void questions(Record& r) {
    is(r.hostSignature == code("8BIM") && r.imageMode == 3 && r.depth == 8 && r.platform && IsWindow(r.platform->window), "the record");
    // Memory, both kinds.
    void* id = nullptr;
    is(r.buffers->count == 5 && r.buffers->allocate(1000, &id) == kFine && id, "a buffer");
    std::memset(r.buffers->lock(id, 0), 7, 1000);
    r.buffers->unlock(id);
    r.buffers->release(id);
    const Mem h = r.handles->make(8);
    std::memcpy(r.handles->lock(h, 0), "12345678", 8);
    is(std::memcmp(*h, "12345678", 8) == 0 && r.handles->size(h) == 8 && r.handles->resize(h, 4000) == kFine && r.handles->size(h) == 4000 && std::memcmp(*h, "12345678", 8) == 0, "a handle");
    r.handles->unlock(h);
    // Values by name, there and back.
    const double real = 2.5, lo = 0, hi = 2;
    std::uint8_t words[] = "\005hello";
    void* w = r.recorded->write->open();
    r.recorded->write->integer(w, code("aaaa"), 42);
    r.recorded->write->real(w, code("bbbb"), &real);
    r.recorded->write->unitReal(w, code("cccc"), code("#Pxl"), &real);
    r.recorded->write->boolean(w, code("dddd"), 1);
    r.recorded->write->choice(w, code("eeee"), code("type"), code("good"));
    r.recorded->write->string(w, code("ffff"), words);
    Mem all = nullptr;
    is(r.recorded->write->close(w, &all) == kFine && all, "values put away");
    Code expected[] = {code("aaaa"), code("zzzz"), 0};
    void* d = r.recorded->read->open(all, expected);
    Code key = 0, type = 0, unit = 0, chosen = 0;
    std::int32_t flags = 0, whole = 0;
    double got = 0;
    Flag yes = 0;
    std::uint8_t back[256]{};
    is(r.recorded->read->next(d, &key, &type, &flags) && key == code("aaaa") && type == code("long") && r.recorded->read->integer(d, &whole) == kFine && whole == 42, "a whole number");
    is(r.recorded->read->next(d, &key, &type, &flags) && r.recorded->read->pinnedReal(d, &lo, &hi, &got) == kPinned && got == 2, "a number kept inside its limits");
    is(r.recorded->read->next(d, &key, &type, &flags) && r.recorded->read->unitReal(d, &unit, &got) == kFine && got == 2.5 && unit == code("#Pxl"), "a number of pixels");
    is(r.recorded->read->next(d, &key, &type, &flags) && r.recorded->read->boolean(d, &yes) == kFine && yes == 1, "yes or no");
    is(r.recorded->read->next(d, &key, &type, &flags) && type == code("enum") && r.recorded->read->choice(d, &chosen) == kFine && chosen == code("good"), "a choice");
    is(r.recorded->read->next(d, &key, &type, &flags) && r.recorded->read->string(d, back) == kFine && std::memcmp(back, words, 6) == 0, "words");
    is(!r.recorded->read->next(d, &key, &type, &flags) && expected[0] == code("null") && expected[1] == code("zzzz"), "the end of the values");
    r.recorded->read->close(d);
    r.handles->dispose(all);
    r.handles->dispose(h);
    // The document.
    std::intptr_t n = 0;
    Mem title = nullptr;
    is(r.properties->get(code("8BIM"), code("docW"), 0, &n, nullptr) == kFine && n == r.wholeSize.h, "how wide the document is");
    is(r.properties->get(code("8BIM"), code("titl"), 0, nullptr, &title) == kFine && r.handles->size(title) > 0, "its name");
    is(r.properties->get(code("8BIM"), code("what"), 0, &n, nullptr) == kNoSuchProperty, "a property that is not");
    // Colours.
    ColourAsk a{};
    a.size = sizeof a;
    a.what = 1;
    a.from = 0;
    for (const auto& [to, x, y, z] : {std::tuple{1, 0, 255, 255}, {5, 0, 255, 128}, {3, 136, 208, 195}, {4, 77, -1, -1}}) {
        a.to = static_cast<std::int16_t>(to);
        a.v[0] = 255; a.v[1] = a.v[2] = 0;
        is(r.colours(&a) == kFine && near_(a.v[0], x, 1) && (y < 0 || (near_(a.v[1], y, 1) && near_(a.v[2], z, 1))), "red in another space");
        if (to == 4) continue;
        std::int16_t t = a.from; a.from = a.to; a.to = t;
        is(r.colours(&a) == kFine && near_(a.v[0], 255, 3) && near_(a.v[1], 0, 4) && near_(a.v[2], 0, 4), "and back");
        a.from = 0;
    }
    a.what = 3; a.to = 0; a.more.which = 0;
    is(r.colours(&a) == kFine && a.v[0] == r.foreColour[0] && a.v[2] == r.foreColour[2], "the front colour");
    // The newer lists.
    struct TextHead { void *ofWide; std::int32_t (*ofNarrow)(const char*, std::size_t, void**); };
    const void* suite = nullptr;
    is(r.suites->acquire("AS ZString Suite", 1, &suite) == 0 && suite, "the list for words");
    void* text = nullptr;
    is(static_cast<const TextHead*>(suite)->ofNarrow("three", 5, &text) == 0 && text, "words made");
    is(reinterpret_cast<std::uint32_t (*)(void*)>(static_cast<void* const*>(suite)[19])(text) == 6, "how long they are");
    is(r.suites->acquire("No Such Suite", 1, &suite) == kSuiteMissing && !suite, "a list that is not");
    for (const char* s : {"Photoshop Buffer Suite for Plug-ins", "Photoshop Property Suite for Plug-ins", "Photoshop UIHooks Suite for Plug-ins", "Photoshop ColorSpace Suite for Plug-ins", "Photoshop Error Suite for Plug-ins"}) is(r.suites->acquire(s, 1, &suite) == 0, s);
    is(r.suites->acquire("Photoshop Handle Suite for Plug-ins", 2, &suite) == 0, "the second list for handles");
    // A picture in a window of its own.
    const HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), 8, -8, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    std::uint32_t* bits = nullptr;
    const HBITMAP map = CreateDIBSection(dc, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&bits), nullptr, 0);
    const HGDIOBJ was = SelectObject(dc, map);
    std::uint8_t px[4 * 4 * 3], cover[16];
    for (int i = 0; i < 16; ++i) { px[i * 3] = 200; px[i * 3 + 1] = 100; px[i * 3 + 2] = 50; cover[i] = i < 8 ? 255 : 0; }
    ShownMask mask{nullptr, cover, 4, 1, 0};
    const ShownPicture shown{1, {0, 0, 4, 4}, 3, 12, 3, 1, px, nullptr, &mask, 0, 0};
    const Box32 part{0, 0, 4, 4};
    is(r.show(&shown, &part, 2, 2, dc) == kFine, "a picture shown");
    GdiFlush();
    is(bits && (bits[2 * 8 + 2] & 0xFFFFFF) == 0xC86432 && (bits[5 * 8 + 3] & 0xFFFFFF) == 0xFFFFFF && bits[0] == 0, "the picture where it was put");
    SelectObject(dc, was);
    DeleteObject(map);
    DeleteDC(dc);
    // Pieces of the picture that lie over its edge, one colour at a time, and a smaller one.
    r.inRect = {-2, -2, 3, 3};
    r.inLoPlane = r.inHiPlane = 1;
    is(r.advance() == kBadParameter, "a piece over the edge is refused");
    r.inputPadding = 9;
    is(r.advance() == kFine && r.inRowBytes == 5 && static_cast<std::uint8_t*>(r.inData)[0] == 9, "or filled");
    const std::uint8_t corner = static_cast<std::uint8_t*>(r.inData)[2 * 5 + 2];
    r.inputPadding = -1;
    is(r.advance() == kFine && static_cast<std::uint8_t*>(r.inData)[0] == corner, "or the edge goes on");
    r.inRect = {0, 0, 2, 2};
    r.inLoPlane = 0; r.inHiPlane = 2;
    r.inputRate = 2 * kOne;
    is(r.advance() == kFine && r.inRowBytes == 6, "half the size");
    r.inputRate = kOne;
    r.inRect = {};
    is(r.advance() == kFine && !r.inData, "and nothing");
}
}  // namespace

extern "C" {
__declspec(dllexport) void TurnOver(std::int16_t selector, void* record, std::intptr_t* data, std::int16_t* result) {
    auto& r = *static_cast<Record*>(record);
    switch (static_cast<Selector>(selector)) {
    case Selector::Parameters:
        if (!r.parameters) r.parameters = r.handles->make(sizeof(Kept));
        if (!r.parameters) { *result = kNoMemory; return; }
        ++static_cast<Kept*>(*r.parameters)->times;
        static_cast<Kept*>(*r.parameters)->strength = 255;
        break;
    case Selector::Prepare: ++*data; break;
    case Selector::Start: if (!r.parameters) { *result = kFilterBadParameters; return; } piece(r, r.filterRect.top); break;
    case Selector::Continue: {
        const int most = static_cast<Kept*>(*r.parameters)->strength;
        for (int y = 0; y < r.outRect.bottom - r.outRect.top; ++y)
            for (int x = 0; x < (r.outRect.right - r.outRect.left) * 3; ++x) static_cast<std::uint8_t*>(r.outData)[y * r.outRowBytes + x] = static_cast<std::uint8_t>(most - static_cast<std::uint8_t*>(r.inData)[y * r.inRowBytes + x]);
        r.progress(r.outRect.bottom - r.filterRect.top, r.filterRect.bottom - r.filterRect.top);
        piece(r, r.outRect.bottom);
        break;
    }
    case Selector::Finish: if (*data > 2) { static_cast<Kept*>(*r.parameters)->strength = 100; } break;
    default: break;
    }
}
__declspec(dllexport) void Questions(std::int16_t selector, void* record, std::intptr_t*, std::int16_t* result) {
    auto& r = *static_cast<Record*>(record);
    if (static_cast<Selector>(selector) != Selector::Start) return;
    g_ok = true;
    questions(r);
    r.inRect = r.outRect = r.maskRect = {};
    if (g_ok) return;
    r.errorText[0] = static_cast<std::uint8_t>(std::strlen(g_what));
    std::memcpy(r.errorText + 1, g_what, r.errorText[0]);
    *result = kSeeText;
}
__declspec(dllexport) void Falls(std::int16_t selector, void*, std::intptr_t*, std::int16_t*) { if (static_cast<Selector>(selector) == Selector::Start) *static_cast<volatile int*>(nullptr) = 1; }
__declspec(dllexport) void Endless(std::int16_t selector, void* record, std::intptr_t*, std::int16_t* result) {
    auto& r = *static_cast<Record*>(record);
    if (static_cast<Selector>(selector) != Selector::Start) return;
    r.progress(1, 3);
    while (!r.aborted()) Sleep(5);
    *result = kCancelled;
}
__declspec(dllexport) void Deaf(std::int16_t selector, void* record, std::intptr_t*, std::int16_t*) { if (static_cast<Selector>(selector) == Selector::Start) { static_cast<Record*>(record)->progress(1, 2); for (;;) Sleep(50); } }
__declspec(dllexport) void Refuses(std::int16_t, void*, std::intptr_t*, std::int16_t* result) { *result = kFilterBadMode; }
}
