#include "vr/usb_tracking_receiver.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <atomic>
#include <chrono>
#include <cstring>
#include <iostream>
#include <limits>
#include <mutex>
#include <thread>
#include <vector>

#define CHECK(cond) do { if (!(cond)) { std::cerr << "CHECK FAILED: " #cond " at line " << __LINE__ << "\n"; return 1; } } while(0)

static vr::TrackingPacketWire MakePacket(
    uint32_t seq, int64_t tsUs, float yaw, float pitch, float roll, uint16_t flags = 1) {
    vr::TrackingPacketWire p{};
    p.magic = 0x56525431u;
    p.version = 1;
    p.flags = flags;
    p.sequence = seq;
    p.timestampUs = tsUs;
    p.yawDeg = yaw;
    p.pitchDeg = pitch;
    p.rollDeg = roll;
    p.crc32 = vr::UsbTrackingValidator::ComputeCrc32(
        reinterpret_cast<const uint8_t*>(&p), sizeof(p) - sizeof(uint32_t));
    return p;
}

static bool WaitUntil(const std::function<bool()>& pred, int timeoutMs = 2000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return pred();
}

int main() {
    vr::UsbTrackingValidator v;
    vr::TrackingSample out;

    // Valid packet
    auto p1 = MakePacket(1, 1000, 15.5f, -5.0f, 1.2f);
    CHECK(v.ValidateAndAccept(p1, out) == vr::PacketRejectReason::Ok);
    CHECK(out.sequence == 1 && out.yawDeg == 15.5f);

    // Duplicate & out-of-order
    CHECK(v.ValidateAndAccept(p1, out) == vr::PacketRejectReason::DuplicateOrOutOfOrder);
    auto p0 = MakePacket(0, 1500, 0.0f, 0.0f, 0.0f);
    CHECK(v.ValidateAndAccept(p0, out) == vr::PacketRejectReason::DuplicateOrOutOfOrder);

    // Bad magic, version, CRC, NaN/range
    auto badMagic = p1; badMagic.magic = 0x12345678u;
    CHECK(v.ValidateAndAccept(badMagic, out) == vr::PacketRejectReason::InvalidMagic);

    auto badVer = p1; badVer.version = 2;
    CHECK(v.ValidateAndAccept(badVer, out) == vr::PacketRejectReason::InvalidVersion);

    auto badCrc = p1; badCrc.crc32 ^= 0xFFu;
    CHECK(v.ValidateAndAccept(badCrc, out) == vr::PacketRejectReason::BadCrc);

    auto badNan = MakePacket(2, 2000, std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f);
    CHECK(v.ValidateAndAccept(badNan, out) == vr::PacketRejectReason::OutOfRangeOrNan);

    auto badRange = MakePacket(2, 2000, 181.0f, 0.0f, 0.0f);
    CHECK(v.ValidateAndAccept(badRange, out) == vr::PacketRejectReason::OutOfRangeOrNan);
    CHECK(v.ValidateAndAccept(MakePacket(2, 2000, -180.1f, 0.0f, 0.0f), out) == vr::PacketRejectReason::OutOfRangeOrNan);
    CHECK(v.ValidateAndAccept(MakePacket(2, 2000, 0.0f, 90.1f, 0.0f), out) == vr::PacketRejectReason::OutOfRangeOrNan);
    CHECK(v.ValidateAndAccept(MakePacket(2, 2000, 0.0f, 0.0f, -90.1f), out) == vr::PacketRejectReason::OutOfRangeOrNan);
    CHECK(v.ValidateAndAccept(MakePacket(2, 2000, std::numeric_limits<float>::infinity(), 0.0f, 0.0f), out) == vr::PacketRejectReason::OutOfRangeOrNan);

    // Stale timestamp rejected
    CHECK(v.ValidateAndAccept(MakePacket(2, 1000, 1.0f, 0.0f, 0.0f), out) == vr::PacketRejectReason::StaleTimestamp);
    CHECK(v.ValidateAndAccept(MakePacket(2, 999, 1.0f, 0.0f, 0.0f), out) == vr::PacketRejectReason::StaleTimestamp);

    // Exact limits & flag bits
    CHECK(v.ValidateAndAccept(MakePacket(2, 2000, -180.0f, 90.0f, -90.0f, 0x3), out) == vr::PacketRejectReason::Ok);
    CHECK(out.calibrated && out.recenter);

    // Stream magic resynchronization helper
    {
        uint8_t buf[36]{};
        std::memset(buf, 0xAA, sizeof(buf));
        auto valid = MakePacket(10, 10000, 5.0f, 1.0f, -2.0f);
        // Copy 30 bytes starting at offset 6 so "VRT1" magic is at index 6
        std::memcpy(buf + 6, &valid, 30);
        const size_t kept = vr::UsbTrackingValidator::ResyncMagicBuffer(buf, 36);
        CHECK(kept == 30);
        CHECK(std::memcmp(buf, &valid, 30) == 0);

        // Trailing partial magic at end of 36-byte junk buffer ("1T" = first 2 LE bytes of VRT1)
        std::memset(buf, 0x55, sizeof(buf));
        buf[34] = 0x31;
        buf[35] = 0x54;
        CHECK(vr::UsbTrackingValidator::ResyncMagicBuffer(buf, 36) == 2);
        CHECK(buf[0] == 0x31 && buf[1] == 0x54);
    }

    // Sequence wraparound: 0xFFFFFFFF -> 0
    v.Reset();
    auto pMax = MakePacket(0xFFFFFFFFu, 5000, 10.0f, 0.0f, 0.0f);
    CHECK(v.ValidateAndAccept(pMax, out) == vr::PacketRejectReason::Ok);
    auto pWrap = MakePacket(0u, 6000, 12.0f, 0.0f, 0.0f);
    CHECK(v.ValidateAndAccept(pWrap, out) == vr::PacketRejectReason::Ok);
    CHECK(out.sequence == 0u);

    // Live loopback socket: partial reads, garbage prefix resync, malformed CRC, disconnect + reconnect
    {
        WSADATA wsa{};
        CHECK(WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
        SOCKET listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        CHECK(listenSock != INVALID_SOCKET);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
        addr.sin_port = 0;
        CHECK(bind(listenSock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
        int addrLen = sizeof(addr);
        CHECK(getsockname(listenSock, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0);
        const uint16_t port = ntohs(addr.sin_port);
        CHECK(listen(listenSock, 2) == 0);

        std::mutex sampleMu;
        std::vector<vr::TrackingSample> samples;
        std::atomic<int> disconnectCount{ 0 };
        vr::UsbTrackingReceiver receiver;
        CHECK(receiver.Start(
            port,
            [&](const vr::TrackingSample& s) {
                std::lock_guard<std::mutex> lk(sampleMu);
                samples.push_back(s);
            },
            [&]() { disconnectCount.fetch_add(1); }
        ));

        SOCKET client1 = accept(listenSock, nullptr, nullptr);
        CHECK(client1 != INVALID_SOCKET);

        // 1) Split packet across two partial writes
        auto lp1 = MakePacket(1, 1000, 22.5f, -4.0f, 1.0f, 0x3);
        const char* raw1 = reinterpret_cast<const char*>(&lp1);
        CHECK(send(client1, raw1, 13, 0) == 13);
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        CHECK(send(client1, raw1 + 13, 23, 0) == 23);

        // 2) Bad CRC packet (rejected, connection stays alive)
        auto lpBad = MakePacket(2, 2000, 1.0f, 1.0f, 1.0f);
        lpBad.crc32 ^= 0xDEADu;
        CHECK(send(client1, reinterpret_cast<const char*>(&lpBad), 36, 0) == 36);

        // 3) 3 garbage bytes followed by valid packet (must resync automatically)
        const uint8_t garbage[3] = { 0xFE, 0xCA, 0x09 };
        auto lp2 = MakePacket(3, 3000, -18.0f, 6.5f, 0.0f, 0x1);
        CHECK(send(client1, reinterpret_cast<const char*>(garbage), 3, 0) == 3);
        CHECK(send(client1, reinterpret_cast<const char*>(&lp2), 36, 0) == 36);

        CHECK(WaitUntil([&]() {
            std::lock_guard<std::mutex> lk(sampleMu);
            return samples.size() == 2 && receiver.GetStats().packetsRejected >= 2;
        }));
        {
            std::lock_guard<std::mutex> lk(sampleMu);
            CHECK(samples[0].sequence == 1 && samples[0].recenter);
            CHECK(samples[1].sequence == 3 && samples[1].yawDeg == -18.0f);
        }

        // 4) Close client1 -> verify disconnect callback, then accept reconnect
        closesocket(client1);
        CHECK(WaitUntil([&]() { return disconnectCount.load() == 1; }));

        SOCKET client2 = accept(listenSock, nullptr, nullptr);
        CHECK(client2 != INVALID_SOCKET);
        // After reconnect validator resets so seq=1 ts=500 works cleanly again
        auto lpReconnect = MakePacket(1, 500, 7.25f, 0.0f, 0.0f, 0x1);
        CHECK(send(client2, reinterpret_cast<const char*>(&lpReconnect), 36, 0) == 36);
        CHECK(WaitUntil([&]() {
            std::lock_guard<std::mutex> lk(sampleMu);
            return samples.size() == 3;
        }));
        {
            std::lock_guard<std::mutex> lk(sampleMu);
            CHECK(samples[2].yawDeg == 7.25f);
        }

        closesocket(client2);
        closesocket(listenSock);
        receiver.Stop();
    }

    std::cout << "test_usb_protocol: ALL PASSED\n";
    return 0;
}
