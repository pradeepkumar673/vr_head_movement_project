# Head-Tracking Coordinate Convention & USB Packet Protocol

## Coordinate Convention
- **Units**: Degrees (`float32`), relative to calibrated neutral orientation.
- **Yaw**: `+` = turn head right, `-` = turn head left (clamped `[-160, +160]`).
- **Pitch**: `+` = look up, `-` = look down (clamped `[-85, +85]`).
- **Roll**: `+` = tilt head right, `-` = tilt head left (clamped `[-45, +45]`).
- **Modes**:
  - `DIRECT_1_TO_1`: 1.0x gain on all axes.
  - `SENSITIVITY`: independent per-axis multiplier in `[0.5, 3.0]`, step `0.1`.

## USB Packet Format (Little-Endian, 32 bytes fixed)
Transport: **ADB-over-USB forwarded local TCP socket** (`adb forward tcp:27183 tcp:27183`), bound to `127.0.0.1` only.
Never assume an ordinary USB cable exposes a serial COM port.

| Offset | Size | Field | Description |
|---|---|---|---|
| 0 | 4 | `magic` | `0x56525431` (`"VRT1"`) |
| 4 | 2 | `version` | `1` |
| 6 | 2 | `flags` | Bit 0: calibrated, Bit 1: recenterEvent |
| 8 | 4 | `sequence` | Monotonic `uint32` (wraps cleanly via modular delta) |
| 12 | 8 | `timestampUs` | `int64` monotonic microseconds |
| 20 | 4 | `yawDeg` | `float32` |
| 24 | 4 | `pitchDeg` | `float32` |
| 28 | 4 | `rollDeg` | `float32` |
| 32 | 4 | `crc32` | IEEE CRC-32 over bytes `0..31` (total packet size = **36 bytes**) |
