#include "vr/h264_encoder.hpp"
#include "vr/logger.hpp"

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <codecapi.h>
#include <icodecapi.h>
#include <wrl/client.h>

#include <chrono>
#include <cstring>
#include <thread>

using Microsoft::WRL::ComPtr;

namespace vr {

namespace {

bool EnsureMediaFoundationStarted() {
    static bool started = (MFStartup(MF_VERSION) == S_OK);
    return started;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), size, nullptr, nullptr);
    return out;
}

// Fast BT.601 BGRA32 -> NV12 conversion for Media Foundation H.264 MFT input
void BgraToNv12(const uint8_t* bgra, uint32_t bgraStride, uint32_t w, uint32_t h, uint8_t* nv12Out) {
    uint8_t* yPlane = nv12Out;
    uint8_t* uvPlane = nv12Out + (w * h);

    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* row = bgra + y * bgraStride;
        uint8_t* yRow = yPlane + y * w;
        for (uint32_t x = 0; x < w; ++x) {
            uint8_t b = row[x * 4 + 0];
            uint8_t g = row[x * 4 + 1];
            uint8_t r = row[x * 4 + 2];
            int yVal = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
            yRow[x] = static_cast<uint8_t>(yVal < 0 ? 0 : (yVal > 255 ? 255 : yVal));
        }
    }

    for (uint32_t y = 0; y < h; y += 2) {
        const uint8_t* row = bgra + y * bgraStride;
        uint8_t* uvRow = uvPlane + (y / 2) * w;
        for (uint32_t x = 0; x < w; x += 2) {
            uint8_t b = row[x * 4 + 0];
            uint8_t g = row[x * 4 + 1];
            uint8_t r = row[x * 4 + 2];
            int uVal = ((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128;
            int vVal = ((112 * r - 94 * g - 18 * b + 128) >> 8) + 128;
            uvRow[x + 0] = static_cast<uint8_t>(uVal < 0 ? 0 : (uVal > 255 ? 255 : uVal));
            uvRow[x + 1] = static_cast<uint8_t>(vVal < 0 ? 0 : (vVal > 255 ? 255 : vVal));
        }
    }
}

} // namespace

struct H264Encoder::Impl {
    bool comStarted = false;
    bool mfStarted = false;
    bool isAsync = false;
    ComPtr<IMFTransform> mft;
    ComPtr<IMFMediaEventGenerator> eventGen;
    DWORD inStreamId = 0;
    DWORD outStreamId = 0;
    bool outHasOwnBuffer = false;
    std::vector<uint8_t> nv12Scratch;
};

H264Encoder::~H264Encoder() {
    Shutdown();
}

EncoderProbeResult H264Encoder::ProbeCapabilities() {
    EncoderProbeResult res;
    if (HMODULE nvenc = LoadLibraryW(L"nvEncodeAPI64.dll")) {
        res.nvencDllPresent = true;
        using GetMaxVer_t = uint32_t(__stdcall*)(uint32_t*);
        if (auto fn = reinterpret_cast<GetMaxVer_t>(GetProcAddress(nvenc, "NvEncodeAPIGetMaxSupportedVersion"))) {
            uint32_t ver = 0;
            if (fn(&ver) == 0) {
                res.nvencMaxApiMajor = ver >> 4;
                res.nvencMaxApiMinor = ver & 0xF;
            }
        }
        FreeLibrary(nvenc);
    }

    if (EnsureMediaFoundationStarted()) {
        MFT_REGISTER_TYPE_INFO outType = { MFMediaType_Video, MFVideoFormat_H264 };
        IMFActivate** acts = nullptr;
        UINT32 count = 0;
        if (SUCCEEDED(MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER,
                                nullptr, &outType, &acts, &count))) {
            for (UINT32 i = 0; i < count; ++i) {
                WCHAR* name = nullptr;
                UINT32 len = 0;
                if (SUCCEEDED(acts[i]->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute, &name, &len))) {
                    res.hwMftNames.push_back(WideToUtf8(name));
                    CoTaskMemFree(name);
                }
                acts[i]->Release();
            }
            CoTaskMemFree(acts);
        }

        acts = nullptr;
        count = 0;
        if (SUCCEEDED(MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_ASYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER,
                                nullptr, &outType, &acts, &count))) {
            for (UINT32 i = 0; i < count; ++i) {
                WCHAR* name = nullptr;
                UINT32 len = 0;
                if (SUCCEEDED(acts[i]->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute, &name, &len))) {
                    res.swMftNames.push_back(WideToUtf8(name));
                    CoTaskMemFree(name);
                }
                acts[i]->Release();
            }
            CoTaskMemFree(acts);
        }
    }
    return res;
}

bool H264Encoder::Initialize(const EncoderConfig& cfg) {
    Shutdown();
    cfg_ = cfg;
    impl_ = new Impl();

    HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    impl_->comStarted = (comHr == S_OK);

    if (!EnsureMediaFoundationStarted()) {
        LogError("H264Encoder", "MFStartup failed");
        Shutdown();
        return false;
    }
    impl_->mfStarted = false; // managed process-wide by EnsureMediaFoundationStarted()

    MFT_REGISTER_TYPE_INFO outType = { MFMediaType_Video, MFVideoFormat_H264 };
    auto tryActivateList = [&](DWORD flags, EncoderBackend candidateBackend) -> bool {
        IMFActivate** acts = nullptr;
        UINT32 count = 0;
        if (FAILED(MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, flags, nullptr, &outType, &acts, &count)) || count == 0) {
            return false;
        }
        bool ok = false;
        for (UINT32 i = 0; i < count && !ok; ++i) {
            WCHAR* name = nullptr;
            UINT32 len = 0;
            std::string friendlyName = "Unknown MFT";
            if (SUCCEEDED(acts[i]->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute, &name, &len))) {
                friendlyName = WideToUtf8(name);
                CoTaskMemFree(name);
            }

            ComPtr<IMFTransform> mft;
            if (FAILED(acts[i]->ActivateObject(IID_PPV_ARGS(&mft)))) {
                LogWarn("H264Encoder", "ActivateObject failed for " + friendlyName);
                continue;
            }

            bool isAsync = false;
            ComPtr<IMFAttributes> attrs;
            if (SUCCEEDED(mft->GetAttributes(&attrs))) {
                UINT32 asyncAttr = 0;
                if (SUCCEEDED(attrs->GetUINT32(MF_TRANSFORM_ASYNC, &asyncAttr)) && asyncAttr) {
                    attrs->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
                    isAsync = true;
                }
            }

            ComPtr<IMFMediaType> outMt;
            MFCreateMediaType(&outMt);
            outMt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            outMt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
            outMt->SetUINT32(MF_MT_AVG_BITRATE, cfg_.bitrateBps);
            MFSetAttributeSize(outMt.Get(), MF_MT_FRAME_SIZE, cfg_.width, cfg_.height);
            MFSetAttributeRatio(outMt.Get(), MF_MT_FRAME_RATE, cfg_.fps, 1);
            outMt->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            outMt->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Base);

            HRESULT hrOut = mft->SetOutputType(0, outMt.Get(), 0);
            if (FAILED(hrOut)) {
                LogWarn("H264Encoder", "SetOutputType failed for " + friendlyName + " hr=" + std::to_string(hrOut));
                continue;
            }

            ComPtr<IMFMediaType> inMt;
            MFCreateMediaType(&inMt);
            inMt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            inMt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
            MFSetAttributeSize(inMt.Get(), MF_MT_FRAME_SIZE, cfg_.width, cfg_.height);
            MFSetAttributeRatio(inMt.Get(), MF_MT_FRAME_RATE, cfg_.fps, 1);
            inMt->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);

            HRESULT hrIn = mft->SetInputType(0, inMt.Get(), 0);
            if (FAILED(hrIn)) {
                LogWarn("H264Encoder", "SetInputType failed for " + friendlyName + " hr=" + std::to_string(hrIn));
                continue;
            }

            ComPtr<ICodecAPI> codecApi;
            if (SUCCEEDED(mft.As(&codecApi))) {
                VARIANT v{};
                v.vt = VT_BOOL;
                v.boolVal = VARIANT_TRUE;
                codecApi->SetValue(&CODECAPI_AVLowLatencyMode, &v);

                VARIANT gop{};
                gop.vt = VT_UI4;
                gop.ulVal = cfg_.fps > 0 ? cfg_.fps : 30;
                codecApi->SetValue(&CODECAPI_AVEncMPVGOPSize, &gop);
            }

            MFT_OUTPUT_STREAM_INFO osi{};
            if (SUCCEEDED(mft->GetOutputStreamInfo(0, &osi))) {
                impl_->outHasOwnBuffer = (osi.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) != 0;
            }

            mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
            mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);

            impl_->mft = mft;
            impl_->isAsync = isAsync;
            if (isAsync) {
                mft.As(&impl_->eventGen);
            }
            if (candidateBackend == EncoderBackend::MediaFoundationHardware &&
                friendlyName.find("NVIDIA") != std::string::npos) {
                backend_ = EncoderBackend::NvencHardware;
            } else {
                backend_ = candidateBackend;
            }
            LogInfo("H264Encoder", "Selected encoder: " + friendlyName + " (" + ActiveBackendName() + ")");
            ok = true;
        }
        for (UINT32 i = 0; i < count; ++i) acts[i]->Release();
        CoTaskMemFree(acts);
        return ok;
    };

    bool initialized = false;
    if (cfg_.preferHardware) {
        initialized = tryActivateList(MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER,
                                      EncoderBackend::MediaFoundationHardware);
    }
    if (!initialized) {
        initialized = tryActivateList(MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_ASYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER,
                                      EncoderBackend::MediaFoundationSoftware);
    }

    if (!initialized) {
        LogError("H264Encoder", "No H.264 MFT could be initialized");
        Shutdown();
        return false;
    }

    impl_->nv12Scratch.resize(static_cast<size_t>(cfg_.width) * cfg_.height * 3 / 2);
    return true;
}

bool H264Encoder::RequestKeyFrame() {
    if (!impl_ || !impl_->mft) return false;
    ComPtr<ICodecAPI> codecApi;
    if (FAILED(impl_->mft.As(&codecApi))) return false;
    VARIANT v{};
    v.vt = VT_UI4;
    v.ulVal = 1;
    return SUCCEEDED(codecApi->SetValue(&CODECAPI_AVEncVideoForceKeyFrame, &v));
}

bool H264Encoder::EncodeBGRA(const uint8_t* bgra, uint32_t strideBytes, int64_t timestampUs, EncodedPacket& outPacket) {
    if (!impl_ || !impl_->mft || !bgra) return false;
    auto t0 = std::chrono::steady_clock::now();

    BgraToNv12(bgra, strideBytes, cfg_.width, cfg_.height, impl_->nv12Scratch.data());

    ComPtr<IMFMediaBuffer> inBuf;
    DWORD nv12Size = static_cast<DWORD>(impl_->nv12Scratch.size());
    if (FAILED(MFCreateMemoryBuffer(nv12Size, &inBuf))) return false;

    BYTE* dst = nullptr;
    if (SUCCEEDED(inBuf->Lock(&dst, nullptr, nullptr))) {
        std::memcpy(dst, impl_->nv12Scratch.data(), nv12Size);
        inBuf->Unlock();
        inBuf->SetCurrentLength(nv12Size);
    }

    ComPtr<IMFSample> inSample;
    MFCreateSample(&inSample);
    inSample->AddBuffer(inBuf.Get());
    inSample->SetSampleTime(timestampUs * 10); // 100-ns units
    inSample->SetSampleDuration(10'000'000 / cfg_.fps);

    if (impl_->isAsync && impl_->eventGen) {
        // Wait for METransformNeedInput
        for (int tries = 0; tries < 20; ++tries) {
            ComPtr<IMFMediaEvent> ev;
            if (FAILED(impl_->eventGen->GetEvent(0, &ev))) break;
            MediaEventType met = MEUnknown;
            ev->GetType(&met);
            if (met == METransformNeedInput) break;
            if (met == METransformHaveOutput) {
                MFT_OUTPUT_DATA_BUFFER odb{};
                DWORD status = 0;
                if (SUCCEEDED(impl_->mft->ProcessOutput(0, 1, &odb, &status)) && odb.pSample) {
                    ComPtr<IMFMediaBuffer> buf;
                    if (SUCCEEDED(odb.pSample->ConvertToContiguousBuffer(&buf))) {
                        BYTE* ptr = nullptr;
                        DWORD len = 0;
                        if (SUCCEEDED(buf->Lock(&ptr, nullptr, &len))) {
                            outPacket.annexBData.insert(outPacket.annexBData.end(), ptr, ptr + len);
                            buf->Unlock();
                        }
                    }
                    odb.pSample->Release();
                }
                if (odb.pEvents) odb.pEvents->Release();
            }
        }
    }

    HRESULT hr = impl_->mft->ProcessInput(0, inSample.Get(), 0);
    if (FAILED(hr)) return false;

    outPacket.sequence = ++encodedFrames_;
    outPacket.timestampUs = timestampUs;

    if (impl_->isAsync && impl_->eventGen) {
        ComPtr<IMFMediaEvent> ev;
        if (SUCCEEDED(impl_->eventGen->GetEvent(MF_EVENT_FLAG_NO_WAIT, &ev))) {
            MediaEventType met = MEUnknown;
            ev->GetType(&met);
            if (met == METransformHaveOutput) {
                MFT_OUTPUT_DATA_BUFFER odb{};
                DWORD status = 0;
                if (SUCCEEDED(impl_->mft->ProcessOutput(0, 1, &odb, &status)) && odb.pSample) {
                    ComPtr<IMFMediaBuffer> buf;
                    if (SUCCEEDED(odb.pSample->ConvertToContiguousBuffer(&buf))) {
                        BYTE* ptr = nullptr;
                        DWORD len = 0;
                        if (SUCCEEDED(buf->Lock(&ptr, nullptr, &len))) {
                            outPacket.annexBData.insert(outPacket.annexBData.end(), ptr, ptr + len);
                            buf->Unlock();
                        }
                    }
                    odb.pSample->Release();
                }
                if (odb.pEvents) odb.pEvents->Release();
            }
        }
        auto t1 = std::chrono::steady_clock::now();
        lastEncodeMs_ = std::chrono::duration<double, std::milli>(t1 - t0).count();
        return true;
    }

    MFT_OUTPUT_DATA_BUFFER odb{};
    ComPtr<IMFSample> outSample;
    ComPtr<IMFMediaBuffer> outBuf;
    if (!impl_->outHasOwnBuffer) {
        MFCreateSample(&outSample);
        MFCreateMemoryBuffer(cfg_.width * cfg_.height, &outBuf);
        outSample->AddBuffer(outBuf.Get());
        odb.pSample = outSample.Get();
    }

    DWORD status = 0;
    hr = impl_->mft->ProcessOutput(0, 1, &odb, &status);
    if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
        // Buffering initial frame; valid for B-frame/lookahead or async MFT
        auto t1 = std::chrono::steady_clock::now();
        lastEncodeMs_ = std::chrono::duration<double, std::milli>(t1 - t0).count();
        return true;
    }
    if (SUCCEEDED(hr) && odb.pSample) {
        ComPtr<IMFMediaBuffer> buf;
        if (SUCCEEDED(odb.pSample->ConvertToContiguousBuffer(&buf))) {
            BYTE* ptr = nullptr;
            DWORD len = 0;
            if (SUCCEEDED(buf->Lock(&ptr, nullptr, &len))) {
                outPacket.annexBData.assign(ptr, ptr + len);
                buf->Unlock();
            }
        }
        UINT32 cleanPoint = 0;
        if (SUCCEEDED(odb.pSample->GetUINT32(MFSampleExtension_CleanPoint, &cleanPoint))) {
            outPacket.isKeyFrame = cleanPoint != 0;
        }
        if (impl_->outHasOwnBuffer) odb.pSample->Release();
    }
    if (odb.pEvents) odb.pEvents->Release();

    auto t1 = std::chrono::steady_clock::now();
    lastEncodeMs_ = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return true;
}

void H264Encoder::Shutdown() {
    if (impl_) {
        bool wasAsync = impl_->isAsync;
        if (impl_->mft) {
            impl_->mft->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
            impl_->mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
            ComPtr<IMFShutdown> mfShutdown;
            if (SUCCEEDED(impl_->mft.As(&mfShutdown))) {
                mfShutdown->Shutdown();
            }
            impl_->eventGen.Reset();
            impl_->mft.Reset();
        } else {
            impl_->eventGen.Reset();
        }
        if (wasAsync) {
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        if (impl_->mfStarted) {
            MFShutdown();
            impl_->mfStarted = false;
        }
        if (impl_->comStarted) {
            CoUninitialize();
            impl_->comStarted = false;
        }
        delete impl_;
        impl_ = nullptr;
    }
    backend_ = EncoderBackend::None;
}

std::string H264Encoder::ActiveBackendName() const {
    switch (backend_) {
        case EncoderBackend::NvencHardware: return "NVENC Hardware H.264";
        case EncoderBackend::MediaFoundationHardware: return "Media Foundation Hardware H.264";
        case EncoderBackend::MediaFoundationSoftware: return "Media Foundation Software H.264";
        default: return "None";
    }
}

} // namespace vr
