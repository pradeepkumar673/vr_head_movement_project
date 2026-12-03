#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <d3d11.h>
#include <wrl/client.h>

namespace vr {

enum class EncoderBackend {
    None,
    NvencHardware,
    MediaFoundationHardware,
    MediaFoundationSoftware
};

struct EncoderConfig {
    uint32_t width = 1280;
    uint32_t height = 720;
    uint32_t fps = 60;
    uint32_t bitrateBps = 8'000'000;
    bool preferHardware = true;
};

struct EncodedPacket {
    uint64_t sequence = 0;
    int64_t timestampUs = 0;
    bool isKeyFrame = false;
    std::vector<uint8_t> annexBData;
};

struct EncoderProbeResult {
    bool nvencDllPresent = false;
    uint32_t nvencMaxApiMajor = 0;
    uint32_t nvencMaxApiMinor = 0;
    std::vector<std::string> hwMftNames;
    std::vector<std::string> swMftNames;
};

class H264Encoder {
public:
    H264Encoder() = default;
    ~H264Encoder();

    static EncoderProbeResult ProbeCapabilities();

    bool Initialize(const EncoderConfig& cfg);
    void Shutdown();

    // Encodes a BGRA32 CPU buffer (or converted from GPU texture) into H.264 Annex-B NALUs.
    bool EncodeBGRA(const uint8_t* bgra, uint32_t strideBytes, int64_t timestampUs, EncodedPacket& outPacket);

    // Requests an immediate IDR keyframe (with SPS/PPS) on the next encoded frame.
    bool RequestKeyFrame();

    EncoderBackend ActiveBackend() const { return backend_; }
    std::string ActiveBackendName() const;
    const EncoderConfig& Config() const { return cfg_; }
    uint64_t EncodedFrames() const { return encodedFrames_; }
    double LastEncodeLatencyMs() const { return lastEncodeMs_; }

private:
    struct Impl;
    Impl* impl_ = nullptr;
    EncoderConfig cfg_{};
    EncoderBackend backend_ = EncoderBackend::None;
    uint64_t encodedFrames_ = 0;
    double lastEncodeMs_ = 0.0;
};

} // namespace vr
