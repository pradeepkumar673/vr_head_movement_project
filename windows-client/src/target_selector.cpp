#include "vr/target_selector.hpp"
#include <dwmapi.h>
#include <algorithm>
#include <cwctype>

#pragma comment(lib, "dwmapi.lib")

namespace vr {

namespace {

bool IsWindowCapturable(HWND hwnd) {
    if (!IsWindowVisible(hwnd)) return false;
    if (GetWindowTextLengthW(hwnd) == 0) return false;

    LONG exStyle = GetWindowLongW(hwnd, GWL_EXSTYLE);
    if (exStyle & WS_EX_TOOLWINDOW) return false;

    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) {
        return false;
    }

    RECT rc{};
    if (!GetWindowRect(hwnd, &rc)) return false;
    if ((rc.right - rc.left) <= 0 || (rc.bottom - rc.top) <= 0) return false;
    return true;
}

BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam) {
    auto* out = reinterpret_cast<std::vector<CaptureTarget>*>(lParam);
    if (!IsWindowCapturable(hwnd)) return TRUE;

    int len = GetWindowTextLengthW(hwnd);
    std::wstring title(len + 1, L'\0');
    GetWindowTextW(hwnd, title.data(), len + 1);
    title.resize(len);

    RECT rc{};
    GetClientRect(hwnd, &rc);
    CaptureTarget t;
    t.kind = CaptureTarget::Kind::Window;
    t.hwnd = hwnd;
    t.title = std::move(title);
    t.width = static_cast<uint32_t>(std::max<LONG>(0, rc.right - rc.left));
    t.height = static_cast<uint32_t>(std::max<LONG>(0, rc.bottom - rc.top));
    out->push_back(std::move(t));
    return TRUE;
}

BOOL CALLBACK EnumMonitorsProc(HMONITOR hMon, HDC, LPRECT, LPARAM lParam) {
    auto* out = reinterpret_cast<std::vector<CaptureTarget>*>(lParam);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMon, &mi)) {
        CaptureTarget t;
        t.kind = CaptureTarget::Kind::Monitor;
        t.hmonitor = hMon;
        t.title = mi.szDevice;
        if (mi.dwFlags & MONITORINFOF_PRIMARY) t.title += L" (Primary)";
        t.width = static_cast<uint32_t>(mi.rcMonitor.right - mi.rcMonitor.left);
        t.height = static_cast<uint32_t>(mi.rcMonitor.bottom - mi.rcMonitor.top);
        out->push_back(std::move(t));
    }
    return TRUE;
}

std::wstring ToLower(const std::wstring& s) {
    std::wstring out = s;
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c) { return std::towlower(c); });
    return out;
}

} // namespace

std::vector<CaptureTarget> TargetSelector::EnumerateWindows() {
    std::vector<CaptureTarget> res;
    EnumWindows(EnumWindowsProc, reinterpret_cast<LPARAM>(&res));
    return res;
}

std::vector<CaptureTarget> TargetSelector::EnumerateMonitors() {
    std::vector<CaptureTarget> res;
    EnumDisplayMonitors(nullptr, nullptr, EnumMonitorsProc, reinterpret_cast<LPARAM>(&res));
    return res;
}

std::optional<CaptureTarget> TargetSelector::FindWindowBySubstring(const std::wstring& substring) {
    auto wins = EnumerateWindows();
    std::wstring needle = ToLower(substring);
    for (auto& w : wins) {
        if (ToLower(w.title).find(needle) != std::wstring::npos) {
            return w;
        }
    }
    return std::nullopt;
}

std::optional<CaptureTarget> TargetSelector::GetPrimaryMonitor() {
    POINT pt{ 0, 0 };
    HMONITOR hMon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    if (!hMon) return std::nullopt;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) return std::nullopt;
    CaptureTarget t;
    t.kind = CaptureTarget::Kind::Monitor;
    t.hmonitor = hMon;
    t.title = std::wstring(mi.szDevice) + L" (Primary)";
    t.width = static_cast<uint32_t>(mi.rcMonitor.right - mi.rcMonitor.left);
    t.height = static_cast<uint32_t>(mi.rcMonitor.bottom - mi.rcMonitor.top);
    return t;
}

} // namespace vr
