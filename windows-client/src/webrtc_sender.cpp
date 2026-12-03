#include "vr/webrtc_sender.hpp"
#include "vr/logger.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <algorithm>
#include <cstring>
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

std::vector<std::pair<size_t, size_t>> SplitAnnexBNals(const std::vector<uint8_t>& data) {
    std::vector<std::pair<size_t, size_t>> nals;
    size_t i = 0;
    const size_t n = data.size();
    while (i + 3 < n) {
        size_t scLen = 0;
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) scLen = 3;
        else if (i + 4 < n && data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 0 && data[i + 3] == 1) scLen = 4;

        if (scLen > 0) {
            size_t start = i + scLen;
            size_t end = start;
            while (end + 3 < n) {
                if (data[end] == 0 && data[end + 1] == 0 &&
                    (data[end + 2] == 1 || (end + 3 < n && data[end + 2] == 0 && data[end + 3] == 1))) {
                    break;
                }
                ++end;
            }
            if (end + 3 >= n) end = n;
            if (end > start) nals.emplace_back(start, end - start);
            i = end;
        } else {
            ++i;
        }
    }
    return nals;
}

} // namespace

WebRtcSender::~WebRtcSender() {
    Stop();
}

bool WebRtcSender::IsPrivateOrLoopbackIpv4(const std::string& ip) {
    IN_ADDR addr{};
    if (inet_pton(AF_INET, ip.c_str(), &addr) != 1) return false;
    uint32_t h = ntohl(addr.S_un.S_addr);
    uint8_t b0 = (h >> 24) & 0xFF;
    uint8_t b1 = (h >> 16) & 0xFF;
    if (b0 == 127) return true;                          // 127.0.0.0/8 loopback
    if (b0 == 10) return true;                           // 10.0.0.0/8
    if (b0 == 172 && b1 >= 16 && b1 <= 31) return true;  // 172.16.0.0/12
    if (b0 == 192 && b1 == 168) return true;             // 192.168.0.0/16
    return false;
}

bool WebRtcSender::Start(uint16_t signalingPort) {
    Stop();
    if (!EnsureWinsock()) {
        LogError("WebRtcSender", "WSAStartup failed");
        return false;
    }

    sigPort_ = signalingPort;
    SOCKET rtp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (rtp == INVALID_SOCKET) {
        LogError("WebRtcSender", "Failed to create RTP UDP socket");
        return false;
    }
    rtpSock_ = static_cast<uintptr_t>(rtp);

    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == INVALID_SOCKET) {
        Stop();
        return false;
    }
    int opt = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(signalingPort);
    if (bind(ls, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        listen(ls, 4) == SOCKET_ERROR) {
        LogError("WebRtcSender", "Failed to bind/listen local signaling port " + std::to_string(signalingPort));
        closesocket(ls);
        Stop();
        return false;
    }

    listenSock_ = static_cast<uintptr_t>(ls);
    running_.store(true);
    state_.store(StreamConnectionState::WaitingForPeer);
    sigThread_ = std::thread(&WebRtcSender::SignalingLoop, this);
    LogInfo("WebRtcSender", "Local signaling listening on port " + std::to_string(signalingPort) + " (private LAN/hotspot only)");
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
    if (rtpSock_ != ~0ULL) {
        closesocket(static_cast<SOCKET>(rtpSock_));
        rtpSock_ = ~0ULL;
    }
}

bool WebRtcSender::SetPeerEndpoint(const std::string& ip, uint16_t rtpPort) {
    if (!IsPrivateOrLoopbackIpv4(ip) || rtpPort == 0) {
        LogWarn("WebRtcSender", "Rejected non-private or invalid peer endpoint: " + ip);
        return false;
    }
    std::lock_guard<std::mutex> lock(peerMu_);
    peerIp_ = ip;
    peerPort_ = rtpPort;
    state_.store(StreamConnectionState::Connected);
    LogInfo("WebRtcSender", "Peer paired: " + ip + ":" + std::to_string(rtpPort));
    return true;
}

void WebRtcSender::SignalingLoop() {
    SOCKET ls = static_cast<SOCKET>(listenSock_);
    while (running_.load()) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(ls, &fds);
        timeval tv{ 0, 200000 }; // 200ms
        int sel = select(0, &fds, nullptr, nullptr, &tv);
        if (sel <= 0) continue;

        sockaddr_in clientAddr{};
        int clientLen = sizeof(clientAddr);
        SOCKET cs = accept(ls, reinterpret_cast<sockaddr*>(&clientAddr), &clientLen);
        if (cs == INVALID_SOCKET) continue;

        char ipBuf[INET_ADDRSTRLEN]{};
        inet_ntop(AF_INET, &clientAddr.sin_addr, ipBuf, sizeof(ipBuf));
        std::string clientIp(ipBuf);

        char req[2048]{};
        int rcv = recv(cs, req, sizeof(req) - 1, 0);
        if (rcv > 0 && IsPrivateOrLoopbackIpv4(clientIp)) {
            std::string reqStr(req, rcv);
            // Parse ?rtp_port=NNNN if present
            uint16_t rtpPort = 5004;
            auto pos = reqStr.find("rtp_port=");
            if (pos != std::string::npos) {
                try {
                    rtpPort = static_cast<uint16_t>(std::stoi(reqStr.substr(pos + 9)));
                } catch (...) {}
            }
            if (reqStr.find("POST /pair") != std::string::npos || reqStr.find("GET /pair") != std::string::npos) {
                SetPeerEndpoint(clientIp, rtpPort);
            }

            std::ostringstream body;
            body << "{\"status\":\"ok\",\"codec\":\"H264\",\"payloadType\":96,\"clockRate\":90000,\"peerIp\":\""
                 << clientIp << "\",\"rtpPort\":" << rtpPort << "}";
            std::string bodyStr = body.str();
            std::ostringstream resp;
            resp << "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                 << bodyStr.size() << "\r\nConnection: close\r\n\r\n" << bodyStr;
            std::string respStr = resp.str();
            send(cs, respStr.data(), static_cast<int>(respStr.size()), 0);
        }
        closesocket(cs);
    }
}

bool WebRtcSender::SendRtpFragment(const uint8_t* payload, size_t len, uint32_t rtpTimestamp, bool marker) {
    std::string ip;
    uint16_t port = 0;
    {
        std::lock_guard<std::mutex> lock(peerMu_);
        ip = peerIp_;
        port = peerPort_;
    }
    if (ip.empty() || port == 0 || rtpSock_ == ~0ULL) return false;

    uint8_t pkt[1500]{};
    if (12 + len > sizeof(pkt)) return false;

    uint16_t seq = rtpSeq_++;
    pkt[0] = 0x80; // V=2
    pkt[1] = static_cast<uint8_t>((marker ? 0x80 : 0x00) | 96); // PT=96 H264
    pkt[2] = static_cast<uint8_t>((seq >> 8) & 0xFF);
    pkt[3] = static_cast<uint8_t>(seq & 0xFF);
    pkt[4] = static_cast<uint8_t>((rtpTimestamp >> 24) & 0xFF);
    pkt[5] = static_cast<uint8_t>((rtpTimestamp >> 16) & 0xFF);
    pkt[6] = static_cast<uint8_t>((rtpTimestamp >> 8) & 0xFF);
    pkt[7] = static_cast<uint8_t>(rtpTimestamp & 0xFF);
    pkt[8] = static_cast<uint8_t>((ssrc_ >> 24) & 0xFF);
    pkt[9] = static_cast<uint8_t>((ssrc_ >> 16) & 0xFF);
    pkt[10] = static_cast<uint8_t>((ssrc_ >> 8) & 0xFF);
    pkt[11] = static_cast<uint8_t>(ssrc_ & 0xFF);
    std::memcpy(pkt + 12, payload, len);

    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    inet_pton(AF_INET, ip.c_str(), &dst.sin_addr);

    int sent = sendto(static_cast<SOCKET>(rtpSock_), reinterpret_cast<const char*>(pkt),
                      static_cast<int>(12 + len), 0, reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
    if (sent == SOCKET_ERROR) {
        droppedFrames_.fetch_add(1);
        return false;
    }
    packetsSent_.fetch_add(1);
    bytesSent_.fetch_add(static_cast<uint64_t>(sent));
    return true;
}

bool WebRtcSender::SendH264Packet(const EncodedPacket& pkt) {
    if (pkt.annexBData.empty()) return true;
    auto nals = SplitAnnexBNals(pkt.annexBData);
    uint32_t rtpTs = static_cast<uint32_t>((pkt.timestampUs * 90) / 1000);
    constexpr size_t kMaxPayload = 1180;

    for (size_t idx = 0; idx < nals.size(); ++idx) {
        const uint8_t* nal = pkt.annexBData.data() + nals[idx].first;
        size_t nalLen = nals[idx].second;
        bool isLastNal = (idx + 1 == nals.size());

        if (nalLen <= kMaxPayload) {
            SendRtpFragment(nal, nalLen, rtpTs, isLastNal);
        } else {
            // RFC 6184 FU-A fragmentation
            uint8_t nalHeader = nal[0];
            uint8_t fuIndicator = (nalHeader & 0xE0) | 28; // Type 28 = FU-A
            size_t offset = 1;
            while (offset < nalLen) {
                size_t chunk = std::min(kMaxPayload - 2, nalLen - offset);
                bool first = (offset == 1);
                bool last = (offset + chunk >= nalLen);
                uint8_t fuHeader = (nalHeader & 0x1F) | (first ? 0x80 : 0x00) | (last ? 0x40 : 0x00);
                uint8_t buf[kMaxPayload]{};
                buf[0] = fuIndicator;
                buf[1] = fuHeader;
                std::memcpy(buf + 2, nal + offset, chunk);
                SendRtpFragment(buf, 2 + chunk, rtpTs, isLastNal && last);
                offset += chunk;
            }
        }
    }
    return true;
}

StreamStats WebRtcSender::GetStats() const {
    StreamStats s;
    s.state = state_.load();
    {
        std::lock_guard<std::mutex> lock(peerMu_);
        s.peerIp = peerIp_;
        s.peerRtpPort = peerPort_;
    }
    s.packetsSent = packetsSent_.load();
    s.bytesSent = bytesSent_.load();
    s.droppedFrames = droppedFrames_.load();
    return s;
}

} // namespace vr
