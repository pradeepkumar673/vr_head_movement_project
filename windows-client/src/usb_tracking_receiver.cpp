#include "vr/usb_tracking_receiver.hpp"
#include "vr/logger.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <cmath>
#include <cstring>

namespace vr {

uint32_t UsbTrackingValidator::ComputeCrc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

bool UsbTrackingValidator::IsSeqNewer(uint32_t seq, uint32_t lastSeq) {
    if (seq == lastSeq) return false;
    // Modular half-space comparison for uint32 wraparound
    return static_cast<int32_t>(seq - lastSeq) > 0;
}

size_t UsbTrackingValidator::ResyncMagicBuffer(uint8_t* buf, size_t len) {
    if (!buf || len <= 1) return 0;
    // Little-endian bytes of 0x56525431 ("VRT1"): '1' (0x31), 'T' (0x54), 'R' (0x52), 'V' (0x56)
    constexpr uint8_t kMagic[4] = { 0x31, 0x54, 0x52, 0x56 };
    for (size_t i = 1; i + 4 <= len; ++i) {
        if (buf[i] == kMagic[0] && buf[i + 1] == kMagic[1] &&
            buf[i + 2] == kMagic[2] && buf[i + 3] == kMagic[3]) {
            const size_t rem = len - i;
            std::memmove(buf, buf + i, rem);
            return rem;
        }
    }
    // Preserve up to 3 trailing bytes if they match a prefix of kMagic (handles magic straddling read boundary)
    for (size_t suffix = (len >= 3 ? 3 : len); suffix >= 1; --suffix) {
        bool match = true;
        for (size_t j = 0; j < suffix; ++j) {
            if (buf[len - suffix + j] != kMagic[j]) {
                match = false;
                break;
            }
        }
        if (match) {
            std::memmove(buf, buf + (len - suffix), suffix);
            return suffix;
        }
    }
    return 0;
}

void UsbTrackingValidator::Reset() {
    hasLast_ = false;
    lastSeq_ = 0;
    lastTimestampUs_ = 0;
}

PacketRejectReason UsbTrackingValidator::ValidateAndAccept(const TrackingPacketWire& pkt, TrackingSample& out) {
    if (pkt.magic != 0x56525431u) return PacketRejectReason::InvalidMagic;
    if (pkt.version != 1) return PacketRejectReason::InvalidVersion;

    uint32_t expectedCrc = ComputeCrc32(reinterpret_cast<const uint8_t*>(&pkt), sizeof(TrackingPacketWire) - sizeof(uint32_t));
    if (pkt.crc32 != expectedCrc) return PacketRejectReason::BadCrc;

    if (!std::isfinite(pkt.yawDeg) || !std::isfinite(pkt.pitchDeg) || !std::isfinite(pkt.rollDeg) ||
        std::fabs(pkt.yawDeg) > 180.0f || std::fabs(pkt.pitchDeg) > 90.0f || std::fabs(pkt.rollDeg) > 90.0f) {
        return PacketRejectReason::OutOfRangeOrNan;
    }

    if (hasLast_) {
        if (!IsSeqNewer(pkt.sequence, lastSeq_)) {
            return PacketRejectReason::DuplicateOrOutOfOrder;
        }
        if (pkt.timestampUs <= lastTimestampUs_) {
            return PacketRejectReason::StaleTimestamp;
        }
    }

    hasLast_ = true;
    lastSeq_ = pkt.sequence;
    lastTimestampUs_ = pkt.timestampUs;

    out.sequence = pkt.sequence;
    out.timestampUs = pkt.timestampUs;
    out.yawDeg = pkt.yawDeg;
    out.pitchDeg = pkt.pitchDeg;
    out.rollDeg = pkt.rollDeg;
    out.calibrated = (pkt.flags & 0x1u) != 0;
    out.recenter = (pkt.flags & 0x2u) != 0;
    return PacketRejectReason::Ok;
}

UsbTrackingReceiver::~UsbTrackingReceiver() {
    Stop();
}

bool UsbTrackingReceiver::Start(uint16_t localPort, OnSampleFn onSample, OnDisconnectFn onDisconnect) {
    Stop();
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);

    port_ = localPort;
    onSample_ = std::move(onSample);
    onDisconnect_ = std::move(onDisconnect);
    validator_.Reset();
    running_.store(true);
    thread_ = std::thread(&UsbTrackingReceiver::ReceiverLoop, this);
    return true;
}

void UsbTrackingReceiver::Stop() {
    running_.store(false);
    if (thread_.joinable()) thread_.join();
    if (connected_.exchange(false) && onDisconnect_) {
        onDisconnect_();
    }
}

void UsbTrackingReceiver::ReceiverLoop() {
    while (running_.load()) {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            continue;
        }
        DWORD timeoutMs = 500;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port_);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr); // Least privilege: loopback only (ADB forward)

        if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            closesocket(s);
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            continue;
        }

        validator_.Reset();
        bool receivedData = false;

        TrackingPacketWire pkt{};
        size_t offset = 0;
        uint8_t* raw = reinterpret_cast<uint8_t*>(&pkt);

        while (running_.load()) {
            int n = recv(s, reinterpret_cast<char*>(raw + offset), static_cast<int>(sizeof(pkt) - offset), 0);
            if (n == 0) break; // clean disconnect (e.g., ADB forward closed before phone started server)
            if (n < 0) {
                int err = WSAGetLastError();
                if (err == WSAETIMEDOUT) continue;
                break; // connection lost
            }
            if (!receivedData) {
                receivedData = true;
                connected_.store(true);
                LogInfo("UsbTrackingReceiver", "Connected to 127.0.0.1:" + std::to_string(port_));
            }
            offset += static_cast<size_t>(n);
            if (offset == sizeof(pkt)) {
                TrackingSample sample;
                const auto reason = validator_.ValidateAndAccept(pkt, sample);
                if (reason == PacketRejectReason::Ok) {
                    offset = 0;
                    accepted_.fetch_add(1);
                    if (onSample_) onSample_(sample);
                } else {
                    rejected_.fetch_add(1);
                    offset = (reason == PacketRejectReason::InvalidMagic)
                        ? UsbTrackingValidator::ResyncMagicBuffer(raw, sizeof(pkt))
                        : 0;
                }
            }
        }

        closesocket(s);
        if (connected_.exchange(false)) {
            LogWarn("UsbTrackingReceiver", "USB tracking disconnected; neutralizing game inputs");
            if (onDisconnect_) onDisconnect_();
        }
        if (running_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
    }
}

UsbReceiverStats UsbTrackingReceiver::GetStats() const {
    return UsbReceiverStats{
        connected_.load(),
        accepted_.load(),
        rejected_.load()
    };
}

} // namespace vr
