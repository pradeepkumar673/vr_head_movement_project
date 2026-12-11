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
    float rawyaw;
    float rawpitch;
    float rawroll;
    float rawx;
    float rawy;
    float rawz;
    float x1, y1, x2, y2, x3, y3, x4, y4;
};
struct InspectFTMemMap {
    InspectFTData data;
    int32_t gameId;
    uint8_t tableInts[8];
    int32_t gameId2;
};
#pragma pack(pop)

int main() {
    // 1. Pre-create FT_SharedMem with ETS2 gameId=13602 to verify Initialize() preserves gameId and populates cipher table.
    HANDLE hPre = CreateFileMappingW(
        INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(InspectFTMemMap), L"FT_SharedMem");
    CHECK(hPre != nullptr);
    auto* preMem = static_cast<InspectFTMemMap*>(
        MapViewOfFile(hPre, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(InspectFTMemMap)));
    CHECK(preMem != nullptr);
    ZeroMemory(preMem, sizeof(InspectFTMemMap));
    preMem->gameId = 13602;

    vr::Ets2CameraBridge bridge;
    CHECK(bridge.Initialize());
    CHECK(preMem->gameId == 13602);
    CHECK(preMem->gameId2 == 13602);
    const uint8_t expectedEts2[8] = { 0x8B, 0xFF, 0x4B, 0x1B, 0x66, 0x29, 0xA3, 0x3E };
    for (int i = 0; i < 8; ++i) CHECK(preMem->tableInts[i] == expectedEts2[i]);

    // Changing gameId after Initialize negotiates the new cipher via NeutralizeIfStale()
    preMem->gameId = 13603;
    CHECK(!bridge.NeutralizeIfStale());
    CHECK(preMem->gameId2 == 13603);
    const uint8_t expectedAts[8] = { 0x04, 0x14, 0xF5, 0xF6, 0xD3, 0x5E, 0x65, 0x00 };
    for (int i = 0; i < 8; ++i) CHECK(preMem->tableInts[i] == expectedAts[i]);
    UnmapViewOfFile(preMem);
    CloseHandle(hPre);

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
