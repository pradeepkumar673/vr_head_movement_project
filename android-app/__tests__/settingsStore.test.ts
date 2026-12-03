import { clampRange, clampSensitivity, DEFAULT_SETTINGS, sanitizeSettings } from '../src/state/settingsStore';

describe('settingsStore', () => {
  it('clamps sensitivity between 0.5 and 3.0 in 0.1 steps', () => {
    expect(clampSensitivity(0.1)).toBe(0.5);
    expect(clampSensitivity(3.8)).toBe(3.0);
    expect(clampSensitivity(1.24)).toBe(1.2);
    expect(clampSensitivity(1.26)).toBe(1.3);
  });

  it('sanitizes partial settings, ports, tokens, dead zone, smoothing, and lens bounds safely', () => {
    const s = sanitizeSettings({
      pcHostIp: ' 192.168.43.55 ',
      signalingPort: 99999,
      pairingToken: ' ab12cd34 ',
      tracking: {
        ...DEFAULT_SETTINGS.tracking,
        yawSensitivity: 9.9,
        pitchSensitivity: 0.1,
        rollSensitivity: 2.34,
        deadZoneDeg: 10.0,
        smoothingAlpha: 1.5,
      },
      lens: {
        ...DEFAULT_SETTINGS.lens,
        ipdOffsetPx: 500,
        scale: 3.0,
        k1: -1.0,
        brightness: 0.1,
        cropPercent: 50,
      },
    });
    expect(s.pcHostIp).toBe('192.168.43.55');
    expect(s.signalingPort).toBe(8088);
    expect(s.pairingToken).toBe('AB12CD34');
    expect(s.tracking.yawSensitivity).toBe(3.0);
    expect(s.tracking.pitchSensitivity).toBe(0.5);
    expect(s.tracking.rollSensitivity).toBe(2.3);
    expect(s.tracking.deadZoneDeg).toBe(5.0);
    expect(s.tracking.smoothingAlpha).toBe(0.95);
    expect(s.lens.ipdOffsetPx).toBe(120);
    expect(s.lens.scale).toBe(1.5);
    expect(s.lens.k1).toBe(0);
    expect(s.lens.brightness).toBe(0.4);
    expect(s.lens.cropPercent).toBe(20);
    expect(clampRange(0.27, 0, 1, 0.05)).toBe(0.25);
  });
});
