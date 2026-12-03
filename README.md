# DIY Smartphone PC VR (ETS2 Companion)

A smartphone-based PC VR companion for **Euro Truck Simulator 2 (ETS2)** on Windows (MSI Katana 15 HX B14WEK).

- **PC Monitor**: Remains a normal single-screen display (never split-screen).
- **Phone Headset View**: **Duplicated mono** (same captured game camera rendered to both eyes via OpenGL ES with Brown-Conrady lens correction). True stereo is unsupported/deferred.
- **Video Stream**: Real **WebRTC** (`libdatachannel v0.22.5` + `MbedTLS v3.6.2` on Windows C++, `io.github.webrtc-sdk:android:125.6422.07` on Android) with H.264 SRTP encryption, RTCP SR/NACK, and local-only host ICE candidates over the phone's Wi-Fi hotspot (no cloud STUN/TURN relay).
- **Head Tracking**: Phone orientation (yaw/pitch/roll) sent over USB (`adb forward tcp:27183 tcp:27183`).

## Quick Start
1. **Phone Hotspot**: Enable Wi-Fi Hotspot on the Android phone and connect the MSI laptop to it.
2. **USB Debugging**: Connect the USB Type-A-to-Type-C cable and authorize USB Debugging on the phone (`adb devices -l`).
3. **ETS2**: Ensure `uset g_trackir "1"` in `E:\Documents\Euro Truck Simulator 2\config.cfg` (see [docs/ETS2_BRIDGE.md](docs/ETS2_BRIDGE.md)) and launch ETS2 normally with OpenTrack/NPClient64 configured.
4. **Windows Client** (interactive until Ctrl+C):
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\scripts\start_vr_session.ps1 -WindowTitle "Euro Truck Simulator 2" -EnableEts2Bridge
   ```
   Note the **8-character Pairing Token** printed in the console (`Pairing Token=XXXXXXXX`).
5. **Android App**: Install `dist\vr-head-movement-debug-v0.2.0.apk` (`adb install -r ...`), open the app, enter PC Hotspot IP + Pairing Token in **Settings**, tap **Start Stream & Tracking**, then **Enter Headset View (Landscape)** and **Recenter**.
6. **Stop Safely**: Tap **Stop Safely** (or press Ctrl+C on Windows); camera inputs neutralize immediately.

## Build & Test Commands
### Full Automated Suite (Windows Debug+Release + TypeScript + Jest + Android Gradle Unit Tests + Debug APK)
```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\run_all_tests.ps1
```
### Package Windows Win64 Zip + Android Debug APK + SHA256
```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\package_release.ps1
```
