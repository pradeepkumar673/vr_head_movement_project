#include "vr/ets2_camera_bridge.hpp"
#include <cmath>
#include <iostream>

#define CHECK(cond) do { if (!(cond)) { std::cerr << "CHECK FAILED: " #cond " at line " << __LINE__ << "\n"; return 1; } } while(0)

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

    // Enable and apply sample
    vr::Ets2BridgeConfig cfg;
    cfg.enabled = true;
    cfg.invertPitch = true;
    bridge.SetConfig(cfg);
    bridge.ApplySample(s);
    auto pose = bridge.LastPose();
    CHECK(std::fabs(pose.yawRad - (45.0f * 3.14159265f / 180.0f)) < 1e-4f);
    CHECK(std::fabs(pose.pitchRad - (-10.0f * 3.14159265f / 180.0f)) < 1e-4f);

    // Disable -> neutralizes back to zero
    bridge.SetEnabled(false);
    pose = bridge.LastPose();
    CHECK(pose.yawRad == 0.0f && pose.pitchRad == 0.0f && pose.rollRad == 0.0f);

    bridge.Shutdown();
    std::cout << "test_ets2_bridge: ALL PASSED\n";
    return 0;
}
