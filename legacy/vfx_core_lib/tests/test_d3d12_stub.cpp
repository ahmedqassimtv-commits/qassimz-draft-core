// The DirectX 12 detection path, compiled against a stub DXGI/D3D12 surface and driven
// through its success and failure cases. The real SDK exists only on Windows, so on any
// other host this is how the branch is exercised instead of merely being present.
//
// What is being checked is the reporting contract: the context names the adapter it
// found, reports its VRAM, never holds a device it does not dispatch through, releases
// everything on the failure paths, and says the CPU is what executes.

#include "vfx/gpu/gpu_foundation.hpp"

#include "dxgi1_6.h" // the stub, through the include path this target adds

#include <cstdio>
#include <string>

namespace {

int g_checks = 0;
int g_fails = 0;

void check(bool ok, const char* expr, int line) {
    ++g_checks;
    if (!ok) {
        ++g_fails;
        std::printf("    FAIL line %d: %s\n", line, expr);
    }
}

#define CHECK(x) check((x), #x, __LINE__)

bool startsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }
bool contains(const std::string& s, const char* needle) {
    return s.find(needle) != std::string::npos;
}

} // namespace

int main() {
    using namespace vfx;
    using namespace vfx::gpu;

    std::printf("D3D12 detection path against the stub DXGI/D3D12 surface\n");

    // 1. The factory cannot be created at all: nothing is claimed and nothing leaks.
    {
        vfx_stub::g_scenario = vfx_stub::FactoryFails;
        vfx_stub::resetCounters();
        GpuContext ctx(GpuBackend::DirectX12);
        const GpuDeviceInfo& info = ctx.deviceInfo();
        CHECK(vfx_stub::g_factoryCreated == 0);
        CHECK(info.dedicatedVramBytes == 0);
        CHECK(!startsWith(info.deviceName, "DirectX 12:"));
        CHECK(contains(info.deviceName, "CPU"));
        CHECK(ctx.activeBackend() == GpuBackend::CpuFallback);
    }

    // 2. Enumeration fails with an error that is not the end of the list, so the adapter
    //    comes back null. The loop has to stop there instead of dereferencing it, and the
    //    factory still has to be released.
    {
        vfx_stub::g_scenario = vfx_stub::EnumerationFails;
        vfx_stub::resetCounters();
        GpuContext ctx(GpuBackend::DirectX12);
        const GpuDeviceInfo& info = ctx.deviceInfo();
        CHECK(vfx_stub::g_factoryCreated == 1);
        CHECK(vfx_stub::g_factoryReleased == 1);
        CHECK(vfx_stub::g_deviceCreated == 0);
        CHECK(info.dedicatedVramBytes == 0);
        CHECK(!startsWith(info.deviceName, "DirectX 12:"));
    }

    // 3. Only a software adapter is present: skipped, the way WARP should be for a "is
    //    there a real GPU here" question.
    {
        vfx_stub::g_scenario = vfx_stub::SoftwareOnly;
        vfx_stub::resetCounters();
        GpuContext ctx(GpuBackend::DirectX12);
        const GpuDeviceInfo& info = ctx.deviceInfo();
        CHECK(vfx_stub::g_adapterReleased == 1);
        CHECK(vfx_stub::g_deviceCreated == 0);
        CHECK(info.dedicatedVramBytes == 0);
        CHECK(!startsWith(info.deviceName, "DirectX 12:"));
    }

    // 4. A hardware adapter that accepts a device: the context names the adapter it found
    //    with its VRAM, releases the device it does not dispatch through, and still says
    //    the CPU is what executes.
    {
        vfx_stub::g_scenario = vfx_stub::Hardware;
        vfx_stub::resetCounters();
        {
            GpuContext ctx(GpuBackend::DirectX12);
            const GpuDeviceInfo& info = ctx.deviceInfo();
            CHECK(startsWith(info.deviceName, "DirectX 12: Stub Adapter 9000"));
            CHECK(info.dedicatedVramBytes == 8ull * 1024ull * 1024ull * 1024ull);
            CHECK(contains(info.deviceName, "CPU fallback executes"));
            CHECK(ctx.activeBackend() == GpuBackend::CpuFallback);
            CHECK(vfx_stub::g_deviceCreated == 1);
            CHECK(vfx_stub::g_deviceReleased == 1); // detected, then released, not held
            CHECK(vfx_stub::g_adapterReleased == 1);
            CHECK(vfx_stub::g_factoryReleased == 1);
        }
        // Destroying the context must not release the device a second time.
        CHECK(vfx_stub::g_deviceReleased == 1);
    }

    std::printf("\n%d checks, %d failures\n", g_checks, g_fails);
    std::printf("%s\n",
                g_fails == 0 ? "D3D12 detection checks passed." : "D3D12 DETECTION TESTS FAILED");
    return g_fails == 0 ? 0 : 1;
}
