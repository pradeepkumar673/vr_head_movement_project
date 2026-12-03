#include "vr/diagnostics.hpp"
#include <windows.h>
#include <psapi.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

namespace vr {

namespace {

uint64_t FileTimeToUint64(const FILETIME& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), size, nullptr, nullptr);
    return out;
}

} // namespace

DiagnosticsMonitor::DiagnosticsMonitor() {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    numProcessors_ = si.dwNumberOfProcessors > 0 ? si.dwNumberOfProcessors : 1;

    FILETIME ftime{}, fsys{}, fuser{}, fcreate{}, fexit{};
    GetSystemTimeAsFileTime(&ftime);
    lastSysTime_ = FileTimeToUint64(ftime);
    GetProcessTimes(GetCurrentProcess(), &fcreate, &fexit, &fsys, &fuser);
    lastProcTime_ = FileTimeToUint64(fsys) + FileTimeToUint64(fuser);

    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if (SUCCEEDED(factory->EnumAdapters1(0, &adapter))) {
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(adapter->GetDesc1(&desc))) {
                gpuName_ = WideToUtf8(desc.Description);
                gpuVramMiB_ = desc.DedicatedVideoMemory / (1024 * 1024);
            }
        }
    }
}

SystemDiagnostics DiagnosticsMonitor::Sample() {
    SystemDiagnostics d;
    d.gpuAdapterName = gpuName_;
    d.gpuDedicatedVramMiB = gpuVramMiB_;

    FILETIME ftime{}, fsys{}, fuser{}, fcreate{}, fexit{};
    GetSystemTimeAsFileTime(&ftime);
    uint64_t now = FileTimeToUint64(ftime);
    GetProcessTimes(GetCurrentProcess(), &fcreate, &fexit, &fsys, &fuser);
    uint64_t proc = FileTimeToUint64(fsys) + FileTimeToUint64(fuser);

    uint64_t sysDiff = now - lastSysTime_;
    uint64_t procDiff = proc - lastProcTime_;
    if (sysDiff > 0) {
        d.processCpuPercent = (100.0 * static_cast<double>(procDiff)) / (static_cast<double>(sysDiff) * numProcessors_);
    }
    lastSysTime_ = now;
    lastProcTime_ = proc;

    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        d.processWorkingSetMiB = pmc.WorkingSetSize / (1024 * 1024);
    }
    return d;
}

} // namespace vr
