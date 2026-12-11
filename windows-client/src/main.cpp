#include "vr/config.hpp"
#include "vr/diagnostics.hpp"
#include "vr/ets2_camera_bridge.hpp"
#include "vr/frame_readback.hpp"
#include "vr/frame_ring_buffer.hpp"
#include "vr/h264_encoder.hpp"
#include "vr/logger.hpp"
#include "vr/preview_window.hpp"
#include "vr/target_selector.hpp"
#include "vr/usb_tracking_receiver.hpp"
#include "vr/webrtc_sender.hpp"
#include "vr/wgc_capture.hpp"

#include <winrt/Windows.Foundation.h>
#include <atomic>
#include <chrono>
#include <conio.h>
#include <iostream>
#include <string>
#include <thread>

namespace {

std::atomic<bool> g_stopRequested{ false };

BOOL WINAPI ConsoleCtrlHandler(DWORD ctrlType) {
    if (ctrlType == CTRL_C_EVENT || ctrlType == CTRL_BREAK_EVENT || ctrlType == CTRL_CLOSE_EVENT) {
        g_stopRequested.store(true);
        return TRUE;
    }
    return FALSE;
}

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

void HandleConsoleOpticsHotkeys(vr::WebRtcSender* sender) {
    if (!sender) return;
    while (_kbhit()) {
        int ch = _getch();
        if (ch == 0 || ch == 224) {
            int ext = _kbhit() ? _getch() : 0;
            if (ext == 75) ch = '[';      // Left arrow -> IPD -
            else if (ext == 77) ch = ']'; // Right arrow -> IPD +
            else if (ext == 72) ch = '='; // Up arrow -> Zoom +
            else if (ext == 80) ch = '-'; // Down arrow -> Zoom -
            else continue;
        }
        bool handled = true;
        vr::RemoteOpticsState updated;
        switch (ch) {
            case '[':
                updated = sender->UpdateOptics([](vr::RemoteOpticsState& st) { st.ipdOffsetPx -= 8; });
                break;
            case ']':
                updated = sender->UpdateOptics([](vr::RemoteOpticsState& st) { st.ipdOffsetPx += 8; });
                break;
            case '-':
            case '_':
                updated = sender->UpdateOptics([](vr::RemoteOpticsState& st) { st.scale -= 0.10f; });
                break;
            case '=':
            case '+':
                updated = sender->UpdateOptics([](vr::RemoteOpticsState& st) { st.scale += 0.10f; });
                break;
            case '1':
                updated = sender->UpdateOptics([](vr::RemoteOpticsState& st) { st.k1 -= 0.02f; });
                break;
            case '2':
                updated = sender->UpdateOptics([](vr::RemoteOpticsState& st) { st.k1 += 0.02f; });
                break;
            case 'v':
            case 'V':
                updated = sender->UpdateOptics([](vr::RemoteOpticsState& st) { st.brightness -= 0.05f; });
                break;
            case 'b':
            case 'B':
                updated = sender->UpdateOptics([](vr::RemoteOpticsState& st) { st.brightness += 0.05f; });
                break;
            case 'g':
            case 'G':
                updated = sender->UpdateOptics([](vr::RemoteOpticsState& st) { st.showTestGrid = !st.showTestGrid; });
                break;
            case 'r':
            case 'R':
                updated = sender->UpdateOptics([](vr::RemoteOpticsState& st) { st.recenterSeq += 1; });
                break;
            default:
                handled = false;
                break;
        }
        if (handled) {
            vr::LogInfo("Optics", "IPD=" + std::to_string(updated.ipdOffsetPx) +
                "px | Scale=" + std::to_string(updated.scale).substr(0, 4) +
                " | k1=" + std::to_string(updated.k1).substr(0, 4) +
                " | Bright=" + std::to_string(updated.brightness).substr(0, 4) +
                " | Grid=" + (updated.showTestGrid ? "ON" : "OFF") +
                " | RecenterSeq=" + std::to_string(updated.recenterSeq));
        }
    }
}

int RunCaptureLoop(const vr::CaptureTarget& target,
                   const vr::AppConfig& cfg,
                   int seconds, // <= 0 means run until Ctrl+C / target close / preview close
                   vr::H264Encoder* encoder = nullptr,
                   vr::WebRtcSender* sender = nullptr,
                   SyntheticMovingWindow* synth = nullptr,
                   vr::Ets2CameraBridge* bridge = nullptr) {
    auto ring = std::make_shared<vr::FrameRingBuffer>(cfg.frameBufferCapacity);
    vr::WgcCapture capture(ring);
    vr::FrameReadback readback;
    vr::CpuBgraFrame cpuFrame;
    vr::DiagnosticsMonitor diag;
    vr::PreviewWindow preview;

    if (cfg.enablePreview && !preview.Create(cfg.previewWidth, cfg.previewHeight)) {
        vr::LogWarn("Main", "Failed to create external preview window");
    }

    if (!capture.Start(target)) {
        vr::LogError("Main", "Failed to start WGC capture");
        return 1;
    }

    bool encoderInitialized = false;
    uint32_t encW = 0, encH = 0;
    uint64_t framesEncoded = 0;
    uint64_t framesSentOk = 0;
    uint64_t framesSendFailedOrSkipped = 0;
    auto start = std::chrono::steady_clock::now();
    auto lastLog = start;

    while (!g_stopRequested.load()) {
        if (seconds > 0 && (std::chrono::steady_clock::now() - start >= std::chrono::seconds(seconds))) {
            break;
        }
        if (capture.IsTargetClosed()) {
            vr::LogWarn("Main", "Capture target closed; stopping loop safely");
            break;
        }
        if (synth) synth->StepAnimation();
        if (bridge) bridge->NeutralizeIfStale();
        HandleConsoleOpticsHotkeys(sender);
        if (cfg.enablePreview) {
            preview.PumpMessages();
            if (preview.IsClosed()) break;
        }

        if (auto f = ring->PopLatest()) {
            if (encoder && sender && f->gpuTexture) {
                if (readback.ReadbackBGRA(capture.Device(), capture.Context(), f->gpuTexture.Get(), cpuFrame)) {
                    if (!encoderInitialized || encW != cpuFrame.width || encH != cpuFrame.height) {
                        vr::EncoderConfig ecfg{};
                        ecfg.width = cpuFrame.width;
                        ecfg.height = cpuFrame.height;
                        ecfg.fps = cfg.targetFps;
                        ecfg.bitrateBps = 8'000'000;
                        ecfg.preferHardware = true;
                        if (!encoder->Initialize(ecfg)) {
                            vr::LogError("Main", "H264Encoder initialization failed for " +
                                std::to_string(cpuFrame.width) + "x" + std::to_string(cpuFrame.height));
                            capture.Stop();
                            return 1;
                        }
                        encoderInitialized = true;
                        encW = cpuFrame.width;
                        encH = cpuFrame.height;
                    }
                    if (sender->ConsumeKeyframeRequest()) {
                        encoder->RequestKeyFrame();
                    }
                    vr::EncodedPacket pkt;
                    if (encoder->EncodeBGRA(cpuFrame.bgra.data(), cpuFrame.strideBytes, f->timestampUs, pkt)) {
                        if (!pkt.annexBData.empty()) {
                            ++framesEncoded;
                            if (sender->SendH264Packet(pkt)) {
                                ++framesSentOk;
                            } else {
                                ++framesSendFailedOrSkipped;
                                auto ss = sender->GetStats();
                                if (ss.state == vr::StreamConnectionState::Connected) {
                                    vr::LogWarn("Main", "SendH264Packet failed while WebRTC connected (dropped=" +
                                        std::to_string(ss.droppedFrames) + ")");
                                }
                            }
                        }
                    } else {
                        vr::LogWarn("Main", "H264Encoder::EncodeBGRA failed on frame " + std::to_string(f->sequence));
                    }
                }
            }
        }

        auto now = std::chrono::steady_clock::now();
        if (now - lastLog >= std::chrono::seconds(1)) {
            auto st = capture.GetStats();
            auto sd = diag.Sample();
            std::string line = "Target=" + WideToUtf8(target.title) +
                " | Res=" + std::to_string(st.width) + "x" + std::to_string(st.height) +
                " | CapFrames=" + std::to_string(st.framesCaptured) +
                " | CapDrops=" + std::to_string(st.framesDropped) +
                " | FPS=" + std::to_string(static_cast<int>(st.currentFps)) +
                " | CPU=" + std::to_string(sd.processCpuPercent).substr(0, 4) + "%" +
                " | Mem=" + std::to_string(sd.processWorkingSetMiB) + "MiB";
            if (sender) {
                auto ss = sender->GetStats();
                line += " | Encoded=" + std::to_string(framesEncoded) +
                        " | Sent=" + std::to_string(framesSentOk) +
                        " | NotOpen/SendDrop=" + std::to_string(framesSendFailedOrSkipped) +
                        " (TrackDrops=" + std::to_string(ss.droppedFrames) + ")" +
                        " | StreamState=" + std::string(vr::StreamStateToString(ss.state)) +
                        " | Peer=" + (ss.peerIp.empty() ? "None" : ss.peerIp);
            }
            vr::LogInfo("Stats", line);
            if (cfg.enablePreview) {
                preview.UpdateStatusOverlay(Utf8ToWide(line));
            }
            lastLog = now;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }

    auto finalStats = capture.GetStats();
    capture.Stop();
    readback.Reset();
    if (encoder && encoderInitialized) {
        encoder->Shutdown();
    }
    vr::LogInfo("Main", "Capture stopped. Total frames=" + std::to_string(finalStats.framesCaptured) +
        ", dropped=" + std::to_string(finalStats.framesDropped) +
        ", res=" + std::to_string(finalStats.width) + "x" + std::to_string(finalStats.height));
    return finalStats.framesCaptured > 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    vr::AppConfig cfg;

    bool listTargets = false;
    bool testSynthetic = false;
    bool captureMonitor = false;
    bool runSession = false;
    bool enableEts2 = false;
    int seconds = -1; // -1 = unspecified
    uint16_t sigPort = 8088;
    std::string bindIp = "0.0.0.0";
    std::string pairingToken;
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
        else if (arg == "--seconds" && i + 1 < argc) {
            try { seconds = std::stoi(argv[++i]); } catch (...) { vr::LogError("Main", "Invalid --seconds"); return 1; }
        } else if (arg == "--port" && i + 1 < argc) {
            try { sigPort = static_cast<uint16_t>(std::stoi(argv[++i])); } catch (...) { vr::LogError("Main", "Invalid --port"); return 1; }
        }
        else if (arg == "--bind-ip" && i + 1 < argc) bindIp = argv[++i];
        else if (arg == "--token" && i + 1 < argc) pairingToken = argv[++i];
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
        int testSecs = (seconds > 0) ? seconds : 2;
        vr::LogInfo("Main", "Running synthetic moving window + close/reopen recovery test...");
        SyntheticMovingWindow synth;
        if (!synth.Create()) {
            vr::LogError("Main", "Failed to create synthetic moving window");
            winrt::uninit_apartment();
            return 1;
        }
        for (int i = 0; i < 10; ++i) {
            synth.StepAnimation();
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }

        auto targetOpt = vr::TargetSelector::FindWindowBySubstring(L"VR Synthetic Moving Test Window");
        vr::CaptureTarget target;
        if (targetOpt) {
            target = *targetOpt;
        } else {
            vr::LogWarn("Main", "Synthetic window not enumerable, using primary monitor fallback");
            auto mon = vr::TargetSelector::GetPrimaryMonitor();
            if (!mon) { synth.Close(); winrt::uninit_apartment(); return 1; }
            target = *mon;
        }
        rc = RunCaptureLoop(target, cfg, testSecs, nullptr, nullptr, &synth);
        if (rc != 0 && target.kind == vr::CaptureTarget::Kind::Window) {
            vr::LogWarn("Main", "Window capture unavailable in current session; testing monitor capture fallback");
            if (auto mon = vr::TargetSelector::GetPrimaryMonitor()) {
                rc = RunCaptureLoop(*mon, cfg, testSecs, nullptr, nullptr, &synth);
            }
        }
        synth.Close();
    } else if (captureMonitor) {
        int capSecs = (seconds > 0) ? seconds : 3;
        auto mon = vr::TargetSelector::GetPrimaryMonitor();
        if (!mon) {
            vr::LogError("Main", "No primary monitor found");
            rc = 1;
        } else {
            rc = RunCaptureLoop(*mon, cfg, capSecs);
        }
    } else if (runSession) {
        vr::LogInfo("Main", "Starting interactive WebRTC VR session (Ctrl+C to stop)...");
        vr::LogInfo("Main", "PC Live VR Controls: [ / ] or Left/Right = IPD (-/+8px) | - / = or Down/Up = Zoom | 1 / 2 = Distortion k1 | V / B = Brightness | G = Test Grid | R = Recenter");
        vr::Ets2CameraBridge bridge;
        if (!bridge.Initialize()) {
            vr::LogError("Main", "ETS2 camera bridge initialization failed");
            winrt::uninit_apartment();
            return 1;
        }
        vr::Ets2BridgeConfig etsCfg;
        etsCfg.enabled = enableEts2;
        etsCfg.invertYaw = true;   // Headset +yaw turns right; FreeTrack +yaw turns left
        etsCfg.invertPitch = true; // Headset +pitch looks up; FreeTrack -pitch looks up
        bridge.SetConfig(etsCfg);

        vr::WebRtcSender sender;
        if (!sender.Start(sigPort, bindIp, pairingToken)) {
            vr::LogError("Main", "WebRTC signaling server startup failed");
            bridge.Shutdown();
            winrt::uninit_apartment();
            return 1;
        }

        vr::UsbTrackingReceiver usbRx;
        if (!usbRx.Start(27183,
                [&](const vr::TrackingSample& s) { bridge.ApplySample(s); },
                [&]() { bridge.Neutralize(); })) {
            vr::LogError("Main", "USB tracking receiver startup failed");
            sender.Stop();
            bridge.Shutdown();
            winrt::uninit_apartment();
            return 1;
        }

        auto targetOpt = vr::TargetSelector::FindWindowBySubstring(windowQuery);
        std::optional<vr::CaptureTarget> target = targetOpt ? targetOpt : vr::TargetSelector::GetPrimaryMonitor();
        if (!target) {
            vr::LogError("Main", "No capture target or primary monitor found");
            rc = 1;
        } else {
            vr::H264Encoder encoder;
            // seconds <= 0 runs interactively until user stops
            rc = RunCaptureLoop(*target, cfg, seconds, &encoder, &sender, nullptr, &bridge);
        }

        usbRx.Stop();
        sender.Stop();
        bridge.Shutdown();
    } else {
        int capSecs = (seconds > 0) ? seconds : 3;
        auto win = vr::TargetSelector::FindWindowBySubstring(windowQuery);
        if (win) {
            rc = RunCaptureLoop(*win, cfg, capSecs);
        } else if (cfg.fallbackToPrimaryMonitor) {
            vr::LogWarn("Main", "Target window not found; falling back to primary monitor");
            auto mon = vr::TargetSelector::GetPrimaryMonitor();
            rc = mon ? RunCaptureLoop(*mon, cfg, capSecs) : 1;
        } else {
            vr::LogError("Main", "Target window not found");
            rc = 1;
        }
    }

    winrt::uninit_apartment();
    return rc;
}
