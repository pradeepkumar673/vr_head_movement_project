import { TrackingSettings } from '../native/VrNativeBridge';

export interface EulerAnglesDeg {
  yaw: number;
  pitch: number;
  roll: number;
  timestampNs: number;
}

export interface ProcessedOrientation {
  yaw: number;
  pitch: number;
  roll: number;
  timestampNs: number;
  stale: boolean;
}

/** Wrap angle delta into [-180, 180] degrees. */
export function wrapAngleDeg(deg: number): number {
  let a = ((deg + 180) % 360 + 360) % 360 - 180;
  return a === -180 ? 180 : a;
}

export function clamp(val: number, min: number, max: number): number {
  return Math.min(max, Math.max(min, val));
}

export function applyDeadZone(val: number, deadZone: number): number {
  if (Math.abs(val) <= deadZone) return 0;
  return val > 0 ? val - deadZone : val + deadZone;
}

export class OrientationProcessor {
  private neutral: EulerAnglesDeg | null = null;
  private smoothedYaw = 0;
  private smoothedPitch = 0;
  private smoothedRoll = 0;
  private lastTimestampNs = 0;

  static readonly MAX_YAW_DEG = 160;
  static readonly MAX_PITCH_DEG = 85;
  static readonly MAX_ROLL_DEG = 45;
  static readonly STALE_THRESHOLD_NS = 250_000_000; // 250 ms

  recenter(currentRaw: EulerAnglesDeg): void {
    this.neutral = { ...currentRaw };
    this.smoothedYaw = 0;
    this.smoothedPitch = 0;
    this.smoothedRoll = 0;
  }

  reset(): void {
    this.neutral = null;
    this.smoothedYaw = 0;
    this.smoothedPitch = 0;
    this.smoothedRoll = 0;
    this.lastTimestampNs = 0;
  }

  process(raw: EulerAnglesDeg, settings: TrackingSettings, nowNs: number = raw.timestampNs): ProcessedOrientation {
    if (this.neutral === null) {
      this.recenter(raw);
    }
    if (raw.timestampNs <= this.lastTimestampNs && this.lastTimestampNs !== 0) {
      return {
        yaw: this.smoothedYaw,
        pitch: this.smoothedPitch,
        roll: this.smoothedRoll,
        timestampNs: this.lastTimestampNs,
        stale: true,
      };
    }
    const stale = nowNs - raw.timestampNs > OrientationProcessor.STALE_THRESHOLD_NS;
    this.lastTimestampNs = raw.timestampNs;

    let dy = wrapAngleDeg(raw.yaw - this.neutral!.yaw);
    let dp = wrapAngleDeg(raw.pitch - this.neutral!.pitch);
    let dr = wrapAngleDeg(raw.roll - this.neutral!.roll);

    if (settings.invertYaw) dy = -dy;
    if (settings.invertPitch) dp = -dp;
    if (settings.invertRoll) dr = -dr;

    dy = applyDeadZone(dy, settings.deadZoneDeg);
    dp = applyDeadZone(dp, settings.deadZoneDeg);
    dr = applyDeadZone(dr, settings.deadZoneDeg);

    const yawGain = settings.mode === 'DIRECT_1_TO_1' ? 1.0 : settings.yawSensitivity;
    const pitchGain = settings.mode === 'DIRECT_1_TO_1' ? 1.0 : settings.pitchSensitivity;
    const rollGain = settings.mode === 'DIRECT_1_TO_1' ? 1.0 : settings.rollSensitivity;

    const targetYaw = clamp(dy * yawGain, -OrientationProcessor.MAX_YAW_DEG, OrientationProcessor.MAX_YAW_DEG);
    const targetPitch = clamp(dp * pitchGain, -OrientationProcessor.MAX_PITCH_DEG, OrientationProcessor.MAX_PITCH_DEG);
    const targetRoll = clamp(dr * rollGain, -OrientationProcessor.MAX_ROLL_DEG, OrientationProcessor.MAX_ROLL_DEG);

    const alpha = clamp(settings.smoothingAlpha, 0, 0.95);
    this.smoothedYaw = alpha * this.smoothedYaw + (1 - alpha) * targetYaw;
    this.smoothedPitch = alpha * this.smoothedPitch + (1 - alpha) * targetPitch;
    this.smoothedRoll = alpha * this.smoothedRoll + (1 - alpha) * targetRoll;

    return {
      yaw: this.smoothedYaw,
      pitch: this.smoothedPitch,
      roll: this.smoothedRoll,
      timestampNs: raw.timestampNs,
      stale,
    };
  }
}
