import { DEFAULT_SETTINGS } from '../src/state/settingsStore';
import { OrientationProcessor, wrapAngleDeg } from '../src/tracking/orientationMath';

describe('OrientationProcessor', () => {
  const baseSettings = {
    ...DEFAULT_SETTINGS.tracking,
    deadZoneDeg: 0,
    smoothingAlpha: 0,
  };

  it('handles wraparound across +/-180 degrees', () => {
    expect(wrapAngleDeg(190)).toBe(-170);
    expect(wrapAngleDeg(-190)).toBe(170);

    const proc = new OrientationProcessor();
    proc.recenter({ yaw: 170, pitch: 0, roll: 0, timestampNs: 1_000_000 });
    const out = proc.process({ yaw: -170, pitch: 0, roll: 0, timestampNs: 2_000_000 }, baseSettings);
    expect(out.yaw).toBeCloseTo(20, 4);
  });

  it('maps 30 deg -> ~30 deg in DIRECT_1_TO_1 and 30*gain in SENSITIVITY mode', () => {
    const proc = new OrientationProcessor();
    proc.recenter({ yaw: 0, pitch: 0, roll: 0, timestampNs: 1_000_000 });

    const direct = proc.process({ yaw: 30, pitch: -15, roll: 10, timestampNs: 2_000_000 }, baseSettings);
    expect(direct.yaw).toBeCloseTo(30, 4);
    expect(direct.pitch).toBeCloseTo(-15, 4);

    const sensSettings = {
      ...baseSettings,
      mode: 'SENSITIVITY' as const,
      yawSensitivity: 2.0,
      pitchSensitivity: 1.5,
      invertPitch: true,
    };
    const sens = proc.process({ yaw: 30, pitch: 10, roll: 0, timestampNs: 3_000_000 }, sensSettings);
    expect(sens.yaw).toBeCloseTo(60, 4);
    expect(sens.pitch).toBeCloseTo(-15, 4);
  });

  it('applies dead zone, smoothing, clamps, recenter, and stale rejection', () => {
    const proc = new OrientationProcessor();
    const s = { ...DEFAULT_SETTINGS.tracking, deadZoneDeg: 2.0, smoothingAlpha: 0.5 };
    proc.recenter({ yaw: 0, pitch: 0, roll: 0, timestampNs: 1_000_000 });

    // Inside dead zone -> 0
    const dz = proc.process({ yaw: 1.5, pitch: -1.9, roll: 0, timestampNs: 2_000_000 }, s);
    expect(dz.yaw).toBe(0);
    expect(dz.pitch).toBe(0);

    // Clamped pitch (>85) and smoothing (0.5 * 0 + 0.5 * 85 = 42.5)
    const clamped = proc.process({ yaw: 0, pitch: 120, roll: 0, timestampNs: 3_000_000 }, s);
    expect(clamped.pitch).toBeCloseTo(42.5, 4);

    // Recenter returns to 0
    proc.recenter({ yaw: 50, pitch: 20, roll: 10, timestampNs: 4_000_000 });
    const zeroed = proc.process({ yaw: 50, pitch: 20, roll: 10, timestampNs: 5_000_000 }, s);
    expect(zeroed.yaw).toBe(0);
    expect(zeroed.pitch).toBe(0);

    // Stale packet detection
    const stale = proc.process({ yaw: 60, pitch: 20, roll: 10, timestampNs: 6_000_000 }, s, 600_000_000);
    expect(stale.stale).toBe(true);
  });
});
