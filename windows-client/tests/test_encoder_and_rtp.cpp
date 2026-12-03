#include "vr/h264_encoder.hpp"
#include "vr/webrtc_sender.hpp"

#include <rtc/rtc.hpp>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#pragma comment(lib, "ws2_32.lib")

#define CHECK(cond) do { if (!(cond)) { std::cerr << "CHECK FAILED: " #cond " at line " << __LINE__ << "\n"; return 1; } } while(0)

static std::string RawTcpExchangeLocal(uint16_t port, const std::string& rawReq) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return {};
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        closesocket(s);
        return {};
    }
    send(s, rawReq.data(), static_cast<int>(rawReq.size()), 0);
    std::string resp;
    char buf[4096]{};
    int n = 0;
    while ((n = recv(s, buf, sizeof(buf), 0)) > 0) {
        resp.append(buf, n);
    }
    closesocket(s);
    return resp;
}

static std::string HttpPostLocal(uint16_t port, const std::string& path, const std::string& token, const std::string& body) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return {};
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        closesocket(s);
        return {};
    }
    std::ostringstream req;
    req << "POST " << path << " HTTP/1.1\r\n"
        << "Host: 127.0.0.1:" << port << "\r\n";
    if (!token.empty()) req << "X-VR-Token: " << token << "\r\n";
    req << "Content-Type: application/json\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Connection: close\r\n\r\n" << body;
    std::string reqStr = req.str();
    send(s, reqStr.data(), static_cast<int>(reqStr.size()), 0);

    std::string resp;
    char buf[4096]{};
    int n = 0;
    while ((n = recv(s, buf, sizeof(buf), 0)) > 0) {
        resp.append(buf, n);
    }
    closesocket(s);
    return resp;
}

static std::string JsonUnescape(const std::string& in) {
    std::string out;
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '\\' && i + 1 < in.size()) {
            char c = in[++i];
            if (c == 'n') out += '\n';
            else if (c == 'r') out += '\r';
            else if (c == 't') out += '\t';
            else out += c;
        } else {
            out += in[i];
        }
    }
    return out;
}

static std::string ExtractAnswerSdp(const std::string& httpResp) {
    auto pos = httpResp.find("\"sdp\":\"");
    if (pos == std::string::npos) return {};
    pos += 7;
    std::string raw;
    for (size_t i = pos; i < httpResp.size(); ++i) {
        if (httpResp[i] == '\\' && i + 1 < httpResp.size()) {
            raw += httpResp[i];
            raw += httpResp[++i];
        } else if (httpResp[i] == '"') {
            break;
        } else {
            raw += httpResp[i];
        }
    }
    return JsonUnescape(raw);
}

int main() {
    std::cout << std::unitbuf;
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);

    // 1. Private IP & H.264 SPS/PPS parameter set checks
    CHECK(vr::WebRtcSender::IsPrivateOrLoopbackIpv4("127.0.0.1"));
    CHECK(vr::WebRtcSender::IsPrivateOrLoopbackIpv4("192.168.43.1"));
    CHECK(vr::WebRtcSender::IsPrivateOrLoopbackIpv4("10.0.0.5"));
    CHECK(vr::WebRtcSender::IsPrivateOrLoopbackIpv4("172.16.0.1"));
    CHECK(vr::WebRtcSender::IsPrivateOrLoopbackIpv4("172.31.255.254"));
    CHECK(!vr::WebRtcSender::IsPrivateOrLoopbackIpv4("172.15.255.254"));
    CHECK(!vr::WebRtcSender::IsPrivateOrLoopbackIpv4("172.32.0.1"));
    CHECK(!vr::WebRtcSender::IsPrivateOrLoopbackIpv4("192.169.1.1"));
    CHECK(!vr::WebRtcSender::IsPrivateOrLoopbackIpv4("8.8.8.8"));
    CHECK(!vr::WebRtcSender::IsPrivateOrLoopbackIpv4("1.1.1.1"));
    CHECK(!vr::WebRtcSender::IsPrivateOrLoopbackIpv4("invalid-ip"));

    {
        std::vector<uint8_t> sample = {
            0,0,0,1, 0x67, 0x42, 0x00, 0x1F,
            0,0,0,1, 0x68, 0xCE, 0x3C, 0x80,
            0,0,0,1, 0x65, 0x88, 0x84
        };
        std::vector<uint8_t> sps, pps;
        bool hasIdr = false;
        CHECK(vr::WebRtcSender::ExtractH264ParameterSets(sample, sps, pps, hasIdr));
        CHECK(sps.size() == 8 && pps.size() == 8 && hasIdr);
    }

    // 2. ParseContentLength & SendH264Packet when not open
    {
        size_t len = 0;
        CHECK(vr::WebRtcSender::ParseContentLength("", 131072, len) && len == 0);
        CHECK(vr::WebRtcSender::ParseContentLength("256", 131072, len) && len == 256);
        CHECK(!vr::WebRtcSender::ParseContentLength("abc", 131072, len));
        CHECK(!vr::WebRtcSender::ParseContentLength("-5", 131072, len));
        CHECK(vr::WebRtcSender::ParseContentLength("99999999999999999", 131072, len) && len > 131072);
    }

    // 3. Encoder probe + initialization
    vr::H264Encoder encoder;
    vr::EncoderConfig ecfg{ 640, 360, 30, 2'000'000, true };
    CHECK(encoder.Initialize(ecfg));
    std::cout << "Initialized encoder: " << encoder.ActiveBackendName() << "\n";

    // 4. Start real WebRTC sender with pairing token
    vr::WebRtcSender sender;
    CHECK(sender.Start(18088, "127.0.0.1", "TEST1234"));

    // Verify SendH264Packet returns false when no WebRTC track is open
    {
        vr::EncodedPacket dummy;
        dummy.timestampUs = 1000;
        dummy.annexBData = { 0,0,0,1, 0x65, 0x88, 0x84 };
        CHECK(!sender.SendH264Packet(dummy));
        auto stBefore = sender.GetStats();
        CHECK(stBefore.framesSent == 0);
        CHECK(stBefore.skippedNotOpen == 1);
    }

    // Malformed HTTP requests must return controlled 400/413 and NOT kill signaling thread
    {
        std::string rBadCl = RawTcpExchangeLocal(18088, "POST /offer HTTP/1.1\r\nContent-Length: abc\r\n\r\n{}");
        CHECK(rBadCl.find("400 Bad Request") != std::string::npos);

        std::string rNegCl = RawTcpExchangeLocal(18088, "POST /offer HTTP/1.1\r\nContent-Length: -10\r\n\r\n");
        CHECK(rNegCl.find("400 Bad Request") != std::string::npos);

        std::string rHugeCl = RawTcpExchangeLocal(18088, "POST /offer HTTP/1.1\r\nContent-Length: 99999999\r\n\r\n");
        CHECK(rHugeCl.find("413 Payload Too Large") != std::string::npos);

        std::string rGiantBody(140000, 'A');
        std::string rTooLarge = RawTcpExchangeLocal(18088, "POST /offer HTTP/1.1\r\nContent-Length: 140000\r\n\r\n" + rGiantBody);
        CHECK(rTooLarge.find("413 Payload Too Large") != std::string::npos);
    }

    // Reject unauthorized token (proves signaling thread is still healthy!) & verify /health
    std::string healthResp = RawTcpExchangeLocal(18088, "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    CHECK(healthResp.find("200 OK") != std::string::npos);
    CHECK(healthResp.find("\"transport\":\"webrtc\"") != std::string::npos);

    std::string unauthResp = HttpPostLocal(18088, "/offer", "WRONG", "{\"sdp\":\"v=0\"}");
    CHECK(unauthResp.find("401 Unauthorized") != std::string::npos);

    // /optics requires token and supports live PC->Android optics updates + bounds clamping
    {
        std::string opticsUnauth = RawTcpExchangeLocal(18088, "GET /optics HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
        CHECK(opticsUnauth.find("401 Unauthorized") != std::string::npos);

        std::string opticsInit = RawTcpExchangeLocal(18088, "GET /optics HTTP/1.1\r\nHost: 127.0.0.1\r\nX-VR-Token: TEST1234\r\nConnection: close\r\n\r\n");
        CHECK(opticsInit.find("200 OK") != std::string::npos);
        CHECK(opticsInit.find("\"version\":0") != std::string::npos);
        CHECK(opticsInit.find("\"ipdOffsetPx\":112") != std::string::npos);

        std::string opticsPost = HttpPostLocal(18088, "/optics", "TEST1234",
            "{\"ipdOffsetPx\":500,\"scale\":1.95,\"showTestGrid\":true,\"recenter\":true}");
        CHECK(opticsPost.find("200 OK") != std::string::npos);
        CHECK(opticsPost.find("\"version\":1") != std::string::npos);
        CHECK(opticsPost.find("\"ipdOffsetPx\":240") != std::string::npos);
        CHECK(opticsPost.find("\"showTestGrid\":true") != std::string::npos);
        CHECK(opticsPost.find("\"recenterSeq\":1") != std::string::npos);
    }

    // 4. Real WebRTC receiver PeerConnection (libdatachannel) over loopback ICE + DTLS + SRTP
    rtc::Configuration rxCfg;
    rxCfg.iceServers.clear();
    auto rxPc = std::make_shared<rtc::PeerConnection>(rxCfg);

    std::mutex mu;
    std::condition_variable cv;
    bool gatherDone = false;
    bool connected = false;
    std::atomic<int> srtpPacketsReceived{ 0 };
    std::atomic<size_t> srtpBytesReceived{ 0 };

    rxPc->onGatheringStateChange([&](rtc::PeerConnection::GatheringState gs) {
        if (gs == rtc::PeerConnection::GatheringState::Complete) {
            std::lock_guard<std::mutex> lk(mu);
            gatherDone = true;
            cv.notify_all();
        }
    });
    rxPc->onStateChange([&](rtc::PeerConnection::State st) {
        if (st == rtc::PeerConnection::State::Connected) {
            std::lock_guard<std::mutex> lk(mu);
            connected = true;
            cv.notify_all();
        }
    });

    rtc::Description::Video rxMedia("video", rtc::Description::Direction::RecvOnly);
    rxMedia.addH264Codec(96);
    auto rxTrack = rxPc->addTrack(rxMedia);
    rxTrack->onMessage([&](rtc::binary msg) {
        srtpPacketsReceived.fetch_add(1);
        srtpBytesReceived.fetch_add(msg.size());
    }, nullptr);

    rxPc->setLocalDescription(rtc::Description::Type::Offer);
    {
        std::unique_lock<std::mutex> lk(mu);
        CHECK(cv.wait_for(lk, std::chrono::seconds(4), [&]() { return gatherDone; }));
    }

    auto offerDesc = rxPc->localDescription();
    CHECK(offerDesc.has_value());
    std::string offerSdp = std::string(*offerDesc);

    // Escape offer SDP into JSON
    std::string escSdp;
    for (char c : offerSdp) {
        if (c == '\r') escSdp += "\\r";
        else if (c == '\n') escSdp += "\\n";
        else if (c == '"') escSdp += "\\\"";
        else if (c == '\\') escSdp += "\\\\";
        else escSdp += c;
    }
    std::string httpResp = HttpPostLocal(18088, "/offer", "TEST1234", "{\"type\":\"offer\",\"sdp\":\"" + escSdp + "\"}");
    CHECK(httpResp.find("200 OK") != std::string::npos);

    std::string answerSdp = ExtractAnswerSdp(httpResp);
    CHECK(!answerSdp.empty());
    rxPc->setRemoteDescription(rtc::Description(answerSdp, rtc::Description::Type::Answer));

    {
        std::unique_lock<std::mutex> lk(mu);
        CHECK(cv.wait_for(lk, std::chrono::seconds(10), [&]() { return connected; }));
    }
    std::cout << "Real WebRTC ICE/DTLS/SRTP connected over loopback!\n";

    // Test /unpair with wrong token (401) and valid token (200)
    std::string unpairFail = HttpPostLocal(18088, "/unpair", "BADTOKEN", "{}");
    CHECK(unpairFail.find("401 Unauthorized") != std::string::npos);

    // Wait briefly for SRTP video track open and verify keyframe request triggers forced IDR
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    CHECK(sender.ConsumeKeyframeRequest());
    CHECK(!sender.ConsumeKeyframeRequest());
    CHECK(encoder.RequestKeyFrame());

    // 5. Encode 25 moving H.264 frames and send via real WebRTC SRTP track
    std::vector<uint8_t> bgra(ecfg.width * ecfg.height * 4, 0);
    bool sawForcedIdr = false;
    for (int f = 0; f < 25; ++f) {
        if (f == 12) {
            CHECK(encoder.RequestKeyFrame());
        }
        for (uint32_t y = 0; y < ecfg.height; ++y) {
            for (uint32_t x = 0; x < ecfg.width; ++x) {
                size_t idx = (y * ecfg.width + x) * 4;
                bool bar = ((x + f * 16) % 128) < 32;
                bgra[idx + 0] = bar ? 240 : 20;
                bgra[idx + 1] = bar ? 180 : 30;
                bgra[idx + 2] = bar ? 40 : 60;
                bgra[idx + 3] = 255;
            }
        }
        vr::EncodedPacket pkt;
        CHECK(encoder.EncodeBGRA(bgra.data(), ecfg.width * 4, f * 33333LL, pkt));
        if (f >= 12 && !pkt.annexBData.empty()) {
            std::vector<uint8_t> ksps, kpps;
            bool forcedIdr = false;
            vr::WebRtcSender::ExtractH264ParameterSets(pkt.annexBData, ksps, kpps, forcedIdr);
            if (forcedIdr) sawForcedIdr = true;
        }
        if (!pkt.annexBData.empty()) {
            sender.SendH264Packet(pkt);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    CHECK(sawForcedIdr);

    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    auto st = sender.GetStats();
    std::cout << "WebRTC framesSent=" << st.framesSent
              << ", srtpPacketsReceived=" << srtpPacketsReceived.load()
              << ", srtpBytesReceived=" << srtpBytesReceived.load() << "\n";
    CHECK(st.framesSent > 0);
    CHECK(srtpPacketsReceived.load() > 0);
    CHECK(srtpBytesReceived.load() > 0);

    rxPc->close();
    std::string unpairOk = HttpPostLocal(18088, "/unpair", "TEST1234", "{}");
    CHECK(unpairOk.find("200 OK") != std::string::npos);

    // 6. Verify Android-style offer (mid="0", VP8=96, H264=102) negotiates cleanly after /unpair and delivers SRTP frames
    {
        auto rxPc2 = std::make_shared<rtc::PeerConnection>(rxCfg);
        std::mutex mu2;
        std::condition_variable cv2;
        bool gather2 = false;
        bool conn2 = false;
        std::atomic<int> pkts2{ 0 };
        rxPc2->onGatheringStateChange([&](rtc::PeerConnection::GatheringState gs) {
            if (gs == rtc::PeerConnection::GatheringState::Complete) {
                std::lock_guard<std::mutex> lk(mu2);
                gather2 = true;
                cv2.notify_all();
            }
        });
        rxPc2->onStateChange([&](rtc::PeerConnection::State st2) {
            if (st2 == rtc::PeerConnection::State::Connected) {
                std::lock_guard<std::mutex> lk(mu2);
                conn2 = true;
                cv2.notify_all();
            }
        });
        rtc::Description::Video androidStyleMedia("0", rtc::Description::Direction::RecvOnly);
        androidStyleMedia.addVP8Codec(96);
        androidStyleMedia.addH264Codec(102, "level-asymmetry-allowed=1;packetization-mode=1;profile-level-id=42e01f");
        auto rxTrack2 = rxPc2->addTrack(androidStyleMedia);
        rxTrack2->onMessage([&](rtc::binary) { pkts2.fetch_add(1); }, nullptr);
        rxPc2->setLocalDescription(rtc::Description::Type::Offer);
        {
            std::unique_lock<std::mutex> lk(mu2);
            CHECK(cv2.wait_for(lk, std::chrono::seconds(4), [&]() { return gather2; }));
        }
        std::string esc2;
        for (char c : std::string(*rxPc2->localDescription())) {
            if (c == '\r') esc2 += "\\r";
            else if (c == '\n') esc2 += "\\n";
            else if (c == '"') esc2 += "\\\"";
            else if (c == '\\') esc2 += "\\\\";
            else esc2 += c;
        }
        std::string resp2 = HttpPostLocal(18088, "/offer", "TEST1234", "{\"type\":\"offer\",\"sdp\":\"" + esc2 + "\"}");
        CHECK(resp2.find("200 OK") != std::string::npos);
        CHECK(resp2.find("\"payloadType\":102") != std::string::npos);
        std::string ans2 = ExtractAnswerSdp(resp2);
        CHECK(ans2.find("a=mid:0") != std::string::npos);
        rxPc2->setRemoteDescription(rtc::Description(ans2, rtc::Description::Type::Answer));
        {
            std::unique_lock<std::mutex> lk(mu2);
            CHECK(cv2.wait_for(lk, std::chrono::seconds(10), [&]() { return conn2; }));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        CHECK(sender.ConsumeKeyframeRequest());
        CHECK(encoder.RequestKeyFrame());
        for (int f = 0; f < 5; ++f) {
            vr::EncodedPacket pkt2;
            CHECK(encoder.EncodeBGRA(bgra.data(), ecfg.width * 4, (30 + f) * 33333LL, pkt2));
            if (!pkt2.annexBData.empty()) {
                sender.SendH264Packet(pkt2);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        CHECK(pkts2.load() > 0);
        rxPc2->close();
    }

    sender.Stop();
    encoder.Shutdown();
    std::cout << "test_webrtc_loopback: ALL PASSED\n";
    return 0;
}
