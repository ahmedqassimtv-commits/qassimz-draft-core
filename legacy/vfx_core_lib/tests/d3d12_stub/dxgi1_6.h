#pragma once
// Stub DirectX 12 / DXGI surface, used only to compile and drive the D3D12 detection
// path on a host that has no Windows SDK. It is not a Windows implementation: it
// answers exactly the calls src/gpu/gpu_foundation.cpp makes, with the same shapes and
// the same failure values, so that code can be run here instead of only existing.
// tests/d3d12_stub/fake_dxgi.cpp implements it and the test picks the scenario.

#include <cstddef>

using HRESULT = int;
using ULONG = unsigned long;
using UINT = unsigned int;
using SIZE_T = std::size_t;
using WCHAR = wchar_t;

// HRESULT values are 32-bit; on a host where int is 32 bits, keep the bit pattern
// without relying on an implementation-defined unsigned-to-signed conversion.
constexpr HRESULT hresultFromU32(unsigned v) {
    return v <= 0x7fffffffu ? static_cast<HRESULT>(v)
                            : -static_cast<HRESULT>(0x100000000ull - v);
}
constexpr HRESULT S_OK = 0;
constexpr HRESULT E_FAIL = hresultFromU32(0x80004005u);
constexpr HRESULT DXGI_ERROR_NOT_FOUND = hresultFromU32(0x887A0002u);

constexpr bool SUCCEEDED(HRESULT hr) { return hr >= 0; }
constexpr bool FAILED(HRESULT hr) { return hr < 0; }

struct IID {
    unsigned long data;
};
using REFIID = const IID&;
// The real macro recovers the interface id from the pointer's type. The stub needs no
// id, only the same two-argument handoff (riid, void**), so a placeholder id is enough.
#define IID_PPV_ARGS(ppType) ::IID{0}, reinterpret_cast<void**>(ppType)

enum D3D_FEATURE_LEVEL : int {
    D3D_FEATURE_LEVEL_11_0 = 0xb000,
    D3D_FEATURE_LEVEL_12_0 = 0xc000
};

enum DXGI_ADAPTER_FLAG : UINT {
    DXGI_ADAPTER_FLAG_NONE = 0,
    DXGI_ADAPTER_FLAG_SOFTWARE = 2
};

struct DXGI_ADAPTER_DESC1 {
    WCHAR Description[128] = {};
    UINT VendorId = 0;
    UINT DeviceId = 0;
    UINT SubSysId = 0;
    UINT Revision = 0;
    SIZE_T DedicatedVideoMemory = 0;
    SIZE_T DedicatedSystemMemory = 0;
    SIZE_T SharedSystemMemory = 0;
    UINT Flags = DXGI_ADAPTER_FLAG_NONE;
};

struct ID3D12Device {
    virtual ~ID3D12Device() = default;
    virtual ULONG Release() = 0;
};

struct IDXGIAdapter1 {
    virtual ~IDXGIAdapter1() = default;
    virtual HRESULT GetDesc1(DXGI_ADAPTER_DESC1* out) = 0;
    virtual ULONG Release() = 0;
};

struct IDXGIFactory4 {
    virtual ~IDXGIFactory4() = default;
    virtual HRESULT EnumAdapters1(UINT index, IDXGIAdapter1** out) = 0;
    virtual ULONG Release() = 0;
};

constexpr UINT CP_UTF8 = 65001;

// Same signature and same return convention as the Windows function: the number of
// bytes written, including the terminator, or the size needed when out is null.
int WideCharToMultiByte(UINT codePage, unsigned long flags, const WCHAR* wide, int wideLen,
                        char* out, int outLen, const char* defaultChar, int* usedDefault);

HRESULT CreateDXGIFactory1(REFIID riid, void** outFactory);
HRESULT D3D12CreateDevice(IDXGIAdapter1* adapter, D3D_FEATURE_LEVEL level, REFIID riid,
                          void** outDevice);

namespace vfx_stub {

enum Scenario {
    FactoryFails,     // CreateDXGIFactory1 fails
    EnumerationFails, // the first EnumAdapters1 fails with something other than NOT_FOUND
    SoftwareOnly,     // one software adapter, then the end of the list
    Hardware          // one hardware adapter that accepts a D3D12 device
};

extern Scenario g_scenario;
extern int g_factoryCreated;
extern int g_factoryReleased;
extern int g_deviceCreated;
extern int g_deviceReleased;
extern int g_adapterReleased;

void resetCounters();

} // namespace vfx_stub
