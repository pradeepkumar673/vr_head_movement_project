#include "vr/diagnostics.hpp"
#include "vr/ets2_camera_bridge.hpp"
#include "vr/h264_encoder.hpp"
#include "vr/usb_tracking_receiver.hpp"
#include "vr/webrtc_sender.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <chrono>
#include <cmath>
#include <iostream>
#include <thread>
#include <vector>

#pragma comment(lib, "ws2_32.lib")

#define CHECK(cond) do { if (!(cond)) { std::cerr << "CHECK FAILED: " #cond " at line " << __LINE__ << "\n"; return 1; } } while(0)

int main() {
    std::cout << std::unitbuf;
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);

    // 1. Repeated start/stop resilience (3 cycles)
    vr::DiagnosticsMonitor diag;
    auto memBefore = diag.Sample().processWorkingSetMiB;
    for (int cycle = 0; cycle < 3; ++cycle) {
        vr::WebRtcSender sender;
        CHECK(sender.Start(static_cast<uint16_t>(18100 + cycle), "127.0.0.1", "TOK12345"));
        CHECK(sender.PairingToken() == "TOK12345");
        sender.Stop();
    }

    // 2. Live TCP USB-socket -> Ets2CameraBridge -> Disconnect neutralization
    SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    CHECK(srv != INVALID_SOCKET);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(27184);
    CHECK(bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    CHECK(listen(srv, 1) == 0);

    vr::Ets2CameraBridge bridge;
    CHECK(bridge.Initialize());
    bridge.SetEnabled(true);

    vr::UsbTrackingReceiver rx;
    rx.Start(27184,
        [&](const vr::TrackingSample& s) { bridge.ApplySample(s); },
        [&]() { bridge.Neutralize(); });

    SOCKET cli = accept(srv, nullptr, nullptr);
    CHECK(cli != INVALID_SOCKET);

    vr::TrackingPacketWire pkt{};
    pkt.magic = 0x56525431u;
    pkt.version = 1;
    pkt.flags = 1;
    pkt.sequence = 1;
    pkt.timestampUs = 10000;
    pkt.yawDeg = 30.0f;
    pkt.pitchDeg = -10.0f;
    pkt.rollDeg = 0.0f;
    pkt.crc32 = vr::UsbTrackingValidator::ComputeCrc32(
        reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt) - sizeof(uint32_t));
    CHECK(send(cli, reinterpret_cast<const char*>(&pkt), sizeof(pkt), 0) == sizeof(pkt));

    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    auto pose = bridge.LastPose();
    CHECK(std::fabs(pose.yawRad - (30.0f * 3.14159265f / 180.0f)) < 1e-4f);

    // Simulate cable unplug -> socket close -> immediate neutralization
    closesocket(cli);
    closesocket(srv);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    pose = bridge.LastPose();
    CHECK(pose.yawRad == 0.0f && pose.pitchRad == 0.0f && pose.rollRad == 0.0f);
    rx.Stop();
    bridge.Shutdown();

    // 3. 720p60 NVENC/MF Encode Benchmark (60 frames)
    vr::H264Encoder enc;
    vr::EncoderConfig ecfg{ 1280, 720, 60, 8'000'000, true };
    CHECK(enc.Initialize(ecfg));
    std::vector<uint8_t> bgra(1280 * 720 * 4, 80);
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 60; ++i) {
        vr::EncodedPacket out;
        CHECK(enc.EncodeBGRA(bgra.data(), 1280 * 4, i * 16666LL, out));
    }
    auto t1 = std::chrono::steady_clock::now();
    double totalMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    double avgMs = totalMs / 60.0;
    auto memAfter = diag.Sample().processWorkingSetMiB;
    std::cout << "Benchmark 720p60 (60 frames): backend=" << enc.ActiveBackendName()
              << ", totalMs=" << totalMs << ", avgMs=" << avgMs
              << ", memBefore=" << memBefore << "MiB, memAfter=" << memAfter << "MiB\n";
    enc.Shutdown();

    std::cout << "test_resilience_and_perf: ALL PASSED\n";
    return 0;
}
