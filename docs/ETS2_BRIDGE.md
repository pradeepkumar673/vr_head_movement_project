# ETS2 Camera Bridge Setup & Reversible Configuration

## Protocol & Limits
- Uses **FreeTrack / OpenTrack-compatible shared memory (`FT_SharedMem`)** + `NPClient64.dll` TrackIR route.
- Supports **3-DoF rotation** (`yaw`, `pitch`, `roll`). Translation (`x`, `y`, `z`) is fixed to `0` (honest 3-DoF limit).
- Keeps ETS2 on the **normal single-screen monitor** (no split-screen, no graphics config edits).

## Reversible ETS2 Config Steps
1. Open `E:\Documents\Euro Truck Simulator 2\config.cfg` (or your profile's `config.cfg`).
2. To enable TrackIR/FreeTrack head tracking:
   `uset g_trackir "1"`
3. To revert to default (disable head tracking):
   `uset g_trackir "0"`
4. Ensure OpenTrack's `NPClient64.dll` (or compatible FreeTrack client DLL) is registered in `HKCU\Software\NaturalPoint\NATURALPOINT\NPClient Location` if not using OpenTrack's built-in launcher.

## Safety Behavior
- Camera output requires deliberate enable (`SetEnabled(true)`).
- On USB disconnect, stale packet, focus loss, or client exit, `Ets2CameraBridge::Neutralize()` immediately zeroes yaw/pitch/roll in `FT_SharedMem`.
