# DIY Smartphone PC VR (ETS2 Companion)

A smartphone-based PC VR companion for **Euro Truck Simulator 2 (ETS2)** on Windows (MSI Katana 15 HX B14WEK).

- **PC Monitor**: Remains a normal single-screen display (never split-screen).
- **Phone Headset View**: **Duplicated mono** (same captured game camera rendered to both eyes with OpenGL ES lens correction).
- **Video Stream**: Local PC-to-phone H.264 RTP/WebRTC-signaling over the phone's Wi-Fi hotspot (no cloud relay).
- **Head Tracking**: Phone orientation (yaw/pitch/roll) sent over USB (`adb forward tcp:27183 tcp:27183`).

## Quick Start
1. **Phone Hotspot**: Enable Wi-Fi Hotspot on the Android phone and connect the MSI laptop to it.
2. **USB Debugging**: Connect the USB Type-A-to-Type-C cable and authorize USB Debugging on the phone.
3. **ETS2**: Ensure `uset g_trackir "1"` in `E:\Documents\Euro Truck Simulator 2\config.cfg` (see [docs/ETS2_BRIDGE.md](docs/ETS2_BRIDGE.md)) and launch ETS2 normally.
4. **Windows Client**:
   ```powershell
   .\scripts\start_vr_session.ps1 -WindowTitle "Euro Truck Simulator 2" -EnableEts2Bridge
   ```
5. **Android App**: Open the app, verify PC Hotspot IP, tap **Start Stream & Tracking**, then **Enter Headset View (Landscape)** and **Recenter**.
6. **Stop Safely**: Tap **Stop Safely** (or close the Windows client); camera inputs neutralize immediately.

## Build & Test Commands
### Windows C++ Client
```cmd
"C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" && cmake -S windows-client -B windows-client/build && cmake --build windows-client/build --config Debug && cmake --build windows-client/build --config Release && ctest --test-dir windows-client/build -C Release --output-on-failure
```
### Android App (TypeScript / Jest)
```cmd
cd android-app && npm install && npm run typecheck && npm test
```
