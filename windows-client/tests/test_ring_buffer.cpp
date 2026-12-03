#include "vr/frame_ring_buffer.hpp"
#include <cassert>
#include <iostream>

int main() {
    // Test 1: Bounded capacity drops oldest
    {
        vr::FrameRingBuffer buf(3);
        assert(buf.Capacity() == 3);
        for (uint64_t i = 1; i <= 5; ++i) {
            vr::CapturedFrame f;
            f.sequence = i;
            f.width = 1920;
            f.height = 1080;
            buf.Push(std::move(f));
        }
        // 2 frames dropped on push (1 and 2)
        assert(buf.DroppedCount() == 2);

        // PopLatest should return sequence 5 and drop 3 and 4
        auto latest = buf.PopLatest();
        assert(latest.has_value());
        assert(latest->sequence == 5);
        assert(buf.DroppedCount() == 4);
        assert(!buf.PopLatest().has_value());
    }

    // Test 2: Clear resets buffer
    {
        vr::FrameRingBuffer buf(2);
        vr::CapturedFrame f;
        f.sequence = 10;
        buf.Push(std::move(f));
        buf.Clear();
        assert(!buf.PopLatest().has_value());
    }

    std::cout << "test_ring_buffer: ALL PASSED\n";
    return 0;
}
