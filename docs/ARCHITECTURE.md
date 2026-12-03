# Architecture Overview

## System Goal
Stream **Euro Truck Simulator 2 (ETS2)** from a Windows gaming PC (MSI Katana 15 HX B14WEK) over a local phone Wi-Fi hotspot to an Android smartphone in a Jio-style / Cardboard headset, while sending head orientation (yaw, pitch, roll) back to Windows over USB to drive the shared ETS2 game camera.

- **PC Monitor**: Always remains a normal single-screen display (never split-screen).
- **Phone Headset View**: Initial mode renders **duplicated mono** (same decoded camera texture to both eyes with OpenGL ES lens-distortion correction).

## Data Flows
1. **Video Path (PC → Phone over Hotspot Wi-Fi via WebRTC)**:
   `ETS2` → `Windows Graphics Capture (WGC)` → `D3D11 Staging FrameReadback (BGRA32)` → `NVENC / Media Foundation H.264` → `libdatachannel WebRTC (ICE host-only + DTLS-SRTP + RTCP SR/NACK)` → `Android org.webrtc PeerConnection + MediaCodec H.264 hardware decoder` → `EglRenderer → SurfaceTexture` → `OpenGL ES DuplicatedMonoRenderer (Brown-Conrady distortion)`
2. **Tracking Path (Phone → PC over USB)**:
   `Android Rotation Vector / Game Rotation Vector / Gyroscope Fallback` → `OrientationProcessor (calibration, recenter, dead zone, smoothing, clamps, Direct 1:1 / Sensitivity)` → `ADB-over-USB forwarded local socket (127.0.0.1:27183)` → `C++ UsbTrackingReceiver (36-byte CRC-32 validation)` → `Ets2CameraBridge (FT_SharedMem)` → `ETS2 camera (via NPClient64 / OpenTrack route)`
