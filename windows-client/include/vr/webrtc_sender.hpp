#pragma once
#include "vr/h264_encoder.hpp"
#include <atomic>
#include <cstdint>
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

struct StreamStats {
    StreamConnectionState state = StreamConnectionState::Disconnected;
    std::string peerIp;
    uint64_t framesSent = 0;
    uint64_t bytesSent = 0;
    uint64_t droppedFrames = 0;
    double encodeLatencyMs = 0.0;
    std::string lastError;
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
    bool SendH264Packet(const EncodedPacket& pkt);

    // Unpairs active peer so another authorized client can connect.
    void Unpair();

    static bool IsPrivateOrLoopbackIpv4(const std::string& ip);
    static bool ExtractH264ParameterSets(const std::vector<uint8_t>& annexB,
                                         std::vector<uint8_t>& outSps,
                                         std::vector<uint8_t>& outPps,
                                         bool& outHasIdr);
    StreamStats GetStats() const;

private:
    struct Impl;
    void SignalingLoop();
    bool HandleOffer(const std::string& clientIp, const std::string& offerSdp, std::string& outAnswerJson);
    std::string BuildHttpResponse(int status, const std::string& statusText, const std::string& jsonBody);

    std::unique_ptr<Impl> impl_;
    std::atomic<bool> running_{ false };
    std::atomic<StreamConnectionState> state_{ StreamConnectionState::Disconnected };
    std::thread sigThread_;
    uintptr_t listenSock_ = ~0ULL;

    uint16_t sigPort_ = 8088;
    std::string bindIp_ = "0.0.0.0";
    std::string pairingToken_;

    mutable std::mutex peerMu_;
    std::string pairedIp_;
    std::string lastError_;

    std::vector<uint8_t> cachedSps_;
    std::vector<uint8_t> cachedPps_;

    std::atomic<uint64_t> framesSent_{ 0 };
    std::atomic<uint64_t> bytesSent_{ 0 };
    std::atomic<uint64_t> droppedFrames_{ 0 };
    double lastEncodeMs_ = 0.0;
};

} // namespace vr
