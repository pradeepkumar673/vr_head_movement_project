#pragma once
#include <cstdint>
#include <vector>
#include <mutex>
#include <atomic>
#include <optional>
#include <d3d11.h>
#include <wrl/client.h>

namespace vr {

struct CapturedFrame {
    uint64_t sequence = 0;
    int64_t timestampUs = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> gpuTexture; // low-copy GPU texture
};

// Bounded ring buffer: overwrites oldest frame when full so capture never blocks.
class FrameRingBuffer {
public:
    explicit FrameRingBuffer(size_t capacity = 3)
        : capacity_(capacity > 0 ? capacity : 1), slots_(capacity_) {}

    void Push(CapturedFrame&& frame) {
        std::lock_guard<std::mutex> lock(mu_);
        if (count_ == capacity_) {
            // Drop oldest frame
            head_ = (head_ + 1) % capacity_;
            --count_;
            droppedCount_.fetch_add(1, std::memory_order_relaxed);
        }
        size_t tail = (head_ + count_) % capacity_;
        slots_[tail] = std::move(frame);
        ++count_;
    }

    std::optional<CapturedFrame> PopLatest() {
        std::lock_guard<std::mutex> lock(mu_);
        if (count_ == 0) return std::nullopt;
        // Skip older frames to minimize latency, keep the newest
        if (count_ > 1) {
            droppedCount_.fetch_add(count_ - 1, std::memory_order_relaxed);
            size_t newestIdx = (head_ + count_ - 1) % capacity_;
            CapturedFrame newest = std::move(slots_[newestIdx]);
            for (size_t i = 0; i < capacity_; ++i) slots_[i] = {};
            head_ = 0;
            count_ = 0;
            return newest;
        }
        CapturedFrame out = std::move(slots_[head_]);
        slots_[head_] = {};
        head_ = (head_ + 1) % capacity_;
        --count_;
        return out;
    }

    void Clear() {
        std::lock_guard<std::mutex> lock(mu_);
        for (auto& s : slots_) s = {};
        head_ = 0;
        count_ = 0;
    }

    size_t Capacity() const { return capacity_; }
    uint64_t DroppedCount() const { return droppedCount_.load(std::memory_order_relaxed); }

private:
    size_t capacity_;
    std::vector<CapturedFrame> slots_;
    size_t head_ = 0;
    size_t count_ = 0;
    std::mutex mu_;
    std::atomic<uint64_t> droppedCount_{ 0 };
};

} // namespace vr
