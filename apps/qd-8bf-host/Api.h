#pragma once
// qd-8bf-host - what a filter plug-in made for Photoshop and the program that runs it agree on: which numbers lie where in
// memory, and which functions each may call. Written here from what is published about it, with names of our own; no file
// of Adobe's kit is used. Only filters are known (selectors 0 to 5), as version 4 of the agreement has them.
#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace host8bf {

using Code = std::uint32_t;  // four letters
constexpr Code code(const char (&s)[5]) { return static_cast<Code>(s[0]) << 24 | static_cast<Code>(s[1]) << 16 | static_cast<Code>(s[2]) << 8 | static_cast<Code>(s[3]); }
using Flag = std::uint8_t;
using Fixed = std::int32_t;  // 16.16
constexpr Fixed kOne = 65536;
using Mem = void**;          // points to where the block's place is kept

struct Point16 { std::int16_t v = 0, h = 0; };
struct Box16 { std::int16_t top = 0, left = 0, bottom = 0, right = 0; bool empty() const { return right <= left || bottom <= top; } bool operator==(const Box16&) const = default; };
struct Box32 { std::int32_t top = 0, left = 0, bottom = 0, right = 0; };
struct Colour16 { std::uint16_t red = 0, green = 0, blue = 0; };
struct Monitor { Fixed gamma, redX, redY, greenX, greenY, blueX, blueY, whiteX, whiteY, ambient; };

enum Error : std::int16_t {
    kFine = 0, kCancelled = -128, kPinned = 2, kBadParameter = -50, kNoMemory = -108, kNoHandle = -109,
    kFilterBadParameters = -30100, kFilterBadMode = -30101,
    kHostLacks = -30900, kNoSuchProperty = -30901, kColumnStep = -30902, kBadSample = -30903, kSeeText = -30904,
};
constexpr std::int32_t kSuiteMissing = 0x53214664, kSuiteBadParameter = 0x5061726D, kSuiteNotMade = 0x21494D50, kTextTooSmall = 0x42554646;

// ---- the lists of functions the plug-in is handed
struct BufferCalls {
    std::int16_t version, count;
    std::int16_t (*allocate)(std::int32_t size, void** id);
    void* (*lock)(void* id, Flag moveHigh);
    void (*unlock)(void* id);
    void (*release)(void* id);
    std::int32_t (*space)();
};
struct HandleCalls {
    std::int16_t version, count;
    Mem (*make)(std::int32_t size);
    void (*dispose)(Mem h);
    std::int32_t (*size)(Mem h);
    std::int16_t (*resize)(Mem h, std::int32_t size);
    void* (*lock)(Mem h, Flag moveHigh);
    void (*unlock)(Mem h);
    void (*recover)(std::int32_t size);
    void (*disposeOther)(Mem h);
};
struct ResourceCalls {
    std::int16_t version, count;
    std::int16_t (*howMany)(Code type);
    Mem (*get)(Code type, std::int16_t index);
    void (*remove)(Code type, std::int16_t index);
    std::int16_t (*add)(Code type, Mem data);
};
using GetProperty = std::int16_t (*)(Code maker, Code key, std::int32_t index, std::intptr_t* simple, Mem* whole);
struct PropertyCalls {
    std::int16_t version, count;
    GetProperty get;
    std::int16_t (*set)(Code maker, Code key, std::int32_t index, std::intptr_t simple, Mem whole);
};
struct ImagePlane { void* data; Box16 bounds; std::int32_t rowBytes, columnBytes; };
using Resample = std::int16_t (*)(ImagePlane* from, ImagePlane* to, Box16* area, Fixed* at, std::int16_t method);
struct ImageCalls { std::int16_t version, count; Resample across, both; };

// ---- values a plug-in keeps by name, which is how a recorded action holds them
struct ReferenceKey { char name[256]; std::int32_t index; Code type, value; };
struct Reference { Code wanted, form; ReferenceKey key; };
struct WriteCalls {
    std::int16_t version, count;
    void* (*open)();
    std::int16_t (*close)(void* d, Mem* out);
    std::int16_t (*integer)(void* d, Code key, std::int32_t v);
    std::int16_t (*real)(void* d, Code key, const double* v);
    std::int16_t (*unitReal)(void* d, Code key, Code unit, const double* v);
    std::int16_t (*boolean)(void* d, Code key, Flag v);
    std::int16_t (*text)(void* d, Code key, Mem v);
    std::int16_t (*alias)(void* d, Code key, Mem v);
    std::int16_t (*choice)(void* d, Code key, Code type, Code v);
    std::int16_t (*kind)(void* d, Code key, Code v);
    std::int16_t (*reference)(void* d, Code key, const Reference* v);
    std::int16_t (*object)(void* d, Code key, Code type, Mem v);
    std::int16_t (*howMany)(void* d, Code key, std::uint32_t n);
    std::int16_t (*string)(void* d, Code key, const std::uint8_t* v);
    std::int16_t (*scopedKind)(void* d, Code key, Code v);
    std::int16_t (*scopedObject)(void* d, Code key, Code type, Mem v);
};
struct ReadCalls {
    std::int16_t version, count;
    void* (*open)(Mem from, Code* expected);
    std::int16_t (*close)(void* d);
    Flag (*next)(void* d, Code* key, Code* type, std::int32_t* flags);
    std::int16_t (*integer)(void* d, std::int32_t* v);
    std::int16_t (*real)(void* d, double* v);
    std::int16_t (*unitReal)(void* d, Code* unit, double* v);
    std::int16_t (*boolean)(void* d, Flag* v);
    std::int16_t (*text)(void* d, Mem* v);
    std::int16_t (*alias)(void* d, Mem* v);
    std::int16_t (*choice)(void* d, Code* v);
    std::int16_t (*kind)(void* d, Code* v);
    std::int16_t (*reference)(void* d, Reference* v);
    std::int16_t (*object)(void* d, Code* type, Mem* v);
    std::int16_t (*howMany)(void* d, std::uint32_t* n);
    std::int16_t (*string)(void* d, std::uint8_t* v);
    std::int16_t (*pinnedInteger)(void* d, std::int32_t lo, std::int32_t hi, std::int32_t* v);
    std::int16_t (*pinnedReal)(void* d, const double* lo, const double* hi, double* v);
    std::int16_t (*pinnedUnitReal)(void* d, const double* lo, const double* hi, const Code* unit, double* v);
};
struct Recorded {
    std::int16_t version;
    std::int16_t play;    // 0 no window, 1 its window, 2 no word at all
    std::int16_t record;  // 0 a window if need be, 1 always, 2 none
    Mem descriptor;
    const WriteCalls* write;
    const ReadCalls* read;
};

// ---- a picture to be shown in the plug-in's own window
struct ShownMask { ShownMask* next; void* data; std::int32_t rowBytes, columnBytes, kind; };  // kind 4: the other way round
struct ShownPicture {
    std::int32_t version;
    Box32 bounds;
    std::int32_t mode, rowBytes, columnBytes, planeBytes;
    void* data;
    ShownMask *mat, *masks;
    std::int32_t phaseRow, phaseColumn;
};
struct ColourAsk {
    std::int32_t size;
    std::int16_t what;            // 0 choose, 1 convert, 2 the picture at a point, 3 the front or the back colour
    std::int16_t from, to;
    Flag gamutKnown, inGamut;
    void *reserved1, *reserved2;
    std::int16_t v[4];
    void* reserved3;
    union { const std::uint8_t* prompt; Point16* at; std::int32_t which; } more;
};
struct BasicSuite {
    std::int32_t (*acquire)(const char* name, std::int32_t version, const void** suite);
    std::int32_t (*release)(const char* name, std::int32_t version);
    std::int32_t (*same)(const char* a, const char* b);
    std::int32_t (*allocate)(std::size_t size, void** block);
    std::int32_t (*release_)(void* block);
    std::int32_t (*resize)(void* block, std::size_t size, void** moved);
    std::int32_t (*undefined)();
};
struct WindowOf { HWND window; };

#pragma pack(push, 4)
struct Record {  // everything a filter and its host tell each other
    std::int32_t serial;
    Flag (*aborted)();
    void (*progress)(std::int32_t done, std::int32_t total);
    Mem parameters;
    Point16 imageSize;
    std::int16_t planes;
    Box16 filterRect;
    Colour16 background, foreground;
    std::int32_t maxSpace, bufferSpace;
    Box16 inRect;
    std::int16_t inLoPlane, inHiPlane;
    Box16 outRect;
    std::int16_t outLoPlane, outHiPlane;
    void* inData;
    std::int32_t inRowBytes;
    void* outData;
    std::int32_t outRowBytes;
    Flag isFloating, haveMask, autoMask;
    Box16 maskRect;
    void* maskData;
    std::int32_t maskRowBytes;
    std::uint8_t backColour[4], foreColour[4];
    Code hostSignature;
    void (*hostProc)(std::int16_t selector, std::intptr_t* data);
    std::int16_t imageMode;
    Fixed imageHRes, imageVRes;
    Point16 floatCoord, wholeSize;
    Monitor monitor;
    WindowOf* platform;
    const BufferCalls* buffers;
    const ResourceCalls* resources;
    void (*processEvent)(void* event);
    std::int16_t (*show)(const ShownPicture* from, const Box32* part, std::int32_t row, std::int32_t column, void* context);
    const HandleCalls* handles;
    Flag dummyChannels, otherLayouts;
    std::int16_t wantLayout, filterCase, dummyPlaneValue;
    void* premiere;
    std::int16_t (*advance)();
    Flag supportsAbsolute, wantsAbsolute;
    GetProperty getPropertyOld;
    Flag cannotUndo, supportsPadding;
    std::int16_t inputPadding, outputPadding, maskPadding;
    std::uint8_t samplingSupport, reservedByte;
    Fixed inputRate, maskRate;
    std::int16_t (*colours)(ColourAsk* ask);
    std::int16_t inLayerPlanes, inTransparencyMask, inLayerMasks, inInvertedLayerMasks, inNonLayerPlanes;
    std::int16_t outLayerPlanes, outTransparencyMask, outLayerMasks, outInvertedLayerMasks, outNonLayerPlanes;
    std::int16_t absLayerPlanes, absTransparencyMask, absLayerMasks, absInvertedLayerMasks, absNonLayerPlanes;
    std::int16_t inPreDummyPlanes, inPostDummyPlanes, outPreDummyPlanes, outPostDummyPlanes;
    std::int32_t inColumnBytes, inPlaneBytes, outColumnBytes, outPlaneBytes;
    const ImageCalls* images;
    const PropertyCalls* properties;
    std::int16_t inTileHeight, inTileWidth;
    Point16 inTileOrigin;
    std::int16_t absTileHeight, absTileWidth;
    Point16 absTileOrigin;
    std::int16_t outTileHeight, outTileWidth;
    Point16 outTileOrigin;
    std::int16_t maskTileHeight, maskTileWidth;
    Point16 maskTileOrigin;
    Recorded* recorded;
    std::uint8_t* errorText;      // 256 bytes, how many letters first
    void* channelPorts;
    void* document;
    const BasicSuite* suites;
    void* plugin;
    std::int32_t depth;
    Mem profile;
    std::int32_t profileSize, canUseProfiles;
    std::uint8_t reserved[54];
};
#pragma pack(pop)

enum class Selector : std::int16_t { About, Parameters, Prepare, Start, Continue, Finish };
using Entry = void (*)(std::int16_t selector, void* record, std::intptr_t* data, std::int16_t* result);

// ---- what Suites.cpp has, and what it asks of main.cpp
extern const BufferCalls kBuffers;
extern const HandleCalls kHandles;
extern const ResourceCalls kResources;
extern const PropertyCalls kProperties;
extern const ImageCalls kImages;
extern const WriteCalls kWrite;
extern const ReadCalls kRead;
extern const BasicSuite kSuites;
std::int16_t show(const ShownPicture* from, const Box32* part, std::int32_t row, std::int32_t column, void* context);
std::int16_t colours(ColourAsk* ask);
std::int32_t space();

struct Shown { int w = 0, h = 0; double ppi = 72; std::string title; std::uint8_t fore[3]{}, back[3]{}; HWND window = nullptr; std::wstring name; const std::uint8_t* rgba = nullptr; };
Shown& shown();
Flag aborted();
void progress(std::int32_t done, std::int32_t total);

}  // namespace host8bf
