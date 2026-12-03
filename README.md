# DIY Smartphone PC VR (ETS2 Companion)

A smartphone-based PC VR companion for **Euro Truck Simulator 2 (ETS2)** on Windows (MSI Katana 15 HX B14WEK).

- **PC Monitor**: Remains a normal single-screen display (never split-screen).
- **Phone Headset View**: Duplicated mono (same captured game camera rendered to both eyes with OpenGL ES lens correction).
- **Video Stream**: Local PC-to-phone WebRTC H.264 over the phone's Wi-Fi hotspot (no cloud relay).
- **Head Tracking**: Phone orientation (yaw/pitch/roll) sent over USB (ADB-over-USB local socket or validated AOA; never assumed serial).

## Repository Structure
- `windows-client/` — C++ Windows capture, encoder, WebRTC sender, USB tracking receiver, ETS2 camera bridge
- `android-app/` — React Native + TypeScript UI and Kotlin native modules (sensors, USB, MediaCodec, OpenGL ES)
- `docs/` — Architecture (`ARCHITECTURE.md`), engineering decisions (`DECISIONS.md`), handover (`HANDOVER.md`)
- `scripts/` — Environment and build/test helper scripts

## Build & Run (Step 1 Probe)
From PowerShell or `cmd`:
```cmd
"C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" && cmake -S windows-client -B windows-client/build && cmake --build windows-client/build --config Release && windows-client\build\Release\vr_probe.exe
```

## Current Status
**Step 1 (Prompt 1): BLOCKED** on missing Android phone USB connection / `adb` and unverified live ETS2 session. See [docs/HANDOVER.md](docs/HANDOVER.md) for full details and recovery steps.
