# DEVELOPMENT HANDOVER SUMMARY

## Current step
Tasks 1–6 Complete (Software Verification, Hardening, Packaging & Documentation)

## Gate status
**APK INSTALL & COLD LAUNCH PASS ON ONEPLUS CPH2717 (`arm64-v8a`, ANDROID 16); USB TRACKING / HOTSPOT VIDEO / LIVE ETS2 PENDING PHYSICAL VERIFICATION**
Fixed the React Native `0.76.5` `UnsatisfiedLinkError: libhermes_executor.so not found` startup crash by passing `OpenSourceMergedSoMapping` to `SoLoader.init(...)` in `MainApplication.kt`. Rebuilt, verified `libhermestooling.so` + `libhermes.so` inside `lib/arm64-v8a/`, installed on OnePlus `CPH2717` (`VS85TKXWK7UCVWXW`), and confirmed clean cold launch (`ReactNativeJS: Running "vr-head-movement-android"`, `PID 5634` stays open). Physical USB tracking, hotspot WebRTC video, and live ETS2 `1.62.2.1` camera checks remain **NOT VERIFIED** pending Steps 3–5.

## Summary of Fixes Across Tasks 1–6
1. **Task 1 (`8d67de9`) — Windows Streaming Hardening**: Fixed stack-captured ICE callback lifetime in `WebRtcSender::HandleOffer` via `shared_ptr<GatherState>` and `weak_ptr<Impl>`, added safe HTTP `Content-Length` / 128 KiB request bounds rejecting malformed inputs with `400`/`413`, handled `SendH264Packet()` return value with distinct `Encoded` / `Sent` / `NotOpen/SendDrop` diagnostics, and added loopback HTTP validation tests.
2. **Task 2 (`db2ab00`) — Android Viewer, Decoder Honesty & Lifecycle**: Added `WebRtcStatsParser` (`WEBRTC_ACTIVE` vs `CAPABILITY_PROBE` vs `NONE` + HW/SW classification), `SurfaceLifecycleGuard` + worker-thread join before `PeerConnection`/`EglBase` teardown, `uTexMatrix` OES transform & old texture release in `DuplicatedMonoRenderer`, `onPause()` cleanup in `VrHeadsetViewManager`, live `updateTrackingSettings`, and Jest/Kotlin unit tests.
3. **Task 3 (`43d6f65`) — USB Tracking Resync & Sensor Reliability**: Added `UsbTrackingValidator::ResyncMagicBuffer` (`VRT1` TCP framing recovery), `socketLock` synchronization in `UsbTrackingServer`, `@Synchronized` `OrientationProcessor` with `recenter` flag emission, sensor timestamp epoch fix (`timestampNs`), and expanded loopback/wire tests.
4. **Task 4 (`f38e054`) — Hotspot WebRTC Keyframe & Reconnect**: Configured 1-second GOP (`CODECAPI_AVEncMPVGOPSize`) + `H264Encoder::RequestKeyFrame()`, added `WebRtcSender::ConsumeKeyframeRequest()` triggered on track open, and expanded loopback tests for `/health`, private-IPv4 bounds, forced IDR generation, and `/unpair` -> reconnect.
5. **Task 5 (`442dcd0`) — ETS2 Bridge Safety & Stale Watchdog**: Added `Ets2CameraBridge::NeutralizeIfStale()` wired into `RunCaptureLoop`, `NaN`/`Inf` rejection in `ApplySample`, expanded `Ets2BridgeTest` (`FT_SharedMem` verification + stale timeout), and documented observed ETS2 `1.62.2.1` host config status.
6. **Task 6 — Final Verification & Release Packaging**: Ran full `scripts/run_all_tests.ps1` (Debug & Release CTest `5/5`, TS/Jest `3/3` suites / `6/6` tests, Gradle `10` tests + `app-debug.apk`) and generated `dist/` release artifacts (`vr_client-v0.2.0-win64.zip`, `vr-head-movement-debug-v0.2.0.apk`, `SHA256SUMS.txt`).

## Next Hardware Verification Steps (For User)
1. Plug in your Android smartphone via USB with **USB Debugging** enabled and verify `adb devices -l` shows the device.
2. Install the APK: `adb install -r dist\vr-head-movement-debug-v0.2.0.apk`.
3. Enable the phone's Wi-Fi hotspot and connect the MSI laptop to it.
4. Set `uset g_trackir "1"` in `E:\Documents\Euro Truck Simulator 2\config.cfg`, ensure OpenTrack (`NPClient64.dll` / FreeTrack output) is configured if needed, and launch ETS2.
5. Run `powershell -ExecutionPolicy Bypass -File .\scripts\start_vr_session.ps1 -WindowTitle "Euro Truck Simulator 2" -EnableEts2Bridge` and enter the printed PC IP + Pairing Token in the Android app.
