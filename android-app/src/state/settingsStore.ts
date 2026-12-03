import { LensSettings, TrackingSettings, VrNativeModuleSpec } from '../native/VrNativeBridge';

export interface AppSettings {
  pcHostIp: string;
  signalingPort: number;
  pairingToken: string;
  usbSocketPort: number;
  tracking: TrackingSettings;
  lens: LensSettings;
}

export const DEFAULT_SETTINGS: AppSettings = {
  pcHostIp: '192.168.43.100',
  signalingPort: 8088,
  pairingToken: '',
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
    ipdOffsetPx: 112,
    scale: 0.9,
    k1: 0.12,
    k2: 0.05,
    brightness: 1.0,
    cropPercent: 0,
    showTestGrid: false,
  },
};

export function clampSensitivity(val: number): number {
  const stepped = Math.round(val * 10) / 10;
  return Math.min(3.0, Math.max(0.5, stepped));
}

export function clampRange(val: number, min: number, max: number, step = 0.1): number {
  const rounded = Math.round(val / step) * step;
  return Number(Math.min(max, Math.max(min, rounded)).toFixed(2));
}

export function sanitizeSettings(raw: Partial<AppSettings>): AppSettings {
  const sigPort =
    typeof raw.signalingPort === 'number' && Number.isInteger(raw.signalingPort) &&
    raw.signalingPort >= 1024 && raw.signalingPort <= 65535
      ? raw.signalingPort
      : DEFAULT_SETTINGS.signalingPort;

  return {
    pcHostIp: typeof raw.pcHostIp === 'string' && raw.pcHostIp.trim() ? raw.pcHostIp.trim() : DEFAULT_SETTINGS.pcHostIp,
    signalingPort: sigPort,
    pairingToken: typeof raw.pairingToken === 'string' ? raw.pairingToken.trim().toUpperCase() : '',
    usbSocketPort: Number.isInteger(raw.usbSocketPort) ? raw.usbSocketPort! : DEFAULT_SETTINGS.usbSocketPort,
    tracking: {
      ...DEFAULT_SETTINGS.tracking,
      ...(raw.tracking ?? {}),
      yawSensitivity: clampSensitivity(raw.tracking?.yawSensitivity ?? DEFAULT_SETTINGS.tracking.yawSensitivity),
      pitchSensitivity: clampSensitivity(raw.tracking?.pitchSensitivity ?? DEFAULT_SETTINGS.tracking.pitchSensitivity),
      rollSensitivity: clampSensitivity(raw.tracking?.rollSensitivity ?? DEFAULT_SETTINGS.tracking.rollSensitivity),
      deadZoneDeg: clampRange(raw.tracking?.deadZoneDeg ?? DEFAULT_SETTINGS.tracking.deadZoneDeg, 0.0, 5.0, 0.1),
      smoothingAlpha: clampRange(raw.tracking?.smoothingAlpha ?? DEFAULT_SETTINGS.tracking.smoothingAlpha, 0.0, 0.95, 0.05),
    },
    lens: {
      ...DEFAULT_SETTINGS.lens,
      ...(raw.lens ?? {}),
      ipdOffsetPx: clampRange(raw.lens?.ipdOffsetPx ?? DEFAULT_SETTINGS.lens.ipdOffsetPx, -120, 240, 4),
      scale: clampRange(raw.lens?.scale ?? DEFAULT_SETTINGS.lens.scale, 0.5, 1.5, 0.05),
      k1: clampRange(raw.lens?.k1 ?? DEFAULT_SETTINGS.lens.k1, 0.0, 0.8, 0.02),
      k2: clampRange(raw.lens?.k2 ?? DEFAULT_SETTINGS.lens.k2, 0.0, 0.8, 0.02),
      brightness: clampRange(raw.lens?.brightness ?? DEFAULT_SETTINGS.lens.brightness, 0.4, 1.5, 0.05),
      cropPercent: clampRange(raw.lens?.cropPercent ?? DEFAULT_SETTINGS.lens.cropPercent, 0, 20, 1),
      showTestGrid: Boolean(raw.lens?.showTestGrid ?? DEFAULT_SETTINGS.lens.showTestGrid),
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
