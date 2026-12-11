#include "vr/ets2_camera_bridge.hpp"
#include "vr/logger.hpp"

#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace vr {

namespace {

// Standard FreeTrack2.0 / OpenTrack shared memory layout ("FT_SharedMem")
#pragma pack(push, 1)
struct FTData {
    int32_t dataID;
    int32_t camWidth;
    int32_t camHeight;
    float yaw;   // radians
    float pitch; // radians
    float roll;  // radians
    float x;
    float y;
    float z;
    float rawyaw;
    float rawpitch;
    float rawroll;
    float rawx;
    float rawy;
    float rawz;
    float x1, y1, x2, y2, x3, y3, x4, y4;
};
struct FTMemMap {
    FTData data;
    int32_t gameId;
    uint8_t tableInts[8];
    int32_t gameId2;
};
#pragma pack(pop)

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

float Clampf(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

class ScopedMutexGuard {
public:
    explicit ScopedMutexGuard(void* mutexHandle) : h_(static_cast<HANDLE>(mutexHandle)) {
        if (h_) {
            const DWORD res = WaitForSingleObject(h_, 5);
            locked_ = (res == WAIT_OBJECT_0 || res == WAIT_ABANDONED);
        }
    }
    ~ScopedMutexGuard() {
        if (locked_ && h_) {
            ReleaseMutex(h_);
        }
    }
private:
    HANDLE h_ = nullptr;
    bool locked_ = false;
};

// Parse OpenTrack's 22-hex-char FTN_ID field into the 8-byte little-endian word table expected by NPClient64.dll.
bool ParseFtnIdKey(const std::string& hex, std::array<uint8_t, 8>& out) {
    if (hex.size() != 22) return false;
    unsigned int b[11]{};
    const int parsed = std::sscanf(
        hex.c_str(),
        "%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x",
        &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6], &b[7], &b[8], &b[9], &b[10]);
    if (parsed != 11) return false;
    out[0] = static_cast<uint8_t>(b[5]);
    out[1] = static_cast<uint8_t>(b[4]);
    out[2] = static_cast<uint8_t>(b[3]);
    out[3] = static_cast<uint8_t>(b[2]);
    out[4] = static_cast<uint8_t>(b[9]);
    out[5] = static_cast<uint8_t>(b[8]);
    out[6] = static_cast<uint8_t>(b[7]);
    out[7] = static_cast<uint8_t>(b[6]);
    return true;
}

bool LookupCipherFromOpenTrackCsv(int32_t gameId, std::array<uint8_t, 8>& out) {
    wchar_t pathBuf[MAX_PATH]{};
    DWORD bytes = sizeof(pathBuf);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\NaturalPoint\\NATURALPOINT\\NPClient Location",
                     L"Path",
                     RRF_RT_REG_SZ,
                     nullptr,
                     pathBuf,
                     &bytes) != ERROR_SUCCESS) {
        return false;
    }
    std::filesystem::path modulesDir(pathBuf);
    if (modulesDir.filename().empty()) {
        modulesDir = modulesDir.parent_path();
    }
    const std::filesystem::path csvPath =
        modulesDir.parent_path() / "doc" / "settings" / "facetracknoir supported games.csv";
    std::ifstream in(csvPath);
    if (!in.is_open()) return false;

    const std::string targetId = std::to_string(gameId);
    std::string line;
    while (std::getline(in, line)) {
        std::vector<std::string> cols;
        std::stringstream ss(line);
        std::string item;
        while (std::getline(ss, item, ';')) {
            cols.push_back(item);
        }
        if (cols.size() >= 8 && cols[6] == targetId) {
            std::string ftn = cols[7];
            while (!ftn.empty() && (ftn.back() == '\r' || ftn.back() == '\n' || ftn.back() == ' ')) {
                ftn.pop_back();
            }
            if (ParseFtnIdKey(ftn, out)) {
                return true;
            }
        }
    }
    return false;
}

bool ResolveTrackIrCipher(int32_t gameId, std::array<uint8_t, 8>& out) {
    switch (gameId) {
        case 13602: // Euro Truck Simulator / Euro Truck Simulator 2
            out = { 0x8B, 0xFF, 0x4B, 0x1B, 0x66, 0x29, 0xA3, 0x3E };
            return true;
        case 13603: // American Truck Simulator
            out = { 0x04, 0x14, 0xF5, 0xF6, 0xD3, 0x5E, 0x65, 0x00 };
            return true;
        case 13601: // 18 Wheels of Steel: Haulin'
            out = { 0xF3, 0x72, 0xF1, 0x21, 0x21, 0xA0, 0x16, 0x51 };
            return true;
        default:
            return LookupCipherFromOpenTrackCsv(gameId, out);
    }
}

} // namespace

Ets2CameraBridge::~Ets2CameraBridge() {
    Shutdown();
}

bool Ets2CameraBridge::Initialize() {
    Shutdown();
    HANDLE hMutex = CreateMutexW(nullptr, FALSE, L"FT_Mutext");
    HANDLE hMap = CreateFileMappingW(
        INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(FTMemMap), L"FT_SharedMem");
    if (!hMap) {
        if (hMutex) CloseHandle(hMutex);
        LogError("Ets2CameraBridge", "CreateFileMappingW(FT_SharedMem) failed");
        return false;
    }
    const bool alreadyExists = (GetLastError() == ERROR_ALREADY_EXISTS);
    void* view = MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(FTMemMap));
    if (!view) {
        CloseHandle(hMap);
        if (hMutex) CloseHandle(hMutex);
        LogError("Ets2CameraBridge", "MapViewOfFile failed");
        return false;
    }

    hMutex_ = hMutex;
    hMapFile_ = hMap;
    mappedView_ = view;
    {
        ScopedMutexGuard guard(hMutex_);
        auto* mem = static_cast<FTMemMap*>(mappedView_);
        if (!alreadyExists) {
            std::memset(mem, 0, sizeof(FTMemMap));
        } else {
            // Preserve mem->gameId / tableInts / gameId2 if the game launched first and opened NPClient64.dll.
            std::memset(&mem->data, 0, sizeof(FTData));
        }
        mem->data.camWidth = 640;
        mem->data.camHeight = 480;
        SyncTrackIrHandshakeLocked();
    }
    LogInfo("Ets2CameraBridge", "Initialized FT_SharedMem (3-DoF yaw/pitch/roll; translation=0)");
    return true;
}

void Ets2CameraBridge::Shutdown() {
    Neutralize();
    enabled_.store(false);
    {
        std::lock_guard<std::mutex> lock(mu_);
        negotiatedGameId_ = 0;
    }
    if (mappedView_) {
        UnmapViewOfFile(mappedView_);
        mappedView_ = nullptr;
    }
    if (hMapFile_) {
        CloseHandle(static_cast<HANDLE>(hMapFile_));
        hMapFile_ = nullptr;
    }
    if (hMutex_) {
        CloseHandle(static_cast<HANDLE>(hMutex_));
        hMutex_ = nullptr;
    }
}

void Ets2CameraBridge::SyncTrackIrHandshakeLocked() {
    if (!mappedView_) return;
    auto* mem = static_cast<FTMemMap*>(mappedView_);
    const int32_t gid = mem->gameId;
    if (gid == 0 || gid == mem->gameId2) return;

    std::array<uint8_t, 8> table{};
    if (!ResolveTrackIrCipher(gid, table)) {
        if (negotiatedGameId_ != gid) {
            negotiatedGameId_ = gid;
            LogWarn("Ets2CameraBridge", "Unknown TrackIR gameId=" + std::to_string(gid) + "; no cipher table entry");
        }
        return;
    }
    std::memcpy(mem->tableInts, table.data(), table.size());
    mem->gameId2 = gid;
    if (negotiatedGameId_ != gid) {
        negotiatedGameId_ = gid;
        LogInfo("Ets2CameraBridge", "Negotiated TrackIR cipher for gameId=" + std::to_string(gid));
    }
}

void Ets2CameraBridge::SetConfig(const Ets2BridgeConfig& cfg) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        cfg_ = cfg;
        enabled_.store(cfg.enabled);
    }
    if (!cfg.enabled) {
        Neutralize();
    }
}

void Ets2CameraBridge::SetEnabled(bool enabled) {
    enabled_.store(enabled);
    {
        std::lock_guard<std::mutex> lock(mu_);
        cfg_.enabled = enabled;
    }
    if (!enabled) {
        Neutralize();
    }
}

void Ets2CameraBridge::ApplySample(const TrackingSample& sample) {
    if (!enabled_.load() || !mappedView_) return;
    if (!std::isfinite(sample.yawDeg) || !std::isfinite(sample.pitchDeg) || !std::isfinite(sample.rollDeg)) {
        return;
    }

    Ets2BridgeConfig cfgCopy;
    {
        std::lock_guard<std::mutex> lock(mu_);
        cfgCopy = cfg_;
        lastSampleTime_ = std::chrono::steady_clock::now();
        hasActivePose_ = true;
    }

    float y = sample.yawDeg * (cfgCopy.invertYaw ? -1.0f : 1.0f) * cfgCopy.yawScale;
    float p = sample.pitchDeg * (cfgCopy.invertPitch ? -1.0f : 1.0f) * cfgCopy.pitchScale;
    float r = sample.rollDeg * (cfgCopy.invertRoll ? -1.0f : 1.0f) * cfgCopy.rollScale;

    y = Clampf(y, -cfgCopy.maxYawDeg, cfgCopy.maxYawDeg);
    p = Clampf(p, -cfgCopy.maxPitchDeg, cfgCopy.maxPitchDeg);
    r = Clampf(r, -cfgCopy.maxRollDeg, cfgCopy.maxRollDeg);

    uint32_t id = dataId_.fetch_add(1) + 1;
    WriteSharedMemory(y * kDegToRad, p * kDegToRad, r * kDegToRad, id);
}

void Ets2CameraBridge::Neutralize() {
    if (!mappedView_) return;
    {
        std::lock_guard<std::mutex> lock(mu_);
        hasActivePose_ = false;
    }
    uint32_t id = dataId_.fetch_add(1) + 1;
    WriteSharedMemory(0.0f, 0.0f, 0.0f, id);
}

bool Ets2CameraBridge::NeutralizeIfStale() {
    if (!mappedView_) return false;
    int64_t timeoutMs = 300;
    {
        std::lock_guard<std::mutex> lock(mu_);
        ScopedMutexGuard guard(hMutex_);
        SyncTrackIrHandshakeLocked();
        if (!hasActivePose_) return false;
        timeoutMs = cfg_.staleTimeoutMs > 0 ? cfg_.staleTimeoutMs : 300;
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - lastSampleTime_).count();
        if (elapsedMs < timeoutMs) return false;
    }
    Neutralize();
    return true;
}

void Ets2CameraBridge::WriteSharedMemory(float yawRad, float pitchRad, float rollRad, uint32_t dataId) {
    std::lock_guard<std::mutex> lock(mu_);
    {
        ScopedMutexGuard guard(hMutex_);
        SyncTrackIrHandshakeLocked();
        auto* mem = static_cast<FTMemMap*>(mappedView_);
        mem->data.dataID = static_cast<int32_t>(dataId);
        mem->data.camWidth = 640;
        mem->data.camHeight = 480;
        mem->data.yaw = yawRad;
        mem->data.pitch = pitchRad;
        mem->data.roll = rollRad;
        mem->data.x = 0.0f;
        mem->data.y = 0.0f;
        mem->data.z = 0.0f;
    }
    lastPose_ = Ets2CameraPose{ yawRad, pitchRad, rollRad, dataId };
}

Ets2CameraPose Ets2CameraBridge::LastPose() const {
    std::lock_guard<std::mutex> lock(mu_);
    return lastPose_;
}

} // namespace vr
