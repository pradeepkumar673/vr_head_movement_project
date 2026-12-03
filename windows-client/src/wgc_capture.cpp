#include "vr/wgc_capture.hpp"
#include "vr/logger.hpp"

#include <d3d11_4.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

namespace vr {

struct WgcCapture::Impl {
    winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice winrtDevice{ nullptr };
    winrt::Windows::Graphics::Capture::GraphicsCaptureItem item{ nullptr };
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool framePool{ nullptr };
    winrt::Windows::Graphics::Capture::GraphicsCaptureSession session{ nullptr };
    winrt::event_token frameArrivedToken{};
    winrt::event_token closedToken{};
};

WgcCapture::WgcCapture(std::shared_ptr<FrameRingBuffer> ringBuffer)
    : impl_(std::make_unique<Impl>()), ringBuffer_(std::move(ringBuffer)) {}

WgcCapture::~WgcCapture() {
    Stop();
}

bool WgcCapture::InitD3D11() {
    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    HRESULT hr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        levels,
        ARRAYSIZE(levels),
        D3D11_SDK_VERSION,
        &d3dDevice_,
        nullptr,
        &d3dContext_);
    if (FAILED(hr)) {
        LogError("WgcCapture", "D3D11CreateDevice failed");
        return false;
    }

    Microsoft::WRL::ComPtr<ID3D11Multithread> mt;
    if (SUCCEEDED(d3dDevice_.As(&mt)) && mt) {
        mt->SetMultithreadProtected(TRUE);
    }

    Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice;
    d3dDevice_.As(&dxgiDevice);
    winrt::com_ptr<IInspectable> insp;
    hr = CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.Get(), insp.put());
    if (FAILED(hr)) {
        LogError("WgcCapture", "CreateDirect3D11DeviceFromDXGIDevice failed");
        return false;
    }
    impl_->winrtDevice = insp.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();
    return true;
}

bool WgcCapture::Start(const CaptureTarget& target) {
    Stop();
    currentTarget_ = target;
    targetClosed_.store(false);
    targetMinimized_.store(false);
    framesCaptured_.store(0);

    if (!winrt::Windows::Graphics::Capture::GraphicsCaptureSession::IsSupported()) {
        LogError("WgcCapture", "Windows Graphics Capture is not supported on this OS");
        return false;
    }
    if (!InitD3D11()) return false;

    try {
        auto interop = winrt::get_activation_factory<
            winrt::Windows::Graphics::Capture::GraphicsCaptureItem,
            IGraphicsCaptureItemInterop>();

        HRESULT hr = E_FAIL;
        if (target.kind == CaptureTarget::Kind::Window && target.hwnd) {
            if (!IsWindow(target.hwnd)) {
                LogError("WgcCapture", "Target window handle is invalid");
                return false;
            }
            hr = interop->CreateForWindow(
                target.hwnd,
                winrt::guid_of<winrt::Windows::Graphics::Capture::GraphicsCaptureItem>(),
                winrt::put_abi(impl_->item));
        } else if (target.kind == CaptureTarget::Kind::Monitor && target.hmonitor) {
            hr = interop->CreateForMonitor(
                target.hmonitor,
                winrt::guid_of<winrt::Windows::Graphics::Capture::GraphicsCaptureItem>(),
                winrt::put_abi(impl_->item));
        }
        if (FAILED(hr) || !impl_->item) {
            LogError("WgcCapture", "Failed to create GraphicsCaptureItem");
            return false;
        }

        auto size = impl_->item.Size();
        width_.store(static_cast<uint32_t>(size.Width));
        height_.store(static_cast<uint32_t>(size.Height));

        impl_->closedToken = impl_->item.Closed([this](auto const&, auto const&) {
            LogWarn("WgcCapture", "Target window/monitor closed");
            targetClosed_.store(true);
            running_.store(false);
        });

        impl_->framePool = winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(
            impl_->winrtDevice,
            winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
            2,
            size);

        {
            std::lock_guard<std::mutex> lock(fpsMu_);
            fpsWindowStart_ = std::chrono::steady_clock::now();
            fpsWindowFrames_ = 0;
            lastFps_ = 0.0;
        }

        impl_->frameArrivedToken = impl_->framePool.FrameArrived([this](auto const& sender, auto const&) {
            if (!running_.load()) return;

            if (currentTarget_.kind == CaptureTarget::Kind::Window && currentTarget_.hwnd) {
                if (!IsWindow(currentTarget_.hwnd)) {
                    targetClosed_.store(true);
                    running_.store(false);
                    return;
                }
                bool minimized = IsIconic(currentTarget_.hwnd) != FALSE;
                targetMinimized_.store(minimized);
                if (minimized) return;
            }

            auto frame = sender.TryGetNextFrame();
            if (!frame) return;

            auto contentSize = frame.ContentSize();
            uint32_t cw = static_cast<uint32_t>(contentSize.Width);
            uint32_t ch = static_cast<uint32_t>(contentSize.Height);
            if (cw == 0 || ch == 0) return;

            if (cw != width_.load() || ch != height_.load()) {
                width_.store(cw);
                height_.store(ch);
                impl_->framePool.Recreate(
                    impl_->winrtDevice,
                    winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                    2,
                    contentSize);
            }

            // Access underlying ID3D11Texture2D
            auto surface = frame.Surface();
            auto access = surface.as<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
            Microsoft::WRL::ComPtr<ID3D11Texture2D> srcTex;
            if (SUCCEEDED(access->GetInterface(IID_PPV_ARGS(&srcTex))) && srcTex) {
                D3D11_TEXTURE2D_DESC desc{};
                srcTex->GetDesc(&desc);
                desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                desc.MiscFlags = 0;
                desc.Usage = D3D11_USAGE_DEFAULT;

                Microsoft::WRL::ComPtr<ID3D11Texture2D> copyTex;
                HRESULT texHr = d3dDevice_->CreateTexture2D(&desc, nullptr, &copyTex);
                if (texHr == DXGI_ERROR_DEVICE_REMOVED || texHr == DXGI_ERROR_DEVICE_RESET) {
                    LogWarn("WgcCapture", "D3D11 device reset detected during capture");
                    running_.store(false);
                    return;
                }
                if (SUCCEEDED(texHr) && copyTex) {
                    d3dContext_->CopyResource(copyTex.Get(), srcTex.Get());
                    CapturedFrame out;
                    out.sequence = framesCaptured_.fetch_add(1) + 1;
                    out.timestampUs = std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now().time_since_epoch()).count();
                    out.width = cw;
                    out.height = ch;
                    out.gpuTexture = copyTex;
                    if (ringBuffer_) ringBuffer_->Push(std::move(out));
                }
            }

            std::lock_guard<std::mutex> lock(fpsMu_);
            ++fpsWindowFrames_;
            auto now = std::chrono::steady_clock::now();
            double elapsed = std::chrono::duration<double>(now - fpsWindowStart_).count();
            if (elapsed >= 1.0) {
                lastFps_ = static_cast<double>(fpsWindowFrames_) / elapsed;
                fpsWindowFrames_ = 0;
                fpsWindowStart_ = now;
            }
        });

        impl_->session = impl_->framePool.CreateCaptureSession(impl_->item);
        running_.store(true);
        impl_->session.StartCapture();
        LogInfo("WgcCapture", "Started capture (" + std::to_string(width_.load()) + "x" + std::to_string(height_.load()) + ")");
        return true;
    } catch (const winrt::hresult_error&) {
        LogError("WgcCapture", "WinRT exception starting WGC capture");
        Stop();
        return false;
    }
}

void WgcCapture::Stop() {
    running_.store(false);
    try {
        if (impl_->framePool && impl_->frameArrivedToken) {
            impl_->framePool.FrameArrived(impl_->frameArrivedToken);
            impl_->frameArrivedToken = {};
        }
        if (impl_->item && impl_->closedToken) {
            impl_->item.Closed(impl_->closedToken);
            impl_->closedToken = {};
        }
        if (impl_->session) {
            impl_->session.Close();
            impl_->session = nullptr;
        }
        if (impl_->framePool) {
            impl_->framePool.Close();
            impl_->framePool = nullptr;
        }
        impl_->item = nullptr;
        impl_->winrtDevice = nullptr;
    } catch (...) {}
    if (ringBuffer_) ringBuffer_->Clear();
    d3dContext_.Reset();
    d3dDevice_.Reset();
}

CaptureStats WgcCapture::GetStats() const {
    CaptureStats s;
    s.running = running_.load();
    s.targetClosed = targetClosed_.load();
    s.targetMinimized = targetMinimized_.load();
    s.width = width_.load();
    s.height = height_.load();
    s.framesCaptured = framesCaptured_.load();
    s.framesDropped = ringBuffer_ ? ringBuffer_->DroppedCount() : 0;
    std::lock_guard<std::mutex> lock(fpsMu_);
    s.currentFps = lastFps_;
    return s;
}

} // namespace vr
