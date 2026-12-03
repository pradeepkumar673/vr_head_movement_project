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
- Non-finite (`NaN`/`Inf`) samples are ignored; rotations clamp strictly within `[-160, 160]` yaw, `[-85, 85]` pitch, and `[-45, 45]` roll degrees with `x/y/z` translation fixed at `0`.
- On USB disconnect, stale packet timeout (`staleTimeoutMs = 300ms` checked via `NeutralizeIfStale()` in the session loop), deliberate disable, or client exit, `Ets2CameraBridge::Neutralize()` immediately zeroes yaw/pitch/roll in `FT_SharedMem`.

## Observed Host Status (ETS2 `1.62.2.1`)
- Installed executable inspected: `E:\game\Euro Truck Simulator 2\bin\win_x64\eurotrucks2.exe` (`ProductVersion 1.62.2.1`).
- `E:\Documents\Euro Truck Simulator 2\config.cfg` currently has `uset g_trackir "0"` (not modified automatically; set `uset g_trackir "1"` when ready for live play) and `HKCU\Software\NaturalPoint\NATURALPOINT\NPClient Location` is not registered on this host.
- **Live ETS2 camera & in-game FPS verification:** **NOT VERIFIED** (ETS2 was not launched with a connected phone).
