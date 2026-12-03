#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdint>
#include <vector>

namespace vr {

struct CpuBgraFrame {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t strideBytes = 0;
    std::vector<uint8_t> bgra;
};

// Reusable GPU->CPU staging readback helper. Handles dynamic resolution changes and even-dimension clamping for NV12.
class FrameReadback {
public:
    bool ReadbackBGRA(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* srcTex, CpuBgraFrame& out);
    void Reset();

private:
    Microsoft::WRL::ComPtr<ID3D11Texture2D> stagingTex_;
    uint32_t texW_ = 0;
    uint32_t texH_ = 0;
};

} // namespace vr
