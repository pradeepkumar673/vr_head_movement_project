#include "vr/h264_encoder.hpp"
#include "vr/webrtc_sender.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iostream>
#include <vector>

#pragma comment(lib, "ws2_32.lib")

#define CHECK(cond) do { if (!(cond)) { std::cerr << "CHECK FAILED: " #cond " at line " << __LINE__ << "\n"; return 1; } } while(0)

int main() {
    std::cout << std::unitbuf;
    CHECK(vr::WebRtcSender::IsPrivateOrLoopbackIpv4("127.0.0.1"));
    CHECK(vr::WebRtcSender::IsPrivateOrLoopbackIpv4("192.168.43.1"));
    CHECK(vr::WebRtcSender::IsPrivateOrLoopbackIpv4("10.0.0.5"));
    CHECK(!vr::WebRtcSender::IsPrivateOrLoopbackIpv4("8.8.8.8"));
    CHECK(!vr::WebRtcSender::IsPrivateOrLoopbackIpv4("1.1.1.1"));

    auto probe = vr::H264Encoder::ProbeCapabilities();
    std::cout << "NVENC DLL: " << (probe.nvencDllPresent ? "YES" : "NO")
              << " (" << probe.nvencMaxApiMajor << "." << probe.nvencMaxApiMinor << ")\n";
    std::cout << "HW H264 MFTs: " << probe.hwMftNames.size()
              << ", SW/Sync/Async H264 MFTs: " << probe.swMftNames.size() << "\n";

    vr::H264Encoder encoder;
    vr::EncoderConfig ecfg;
    ecfg.width = 640;
    ecfg.height = 360;
    ecfg.fps = 30;
    ecfg.bitrateBps = 2'000'000;
    CHECK(encoder.Initialize(ecfg));
    std::cout << "Initialized encoder: " << encoder.ActiveBackendName() << "\n";

    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET rxSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    CHECK(rxSock != INVALID_SOCKET);
    sockaddr_in rxAddr{};
    rxAddr.sin_family = AF_INET;
    rxAddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    rxAddr.sin_port = htons(15004);
    CHECK(bind(rxSock, reinterpret_cast<sockaddr*>(&rxAddr), sizeof(rxAddr)) == 0);
    DWORD timeoutMs = 50;
    setsockopt(rxSock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

    vr::WebRtcSender sender;
    CHECK(sender.Start(18088));
    CHECK(!sender.SetPeerEndpoint("8.8.8.8", 5004));
    CHECK(sender.SetPeerEndpoint("127.0.0.1", 15004));

    std::vector<uint8_t> bgra(ecfg.width * ecfg.height * 4, 0);
    size_t totalAnnexBBytes = 0;
    int rtpReceived = 0;

    for (int f = 0; f < 20; ++f) {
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
        if (!pkt.annexBData.empty()) {
            totalAnnexBBytes += pkt.annexBData.size();
            CHECK(sender.SendH264Packet(pkt));
        }

        uint8_t rxBuf[1600]{};
        int n = recv(rxSock, reinterpret_cast<char*>(rxBuf), sizeof(rxBuf), 0);
        while (n > 12) {
            CHECK((rxBuf[1] & 0x7F) == 96);
            ++rtpReceived;
            n = recv(rxSock, reinterpret_cast<char*>(rxBuf), sizeof(rxBuf), 0);
        }
    }

    auto st = sender.GetStats();
    std::cout << "Encoded bytes=" << totalAnnexBBytes
              << ", RTP sent=" << st.packetsSent
              << ", RTP received=" << rtpReceived
              << ", lastEncodeMs=" << encoder.LastEncodeLatencyMs() << "\n";
    CHECK(totalAnnexBBytes > 0);
    CHECK(st.packetsSent > 0);
    CHECK(rtpReceived > 0);

    sender.Stop();
    encoder.Shutdown();
    closesocket(rxSock);
    std::cout << "test_encoder_and_rtp: ALL PASSED\n";
    return 0;
}
