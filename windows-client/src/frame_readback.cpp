#include "vr/frame_readback.hpp"
#include "vr/logger.hpp"
#include <cstring>

namespace vr {

bool FrameReadback::ReadbackBGRA(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* srcTex, CpuBgraFrame& out) {
    if (!device || !ctx || !srcTex) return false;

    D3D11_TEXTURE2D_DESC srcDesc{};
    srcTex->GetDesc(&srcDesc);
    if (srcDesc.Width < 2 || srcDesc.Height < 2) return false;

    if (!stagingTex_ || texW_ != srcDesc.Width || texH_ != srcDesc.Height) {
        D3D11_TEXTURE2D_DESC stDesc{};
        stDesc.Width = srcDesc.Width;
        stDesc.Height = srcDesc.Height;
        stDesc.MipLevels = 1;
        stDesc.ArraySize = 1;
        stDesc.Format = srcDesc.Format;
        stDesc.SampleDesc.Count = 1;
        stDesc.Usage = D3D11_USAGE_STAGING;
        stDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

        stagingTex_.Reset();
        if (FAILED(device->CreateTexture2D(&stDesc, nullptr, &stagingTex_))) {
            LogError("FrameReadback", "Failed to create staging texture");
            return false;
        }
        texW_ = srcDesc.Width;
        texH_ = srcDesc.Height;
    }

    ctx->CopyResource(stagingTex_.Get(), srcTex);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    HRESULT hr = ctx->Map(stagingTex_.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) {
        LogWarn("FrameReadback", "Map staging texture failed");
        return false;
    }

    // Clamp to even dimensions for NV12 / H.264 encoder compatibility
    uint32_t evenW = srcDesc.Width & ~1u;
    uint32_t evenH = srcDesc.Height & ~1u;
    uint32_t dstStride = evenW * 4;
    out.width = evenW;
    out.height = evenH;
    out.strideBytes = dstStride;
    out.bgra.resize(static_cast<size_t>(dstStride) * evenH);

    const uint8_t* srcRow = static_cast<const uint8_t*>(mapped.pData);
    uint8_t* dstRow = out.bgra.data();
    for (uint32_t y = 0; y < evenH; ++y) {
        std::memcpy(dstRow + y * dstStride, srcRow + y * mapped.RowPitch, dstStride);
    }

    ctx->Unmap(stagingTex_.Get(), 0);
    return true;
}

void FrameReadback::Reset() {
    stagingTex_.Reset();
    texW_ = 0;
    texH_ = 0;
}

} // namespace vr
