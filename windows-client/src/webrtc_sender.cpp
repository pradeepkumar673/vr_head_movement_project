#include "vr/webrtc_sender.hpp"
#include "vr/logger.hpp"

#include <rtc/rtc.hpp>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <optional>
#include <random>
#include <sstream>

#pragma comment(lib, "ws2_32.lib")

namespace vr {

namespace {

constexpr size_t kMaxHttpRequestBytes = 131072; // 128 KiB ceiling for SDP offer/headers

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

bool TryExtractJsonNumber(const std::string& json, const std::string& key, double& outVal) {
    std::string needle = "\"" + key + "\"";
    auto kpos = json.find(needle);
    if (kpos == std::string::npos) return false;
    auto colon = json.find(':', kpos + needle.size());
    if (colon == std::string::npos) return false;
    size_t i = colon + 1;
    while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i]))) ++i;
    if (i >= json.size()) return false;
    try {
        size_t consumed = 0;
        double v = std::stod(json.substr(i), &consumed);
        if (consumed == 0 || !std::isfinite(v)) return false;
        outVal = v;
        return true;
    } catch (...) {
        return false;
    }
}

bool TryExtractJsonBool(const std::string& json, const std::string& key, bool& outVal) {
    std::string needle = "\"" + key + "\"";
    auto kpos = json.find(needle);
    if (kpos == std::string::npos) return false;
    auto colon = json.find(':', kpos + needle.size());
    if (colon == std::string::npos) return false;
    size_t i = colon + 1;
    while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i]))) ++i;
    if (json.compare(i, 4, "true") == 0) { outVal = true; return true; }
    if (json.compare(i, 5, "false") == 0) { outVal = false; return true; }
    return false;
}

void ClampOpticsState(RemoteOpticsState& st) {
    st.ipdOffsetPx = std::max(-120, std::min(240, st.ipdOffsetPx));
    st.scale = std::max(0.5f, std::min(2.5f, st.scale));
    st.k1 = std::max(0.0f, std::min(0.8f, st.k1));
    st.k2 = std::max(0.0f, std::min(0.8f, st.k2));
    st.brightness = std::max(0.4f, std::min(1.5f, st.brightness));
    st.cropPercent = std::max(0, std::min(20, st.cropPercent));
}

std::string ExtractHeaderValue(const std::string& httpReq, const std::string& headerName) {
    std::string lowerReq = httpReq;
    std::string lowerHdr = headerName;
    std::transform(lowerReq.begin(), lowerReq.end(), lowerReq.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(lowerHdr.begin(), lowerHdr.end(), lowerHdr.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    auto pos = lowerReq.find(lowerHdr + ":");
    if (pos == std::string::npos) return {};
    size_t start = pos + lowerHdr.size() + 1;
    while (start < httpReq.size() && (httpReq[start] == ' ' || httpReq[start] == '\t')) ++start;
    size_t end = httpReq.find("\r\n", start);
    if (end == std::string::npos) end = httpReq.size();
    while (end > start && (httpReq[end - 1] == ' ' || httpReq[end - 1] == '\t')) --end;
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

// Shared lifetime state referenced via weak_ptr/shared_ptr by libdatachannel callbacks.
struct WebRtcSender::Impl {
    std::atomic<bool> alive{ true };
    std::atomic<bool> serverRunning{ false };
    std::atomic<StreamConnectionState> state{ StreamConnectionState::Disconnected };

    std::mutex pcMu;
    std::shared_ptr<rtc::PeerConnection> pc;
    std::shared_ptr<rtc::Track> videoTrack;
    std::shared_ptr<rtc::RtpPacketizationConfig> rtpConfig;
    std::shared_ptr<rtc::RtcpSrReporter> srReporter;
    bool trackOpen = false;
    uint32_t ssrc = 0x56523031;

    std::mutex peerMu;
    std::string pairedIp;
    std::string lastError;

    std::atomic<uint64_t> framesSent{ 0 };
    std::atomic<uint64_t> bytesSent{ 0 };
    std::atomic<uint64_t> droppedFrames{ 0 };
    std::atomic<uint64_t> skippedNotOpen{ 0 };
    std::atomic<bool> keyframeNeeded{ false };

    void ClosePeer() {
        std::shared_ptr<rtc::PeerConnection> oldPc;
        std::shared_ptr<rtc::Track> oldTrack;
        {
            std::lock_guard<std::mutex> lock(pcMu);
            trackOpen = false;
            oldTrack = std::move(videoTrack);
            srReporter.reset();
            rtpConfig.reset();
            oldPc = std::move(pc);
        }
        if (oldTrack) {
            oldTrack->onOpen(nullptr);
            oldTrack->onClosed(nullptr);
        }
        if (oldPc) {
            oldPc->onStateChange(nullptr);
            oldPc->onGatheringStateChange(nullptr);
            oldPc->close();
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

bool WebRtcSender::ParseContentLength(const std::string& headerVal, size_t maxBytes, size_t& outLen) {
    if (headerVal.empty()) {
        outLen = 0;
        return true;
    }
    for (unsigned char c : headerVal) {
        if (!std::isdigit(c)) return false;
    }
    size_t acc = 0;
    for (unsigned char c : headerVal) {
        size_t digit = static_cast<size_t>(c - '0');
        if (acc > (maxBytes - digit) / 10) {
            outLen = maxBytes + 1; // signal valid integer exceeding maxBytes
            return true;
        }
        acc = acc * 10 + digit;
    }
    outLen = acc;
    return true;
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

    impl_ = std::make_shared<Impl>();
    sigPort_ = signalingPort;
    bindIp_ = bindIp;
    pairingToken_ = pairingToken.empty() ? GenerateToken() : pairingToken;
    cachedSps_.clear();
    cachedPps_.clear();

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
    impl_->serverRunning.store(true);
    impl_->state.store(StreamConnectionState::WaitingForPeer);
    sigThread_ = std::thread(&WebRtcSender::SignalingLoop, this);
    LogInfo("WebRtcSender", "WebRTC local signaling ready on " + bindIp + ":" + std::to_string(signalingPort) +
            " | Pairing Token=" + pairingToken_ + " (private/loopback peers only)");
    return true;
}

void WebRtcSender::Stop() {
    running_.store(false);
    if (impl_) {
        impl_->serverRunning.store(false);
        impl_->alive.store(false);
        impl_->state.store(StreamConnectionState::Disconnected);
    }
    if (listenSock_ != ~0ULL) {
        closesocket(static_cast<SOCKET>(listenSock_));
        listenSock_ = ~0ULL;
    }
    if (sigThread_.joinable()) sigThread_.join();
    if (impl_) {
        impl_->ClosePeer();
        {
            std::lock_guard<std::mutex> lock(impl_->peerMu);
            impl_->pairedIp.clear();
        }
        impl_.reset();
    }
}

void WebRtcSender::Unpair() {
    if (!impl_) return;
    impl_->ClosePeer();
    {
        std::lock_guard<std::mutex> lock(impl_->peerMu);
        impl_->pairedIp.clear();
    }
    if (running_.load()) impl_->state.store(StreamConnectionState::WaitingForPeer);
}

bool WebRtcSender::ConsumeKeyframeRequest() {
    if (!impl_) return false;
    return impl_->keyframeNeeded.exchange(false);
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
    auto impl = impl_;
    impl->ClosePeer();

    std::string videoMid = "video";
    int h264Pt = 96;
    std::optional<std::string> h264Profile;
    try {
        rtc::Description parsedRemote(offerSdp, rtc::Description::Type::Offer);
        for (int i = 0; i < parsedRemote.mediaCount(); ++i) {
            auto entry = parsedRemote.media(i);
            if (!std::holds_alternative<rtc::Description::Media*>(entry)) continue;
            auto* m = std::get<rtc::Description::Media*>(entry);
            if (!m || m->type() != "video" || m->isRemoved()) continue;

            if (!m->mid().empty()) videoMid = m->mid();
            int fallbackPt = -1;
            std::optional<std::string> fallbackFmtp;
            for (int pt : m->payloadTypes()) {
                const auto* rmap = m->rtpMap(pt);
                if (!rmap) continue;
                std::string fmt = rmap->format;
                std::transform(fmt.begin(), fmt.end(), fmt.begin(), [](unsigned char c) {
                    return static_cast<char>(std::tolower(c));
                });
                if (fmt != "h264") continue;

                std::optional<std::string> fmtpOpt;
                if (!rmap->fmtps.empty()) fmtpOpt = rmap->fmtps.front();
                bool hasMode1 = fmtpOpt.has_value() && fmtpOpt->find("packetization-mode=1") != std::string::npos;
                if (hasMode1) {
                    h264Pt = pt;
                    h264Profile = fmtpOpt;
                    fallbackPt = pt;
                    break;
                }
                if (fallbackPt < 0) {
                    fallbackPt = pt;
                    fallbackFmtp = fmtpOpt;
                }
            }
            if (fallbackPt >= 0 && !h264Profile.has_value()) {
                h264Pt = fallbackPt;
                h264Profile = fallbackFmtp;
            }
            break;
        }
    } catch (const std::exception& ex) {
        std::lock_guard<std::mutex> lock(impl->peerMu);
        impl->lastError = std::string("Invalid remote SDP offer: ") + ex.what();
        LogError("WebRtcSender", impl->lastError);
        return false;
    }

    rtc::Configuration config;
    // Local-only: empty iceServers (host candidates only, no public STUN/TURN relays)
    config.iceServers.clear();
    config.disableAutoNegotiation = true;
    if (bindIp_ != "0.0.0.0") {
        config.bindAddress = bindIp_;
    }

    struct GatherState {
        std::mutex mu;
        std::condition_variable cv;
        bool done = false;
    };
    auto gatherState = std::make_shared<GatherState>();
    std::weak_ptr<Impl> weakImpl = impl;

    auto pc = std::make_shared<rtc::PeerConnection>(config);

    pc->onStateChange([weakImpl, clientIp](rtc::PeerConnection::State st) {
        auto self = weakImpl.lock();
        if (!self || !self->alive.load()) return;
        switch (st) {
            case rtc::PeerConnection::State::Connecting:
                self->state.store(StreamConnectionState::Connecting);
                break;
            case rtc::PeerConnection::State::Connected:
                self->state.store(StreamConnectionState::Connected);
                LogInfo("WebRtcSender", "WebRTC DTLS/ICE Connected with " + clientIp);
                break;
            case rtc::PeerConnection::State::Disconnected:
                self->state.store(StreamConnectionState::Reconnecting);
                LogWarn("WebRtcSender", "WebRTC peer disconnected: " + clientIp);
                break;
            case rtc::PeerConnection::State::Failed:
                self->state.store(StreamConnectionState::Failed);
                {
                    std::lock_guard<std::mutex> lock(self->peerMu);
                    self->lastError = "WebRTC ICE/DTLS failed";
                    self->pairedIp.clear();
                }
                break;
            case rtc::PeerConnection::State::Closed:
                self->state.store(self->serverRunning.load() ? StreamConnectionState::WaitingForPeer : StreamConnectionState::Disconnected);
                {
                    std::lock_guard<std::mutex> lock(self->peerMu);
                    self->pairedIp.clear();
                }
                break;
            default:
                break;
        }
    });

    pc->onGatheringStateChange([gatherState](rtc::PeerConnection::GatheringState gs) {
        if (gs == rtc::PeerConnection::GatheringState::Complete) {
            std::lock_guard<std::mutex> lock(gatherState->mu);
            gatherState->done = true;
            gatherState->cv.notify_all();
        }
    });

    // Attach H.264 SendOnly video track matching the remote offer's mid and H.264 payload type
    rtc::Description::Video media(videoMid, rtc::Description::Direction::SendOnly);
    if (h264Profile.has_value()) {
        media.addH264Codec(h264Pt, h264Profile);
    } else {
        media.addH264Codec(h264Pt);
    }
    media.addSSRC(impl->ssrc, "vr-video", "vr-stream", "vr-video-track");

    auto track = pc->addTrack(media);
    auto rtpConfig = std::make_shared<rtc::RtpPacketizationConfig>(
        impl->ssrc, "vr-video", static_cast<uint8_t>(h264Pt), rtc::H264RtpPacketizer::defaultClockRate);
    auto packetizer = std::make_shared<rtc::H264RtpPacketizer>(
        rtc::H264RtpPacketizer::Separator::LongStartSequence, rtpConfig, 1180);
    auto srReporter = std::make_shared<rtc::RtcpSrReporter>(rtpConfig);
    packetizer->addToChain(srReporter);
    packetizer->addToChain(std::make_shared<rtc::RtcpNackResponder>());
    track->setMediaHandler(packetizer);

    track->onOpen([weakImpl, videoMid, h264Pt]() {
        auto self = weakImpl.lock();
        if (!self || !self->alive.load()) return;
        {
            std::lock_guard<std::mutex> lock(self->pcMu);
            self->trackOpen = true;
        }
        self->keyframeNeeded.store(true);
        LogInfo("WebRtcSender", "WebRTC H.264 SRTP video track OPEN (mid=" + videoMid + ", pt=" + std::to_string(h264Pt) + ")");
    });
    track->onClosed([weakImpl]() {
        auto self = weakImpl.lock();
        if (!self) return;
        std::lock_guard<std::mutex> lock(self->pcMu);
        self->trackOpen = false;
    });

    try {
        pc->setRemoteDescription(rtc::Description(offerSdp, rtc::Description::Type::Offer));
        pc->setLocalDescription(rtc::Description::Type::Answer);
    } catch (const std::exception& ex) {
        pc->onGatheringStateChange(nullptr);
        pc->onStateChange(nullptr);
        pc->close();
        std::lock_guard<std::mutex> lock(impl->peerMu);
        impl->lastError = std::string("SDP negotiation error: ") + ex.what();
        LogError("WebRtcSender", impl->lastError);
        return false;
    }

    {
        std::unique_lock<std::mutex> lock(gatherState->mu);
        gatherState->cv.wait_for(lock, std::chrono::milliseconds(2500), [&]() { return gatherState->done; });
    }
    pc->onGatheringStateChange(nullptr);

    auto localDesc = pc->localDescription();
    if (!localDesc.has_value()) {
        pc->onStateChange(nullptr);
        pc->close();
        std::lock_guard<std::mutex> lock(impl->peerMu);
        impl->lastError = "Failed to generate local WebRTC SDP answer";
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(impl->pcMu);
        impl->pc = pc;
        impl->videoTrack = track;
        impl->rtpConfig = rtpConfig;
        impl->srReporter = srReporter;
    }

    {
        std::lock_guard<std::mutex> lock(impl->peerMu);
        impl->pairedIp = clientIp;
        impl->lastError.clear();
    }

    std::string answerSdp = std::string(*localDesc);
    outAnswerJson = "{\"type\":\"answer\",\"sdp\":\"" + JsonEscape(answerSdp) + "\",\"codec\":\"H264\",\"payloadType\":" + std::to_string(h264Pt) + "}";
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
        size_t contentLen = 0;
        size_t headerEnd = std::string::npos;
        bool badContentLength = false;
        bool payloadTooLarge = false;
        bool readFailed = false;

        while (true) {
            int n = recv(cs, buf, sizeof(buf), 0);
            if (n <= 0) {
                if (req.empty() || headerEnd == std::string::npos ||
                    req.size() < headerEnd + 4 + contentLen) {
                    readFailed = true;
                }
                break;
            }
            if (req.size() + static_cast<size_t>(n) > kMaxHttpRequestBytes) {
                payloadTooLarge = true;
                break;
            }
            req.append(buf, n);
            if (headerEnd == std::string::npos) {
                headerEnd = req.find("\r\n\r\n");
                if (headerEnd != std::string::npos) {
                    std::string clStr = ExtractHeaderValue(req.substr(0, headerEnd), "Content-Length");
                    size_t maxBody = kMaxHttpRequestBytes - (headerEnd + 4);
                    if (!ParseContentLength(clStr, maxBody, contentLen)) {
                        badContentLength = true;
                        break;
                    }
                    if (contentLen > maxBody) {
                        payloadTooLarge = true;
                        break;
                    }
                }
            }
            if (headerEnd != std::string::npos && req.size() >= headerEnd + 4 + contentLen) {
                break;
            }
        }

        std::string resp;
        if (!IsPrivateOrLoopbackIpv4(clientIp)) {
            LogWarn("WebRtcSender", "Rejected signaling from non-private IP: " + clientIp);
            resp = BuildHttpResponse(403, "Forbidden", "{\"error\":\"private_network_only\"}");
        } else if (payloadTooLarge) {
            LogWarn("WebRtcSender", "Rejected oversized HTTP signaling request from " + clientIp);
            resp = BuildHttpResponse(413, "Payload Too Large", "{\"error\":\"request_too_large\"}");
        } else if (badContentLength) {
            LogWarn("WebRtcSender", "Rejected invalid Content-Length from " + clientIp);
            resp = BuildHttpResponse(400, "Bad Request", "{\"error\":\"invalid_content_length\"}");
        } else if (readFailed || headerEnd == std::string::npos) {
            LogWarn("WebRtcSender", "Rejected malformed/incomplete HTTP request from " + clientIp);
            resp = BuildHttpResponse(400, "Bad Request", "{\"error\":\"malformed_http_request\"}");
        } else if (req.rfind("GET /health", 0) == 0) {
            resp = BuildHttpResponse(200, "OK", "{\"status\":\"ok\",\"transport\":\"webrtc\",\"requiresToken\":true}");
        } else {
            std::string hdrToken = ExtractHeaderValue(req.substr(0, headerEnd), "X-VR-Token");
            bool tokenOk = (!hdrToken.empty() && hdrToken == pairingToken_) ||
                           (req.substr(0, headerEnd).find("token=" + pairingToken_) != std::string::npos);

            if (!tokenOk) {
                LogWarn("WebRtcSender", "Rejected unauthorized signaling request from " + clientIp);
                resp = BuildHttpResponse(401, "Unauthorized", "{\"error\":\"invalid_pairing_token\"}");
            } else if (req.rfind("GET /optics", 0) == 0) {
                resp = BuildHttpResponse(200, "OK", OpticsJson());
            } else if (req.rfind("POST /optics", 0) == 0) {
                std::string body = req.substr(headerEnd + 4, contentLen);
                UpdateOptics([&](RemoteOpticsState& st) {
                    double d = 0.0;
                    bool b = false;
                    if (TryExtractJsonNumber(body, "ipdOffsetPx", d)) st.ipdOffsetPx = static_cast<int>(std::llround(d));
                    if (TryExtractJsonNumber(body, "scale", d)) st.scale = static_cast<float>(d);
                    if (TryExtractJsonNumber(body, "k1", d)) st.k1 = static_cast<float>(d);
                    if (TryExtractJsonNumber(body, "k2", d)) st.k2 = static_cast<float>(d);
                    if (TryExtractJsonNumber(body, "brightness", d)) st.brightness = static_cast<float>(d);
                    if (TryExtractJsonNumber(body, "cropPercent", d)) st.cropPercent = static_cast<int>(std::llround(d));
                    if (TryExtractJsonBool(body, "showTestGrid", b)) st.showTestGrid = b;
                    if (TryExtractJsonBool(body, "recenter", b) && b) st.recenterSeq += 1;
                });
                resp = BuildHttpResponse(200, "OK", OpticsJson());
            } else if (req.rfind("POST /unpair", 0) == 0) {
                Unpair();
                resp = BuildHttpResponse(200, "OK", "{\"status\":\"unpaired\"}");
            } else if (req.rfind("POST /offer", 0) == 0) {
                std::string currentPeer;
                {
                    std::lock_guard<std::mutex> lock(impl_->peerMu);
                    currentPeer = impl_->pairedIp;
                }
                auto st = impl_->state.load();
                if (!currentPeer.empty() && currentPeer != clientIp &&
                    (st == StreamConnectionState::Connected || st == StreamConnectionState::Connecting)) {
                    LogWarn("WebRtcSender", "Rejected offer from " + clientIp + " while paired to " + currentPeer);
                    resp = BuildHttpResponse(409, "Conflict", "{\"error\":\"already_paired_to_another_peer\"}");
                } else {
                    std::string body = req.substr(headerEnd + 4, contentLen);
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
    if (pkt.annexBData.empty() || !impl_) return false;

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
        impl_->skippedNotOpen.fetch_add(1);
        return false;
    }

    // Ensure IDR frames carry SPS+PPS parameter sets if not already present in the access unit
    std::vector<uint8_t> payload;
    const std::vector<uint8_t>* sendBuf = &pkt.annexBData;
    if ((hasIdr || pkt.isKeyFrame) && !cachedSps_.empty() && !cachedPps_.empty()) {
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
            impl_->droppedFrames.fetch_add(1);
            return false;
        }
        impl_->framesSent.fetch_add(1);
        impl_->bytesSent.fetch_add(sendBuf->size());
        return true;
    } catch (...) {
        impl_->droppedFrames.fetch_add(1);
        return false;
    }
}

StreamStats WebRtcSender::GetStats() const {
    StreamStats s;
    if (!impl_) return s;
    s.state = impl_->state.load();
    {
        std::lock_guard<std::mutex> lock(impl_->peerMu);
        s.peerIp = impl_->pairedIp;
        s.lastError = impl_->lastError;
    }
    s.framesSent = impl_->framesSent.load();
    s.bytesSent = impl_->bytesSent.load();
    s.droppedFrames = impl_->droppedFrames.load();
    s.skippedNotOpen = impl_->skippedNotOpen.load();
    return s;
}

RemoteOpticsState WebRtcSender::GetOptics() const {
    std::lock_guard<std::mutex> lock(opticsMu_);
    return optics_;
}

RemoteOpticsState WebRtcSender::UpdateOptics(const std::function<void(RemoteOpticsState&)>& updater) {
    std::lock_guard<std::mutex> lock(opticsMu_);
    if (updater) {
        updater(optics_);
        ClampOpticsState(optics_);
        optics_.version += 1;
    }
    return optics_;
}

std::string WebRtcSender::OpticsJson() const {
    auto st = GetOptics();
    std::ostringstream os;
    os << "{\"version\":" << st.version
       << ",\"ipdOffsetPx\":" << st.ipdOffsetPx
       << ",\"scale\":" << st.scale
       << ",\"k1\":" << st.k1
       << ",\"k2\":" << st.k2
       << ",\"brightness\":" << st.brightness
       << ",\"cropPercent\":" << st.cropPercent
       << ",\"showTestGrid\":" << (st.showTestGrid ? "true" : "false")
       << ",\"recenterSeq\":" << st.recenterSeq
       << "}";
    return os.str();
}

} // namespace vr
