#include "vr/webrtc_sender.hpp"
#include "vr/logger.hpp"

#include <rtc/rtc.hpp>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <random>
#include <sstream>

#pragma comment(lib, "ws2_32.lib")

namespace vr {

namespace {

bool EnsureWinsock() {
    static bool initialized = []() {
        WSADATA wsa{};
        return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    }();
    return initialized;
}

std::string GenerateToken() {
    static constexpr char kAlphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    std::random_device rd;
    std::mt19937 rng(rd());
    std::uniform_int_distribution<size_t> dist(0, sizeof(kAlphabet) - 2);
    std::string out(8, 'A');
    for (char& c : out) c = kAlphabet[dist(rng)];
    return out;
}

std::string JsonEscape(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 32);
    for (char c : in) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\r': out += "\\r"; break;
            case '\n': out += "\\n"; break;
            case '\t': out += "\\t"; break;
            default: out += c; break;
        }
    }
    return out;
}

std::string ExtractJsonStringField(const std::string& json, const std::string& key) {
    std::string needle = "\"" + key + "\"";
    auto kpos = json.find(needle);
    if (kpos == std::string::npos) return {};
    auto colon = json.find(':', kpos + needle.size());
    if (colon == std::string::npos) return {};
    auto q1 = json.find('"', colon + 1);
    if (q1 == std::string::npos) return {};

    std::string val;
    for (size_t i = q1 + 1; i < json.size(); ++i) {
        if (json[i] == '\\' && i + 1 < json.size()) {
            char nxt = json[i + 1];
            if (nxt == 'n') val += '\n';
            else if (nxt == 'r') val += '\r';
            else if (nxt == 't') val += '\t';
            else val += nxt;
            ++i;
        } else if (json[i] == '"') {
            return val;
        } else {
            val += json[i];
        }
    }
    return {};
}

std::string ExtractHeaderValue(const std::string& httpReq, const std::string& headerName) {
    std::string lowerReq = httpReq;
    std::string lowerHdr = headerName;
    std::transform(lowerReq.begin(), lowerReq.end(), lowerReq.begin(), ::tolower);
    std::transform(lowerHdr.begin(), lowerHdr.end(), lowerHdr.begin(), ::tolower);

    auto pos = lowerReq.find(lowerHdr + ":");
    if (pos == std::string::npos) return {};
    size_t start = pos + lowerHdr.size() + 1;
    while (start < httpReq.size() && (httpReq[start] == ' ' || httpReq[start] == '\t')) ++start;
    size_t end = httpReq.find("\r\n", start);
    if (end == std::string::npos) end = httpReq.size();
    return httpReq.substr(start, end - start);
}

std::vector<std::pair<size_t, size_t>> FindAnnexBNals(const std::vector<uint8_t>& data) {
    std::vector<std::pair<size_t, size_t>> nals;
    size_t i = 0;
    const size_t n = data.size();
    while (i + 3 < n) {
        size_t scLen = 0;
        size_t scPos = i;
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) scLen = 3;
        else if (i + 4 < n && data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 0 && data[i + 3] == 1) scLen = 4;

        if (scLen > 0) {
            size_t end = i + scLen;
            while (end + 3 < n) {
                if (data[end] == 0 && data[end + 1] == 0 &&
                    (data[end + 2] == 1 || (end + 3 < n && data[end + 2] == 0 && data[end + 3] == 1))) {
                    break;
                }
                ++end;
            }
            if (end + 3 >= n) end = n;
            nals.emplace_back(scPos, end - scPos);
            i = end;
        } else {
            ++i;
        }
    }
    return nals;
}

} // namespace

struct WebRtcSender::Impl {
    std::mutex pcMu;
    std::shared_ptr<rtc::PeerConnection> pc;
    std::shared_ptr<rtc::Track> videoTrack;
    std::shared_ptr<rtc::RtpPacketizationConfig> rtpConfig;
    std::shared_ptr<rtc::RtcpSrReporter> srReporter;
    bool trackOpen = false;
    uint32_t ssrc = 0x56523031;

    void ClosePeer() {
        std::lock_guard<std::mutex> lock(pcMu);
        trackOpen = false;
        videoTrack.reset();
        srReporter.reset();
        rtpConfig.reset();
        if (pc) {
            pc->close();
            pc.reset();
        }
    }
};

WebRtcSender::WebRtcSender() = default;

WebRtcSender::~WebRtcSender() {
    Stop();
}

bool WebRtcSender::IsPrivateOrLoopbackIpv4(const std::string& ip) {
    IN_ADDR addr{};
    if (inet_pton(AF_INET, ip.c_str(), &addr) != 1) return false;
    uint32_t h = ntohl(addr.S_un.S_addr);
    uint8_t b0 = (h >> 24) & 0xFF;
    uint8_t b1 = (h >> 16) & 0xFF;
    if (b0 == 127) return true;
    if (b0 == 10) return true;
    if (b0 == 172 && b1 >= 16 && b1 <= 31) return true;
    if (b0 == 192 && b1 == 168) return true;
    return false;
}

bool WebRtcSender::ExtractH264ParameterSets(const std::vector<uint8_t>& annexB,
                                            std::vector<uint8_t>& outSps,
                                            std::vector<uint8_t>& outPps,
                                            bool& outHasIdr) {
    outHasIdr = false;
    bool foundParam = false;
    auto nals = FindAnnexBNals(annexB);
    for (auto [start, len] : nals) {
        size_t sc = (len >= 4 && annexB[start + 2] == 0) ? 4 : 3;
        if (start + sc >= annexB.size()) continue;
        uint8_t nalType = annexB[start + sc] & 0x1F;
        if (nalType == 7) {
            outSps.assign(annexB.begin() + start, annexB.begin() + start + len);
            foundParam = true;
        } else if (nalType == 8) {
            outPps.assign(annexB.begin() + start, annexB.begin() + start + len);
            foundParam = true;
        } else if (nalType == 5) {
            outHasIdr = true;
        }
    }
    return foundParam || outHasIdr;
}

bool WebRtcSender::Start(uint16_t signalingPort, const std::string& bindIp, const std::string& pairingToken) {
    Stop();
    if (!EnsureWinsock()) {
        LogError("WebRtcSender", "WSAStartup failed");
        return false;
    }

    if (bindIp != "0.0.0.0" && !IsPrivateOrLoopbackIpv4(bindIp)) {
        LogError("WebRtcSender", "Refusing to bind signaling to non-private IP: " + bindIp);
        return false;
    }

    impl_ = std::make_unique<Impl>();
    sigPort_ = signalingPort;
    bindIp_ = bindIp;
    pairingToken_ = pairingToken.empty() ? GenerateToken() : pairingToken;
    cachedSps_.clear();
    cachedPps_.clear();
    framesSent_.store(0);
    bytesSent_.store(0);
    droppedFrames_.store(0);

    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == INVALID_SOCKET) {
        Stop();
        return false;
    }
    int opt = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    if (bindIp == "0.0.0.0") {
        addr.sin_addr.s_addr = INADDR_ANY;
    } else {
        inet_pton(AF_INET, bindIp.c_str(), &addr.sin_addr);
    }
    addr.sin_port = htons(signalingPort);

    if (bind(ls, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        listen(ls, 4) == SOCKET_ERROR) {
        LogError("WebRtcSender", "Failed to bind/listen WebRTC signaling port " + std::to_string(signalingPort));
        closesocket(ls);
        Stop();
        return false;
    }

    listenSock_ = static_cast<uintptr_t>(ls);
    running_.store(true);
    state_.store(StreamConnectionState::WaitingForPeer);
    sigThread_ = std::thread(&WebRtcSender::SignalingLoop, this);
    LogInfo("WebRtcSender", "WebRTC local signaling ready on " + bindIp + ":" + std::to_string(signalingPort) +
            " | Pairing Token=" + pairingToken_ + " (private/loopback peers only)");
    return true;
}

void WebRtcSender::Stop() {
    running_.store(false);
    state_.store(StreamConnectionState::Disconnected);
    if (listenSock_ != ~0ULL) {
        closesocket(static_cast<SOCKET>(listenSock_));
        listenSock_ = ~0ULL;
    }
    if (sigThread_.joinable()) sigThread_.join();
    if (impl_) {
        impl_->ClosePeer();
        impl_.reset();
    }
    {
        std::lock_guard<std::mutex> lock(peerMu_);
        pairedIp_.clear();
    }
}

void WebRtcSender::Unpair() {
    if (impl_) impl_->ClosePeer();
    {
        std::lock_guard<std::mutex> lock(peerMu_);
        pairedIp_.clear();
    }
    if (running_.load()) state_.store(StreamConnectionState::WaitingForPeer);
}

std::string WebRtcSender::PairingToken() const {
    return pairingToken_;
}

std::string WebRtcSender::BuildHttpResponse(int status, const std::string& statusText, const std::string& jsonBody) {
    std::ostringstream resp;
    resp << "HTTP/1.1 " << status << " " << statusText << "\r\n"
         << "Content-Type: application/json\r\n"
         << "Content-Length: " << jsonBody.size() << "\r\n"
         << "Connection: close\r\n\r\n"
         << jsonBody;
    return resp.str();
}

bool WebRtcSender::HandleOffer(const std::string& clientIp, const std::string& offerSdp, std::string& outAnswerJson) {
    if (!impl_) return false;
    impl_->ClosePeer();

    rtc::Configuration config;
    // Local-only: empty iceServers (host candidates only, no public STUN/TURN relays)
    config.iceServers.clear();
    config.disableAutoNegotiation = true;
    if (bindIp_ != "0.0.0.0") {
        config.bindAddress = bindIp_;
    }

    std::mutex gatherMu;
    std::condition_variable gatherCv;
    bool gatherDone = false;

    auto pc = std::make_shared<rtc::PeerConnection>(config);

    pc->onStateChange([this, clientIp](rtc::PeerConnection::State st) {
        switch (st) {
            case rtc::PeerConnection::State::Connecting:
                state_.store(StreamConnectionState::Connecting);
                break;
            case rtc::PeerConnection::State::Connected:
                state_.store(StreamConnectionState::Connected);
                LogInfo("WebRtcSender", "WebRTC DTLS/ICE Connected with " + clientIp);
                break;
            case rtc::PeerConnection::State::Disconnected:
                state_.store(StreamConnectionState::Reconnecting);
                LogWarn("WebRtcSender", "WebRTC peer disconnected: " + clientIp);
                break;
            case rtc::PeerConnection::State::Failed:
                state_.store(StreamConnectionState::Failed);
                {
                    std::lock_guard<std::mutex> lock(peerMu_);
                    lastError_ = "WebRTC ICE/DTLS failed";
                    pairedIp_.clear();
                }
                break;
            case rtc::PeerConnection::State::Closed:
                state_.store(running_.load() ? StreamConnectionState::WaitingForPeer : StreamConnectionState::Disconnected);
                {
                    std::lock_guard<std::mutex> lock(peerMu_);
                    pairedIp_.clear();
                }
                break;
            default:
                break;
        }
    });

    pc->onGatheringStateChange([&](rtc::PeerConnection::GatheringState gs) {
        if (gs == rtc::PeerConnection::GatheringState::Complete) {
            std::lock_guard<std::mutex> lock(gatherMu);
            gatherDone = true;
            gatherCv.notify_all();
        }
    });

    // Attach H.264 SendOnly video track matching standard WebRTC media pipeline
    rtc::Description::Video media("video", rtc::Description::Direction::SendOnly);
    media.addH264Codec(96);
    media.addSSRC(impl_->ssrc, "vr-video", "vr-stream", "vr-video-track");

    auto track = pc->addTrack(media);
    auto rtpConfig = std::make_shared<rtc::RtpPacketizationConfig>(
        impl_->ssrc, "vr-video", 96, rtc::H264RtpPacketizer::defaultClockRate);
    auto packetizer = std::make_shared<rtc::H264RtpPacketizer>(
        rtc::H264RtpPacketizer::Separator::LongStartSequence, rtpConfig, 1180);
    auto srReporter = std::make_shared<rtc::RtcpSrReporter>(rtpConfig);
    packetizer->addToChain(srReporter);
    packetizer->addToChain(std::make_shared<rtc::RtcpNackResponder>());
    track->setMediaHandler(packetizer);

    track->onOpen([this]() {
        if (impl_) {
            std::lock_guard<std::mutex> lock(impl_->pcMu);
            impl_->trackOpen = true;
        }
        LogInfo("WebRtcSender", "WebRTC H.264 SRTP video track OPEN");
    });
    track->onClosed([this]() {
        if (impl_) {
            std::lock_guard<std::mutex> lock(impl_->pcMu);
            impl_->trackOpen = false;
        }
    });

    try {
        pc->setRemoteDescription(rtc::Description(offerSdp, rtc::Description::Type::Offer));
        pc->setLocalDescription(rtc::Description::Type::Answer);
    } catch (const std::exception& ex) {
        std::lock_guard<std::mutex> lock(peerMu_);
        lastError_ = std::string("SDP negotiation error: ") + ex.what();
        LogError("WebRtcSender", lastError_);
        return false;
    }

    {
        std::unique_lock<std::mutex> lock(gatherMu);
        gatherCv.wait_for(lock, std::chrono::milliseconds(2500), [&]() { return gatherDone; });
    }

    auto localDesc = pc->localDescription();
    if (!localDesc.has_value()) {
        std::lock_guard<std::mutex> lock(peerMu_);
        lastError_ = "Failed to generate local WebRTC SDP answer";
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(impl_->pcMu);
        impl_->pc = pc;
        impl_->videoTrack = track;
        impl_->rtpConfig = rtpConfig;
        impl_->srReporter = srReporter;
    }

    {
        std::lock_guard<std::mutex> lock(peerMu_);
        pairedIp_ = clientIp;
        lastError_.clear();
    }

    std::string answerSdp = std::string(*localDesc);
    outAnswerJson = "{\"type\":\"answer\",\"sdp\":\"" + JsonEscape(answerSdp) + "\",\"codec\":\"H264\",\"payloadType\":96}";
    return true;
}

void WebRtcSender::SignalingLoop() {
    SOCKET ls = static_cast<SOCKET>(listenSock_);
    while (running_.load()) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(ls, &fds);
        timeval tv{ 0, 200000 };
        if (select(0, &fds, nullptr, nullptr, &tv) <= 0) continue;

        sockaddr_in clientAddr{};
        int clientLen = sizeof(clientAddr);
        SOCKET cs = accept(ls, reinterpret_cast<sockaddr*>(&clientAddr), &clientLen);
        if (cs == INVALID_SOCKET) continue;

        char ipBuf[INET_ADDRSTRLEN]{};
        inet_ntop(AF_INET, &clientAddr.sin_addr, ipBuf, sizeof(ipBuf));
        std::string clientIp(ipBuf);

        DWORD rcvTimeout = 1000;
        setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&rcvTimeout), sizeof(rcvTimeout));

        std::string req;
        char buf[4096]{};
        int contentLen = -1;
        size_t headerEnd = std::string::npos;
        while (true) {
            int n = recv(cs, buf, sizeof(buf), 0);
            if (n <= 0) break;
            req.append(buf, n);
            if (headerEnd == std::string::npos) {
                headerEnd = req.find("\r\n\r\n");
                if (headerEnd != std::string::npos) {
                    std::string clStr = ExtractHeaderValue(req.substr(0, headerEnd), "Content-Length");
                    contentLen = clStr.empty() ? 0 : std::stoi(clStr);
                }
            }
            if (headerEnd != std::string::npos &&
                req.size() >= headerEnd + 4 + static_cast<size_t>(std::max(0, contentLen))) {
                break;
            }
            if (req.size() > 131072) break;
        }

        std::string resp;
        if (!IsPrivateOrLoopbackIpv4(clientIp)) {
            LogWarn("WebRtcSender", "Rejected signaling from non-private IP: " + clientIp);
            resp = BuildHttpResponse(403, "Forbidden", "{\"error\":\"private_network_only\"}");
        } else if (req.rfind("GET /health", 0) == 0) {
            resp = BuildHttpResponse(200, "OK", "{\"status\":\"ok\",\"transport\":\"webrtc\",\"requiresToken\":true}");
        } else {
            std::string hdrToken = ExtractHeaderValue(req, "X-VR-Token");
            bool tokenOk = (!hdrToken.empty() && hdrToken == pairingToken_) ||
                           (req.find("token=" + pairingToken_) != std::string::npos);

            if (!tokenOk) {
                LogWarn("WebRtcSender", "Rejected unauthorized signaling request from " + clientIp);
                resp = BuildHttpResponse(401, "Unauthorized", "{\"error\":\"invalid_pairing_token\"}");
            } else if (req.rfind("POST /unpair", 0) == 0) {
                Unpair();
                resp = BuildHttpResponse(200, "OK", "{\"status\":\"unpaired\"}");
            } else if (req.rfind("POST /offer", 0) == 0) {
                std::string currentPeer;
                {
                    std::lock_guard<std::mutex> lock(peerMu_);
                    currentPeer = pairedIp_;
                }
                auto st = state_.load();
                if (!currentPeer.empty() && currentPeer != clientIp &&
                    (st == StreamConnectionState::Connected || st == StreamConnectionState::Connecting)) {
                    LogWarn("WebRtcSender", "Rejected offer from " + clientIp + " while paired to " + currentPeer);
                    resp = BuildHttpResponse(409, "Conflict", "{\"error\":\"already_paired_to_another_peer\"}");
                } else {
                    std::string body = (headerEnd != std::string::npos) ? req.substr(headerEnd + 4) : "";
                    std::string offerSdp = ExtractJsonStringField(body, "sdp");
                    if (offerSdp.empty()) {
                        resp = BuildHttpResponse(400, "Bad Request", "{\"error\":\"missing_sdp_offer\"}");
                    } else {
                        std::string answerJson;
                        if (HandleOffer(clientIp, offerSdp, answerJson)) {
                            resp = BuildHttpResponse(200, "OK", answerJson);
                        } else {
                            resp = BuildHttpResponse(500, "Internal Server Error", "{\"error\":\"sdp_negotiation_failed\"}");
                        }
                    }
                }
            } else {
                resp = BuildHttpResponse(404, "Not Found", "{\"error\":\"not_found\"}");
            }
        }

        send(cs, resp.data(), static_cast<int>(resp.size()), 0);
        closesocket(cs);
    }
}

bool WebRtcSender::SendH264Packet(const EncodedPacket& pkt) {
    if (pkt.annexBData.empty() || !impl_) return true;

    bool hasIdr = false;
    ExtractH264ParameterSets(pkt.annexBData, cachedSps_, cachedPps_, hasIdr);

    std::shared_ptr<rtc::Track> track;
    std::shared_ptr<rtc::RtpPacketizationConfig> rtpCfg;
    bool open = false;
    {
        std::lock_guard<std::mutex> lock(impl_->pcMu);
        track = impl_->videoTrack;
        rtpCfg = impl_->rtpConfig;
        open = impl_->trackOpen;
    }
    if (!track || !rtpCfg || !open || !track->isOpen()) {
        return false;
    }

    // Ensure IDR frames carry SPS+PPS parameter sets if not already present in the access unit
    std::vector<uint8_t> payload;
    const std::vector<uint8_t>* sendBuf = &pkt.annexBData;
    if ((hasIdr || pkt.isKeyFrame) && !cachedSps_.empty() && !cachedPps_.empty()) {
        // Check if packet already starts with SPS
        bool hasSps = false;
        auto nals = FindAnnexBNals(pkt.annexBData);
        for (auto [s, l] : nals) {
            size_t sc = (l >= 4 && pkt.annexBData[s + 2] == 0) ? 4 : 3;
            if (s + sc < pkt.annexBData.size() && (pkt.annexBData[s + sc] & 0x1F) == 7) {
                hasSps = true;
                break;
            }
        }
        if (!hasSps) {
            payload.reserve(cachedSps_.size() + cachedPps_.size() + pkt.annexBData.size());
            payload.insert(payload.end(), cachedSps_.begin(), cachedSps_.end());
            payload.insert(payload.end(), cachedPps_.begin(), cachedPps_.end());
            payload.insert(payload.end(), pkt.annexBData.begin(), pkt.annexBData.end());
            sendBuf = &payload;
        }
    }

    try {
        rtpCfg->timestamp = static_cast<uint32_t>((pkt.timestampUs * 90) / 1000);
        if (!track->send(reinterpret_cast<const std::byte*>(sendBuf->data()), sendBuf->size())) {
            droppedFrames_.fetch_add(1);
            return false;
        }
        framesSent_.fetch_add(1);
        bytesSent_.fetch_add(sendBuf->size());
        return true;
    } catch (...) {
        droppedFrames_.fetch_add(1);
        return false;
    }
}

StreamStats WebRtcSender::GetStats() const {
    StreamStats s;
    s.state = state_.load();
    {
        std::lock_guard<std::mutex> lock(peerMu_);
        s.peerIp = pairedIp_;
        s.lastError = lastError_;
    }
    s.framesSent = framesSent_.load();
    s.bytesSent = bytesSent_.load();
    s.droppedFrames = droppedFrames_.load();
    s.encodeLatencyMs = lastEncodeMs_;
    return s;
}

} // namespace vr
