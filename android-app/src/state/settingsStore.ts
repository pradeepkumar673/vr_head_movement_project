import { LensSettings, TrackingSettings, VrNativeModuleSpec } from '../native/VrNativeBridge';

export interface AppSettings {
  pcHostIp: string;
  signalingPort: number;
  rtpPort: number;
  usbSocketPort: number;
  tracking: TrackingSettings;
  lens: LensSettings;
}

export const DEFAULT_SETTINGS: AppSettings = {
  pcHostIp: '192.168.43.100',
  signalingPort: 8088,
  rtpPort: 5004,
  usbSocketPort: 27183,
  tracking: {
    mode: 'DIRECT_1_TO_1',
    yawSensitivity: 1.0,
    pitchSensitivity: 1.0,
    rollSensitivity: 1.0,
    deadZoneDeg: 0.3,
    smoothingAlpha: 0.25,
    invertYaw: false,
    invertPitch: false,
    invertRoll: false,
  },
  lens: {
    ipdOffsetPx: 0,
    scale: 1.0,
    k1: 0.22,
    k2: 0.14,
    brightness: 1.0,
    cropPercent: 0,
  },
};

export function clampSensitivity(val: number): number {
  const stepped = Math.round(val * 10) / 10;
  return Math.min(3.0, Math.max(0.5, stepped));
}

export function sanitizeSettings(raw: Partial<AppSettings>): AppSettings {
  return {
    pcHostIp: typeof raw.pcHostIp === 'string' && raw.pcHostIp.trim() ? raw.pcHostIp.trim() : DEFAULT_SETTINGS.pcHostIp,
    signalingPort: Number.isInteger(raw.signalingPort) ? raw.signalingPort! : DEFAULT_SETTINGS.signalingPort,
    rtpPort: Number.isInteger(raw.rtpPort) ? raw.rtpPort! : DEFAULT_SETTINGS.rtpPort,
    usbSocketPort: Number.isInteger(raw.usbSocketPort) ? raw.usbSocketPort! : DEFAULT_SETTINGS.usbSocketPort,
    tracking: {
      ...DEFAULT_SETTINGS.tracking,
      ...(raw.tracking ?? {}),
      yawSensitivity: clampSensitivity(raw.tracking?.yawSensitivity ?? DEFAULT_SETTINGS.tracking.yawSensitivity),
      pitchSensitivity: clampSensitivity(raw.tracking?.pitchSensitivity ?? DEFAULT_SETTINGS.tracking.pitchSensitivity),
      rollSensitivity: clampSensitivity(raw.tracking?.rollSensitivity ?? DEFAULT_SETTINGS.tracking.rollSensitivity),
    },
    lens: {
      ...DEFAULT_SETTINGS.lens,
      ...(raw.lens ?? {}),
    },
  };
}

export async function loadPersistedSettings(nativeMod: VrNativeModuleSpec | null): Promise<AppSettings> {
  if (!nativeMod) return DEFAULT_SETTINGS;
  try {
    const json = await nativeMod.loadSettingsJson();
    if (!json) return DEFAULT_SETTINGS;
    return sanitizeSettings(JSON.parse(json) as Partial<AppSettings>);
  } catch {
    return DEFAULT_SETTINGS;
  }
}

export async function savePersistedSettings(nativeMod: VrNativeModuleSpec | null, settings: AppSettings): Promise<void> {
  if (!nativeMod) return;
  await nativeMod.saveSettingsJson(JSON.stringify(settings));
}
