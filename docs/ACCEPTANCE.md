# Final Acceptance Report

## Hardware & Software Versions Verified
- **PC**: MSI `Katana 15 HX B14WEK`, Intel Core i5-14450HX, 16 GB RAM
- **OS**: Microsoft Windows 11 Home Single Language (`10.0.26200`, 64-bit)
- **GPU / Driver / Encoder**: NVIDIA GeForce RTX 5050 Laptop GPU (Driver `32.0.16.2147` / NVIDIA-SMI `621.47`, NVENC `13.1`, `NVIDIA H.264 Encoder MFT`), Intel UHD Graphics (`32.0.101.6078`)
- **ETS2**: Version `1.62.2.1` (`E:\game\Euro Truck Simulator 2\bin\win_x64\eurotrucks2.exe`)
- **Windows Toolchain**: MSVC `14.52.37025`, Windows SDK `10.0.26100.0`, CMake 4.3, `libdatachannel v0.22.5`, `MbedTLS v3.6.2`
- **Android Toolchain**: JDK `17.0.21`, Android SDK (`compileSdk 35`, `build-tools 35.0.0`, `adb 37.0.3-16887417`), Gradle `8.10.2`, AGP `8.6.0`, Kotlin `1.9.24`, React Native `0.76.5`, `io.github.webrtc-sdk:android:125.6422.07`
- **Android Phone**: **OnePlus `CPH2717` (OnePlus Nord CE5)**, Android `16` (API `36`), ABI `arm64-v8a` (`adb devices -l`: `VS85TKXWK7UCVWXW`)

## Verification Matrix
| Criterion | Status | Evidence / Notes |
|---|---|---|
| Windows C++ Debug & Release builds | **PASS** | `vr_core.lib`, `vr_client.exe`, 5 test binaries built cleanly (`scripts/run_all_tests.ps1`) |
| Windows CTest suite (5/5 Debug & Release) | **PASS** | Debug `5/5` (`5.54s`), Release `5/5` (`5.37s`): `RingBufferTest`, `WebRtcEncoderLoopbackTest`, `UsbProtocolTest`, `Ets2BridgeTest`, `ResiliencePerfTest` |
| Real WebRTC ICE/DTLS/SRTP + token pairing lock | **PASS** | `WebRtcEncoderLoopbackTest` verified SDP/ICE/DTLS/SRTP, `/health`, `401`/`400`/`413` HTTP checks, `RequestKeyFrame` IDR, `ConsumeKeyframeRequest`, and `/unpair` + reconnect |
| Capture → Readback → H.264 → WebRTC session | **PASS** | `vr_client.exe --session` runs interactively until Ctrl+C; `1920x1080` WGC + NVENC (`53` FPS, `88 MiB` RAM) with `Encoded`/`Sent`/`NotOpen/SendDrop` diagnostics |
| Android TypeScript, Jest & Gradle JUnit tests | **PASS** | `tsc --noEmit` (`0` errors), Jest (`3` suites, `6` tests), Gradle `:app:testDebugUnitTest` (`11` tests, `0` failures across 4 suites including `OpenSourceMergedSoMapping` Hermes mapping test) |
| Android Debug APK build (standalone bundled JS) | **PASS** | `:app:assembleDebug` built `app-debug.apk` (`151,584,116` bytes) with `lib/arm64-v8a/libhermes.so`, `libhermestooling.so`, `libreactnative.so`, `libjingle_peerconnection_so.so` |
| Duplicated mono labeling & honest limits | **PASS** | Viewer overlay & docs explicitly label **Duplicated mono**; true stereo unsupported; normal laptop monitor stays single-screen |
| Release packaging & SHA256 checksums | **PASS** | `dist/vr_client-v0.2.0-win64.zip` (`909,686` bytes, SHA256 `EDC767CA47ED795A163AC649F70FF69806C67D0E65389930F895AC7D15D5ED9A`) & `dist/vr-head-movement-debug-v0.2.0.apk` (`151,584,116` bytes, SHA256 `B60F6D3AA7FBC273C549D860312609BCDE2E20CD5B02888495B8148380ABD88B`) |
| Physical APK install & launch on Android phone | **PASS** | Installed on OnePlus `CPH2717` (`arm64-v8a`, Android 16); `SoLoader.init(this, OpenSourceMergedSoMapping)` resolved `libhermes_executor.so` -> `libhermestooling.so`; cold launch OK (`TotalTime: 779ms`), `ReactNativeJS: Running "vr-head-movement-android"`, `PID 5634` stays open, 0 `UnsatisfiedLinkError` |
| Live phone hotspot WebRTC + MediaCodec + OpenGL ES | **NOT VERIFIED** | Not yet run in physical Step 4 |
| Live USB cable `adb forward` & unplug safety | **NOT VERIFIED** | Not yet run in physical Step 3 |
| Live ETS2 `1.62.2.1` camera movement & FPS delta | **NOT VERIFIED** | Not yet run in physical Step 5 (`config.cfg` has `uset g_trackir "0"`; HKCU `NPClient Location` unset) |
