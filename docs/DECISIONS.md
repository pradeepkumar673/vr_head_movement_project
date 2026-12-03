# Engineering Decisions (Step 1)

## 1. Screen / Window Capture API
- **Evaluated**:
  - `IDXGIOutput1::DuplicateOutput` (Desktop Duplication): Failed on this hybrid-GPU laptop (NVIDIA GeForce RTX 5050 Laptop GPU + Intel UHD Graphics) with `0x80070005` (`E_ACCESSDENIED`).
  - **Windows Graphics Capture (`Windows.Graphics.Capture`)**: `GraphicsCaptureSession::IsSupported()` returned `TRUE`; live window capture proof succeeded on a Win32 test window without altering the normal monitor output.
- **Decision**: Use **Windows Graphics Capture (WGC)** for window/game capture in Prompt 2+.

## 2. Video Encoder
- **Evaluated**:
  - **NVENC**: `nvEncodeAPI64.dll` present; `NvEncodeAPIGetMaxSupportedVersion` returned `13.1`; `NvEncodeAPICreateInstance` exported.
  - **Media Foundation H.264**: 3 hardware MFTs detected (`NVIDIA H.264 Encoder MFT`, `Intel Quick Sync Video H.264 Encoder MFT` x2) and 1 software MFT (`H264 Encoder MFT`).
- **Decision**: Prefer **NVENC H.264** when runtime profile initialization succeeds, with **Media Foundation H.264 hardware** and **software** fallbacks.

## 3. USB Head-Tracking Transport
- **Rule**: Never assume an ordinary USB cable exposes a COM/serial port (`COM3` on this machine is `VID_2E8A&PID_0005`, an unrelated Raspberry Pi Pico).
- **Planned Protocol**: **ADB-over-USB forwarded local TCP socket** (`adb forward`) with authorized USB debugging, or Android Open Accessory (AOA) if ADB is unavailable.
- **Step 1 Status**: **BLOCKED** — `adb.exe` is not installed and no Android smartphone is currently connected via USB.

## 4. ETS2 Camera-Input Route
- **Inspected**: ETS2 `1.62.2.1` (`E:\game\Euro Truck Simulator 2\bin\win_x64\eurotrucks2.exe`). `E:\Documents\Euro Truck Simulator 2\config.cfg` contains `uset g_trackir "0"` and `uset g_tobii "0"`. `bin\win_x64\plugins` does not exist yet; `HKCU:\Software\NaturalPoint\NATURALPOINT\NPClient Location` is not yet configured.
- **Planned Route**: OpenTrack/FreeTrack-compatible `NPClient64.dll` (TrackIR protocol with `g_trackir "1"`), or SCS Telemetry/camera SDK plugin if needed.
- **Step 1 Status**: **UNVERIFIED (live game test pending)** — ETS2 was not launched during Step 1.
