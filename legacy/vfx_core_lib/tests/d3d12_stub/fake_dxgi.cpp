#include "dxgi1_6.h"

#include <cwchar>

namespace vfx_stub {

Scenario g_scenario = Hardware;
int g_factoryCreated = 0;
int g_factoryReleased = 0;
int g_deviceCreated = 0;
int g_deviceReleased = 0;
int g_adapterReleased = 0;

void resetCounters() {
    g_factoryCreated = 0;
    g_factoryReleased = 0;
    g_deviceCreated = 0;
    g_deviceReleased = 0;
    g_adapterReleased = 0;
}

} // namespace vfx_stub

namespace {

using namespace vfx_stub;

constexpr const WCHAR* kAdapterName = L"Stub Adapter 9000";
constexpr SIZE_T kAdapterVram = 8ull * 1024ull * 1024ull * 1024ull;

struct FakeDevice final : ID3D12Device {
    ULONG Release() override {
        ++g_deviceReleased;
        delete this;
        return 0;
    }
};

struct FakeAdapter final : IDXGIAdapter1 {
    bool software = false;

    HRESULT GetDesc1(DXGI_ADAPTER_DESC1* out) override {
        if (!out) return E_FAIL;
        *out = DXGI_ADAPTER_DESC1{};
        std::wmemcpy(out->Description, kAdapterName, std::wcslen(kAdapterName) + 1);
        out->DedicatedVideoMemory = kAdapterVram;
        out->Flags = software ? DXGI_ADAPTER_FLAG_SOFTWARE : DXGI_ADAPTER_FLAG_NONE;
        return S_OK;
    }

    ULONG Release() override {
        ++g_adapterReleased;
        delete this;
        return 0;
    }
};

struct FakeFactory final : IDXGIFactory4 {
    HRESULT EnumAdapters1(UINT index, IDXGIAdapter1** out) override {
        if (out) *out = nullptr;
        switch (g_scenario) {
        case EnumerationFails:
            // A real failure, not the end of the list: the adapter stays null and the
            // caller must stop rather than dereference it.
            return E_FAIL;
        case SoftwareOnly:
            if (index == 0) {
                auto* adapter = new FakeAdapter();
                adapter->software = true;
                if (out) *out = adapter;
                return S_OK;
            }
            return DXGI_ERROR_NOT_FOUND;
        case Hardware:
            if (index == 0) {
                if (out) *out = new FakeAdapter();
                return S_OK;
            }
            return DXGI_ERROR_NOT_FOUND;
        case FactoryFails:
        default:
            return DXGI_ERROR_NOT_FOUND;
        }
    }

    ULONG Release() override {
        ++g_factoryReleased;
        delete this;
        return 0;
    }
};

} // namespace

int WideCharToMultiByte(UINT, unsigned long, const WCHAR* wide, int wideLen, char* out,
                        int outLen, const char*, int*) {
    if (!wide) return 0;
    int length = 0;
    while (wide[length] != L'\0') ++length;
    if (wideLen > 0 && wideLen - 1 < length) length = wideLen - 1;
    if (!out || outLen <= 0) return length + 1;
    int written = 0;
    for (int i = 0; i < length && written < outLen - 1; ++i)
        out[written++] = (wide[i] < 128) ? static_cast<char>(wide[i]) : '?';
    out[written] = '\0';
    return written + 1;
}

HRESULT CreateDXGIFactory1(REFIID, void** outFactory) {
    if (!outFactory) return E_FAIL;
    *outFactory = nullptr;
    if (vfx_stub::g_scenario == vfx_stub::FactoryFails) return E_FAIL;
    *outFactory = static_cast<IDXGIFactory4*>(new FakeFactory());
    ++vfx_stub::g_factoryCreated;
    return S_OK;
}

HRESULT D3D12CreateDevice(IDXGIAdapter1*, D3D_FEATURE_LEVEL, REFIID, void** outDevice) {
    if (!outDevice) return E_FAIL;
    *outDevice = nullptr;
    if (vfx_stub::g_scenario != vfx_stub::Hardware) return E_FAIL;
    *outDevice = static_cast<ID3D12Device*>(new FakeDevice());
    ++vfx_stub::g_deviceCreated;
    return S_OK;
}
