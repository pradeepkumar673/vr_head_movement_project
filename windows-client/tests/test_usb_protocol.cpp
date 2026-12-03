#include "vr/usb_tracking_receiver.hpp"
#include <iostream>
#include <limits>

#define CHECK(cond) do { if (!(cond)) { std::cerr << "CHECK FAILED: " #cond " at line " << __LINE__ << "\n"; return 1; } } while(0)

static vr::TrackingPacketWire MakePacket(uint32_t seq, int64_t tsUs, float yaw, float pitch, float roll) {
    vr::TrackingPacketWire p{};
    p.magic = 0x56525431u;
    p.version = 1;
    p.flags = 1;
    p.sequence = seq;
    p.timestampUs = tsUs;
    p.yawDeg = yaw;
    p.pitchDeg = pitch;
    p.rollDeg = roll;
    p.crc32 = vr::UsbTrackingValidator::ComputeCrc32(
        reinterpret_cast<const uint8_t*>(&p), sizeof(p) - sizeof(uint32_t));
    return p;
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

    // Sequence wraparound: 0xFFFFFFFF -> 0
    v.Reset();
    auto pMax = MakePacket(0xFFFFFFFFu, 5000, 10.0f, 0.0f, 0.0f);
    CHECK(v.ValidateAndAccept(pMax, out) == vr::PacketRejectReason::Ok);
    auto pWrap = MakePacket(0u, 6000, 12.0f, 0.0f, 0.0f);
    CHECK(v.ValidateAndAccept(pWrap, out) == vr::PacketRejectReason::Ok);
    CHECK(out.sequence == 0u);

    std::cout << "test_usb_protocol: ALL PASSED\n";
    return 0;
}
