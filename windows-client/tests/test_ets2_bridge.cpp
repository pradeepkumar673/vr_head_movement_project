#include "vr/ets2_camera_bridge.hpp"
#include <windows.h>
#include <cmath>
#include <iostream>
#include <limits>
#include <thread>

#define CHECK(cond) do { if (!(cond)) { std::cerr << "CHECK FAILED: " #cond " at line " << __LINE__ << "\n"; return 1; } } while(0)

#pragma pack(push, 1)
struct InspectFTData {
    int32_t dataID;
    int32_t camWidth;
    int32_t camHeight;
    float yaw;
    float pitch;
    float roll;
    float x;
    float y;
    float z;
};
#pragma pack(pop)

int main() {
    vr::Ets2CameraBridge bridge;
    CHECK(bridge.Initialize());

    // Deliberate enable required: disabled bridge ignores samples
    vr::TrackingSample s;
    s.sequence = 1;
    s.timestampUs = 1000;
    s.yawDeg = 45.0f;
    s.pitchDeg = 10.0f;
    s.rollDeg = -5.0f;
    bridge.ApplySample(s);
    CHECK(bridge.LastPose().yawRad == 0.0f);

    // Enable with sensitivity scaling, axis inversion, max-angle clamping, and short stale timeout
    vr::Ets2BridgeConfig cfg;
    cfg.enabled = true;
    cfg.invertPitch = true;
    cfg.yawScale = 2.0f;
    cfg.pitchScale = 1.5f;
    cfg.rollScale = 2.0f;
    cfg.staleTimeoutMs = 60;
    bridge.SetConfig(cfg);
    bridge.ApplySample(s);
    auto pose = bridge.LastPose();
    // yaw: 45*2 = 90 deg; pitch: -(10*1.5) = -15 deg; roll: -5*2 = -10 deg
    CHECK(std::fabs(pose.yawRad - (90.0f * 3.14159265f / 180.0f)) < 1e-4f);
    CHECK(std::fabs(pose.pitchRad - (-15.0f * 3.14159265f / 180.0f)) < 1e-4f);
    CHECK(std::fabs(pose.rollRad - (-10.0f * 3.14159265f / 180.0f)) < 1e-4f);

    // Verify FT_SharedMem contents directly (3-DoF rotation written, translation fixed at 0)
    HANDLE hMap = OpenFileMappingW(FILE_MAP_READ, FALSE, L"FT_SharedMem");
    CHECK(hMap != nullptr);
    auto* mem = static_cast<const InspectFTData*>(MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, sizeof(InspectFTData)));
    CHECK(mem != nullptr);
    CHECK(mem->dataID == static_cast<int32_t>(pose.dataId));
    CHECK(std::fabs(mem->yaw - pose.yawRad) < 1e-5f);
    CHECK(mem->x == 0.0f && mem->y == 0.0f && mem->z == 0.0f);

    // Extreme values clamp to [-160, 160], [-85, 85], [-45, 45]; NaN is ignored
    vr::TrackingSample extreme = s;
    extreme.sequence = 2;
    extreme.yawDeg = 170.0f;
    extreme.pitchDeg = -80.0f;
    extreme.rollDeg = 40.0f;
    bridge.ApplySample(extreme);
    pose = bridge.LastPose();
    CHECK(std::fabs(pose.yawRad - (160.0f * 3.14159265f / 180.0f)) < 1e-4f);
    CHECK(std::fabs(pose.pitchRad - (85.0f * 3.14159265f / 180.0f)) < 1e-4f);
    CHECK(std::fabs(pose.rollRad - (45.0f * 3.14159265f / 180.0f)) < 1e-4f);

    vr::TrackingSample nanSample = s;
    nanSample.yawDeg = std::numeric_limits<float>::quiet_NaN();
    bridge.ApplySample(nanSample);
    CHECK(bridge.LastPose().dataId == pose.dataId); // unchanged

    // Watchdog stale timeout neutralizes FT_SharedMem cleanly
    CHECK(!bridge.NeutralizeIfStale());
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    CHECK(bridge.NeutralizeIfStale());
    pose = bridge.LastPose();
    CHECK(pose.yawRad == 0.0f && pose.pitchRad == 0.0f && pose.rollRad == 0.0f);
    CHECK(mem->yaw == 0.0f && mem->pitch == 0.0f && mem->roll == 0.0f);

    UnmapViewOfFile(mem);
    CloseHandle(hMap);

    // Disable -> stays neutralized
    bridge.ApplySample(s);
    bridge.SetEnabled(false);
    pose = bridge.LastPose();
    CHECK(pose.yawRad == 0.0f && pose.pitchRad == 0.0f && pose.rollRad == 0.0f);

    bridge.Shutdown();
    std::cout << "test_ets2_bridge: ALL PASSED\n";
    return 0;
}
