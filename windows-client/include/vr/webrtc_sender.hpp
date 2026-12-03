#pragma once
#include "vr/h264_encoder.hpp"
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace vr {

enum class StreamConnectionState {
    Disconnected,
    WaitingForPeer,
    Connecting,
    Connected,
    Reconnecting,
    Failed
};

inline const char* StreamStateToString(StreamConnectionState s) {
    switch (s) {
        case StreamConnectionState::Disconnected: return "Disconnected";
        case StreamConnectionState::WaitingForPeer: return "WaitingForPeer";
        case StreamConnectionState::Connecting: return "Connecting";
        case StreamConnectionState::Connected: return "Connected";
        case StreamConnectionState::Reconnecting: return "Reconnecting";
        case StreamConnectionState::Failed: return "Failed";
        default: return "Unknown";
    }
}

struct StreamStats {
    StreamConnectionState state = StreamConnectionState::Disconnected;
    std::string peerIp;
    uint64_t framesSent = 0;
    uint64_t bytesSent = 0;
    uint64_t droppedFrames = 0;
    uint64_t skippedNotOpen = 0;
    double encodeLatencyMs = 0.0;
    std::string lastError;
};

struct RemoteOpticsState {
    uint64_t version = 0;
    int ipdOffsetPx = 112;
    float scale = 1.75f;
    float k1 = 0.10f;
    float k2 = 0.04f;
    float brightness = 1.0f;
    int cropPercent = 0;
    bool showTestGrid = false;
    uint64_t recenterSeq = 0;
};

// Real WebRTC H.264 video sender backed by libdatachannel (ICE + DTLS + SRTP + RTCP).
// Enforces local-only private/loopback signaling and per-session pairing token lock.
class WebRtcSender {
public:
    WebRtcSender();
    ~WebRtcSender();

    // Starts local HTTP SDP signaling server. bindIp="0.0.0.0" or specific private interface IP.
    // If pairingToken is empty, generates a random 8-char per-session token.
    bool Start(uint16_t signalingPort = 8088, const std::string& bindIp = "0.0.0.0", const std::string& pairingToken = "");
    void Stop();

    std::string PairingToken() const;
    uint16_t SignalingPort() const { return sigPort_; }

    // Sends encoded H.264 Annex-B NALUs over the active WebRTC SRTP video track.
    // Returns true only when sent on an open SRTP track; false when track is not open or send fails.
    bool SendH264Packet(const EncodedPacket& pkt);

    // Unpairs active peer so another authorized client can connect.
    void Unpair();

    // Returns true once when a newly opened WebRTC video track requests an immediate IDR keyframe.
    bool ConsumeKeyframeRequest();

    static bool IsPrivateOrLoopbackIpv4(const std::string& ip);
    static bool ExtractH264ParameterSets(const std::vector<uint8_t>& annexB,
                                         std::vector<uint8_t>& outSps,
                                         std::vector<uint8_t>& outPps,
                                         bool& outHasIdr);
    static bool ParseContentLength(const std::string& headerVal, size_t maxBytes, size_t& outLen);
    StreamStats GetStats() const;

    RemoteOpticsState GetOptics() const;
    RemoteOpticsState UpdateOptics(const std::function<void(RemoteOpticsState&)>& updater);
    std::string OpticsJson() const;

private:
    struct Impl;
    void SignalingLoop();
    bool HandleOffer(const std::string& clientIp, const std::string& offerSdp, std::string& outAnswerJson);
    std::string BuildHttpResponse(int status, const std::string& statusText, const std::string& jsonBody);

    std::shared_ptr<Impl> impl_;
    std::atomic<bool> running_{ false };
    std::thread sigThread_;
    uintptr_t listenSock_ = ~0ULL;

    uint16_t sigPort_ = 8088;
    std::string bindIp_ = "0.0.0.0";
    std::string pairingToken_;

    mutable std::mutex opticsMu_;
    RemoteOpticsState optics_{};

    std::vector<uint8_t> cachedSps_;
    std::vector<uint8_t> cachedPps_;
};

} // namespace vr
