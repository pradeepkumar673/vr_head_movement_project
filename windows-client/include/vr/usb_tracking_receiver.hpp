#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>

namespace vr {

#pragma pack(push, 1)
struct TrackingPacketWire {
    uint32_t magic;       // 0x56525431 ("VRT1")
    uint16_t version;     // 1
    uint16_t flags;       // bit 0: calibrated, bit 1: recenter
    uint32_t sequence;
    int64_t timestampUs;
    float yawDeg;
    float pitchDeg;
    float rollDeg;
    uint32_t crc32;
};
#pragma pack(pop)
static_assert(sizeof(TrackingPacketWire) == 36, "TrackingPacketWire must be 36 bytes");

enum class PacketRejectReason {
    Ok,
    InvalidMagic,
    InvalidVersion,
    BadCrc,
    OutOfRangeOrNan,
    DuplicateOrOutOfOrder,
    StaleTimestamp
};

struct TrackingSample {
    uint32_t sequence = 0;
    int64_t timestampUs = 0;
    float yawDeg = 0.0f;
    float pitchDeg = 0.0f;
    float rollDeg = 0.0f;
    bool calibrated = false;
    bool recenter = false;
};

struct UsbReceiverStats {
    bool connected = false;
    uint64_t packetsAccepted = 0;
    uint64_t packetsRejected = 0;
};

class UsbTrackingValidator {
public:
    PacketRejectReason ValidateAndAccept(const TrackingPacketWire& pkt, TrackingSample& out);
    void Reset();

    static uint32_t ComputeCrc32(const uint8_t* data, size_t len);
    static bool IsSeqNewer(uint32_t seq, uint32_t lastSeq);
    // Scans buf[1..len-1] for "VRT1" LE magic or partial trailing magic prefix, shifts left, returns preserved byte count.
    static size_t ResyncMagicBuffer(uint8_t* buf, size_t len);

private:
    bool hasLast_ = false;
    uint32_t lastSeq_ = 0;
    int64_t lastTimestampUs_ = 0;
};

class UsbTrackingReceiver {
public:
    using OnSampleFn = std::function<void(const TrackingSample&)>;
    using OnDisconnectFn = std::function<void()>;

    UsbTrackingReceiver() = default;
    ~UsbTrackingReceiver();

    bool Start(uint16_t localPort, OnSampleFn onSample, OnDisconnectFn onDisconnect);
    void Stop();

    UsbReceiverStats GetStats() const;

private:
    void ReceiverLoop();

    uint16_t port_ = 27183;
    OnSampleFn onSample_;
    OnDisconnectFn onDisconnect_;
    std::atomic<bool> running_{ false };
    std::atomic<bool> connected_{ false };
    std::atomic<uint64_t> accepted_{ 0 };
    std::atomic<uint64_t> rejected_{ 0 };
    std::thread thread_;
    UsbTrackingValidator validator_;
};

} // namespace vr
