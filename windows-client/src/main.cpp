#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <wrl/client.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include <atomic>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), size, nullptr, nullptr);
    return out;
}

void ProbeNvenc() {
    std::cout << "\n[NVENC Probe]\n";
    HMODULE nvenc = LoadLibraryW(L"nvEncodeAPI64.dll");
    if (!nvenc) {
        std::cout << "  nvEncodeAPI64.dll: NOT FOUND (err=" << GetLastError() << ")\n";
        return;
    }
    std::cout << "  nvEncodeAPI64.dll: LOADED\n";

    using NvEncodeAPIGetMaxSupportedVersion_t = uint32_t(__stdcall*)(uint32_t*);
    auto getMaxVer = reinterpret_cast<NvEncodeAPIGetMaxSupportedVersion_t>(
        GetProcAddress(nvenc, "NvEncodeAPIGetMaxSupportedVersion"));
    if (getMaxVer) {
        uint32_t ver = 0;
        uint32_t status = getMaxVer(&ver);
        if (status == 0) {
            uint32_t major = ver >> 4;
            uint32_t minor = ver & 0xF;
            std::cout << "  NvEncodeAPIGetMaxSupportedVersion: " << major << "." << minor << " (raw=0x" << std::hex << ver << std::dec << ")\n";
        } else {
            std::cout << "  NvEncodeAPIGetMaxSupportedVersion failed: status=" << status << "\n";
        }
    } else {
        std::cout << "  NvEncodeAPIGetMaxSupportedVersion export not found\n";
    }

    auto createInst = GetProcAddress(nvenc, "NvEncodeAPICreateInstance");
    std::cout << "  NvEncodeAPICreateInstance export: " << (createInst ? "FOUND" : "NOT FOUND") << "\n";
    FreeLibrary(nvenc);
}

void ProbeMediaFoundationH264() {
    std::cout << "\n[Media Foundation H.264 Encoder Probe]\n";
    HRESULT hr = MFStartup(MF_VERSION);
    if (FAILED(hr)) {
        std::cout << "  MFStartup failed: 0x" << std::hex << hr << std::dec << "\n";
        return;
    }

    MFT_REGISTER_TYPE_INFO outputType = { MFMediaType_Video, MFVideoFormat_H264 };
    IMFActivate** activates = nullptr;
    UINT32 count = 0;

    hr = MFTEnumEx(
        MFT_CATEGORY_VIDEO_ENCODER,
        MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER,
        nullptr,
        &outputType,
        &activates,
        &count);

    if (SUCCEEDED(hr)) {
        std::cout << "  Hardware H.264 MFTs found: " << count << "\n";
        for (UINT32 i = 0; i < count; ++i) {
            WCHAR* name = nullptr;
            UINT32 len = 0;
            if (SUCCEEDED(activates[i]->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute, &name, &len))) {
                std::cout << "    [" << i << "] " << WideToUtf8(name) << "\n";
                CoTaskMemFree(name);
            }
            activates[i]->Release();
        }
        CoTaskMemFree(activates);
    } else {
        std::cout << "  MFTEnumEx (hardware) failed: 0x" << std::hex << hr << std::dec << "\n";
    }

    activates = nullptr;
    count = 0;
    hr = MFTEnumEx(
        MFT_CATEGORY_VIDEO_ENCODER,
        MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_ASYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER,
        nullptr,
        &outputType,
        &activates,
        &count);
    if (SUCCEEDED(hr)) {
        std::cout << "  Software/Sync/Async H.264 MFTs found: " << count << "\n";
        for (UINT32 i = 0; i < count; ++i) {
            WCHAR* name = nullptr;
            UINT32 len = 0;
            if (SUCCEEDED(activates[i]->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute, &name, &len))) {
                std::cout << "    [" << i << "] " << WideToUtf8(name) << "\n";
                CoTaskMemFree(name);
            }
            activates[i]->Release();
        }
        CoTaskMemFree(activates);
    }

    MFShutdown();
}

void ProbeDxgiAndDesktopDuplication() {
    std::cout << "\n[DXGI & Desktop Duplication Probe]\n";
    ComPtr<IDXGIFactory1> factory;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    if (FAILED(hr)) {
        std::cout << "  CreateDXGIFactory1 failed: 0x" << std::hex << hr << std::dec << "\n";
        return;
    }

    for (UINT a = 0;; ++a) {
        ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(a, &adapter) == DXGI_ERROR_NOT_FOUND) break;

        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        std::cout << "  Adapter[" << a << "]: " << WideToUtf8(desc.Description)
                  << " (VRAM=" << (desc.DedicatedVideoMemory / (1024 * 1024)) << " MiB)\n";

        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> ctx;
        D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
        hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0,
                               D3D11_SDK_VERSION, &device, &fl, &ctx);
        if (FAILED(hr)) continue;

        for (UINT o = 0;; ++o) {
            ComPtr<IDXGIOutput> output;
            if (adapter->EnumOutputs(o, &output) == DXGI_ERROR_NOT_FOUND) break;

            DXGI_OUTPUT_DESC odesc{};
            output->GetDesc(&odesc);
            std::cout << "    Output[" << o << "]: " << WideToUtf8(odesc.DeviceName)
                      << " (" << (odesc.DesktopCoordinates.right - odesc.DesktopCoordinates.left)
                      << "x" << (odesc.DesktopCoordinates.bottom - odesc.DesktopCoordinates.top) << ")\n";

            ComPtr<IDXGIOutput1> output1;
            if (SUCCEEDED(output.As(&output1))) {
                ComPtr<IDXGIOutputDuplication> dup;
                hr = output1->DuplicateOutput(device.Get(), &dup);
                if (SUCCEEDED(hr)) {
                    std::cout << "      DuplicateOutput: SUPPORTED\n";
                } else {
                    std::cout << "      DuplicateOutput failed: 0x" << std::hex << hr << std::dec << "\n";
                }
            }
        }
    }
}

LRESULT CALLBACK TestWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        HBRUSH br = CreateSolidBrush(RGB(25, 110, 200));
        FillRect(hdc, &rc, br);
        DeleteObject(br);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void ProbeWgcCaptureProof() {
    std::cout << "\n[Windows Graphics Capture (WGC) Live Window Proof]\n";
    try {
        bool supported = winrt::Windows::Graphics::Capture::GraphicsCaptureSession::IsSupported();
        std::cout << "  GraphicsCaptureSession::IsSupported(): " << (supported ? "TRUE" : "FALSE") << "\n";
        if (!supported) return;

        // Create a small test window
        WNDCLASSW wc{};
        wc.lpfnWndProc = TestWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"VRProbeTestWindow";
        RegisterClassW(&wc);

        HWND hwnd = CreateWindowExW(
            0, wc.lpszClassName, L"VR Probe Test Window",
            WS_OVERLAPPEDWINDOW | WS_VISIBLE,
            100, 100, 640, 360,
            nullptr, nullptr, wc.hInstance, nullptr);
        if (!hwnd) {
            std::cout << "  CreateWindowExW failed: " << GetLastError() << "\n";
            return;
        }
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow(hwnd);
        {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }

        // Create D3D11 device with BGRA support for WGC
        ComPtr<ID3D11Device> d3dDevice;
        ComPtr<ID3D11DeviceContext> d3dCtx;
        HRESULT hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
            D3D11_SDK_VERSION, &d3dDevice, nullptr, &d3dCtx);
        if (FAILED(hr)) {
            std::cout << "  D3D11CreateDevice failed: 0x" << std::hex << hr << std::dec << "\n";
            DestroyWindow(hwnd);
            return;
        }

        ComPtr<IDXGIDevice> dxgiDevice;
        d3dDevice.As(&dxgiDevice);
        winrt::com_ptr<IInspectable> inspectableDevice;
        hr = CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.Get(), inspectableDevice.put());
        if (FAILED(hr)) {
            std::cout << "  CreateDirect3D11DeviceFromDXGIDevice failed: 0x" << std::hex << hr << std::dec << "\n";
            DestroyWindow(hwnd);
            return;
        }
        auto winrtDevice = inspectableDevice.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();

        auto interop = winrt::get_activation_factory<
            winrt::Windows::Graphics::Capture::GraphicsCaptureItem,
            IGraphicsCaptureItemInterop>();
        winrt::Windows::Graphics::Capture::GraphicsCaptureItem item{ nullptr };
        hr = interop->CreateForWindow(
            hwnd,
            winrt::guid_of<winrt::Windows::Graphics::Capture::GraphicsCaptureItem>(),
            winrt::put_abi(item));
        if (FAILED(hr) || !item) {
            std::cout << "  CreateForWindow(testHwnd) failed: 0x" << std::hex << hr << std::dec << "\n";
            HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
            hr = interop->CreateForMonitor(
                mon,
                winrt::guid_of<winrt::Windows::Graphics::Capture::GraphicsCaptureItem>(),
                winrt::put_abi(item));
            if (FAILED(hr) || !item) {
                std::cout << "  CreateForMonitor failed: 0x" << std::hex << hr << std::dec << "\n";
                DestroyWindow(hwnd);
                return;
            }
            std::cout << "  CreateForMonitor fallback succeeded!\n";
        }

        auto size = item.Size();
        std::cout << "  Captured item size: " << size.Width << "x" << size.Height << "\n";

        auto pool = winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(
            winrtDevice,
            winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
            2,
            size);

        std::atomic<int> frameCount{ 0 };
        int capturedW = 0, capturedH = 0;
        pool.FrameArrived([&](auto const& sender, auto const&) {
            if (auto frame = sender.TryGetNextFrame()) {
                auto contentSize = frame.ContentSize();
                capturedW = contentSize.Width;
                capturedH = contentSize.Height;
                frameCount.fetch_add(1);
            }
        });

        auto session = pool.CreateCaptureSession(item);
        session.StartCapture();

        auto start = std::chrono::steady_clock::now();
        while (frameCount.load() < 2) {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (std::chrono::steady_clock::now() - start > std::chrono::seconds(3)) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        session.Close();
        pool.Close();
        DestroyWindow(hwnd);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);

        std::cout << "  WGC frames captured: " << frameCount.load()
                  << " (content=" << capturedW << "x" << capturedH
                  << ", monitor untouched)\n";
    } catch (const winrt::hresult_error& ex) {
        std::cout << "  WGC WinRT error: 0x" << std::hex << ex.code() << std::dec
                  << " (" << WideToUtf8(ex.message().c_str()) << ")\n";
    }
}

} // namespace

int main() {
    std::cout << "=== DIY Smartphone PC VR - Step 1 Feasibility Probe ===\n";
    winrt::init_apartment(winrt::apartment_type::multi_threaded);

    ProbeDxgiAndDesktopDuplication();
    ProbeWgcCaptureProof();
    ProbeNvenc();
    ProbeMediaFoundationH264();

    winrt::uninit_apartment();
    std::cout << "\nProbe completed.\n";
    return 0;
}
