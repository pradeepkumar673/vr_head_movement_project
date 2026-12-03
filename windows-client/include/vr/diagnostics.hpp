#pragma once
#include <cstdint>
#include <string>
#include <chrono>

namespace vr {

struct SystemDiagnostics {
    double processCpuPercent = 0.0;
    std::string gpuAdapterName;
    uint64_t gpuDedicatedVramMiB = 0;
    uint64_t processWorkingSetMiB = 0;
};

class DiagnosticsMonitor {
public:
    DiagnosticsMonitor();
    SystemDiagnostics Sample();

private:
    uint64_t lastSysTime_ = 0;
    uint64_t lastProcTime_ = 0;
    uint32_t numProcessors_ = 1;
    std::string gpuName_;
    uint64_t gpuVramMiB_ = 0;
};

} // namespace vr
