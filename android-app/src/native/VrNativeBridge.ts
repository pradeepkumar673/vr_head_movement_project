import { NativeModules, Platform } from 'react-native';

export type SubsystemState = 'DISCONNECTED' | 'CONNECTING' | 'CONNECTED' | 'RECONNECTING' | 'ERROR';

export interface HardwareStatus {
  hotspotIp: string | null;
  usbConnected: boolean;
  usbMode: 'ADB_SOCKET' | 'NONE';
  streamState: SubsystemState;
  decoderName: string | null;
  isHardwareDecoder: boolean;
  decoderSource: 'WEBRTC_ACTIVE' | 'CAPABILITY_PROBE' | 'NONE';
  framesDecoded: number;
  framesRendered: number;
  videoWidth: number;
  videoHeight: number;
  sensorAvailable: boolean;
  sensorMode: 'ROTATION_VECTOR' | 'GAME_ROTATION_VECTOR' | 'GYROSCOPE_FALLBACK' | 'UNAVAILABLE';
  trackingActive: boolean;
  lastError: string | null;
}

export interface TrackingSettings {
  mode: 'DIRECT_1_TO_1' | 'SENSITIVITY';
  yawSensitivity: number;   // 0.5 - 3.0, step 0.1
  pitchSensitivity: number; // 0.5 - 3.0, step 0.1
  rollSensitivity: number;  // 0.5 - 3.0, step 0.1
  deadZoneDeg: number;      // 0.0 - 5.0
  smoothingAlpha: number;   // 0.0 - 0.95
  invertYaw: boolean;
  invertPitch: boolean;
  invertRoll: boolean;
}

export interface LensSettings {
  ipdOffsetPx: number;
  scale: number;
  k1: number;
  k2: number;
  brightness: number;
  cropPercent: number;
  showTestGrid: boolean;
}

export interface VrNativeModuleSpec {
  getHardwareStatus(): Promise<HardwareStatus>;
  startTracking(settings: TrackingSettings): Promise<boolean>;
  updateTrackingSettings(settings: TrackingSettings): Promise<void>;
  stopTracking(): Promise<void>;
  recenterOrientation(): Promise<void>;
  startVideoStream(pcHostIp: string, signalingPort: number, pairingToken: string): Promise<boolean>;
  unpairVideoStream(pcHostIp: string, signalingPort: number, pairingToken: string): Promise<void>;
  stopVideoStream(): Promise<void>;
  updateLensSettings(settings: LensSettings): Promise<void>;
  setImmersiveLandscape(enabled: boolean): Promise<void>;
  saveSettingsJson(json: string): Promise<void>;
  loadSettingsJson(): Promise<string | null>;
}

const NativeVrModule = NativeModules.VrNativeModule as VrNativeModuleSpec | undefined;

export function getVrNativeModule(): VrNativeModuleSpec | null {
  if (Platform.OS !== 'android' || !NativeVrModule) {
    return null;
  }
  return NativeVrModule;
}

// Honest fallback when running outside Android runtime: never fakes connected states.
export function createDisconnectedStatus(reason = 'Native Android module unavailable'): HardwareStatus {
  return {
    hotspotIp: null,
    usbConnected: false,
    usbMode: 'NONE',
    streamState: 'DISCONNECTED',
    decoderName: null,
    isHardwareDecoder: false,
    decoderSource: 'NONE',
    framesDecoded: 0,
    framesRendered: 0,
    videoWidth: 0,
    videoHeight: 0,
    sensorAvailable: false,
    sensorMode: 'UNAVAILABLE',
    trackingActive: false,
    lastError: reason,
  };
}
