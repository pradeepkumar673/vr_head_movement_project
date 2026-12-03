# Performance, Resilience & Test Summary (Step 11)

## Automated Test Suite
- **Windows CTest (Debug & Release)**:
  1. `RingBufferTest` — Bounded 3-slot ring buffer drop-oldest & clear.
  2. `EncoderAndRtpTest` — NVENC/MF H.264 encode + RFC 6184 RTP loopback + private IP enforcement.
  3. `UsbProtocolTest` — 36-byte CRC-32 validation, NaN/range, duplicate/out-of-order, `uint32` wraparound.
  4. `Ets2BridgeTest` — `FT_SharedMem` deliberate enable, axis inversion/limits, neutralize on disable.
  5. `ResiliencePerfTest` — 3x start/stop cycles, live TCP USB-socket disconnect neutralization, and 60-frame 720p60 NVENC encode benchmark.
- **Android TypeScript / Jest**:
  1. `tsc --noEmit` — Strict TypeScript check.
  2. `settingsStore.test.ts` & `orientationMath.test.ts` — 5/5 unit tests.

## Measured Windows Benchmark (`ResiliencePerfTest`, Release)
- **Encoder**: `NVIDIA H.264 Encoder MFT (NVENC Hardware H.264)` on RTX 5050 Laptop GPU (Driver 621.47)
- **Workload**: 60 frames @ `1280x720`, 60 fps, 8 Mbps
- **Total Time**: `280.57 ms` (`4.68 ms/frame` average, including CPU BGRA->NV12 conversion)
- **Process Memory**: `8 MiB` before -> `63 MiB` after
- **USB Disconnect Neutralization**: Verified live loopback TCP close immediately zeroes `FT_SharedMem` yaw/pitch/roll.

## Unverified Physical Device / Soak Criteria
- 30-minute thermal/memory soak on physical phone + hotspot: **NOT VERIFIED** (phone not connected).
- Live ETS2 `1.62.2.1` baseline vs streaming FPS: **NOT VERIFIED** (game not running).
