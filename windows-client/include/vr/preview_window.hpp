#pragma once
#include <windows.h>
#include <cstdint>
#include <string>

namespace vr {

// Lightweight external preview window (never alters the game's single-screen output).
class PreviewWindow {
public:
    PreviewWindow() = default;
    ~PreviewWindow();

    bool Create(uint32_t width, uint32_t height, const std::wstring& title = L"VR Capture Preview");
    void UpdateStatusOverlay(const std::wstring& statusText);
    void PumpMessages();
    bool IsClosed() const { return closed_; }
    void Close();

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    HWND hwnd_ = nullptr;
    bool closed_ = false;
    std::wstring statusText_ = L"Initializing...";
};

} // namespace vr
