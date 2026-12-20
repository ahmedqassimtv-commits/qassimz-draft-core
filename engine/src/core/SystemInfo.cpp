// Draft Core engine (EffectDraft Suite) - CPU / memory / OS discovery for Windows, Linux and macOS.
#include "qd/core/SystemInfo.h"

#include <algorithm>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#include <vector>
#elif defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/utsname.h>
#include <mach/mach.h>
#else
#include <set>
#include <fstream>
#include <sstream>
#include <sys/utsname.h>
#endif

namespace qd::sys {

namespace {
std::string trim(std::string s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    const auto e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}
} // namespace

SystemInfo systemInfo() {
    SystemInfo s;
    s.logicalCores = std::max(1u, std::thread::hardware_concurrency());
    s.physicalCores = s.logicalCores;
#if defined(_WIN32)
    // Physical cores: one RelationProcessorCore record per core.
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
    if (len > 0) {
        std::vector<char> buf(len);
        auto* info = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buf.data());
        if (GetLogicalProcessorInformationEx(RelationProcessorCore, info, &len)) {
            unsigned cores = 0;
            for (DWORD off = 0; off < len;) {
                auto* rec = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buf.data() + off);
                if (rec->Relationship == RelationProcessorCore) ++cores;
                off += rec->Size;
            }
            if (cores > 0) s.physicalCores = cores;
        }
    }
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        s.ramBytes = ms.ullTotalPhys;
        s.ramAvailableBytes = ms.ullAvailPhys;
    }
    char name[256] = {};
    DWORD size = sizeof(name);
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", "ProcessorNameString",
                     RRF_RT_REG_SZ, nullptr, name, &size) == ERROR_SUCCESS)
        s.cpu = trim(name);
    // RtlGetVersion reports the real version (GetVersionEx is capped by the manifest).
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    if (HMODULE nt = GetModuleHandleW(L"ntdll.dll")) {
        if (auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(nt, "RtlGetVersion")))) {
            RTL_OSVERSIONINFOW v{};
            v.dwOSVersionInfoSize = sizeof(v);
            if (fn(&v) == 0)
                s.os = "Windows " + std::to_string(v.dwMajorVersion) + "." + std::to_string(v.dwMinorVersion) + "." +
                       std::to_string(v.dwBuildNumber);
        }
    }
    if (s.os.empty()) s.os = "Windows";
#elif defined(__APPLE__)
    int phys = 0;
    size_t len = sizeof(phys);
    if (sysctlbyname("hw.physicalcpu", &phys, &len, nullptr, 0) == 0 && phys > 0) s.physicalCores = unsigned(phys);
    uint64_t mem = 0;
    len = sizeof(mem);
    if (sysctlbyname("hw.memsize", &mem, &len, nullptr, 0) == 0) s.ramBytes = mem;
    char brand[256] = {};
    len = sizeof(brand);
    if (sysctlbyname("machdep.cpu.brand_string", brand, &len, nullptr, 0) == 0) s.cpu = trim(brand);
    vm_statistics64_data_t vm{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    if (host_statistics64(mach_host_self(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vm), &count) == KERN_SUCCESS)
        s.ramAvailableBytes = uint64_t(vm.free_count + vm.inactive_count) * uint64_t(vm_page_size);
    char ver[64] = {};
    len = sizeof(ver);
    s.os = sysctlbyname("kern.osproductversion", ver, &len, nullptr, 0) == 0 ? std::string("macOS ") + ver : "macOS";
#else
    std::ifstream cpuinfo("/proc/cpuinfo");
    std::set<std::pair<std::string, std::string>> cores;  // (physical id, core id)
    std::string line, physId;
    while (std::getline(cpuinfo, line)) {
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string key = trim(line.substr(0, colon)), val = trim(line.substr(colon + 1));
        if (key == "model name" && s.cpu.empty()) s.cpu = val;
        else if (key == "physical id") physId = val;
        else if (key == "core id") cores.insert({physId, val});
    }
    if (!cores.empty()) s.physicalCores = std::min<unsigned>(unsigned(cores.size()), s.logicalCores);
    std::ifstream meminfo("/proc/meminfo");
    while (std::getline(meminfo, line)) {
        std::istringstream ss(line);
        std::string key;
        uint64_t kb = 0;
        ss >> key >> kb;
        if (key == "MemTotal:") s.ramBytes = kb * 1024;
        else if (key == "MemAvailable:") s.ramAvailableBytes = kb * 1024;
    }
    utsname u{};
    s.os = uname(&u) == 0 ? std::string(u.sysname) + " " + u.release : "Linux";
#endif
    s.physicalCores = std::clamp(s.physicalCores, 1u, s.logicalCores);
    return s;
}

} // namespace qd::sys
