#pragma once
#include "vr/h264_encoder.hpp"
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace vr {

enum class StreamConnectionState {
    Disconnected,
    WaitingForPeer,
    Connected,
    Reconnecting
};

struct StreamStats {
    StreamConnectionState state = StreamConnectionState::Disconnected;
    std::string peerIp;
    uint16_t peerRtpPort = 0;
    uint64_t packetsSent = 0;
    uint64_t bytesSent = 0;
    uint64_t droppedFrames = 0;
    double bitrateMbps = 0.0;
    double encodeLatencyMs = 0.0;
};

// Local-only WebRTC-compatible signaling (HTTP SDP/ICE over private LAN/hotspot) + RFC 6184 RTP H.264 sender.
class WebRtcSender {
public:
    WebRtcSender() = default;
    ~WebRtcSender();

    // Starts local signaling server on signalingPort (private-network only) and opens UDP RTP socket.
    bool Start(uint16_t signalingPort = 8088);
    void Stop();

    // Manually set peer endpoint (also updated automatically when peer POSTs /offer or /pair).
    bool SetPeerEndpoint(const std::string& ip, uint16_t rtpPort);

    // Packetizes Annex-B H.264 NALUs into RFC 6184 RTP packets and sends to peer.
    bool SendH264Packet(const EncodedPacket& pkt);

    static bool IsPrivateOrLoopbackIpv4(const std::string& ip);
    StreamStats GetStats() const;

private:
    void SignalingLoop();
    bool SendRtpFragment(const uint8_t* payload, size_t len, uint32_t rtpTimestamp, bool marker);

    std::atomic<bool> running_{ false };
    std::atomic<StreamConnectionState> state_{ StreamConnectionState::Disconnected };
    std::thread sigThread_;
    uintptr_t listenSock_ = ~0ULL;
    uintptr_t rtpSock_ = ~0ULL;

    mutable std::mutex peerMu_;
    std::string peerIp_;
    uint16_t peerPort_ = 0;
    uint16_t sigPort_ = 8088;

    uint16_t rtpSeq_ = 0;
    uint32_t ssrc_ = 0x56523031; // "VR01"
    std::atomic<uint64_t> packetsSent_{ 0 };
    std::atomic<uint64_t> bytesSent_{ 0 };
    std::atomic<uint64_t> droppedFrames_{ 0 };
};

} // namespace vr
