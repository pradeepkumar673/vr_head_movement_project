#pragma once
#include <string>
#include <cstdint>

namespace vr {

struct AppConfig {
    std::wstring targetWindowTitle = L"Euro Truck Simulator 2";
    bool fallbackToPrimaryMonitor = true;
    uint32_t targetFps = 60;
    size_t frameBufferCapacity = 3; // bounded low-copy ring buffer
    bool enablePreview = false;
    uint32_t previewWidth = 640;
    uint32_t previewHeight = 360;
    bool verboseLogging = false;
};

} // namespace vr
