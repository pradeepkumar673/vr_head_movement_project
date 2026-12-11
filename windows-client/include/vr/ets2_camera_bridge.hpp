#pragma once
#include "vr/usb_tracking_receiver.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>

namespace vr {

struct Ets2BridgeConfig {
    bool enabled = false; // Requires deliberate enable
    bool invertYaw = false;
    bool invertPitch = false;
    bool invertRoll = false;
    float yawScale = 1.0f;
    float pitchScale = 1.0f;
    float rollScale = 1.0f;
    float maxYawDeg = 160.0f;
    float maxPitchDeg = 85.0f;
    float maxRollDeg = 45.0f;
    int64_t staleTimeoutMs = 300;
};

struct Ets2CameraPose {
    float yawRad = 0.0f;
    float pitchRad = 0.0f;
    float rollRad = 0.0f;
    uint32_t dataId = 0;
};

// FreeTrack / OpenTrack-compatible shared memory camera bridge ("FT_SharedMem").
// Supports 3-DoF rotation (yaw, pitch, roll); 3-DoF translation (X/Y/Z) remains 0.
class Ets2CameraBridge {
public:
    Ets2CameraBridge() = default;
    ~Ets2CameraBridge();

    bool Initialize();
    void Shutdown();

    void SetConfig(const Ets2BridgeConfig& cfg);
    void SetEnabled(bool enabled);
    bool IsEnabled() const { return enabled_.load(); }

    void ApplySample(const TrackingSample& sample);
    void Neutralize();
    // Neutralizes FT_SharedMem if active pose is non-zero and no fresh sample arrived within staleTimeoutMs.
    bool NeutralizeIfStale();

    Ets2CameraPose LastPose() const;

private:
    void WriteSharedMemory(float yawRad, float pitchRad, float rollRad, uint32_t dataId);
    void SyncTrackIrHandshakeLocked();

    void* hMapFile_ = nullptr;
    void* hMutex_ = nullptr;
    void* mappedView_ = nullptr;
    std::atomic<bool> enabled_{ false };
    std::atomic<uint32_t> dataId_{ 0 };

    mutable std::mutex mu_;
    Ets2BridgeConfig cfg_{};
    Ets2CameraPose lastPose_{};
    std::chrono::steady_clock::time_point lastSampleTime_{};
    bool hasActivePose_ = false;
    int32_t negotiatedGameId_ = 0;
};

} // namespace vr
