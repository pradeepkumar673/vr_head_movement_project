# Architecture Overview

## System Goal
Stream **Euro Truck Simulator 2 (ETS2)** from a Windows gaming PC (MSI Katana 15 HX B14WEK) over a local phone Wi-Fi hotspot to an Android smartphone in a Jio-style / Cardboard headset, while sending head orientation (yaw, pitch, roll) back to Windows over USB to drive the shared ETS2 game camera.

- **PC Monitor**: Always remains a normal single-screen display (never split-screen).
- **Phone Headset View**: Initial release renders **duplicated mono** (same captured game camera to both eyes with OpenGL ES lens-distortion correction).

## Data Flows
1. **Video Path (PC → Phone over Hotspot Wi-Fi)**:
   `ETS2 (1920x1080)` → `Windows Graphics Capture (WGC)` → `NVENC H.264 (or Media Foundation fallback)` → `Local WebRTC (no cloud relay)` → `Android MediaCodec H.264 hardware decode` → `OpenGL ES duplicated-mono lens shader`
2. **Tracking Path (Phone → PC over USB)**:
   `Android Rotation Vector / Gyro+Accel` → `Kotlin calibration/filtering` → `ADB-over-USB forwarded local socket (or validated AOA)` → `C++ USB receiver` → `ETS2 camera bridge (OpenTrack/FreeTrack NPClient64 or verified ETS2 route)` → `ETS2 shared camera`

## Repository Layout
- `windows-client/` — C++ Windows capture, encoder, WebRTC sender, USB tracking receiver, ETS2 camera bridge
- `android-app/` — React Native + TypeScript UI, Kotlin native modules (sensors, USB, MediaCodec, OpenGL ES)
- `docs/` — Architecture, engineering decisions, acceptance results, handover summary
- `scripts/` — Environment discovery and build/test helper scripts
