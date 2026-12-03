#pragma once
#include "vr/target_selector.hpp"
#include "vr/frame_ring_buffer.hpp"
#include <d3d11.h>
#include <wrl/client.h>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>

namespace vr {

struct CaptureStats {
    bool running = false;
    bool targetClosed = false;
    bool targetMinimized = false;
    uint32_t width = 0;
    uint32_t height = 0;
    uint64_t framesCaptured = 0;
    uint64_t framesDropped = 0;
    double currentFps = 0.0;
};

class WgcCapture {
public:
    explicit WgcCapture(std::shared_ptr<FrameRingBuffer> ringBuffer);
    ~WgcCapture();

    bool Start(const CaptureTarget& target);
    void Stop();

    bool IsRunning() const { return running_.load(); }
    bool IsTargetClosed() const { return targetClosed_.load(); }
    CaptureStats GetStats() const;

    ID3D11Device* Device() const { return d3dDevice_.Get(); }
    ID3D11DeviceContext* Context() const { return d3dContext_.Get(); }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::shared_ptr<FrameRingBuffer> ringBuffer_;
    Microsoft::WRL::ComPtr<ID3D11Device> d3dDevice_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> d3dContext_;
    std::atomic<bool> running_{ false };
    std::atomic<bool> targetClosed_{ false };
    std::atomic<bool> targetMinimized_{ false };
    std::atomic<uint32_t> width_{ 0 };
    std::atomic<uint32_t> height_{ 0 };
    std::atomic<uint64_t> framesCaptured_{ 0 };

    mutable std::mutex fpsMu_;
    std::chrono::steady_clock::time_point fpsWindowStart_;
    uint64_t fpsWindowFrames_ = 0;
    double lastFps_ = 0.0;
    CaptureTarget currentTarget_{};

    bool InitD3D11();
};

} // namespace vr
