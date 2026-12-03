#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <optional>

namespace vr {

struct CaptureTarget {
    enum class Kind { Window, Monitor };
    Kind kind = Kind::Window;
    HWND hwnd = nullptr;
    HMONITOR hmonitor = nullptr;
    std::wstring title;
    uint32_t width = 0;
    uint32_t height = 0;
};

class TargetSelector {
public:
    static std::vector<CaptureTarget> EnumerateWindows();
    static std::vector<CaptureTarget> EnumerateMonitors();
    static std::optional<CaptureTarget> FindWindowBySubstring(const std::wstring& substring);
    static std::optional<CaptureTarget> GetPrimaryMonitor();
};

} // namespace vr
