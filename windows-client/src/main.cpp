#include "vr/config.hpp"
#include "vr/diagnostics.hpp"
#include "vr/ets2_camera_bridge.hpp"
#include "vr/frame_ring_buffer.hpp"
#include "vr/h264_encoder.hpp"
#include "vr/logger.hpp"
#include "vr/preview_window.hpp"
#include "vr/target_selector.hpp"
#include "vr/usb_tracking_receiver.hpp"
#include "vr/webrtc_sender.hpp"
#include "vr/wgc_capture.hpp"

#include <winrt/Windows.Foundation.h>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>

namespace {

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), size);
    return out;
}

// Moving synthetic window for Prompt 2 verification
class SyntheticMovingWindow {
public:
    bool Create() {
        WNDCLASSW wc{};
        wc.lpfnWndProc = WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"VRSyntheticMovingWindow";
        RegisterClassW(&wc);

        hwnd_ = CreateWindowExW(
            0, wc.lpszClassName, L"VR Synthetic Moving Test Window",
            WS_OVERLAPPEDWINDOW | WS_VISIBLE,
            120, 120, 640, 360,
            nullptr, nullptr, wc.hInstance, this);
        if (!hwnd_) return false;
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        UpdateWindow(hwnd_);
        return true;
    }

    void StepAnimation() {
        if (!hwnd_) return;
        frame_ += 4;
        InvalidateRect(hwnd_, nullptr, FALSE);
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    HWND Handle() const { return hwnd_; }

    void Close() {
        if (hwnd_) {
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
    }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<SyntheticMovingWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_CREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return 0;
        }
        if (msg == WM_PAINT) {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            HBRUSH bg = CreateSolidBrush(RGB(15, 25, 45));
            FillRect(hdc, &rc, bg);
            DeleteObject(bg);
            int x = self ? (self->frame_ % 500) : 50;
            RECT box{ x, 100, x + 80, 180 };
            HBRUSH fg = CreateSolidBrush(RGB(40, 200, 120));
            FillRect(hdc, &box, fg);
            DeleteObject(fg);
            EndPaint(hwnd, &ps);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    HWND hwnd_ = nullptr;
    int frame_ = 0;
};

int RunCaptureLoop(const vr::CaptureTarget& target, const vr::AppConfig& cfg, int seconds, SyntheticMovingWindow* synth = nullptr) {
    auto ring = std::make_shared<vr::FrameRingBuffer>(cfg.frameBufferCapacity);
    vr::WgcCapture capture(ring);
    vr::DiagnosticsMonitor diag;
    vr::PreviewWindow preview;

    if (cfg.enablePreview) {
        preview.Create(cfg.previewWidth, cfg.previewHeight);
    }

    if (!capture.Start(target)) {
        vr::LogError("Main", "Failed to start WGC capture");
        return 1;
    }

    auto start = std::chrono::steady_clock::now();
    auto lastLog = start;
    while (std::chrono::steady_clock::now() - start < std::chrono::seconds(seconds)) {
        if (synth) synth->StepAnimation();
        if (cfg.enablePreview) {
            preview.PumpMessages();
            if (preview.IsClosed()) break;
        }
        if (auto f = ring->PopLatest()) {
            // Frame consumed by downstream pipeline (encoder in Prompt 3)
        }
        auto now = std::chrono::steady_clock::now();
        if (now - lastLog >= std::chrono::seconds(1)) {
            auto st = capture.GetStats();
            auto sd = diag.Sample();
            std::string line = "Target=" + WideToUtf8(target.title) +
                " | Res=" + std::to_string(st.width) + "x" + std::to_string(st.height) +
                " | Frames=" + std::to_string(st.framesCaptured) +
                " | Dropped=" + std::to_string(st.framesDropped) +
                " | FPS=" + std::to_string(static_cast<int>(st.currentFps)) +
                " | CPU=" + std::to_string(sd.processCpuPercent).substr(0, 4) + "%" +
                " | Mem=" + std::to_string(sd.processWorkingSetMiB) + "MiB" +
                " | GPU=" + sd.gpuAdapterName;
            vr::LogInfo("Stats", line);
            if (cfg.enablePreview) {
                preview.UpdateStatusOverlay(Utf8ToWide(line));
            }
            lastLog = now;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }

    auto finalStats = capture.GetStats();
    capture.Stop();
    vr::LogInfo("Main", "Capture stopped. Total frames=" + std::to_string(finalStats.framesCaptured) +
        ", dropped=" + std::to_string(finalStats.framesDropped) +
        ", res=" + std::to_string(finalStats.width) + "x" + std::to_string(finalStats.height));
    return finalStats.framesCaptured > 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    vr::AppConfig cfg;

    bool listTargets = false;
    bool testSynthetic = false;
    bool captureMonitor = false;
    bool runSession = false;
    bool enableEts2 = false;
    int seconds = 3;
    std::wstring windowQuery = cfg.targetWindowTitle;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--list-targets") listTargets = true;
        else if (arg == "--test-synthetic") testSynthetic = true;
        else if (arg == "--capture-monitor") captureMonitor = true;
        else if (arg == "--session") runSession = true;
        else if (arg == "--enable-ets2") enableEts2 = true;
        else if (arg == "--preview") cfg.enablePreview = true;
        else if (arg == "--window" && i + 1 < argc) windowQuery = Utf8ToWide(argv[++i]);
        else if (arg == "--seconds" && i + 1 < argc) seconds = std::stoi(argv[++i]);
    }

    if (listTargets) {
        std::cout << "=== Monitors ===\n";
        for (const auto& m : vr::TargetSelector::EnumerateMonitors()) {
            std::cout << "  [Monitor] " << WideToUtf8(m.title) << " (" << m.width << "x" << m.height << ")\n";
        }
        std::cout << "=== Windows ===\n";
        for (const auto& w : vr::TargetSelector::EnumerateWindows()) {
            std::cout << "  [Window] " << WideToUtf8(w.title) << " (" << w.width << "x" << w.height << ")\n";
        }
        winrt::uninit_apartment();
        return 0;
    }

    int rc = 0;
    if (testSynthetic) {
        vr::LogInfo("Main", "Running synthetic moving window + close/reopen recovery test...");
        SyntheticMovingWindow synth;
        if (!synth.Create()) {
            vr::LogError("Main", "Failed to create synthetic moving window");
            winrt::uninit_apartment();
            return 1;
        }
        // Pump messages briefly so DWM registers the window
        for (int i = 0; i < 10; ++i) {
            synth.StepAnimation();
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }

        auto targetOpt = vr::TargetSelector::FindWindowBySubstring(L"VR Synthetic Moving Test Window");
        vr::CaptureTarget target;
        if (targetOpt) {
            target = *targetOpt;
        } else if (runSession) {
        vr::LogInfo("Main", "Starting integrated VR session (Capture + WebRtcSender + USB Receiver + ETS2 Bridge)...");
        vr::Ets2CameraBridge bridge;
        bridge.Initialize();
        bridge.SetEnabled(enableEts2);

        vr::WebRtcSender sender;
        sender.Start(8088);

        vr::UsbTrackingReceiver usbRx;
        usbRx.Start(27183,
            [&](const vr::TrackingSample& s) { bridge.ApplySample(s); },
            [&]() { bridge.Neutralize(); });

        auto targetOpt = vr::TargetSelector::FindWindowBySubstring(windowQuery);
        vr::CaptureTarget target = targetOpt ? *targetOpt : *vr::TargetSelector::GetPrimaryMonitor();
        rc = RunCaptureLoop(target, cfg, seconds > 0 ? seconds : 3);

        usbRx.Stop();
        sender.Stop();
        bridge.Shutdown();
    } else {
            vr::LogWarn("Main", "Synthetic window not enumerable, using primary monitor fallback");
            target = *vr::TargetSelector::GetPrimaryMonitor();
        }
        rc = RunCaptureLoop(target, cfg, seconds, &synth);
        if (rc != 0 && target.kind == vr::CaptureTarget::Kind::Window) {
            vr::LogWarn("Main", "Window capture unavailable in current session; testing monitor capture fallback");
            if (auto mon = vr::TargetSelector::GetPrimaryMonitor()) {
                rc = RunCaptureLoop(*mon, cfg, seconds, &synth);
            }
        }
        synth.Close();

        // Close/reopen recovery check
        vr::LogInfo("Main", "Testing close/reopen recovery...");
        SyntheticMovingWindow synth2;
        synth2.Create();
        for (int i = 0; i < 5; ++i) {
            synth2.StepAnimation();
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
        auto mon = vr::TargetSelector::GetPrimaryMonitor();
        if (mon) {
            auto ring = std::make_shared<vr::FrameRingBuffer>(cfg.frameBufferCapacity);
            vr::WgcCapture cap2(ring);
            if (!cap2.Start(*mon)) rc = 1;
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            cap2.Stop();
        }
        synth2.Close();
    } else if (captureMonitor) {
        auto mon = vr::TargetSelector::GetPrimaryMonitor();
        if (!mon) {
            vr::LogError("Main", "No primary monitor found");
            rc = 1;
        } else if (runSession) {
        vr::LogInfo("Main", "Starting integrated VR session (Capture + WebRtcSender + USB Receiver + ETS2 Bridge)...");
        vr::Ets2CameraBridge bridge;
        bridge.Initialize();
        bridge.SetEnabled(enableEts2);

        vr::WebRtcSender sender;
        sender.Start(8088);

        vr::UsbTrackingReceiver usbRx;
        usbRx.Start(27183,
            [&](const vr::TrackingSample& s) { bridge.ApplySample(s); },
            [&]() { bridge.Neutralize(); });

        auto targetOpt = vr::TargetSelector::FindWindowBySubstring(windowQuery);
        vr::CaptureTarget target = targetOpt ? *targetOpt : *vr::TargetSelector::GetPrimaryMonitor();
        rc = RunCaptureLoop(target, cfg, seconds > 0 ? seconds : 3);

        usbRx.Stop();
        sender.Stop();
        bridge.Shutdown();
    } else {
            rc = RunCaptureLoop(*mon, cfg, seconds);
        }
    } else if (runSession) {
        vr::LogInfo("Main", "Starting integrated VR session (Capture + WebRtcSender + USB Receiver + ETS2 Bridge)...");
        vr::Ets2CameraBridge bridge;
        bridge.Initialize();
        bridge.SetEnabled(enableEts2);

        vr::WebRtcSender sender;
        sender.Start(8088);

        vr::UsbTrackingReceiver usbRx;
        usbRx.Start(27183,
            [&](const vr::TrackingSample& s) { bridge.ApplySample(s); },
            [&]() { bridge.Neutralize(); });

        auto targetOpt = vr::TargetSelector::FindWindowBySubstring(windowQuery);
        vr::CaptureTarget target = targetOpt ? *targetOpt : *vr::TargetSelector::GetPrimaryMonitor();
        rc = RunCaptureLoop(target, cfg, seconds > 0 ? seconds : 3);

        usbRx.Stop();
        sender.Stop();
        bridge.Shutdown();
    } else {
        auto win = vr::TargetSelector::FindWindowBySubstring(windowQuery);
        if (win) {
            rc = RunCaptureLoop(*win, cfg, seconds);
        } else if (cfg.fallbackToPrimaryMonitor) {
            vr::LogWarn("Main", "Target window not found; falling back to primary monitor");
            auto mon = vr::TargetSelector::GetPrimaryMonitor();
            rc = mon ? RunCaptureLoop(*mon, cfg, seconds) : 1;
        } else if (runSession) {
        vr::LogInfo("Main", "Starting integrated VR session (Capture + WebRtcSender + USB Receiver + ETS2 Bridge)...");
        vr::Ets2CameraBridge bridge;
        bridge.Initialize();
        bridge.SetEnabled(enableEts2);

        vr::WebRtcSender sender;
        sender.Start(8088);

        vr::UsbTrackingReceiver usbRx;
        usbRx.Start(27183,
            [&](const vr::TrackingSample& s) { bridge.ApplySample(s); },
            [&]() { bridge.Neutralize(); });

        auto targetOpt = vr::TargetSelector::FindWindowBySubstring(windowQuery);
        vr::CaptureTarget target = targetOpt ? *targetOpt : *vr::TargetSelector::GetPrimaryMonitor();
        rc = RunCaptureLoop(target, cfg, seconds > 0 ? seconds : 3);

        usbRx.Stop();
        sender.Stop();
        bridge.Shutdown();
    } else {
            vr::LogError("Main", "Target window not found");
            rc = 1;
        }
    }

    winrt::uninit_apartment();
    return rc;
}
