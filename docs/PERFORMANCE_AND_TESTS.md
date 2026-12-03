# Performance, Resilience & Test Summary

## Automated Test Results (Actual Runs)
### Windows CTest (Debug & Release — 5/5 Passed)
1. `RingBufferTest`: Bounded 3-slot low-copy ring buffer drop-oldest & clear.
2. `WebRtcEncoderLoopbackTest`: Real `libdatachannel` ICE/DTLS/SRTP handshake over loopback, private-IPv4 boundaries (`10.x`, `172.16-31.x`, `192.168.x`, `127.x`), `/health`, `401` token rejection, `400`/`413` malformed/oversized HTTP & invalid `Content-Length` handling, `SendH264Packet` not-open accounting (`skippedNotOpen`), `RequestKeyFrame()` + `ConsumeKeyframeRequest()` on track open, `/unpair` + reconnect, H.264 SPS/PPS extraction, and `NVIDIA H.264 Encoder MFT` sending frames over SRTP to peer `rtc::PeerConnection`.
3. `UsbProtocolTest`: 36-byte CRC-32 validation, NaN/Inf/range & stale-timestamp checks, duplicate/out-of-order, `uint32` wraparound, `ResyncMagicBuffer` stream resynchronization, and live loopback `UsbTrackingReceiver` partial-read, garbage-prefix resync, bad-CRC recovery, disconnect callback, and reconnect.
4. `Ets2BridgeTest`: `FT_SharedMem` deliberate enable, sensitivity scaling, axis inversion, max-angle limits, zero translation verified directly in mapped memory, `NaN` rejection, `NeutralizeIfStale()` stale timeout watchdog, and neutralize on disable.
5. `ResiliencePerfTest`: 3x WebRTC sender start/stop cycles, live loopback TCP USB-socket close → `FT_SharedMem` disconnect neutralization, and 60-frame 720p60 NVENC encode benchmark.

### Measured Windows Benchmark (`ResiliencePerfTest`, Release)
- **Encoder**: `NVIDIA H.264 Encoder MFT (NVENC Hardware H.264)` on RTX 5050 Laptop GPU (Driver `621.47`)
- **Workload**: 60 frames @ `1280x720`, 60 fps, 8 Mbps
- **Total Time**: `~116–178 ms` (`1.94–2.97 ms/frame` average including CPU BGRA→NV12)
- **Interactive `--session` Capture**: `1920x1080` WGC capture + `NVIDIA H.264 Encoder MFT`, `1.09%` CPU, `89 MiB` RAM, normal single-screen monitor untouched.

### Android TypeScript, Jest & Gradle Unit Tests
- `tsc --noEmit`: **PASS** (`0` errors)
- Jest (`settingsStore.test.ts`, `orientationMath.test.ts`, `vrNativeBridge.test.ts`): **PASS** (`3` suites, `6` tests)
- Gradle `:app:testDebugUnitTest` (`RtpH264DepacketizerTest`, `SensorAndTransportTest`, `UsbTrackingProtocolTest`, `ViewerAndDecoderStatusTest`): **PASS** (`11` tests, `0` failures)
- Gradle `:app:assembleDebug` + physical launch (`OnePlus CPH2717`, `arm64-v8a`, Android 16): **PASS** (`app-debug.apk` `151,584,116` bytes with `libhermestooling.so` + `libhermes.so`; `SoLoader.init(this, OpenSourceMergedSoMapping)` verified via cold launch `ReactNativeJS: Running "vr-head-movement-android"`, `0` `UnsatisfiedLinkError`)

## Unverified Physical Device / Live Game Criteria (`NOT VERIFIED`)
- Physical Android phone hotspot WebRTC + `MediaCodec` + OpenGL ES rendering + 30-min thermal/memory soak: **NOT VERIFIED** (no phone connected).
- Physical USB cable `adb forward` live packet streaming & unplug during ETS2: **NOT VERIFIED** (no phone connected).
- Live ETS2 `1.62.2.1` baseline vs streaming FPS & in-game camera verification: **NOT VERIFIED** (game not launched).
