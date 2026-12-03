import { clampSensitivity, DEFAULT_SETTINGS, sanitizeSettings } from '../src/state/settingsStore';

describe('settingsStore', () => {
  it('clamps sensitivity between 0.5 and 3.0 in 0.1 steps', () => {
    expect(clampSensitivity(0.1)).toBe(0.5);
    expect(clampSensitivity(3.8)).toBe(3.0);
    expect(clampSensitivity(1.24)).toBe(1.2);
    expect(clampSensitivity(1.26)).toBe(1.3);
  });

  it('sanitizes partial settings safely', () => {
    const s = sanitizeSettings({
      pcHostIp: ' 192.168.43.55 ',
      tracking: { ...DEFAULT_SETTINGS.tracking, yawSensitivity: 9.9 },
    });
    expect(s.pcHostIp).toBe('192.168.43.55');
    expect(s.tracking.yawSensitivity).toBe(3.0);
    expect(s.rtpPort).toBe(5004);
  });
});
