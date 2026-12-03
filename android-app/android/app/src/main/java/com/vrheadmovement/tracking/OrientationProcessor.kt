package com.vrheadmovement.tracking

import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min

data class TrackingConfig(
    val directMode: Boolean = true,
    val yawSensitivity: Float = 1.0f,
    val pitchSensitivity: Float = 1.0f,
    val rollSensitivity: Float = 1.0f,
    val deadZoneDeg: Float = 0.3f,
    val smoothingAlpha: Float = 0.25f,
    val invertYaw: Boolean = false,
    val invertPitch: Boolean = false,
    val invertRoll: Boolean = false
)

data class OrientationSample(
    val yawDeg: Float,
    val pitchDeg: Float,
    val rollDeg: Float,
    val timestampNs: Long,
    val stale: Boolean = false,
    val recenter: Boolean = false
)

class OrientationProcessor {
    private var neutralYaw = 0f
    private var neutralPitch = 0f
    private var neutralRoll = 0f
    private var hasNeutral = false
    private var pendingRecenterFlag = false

    private var smoothedYaw = 0f
    private var smoothedPitch = 0f
    private var smoothedRoll = 0f
    private var lastTimestampNs = 0L

    @Synchronized
    fun recenter(rawYaw: Float, rawPitch: Float, rawRoll: Float) {
        neutralYaw = rawYaw
        neutralPitch = rawPitch
        neutralRoll = rawRoll
        hasNeutral = true
        pendingRecenterFlag = true
        smoothedYaw = 0f
        smoothedPitch = 0f
        smoothedRoll = 0f
    }

    @Synchronized
    fun reset() {
        hasNeutral = false
        pendingRecenterFlag = false
        smoothedYaw = 0f
        smoothedPitch = 0f
        smoothedRoll = 0f
        lastTimestampNs = 0L
    }

    @Synchronized
    fun process(
        rawYaw: Float,
        rawPitch: Float,
        rawRoll: Float,
        timestampNs: Long,
        cfg: TrackingConfig,
        nowNs: Long = timestampNs
    ): OrientationSample {
        if (!hasNeutral) recenter(rawYaw, rawPitch, rawRoll)
        if (lastTimestampNs != 0L && timestampNs <= lastTimestampNs) {
            return OrientationSample(smoothedYaw, smoothedPitch, smoothedRoll, lastTimestampNs, stale = true)
        }
        val stale = (nowNs - timestampNs) > 250_000_000L
        lastTimestampNs = timestampNs
        val didRecenter = pendingRecenterFlag
        if (!stale) pendingRecenterFlag = false

        var dy = wrapAngleDeg(rawYaw - neutralYaw)
        var dp = wrapAngleDeg(rawPitch - neutralPitch)
        var dr = wrapAngleDeg(rawRoll - neutralRoll)

        if (cfg.invertYaw) dy = -dy
        if (cfg.invertPitch) dp = -dp
        if (cfg.invertRoll) dr = -dr

        dy = applyDeadZone(dy, cfg.deadZoneDeg)
        dp = applyDeadZone(dp, cfg.deadZoneDeg)
        dr = applyDeadZone(dr, cfg.deadZoneDeg)

        val yGain = if (cfg.directMode) 1.0f else cfg.yawSensitivity.coerceIn(0.5f, 3.0f)
        val pGain = if (cfg.directMode) 1.0f else cfg.pitchSensitivity.coerceIn(0.5f, 3.0f)
        val rGain = if (cfg.directMode) 1.0f else cfg.rollSensitivity.coerceIn(0.5f, 3.0f)

        val ty = (dy * yGain).coerceIn(-160f, 160f)
        val tp = (dp * pGain).coerceIn(-85f, 85f)
        val tr = (dr * rGain).coerceIn(-45f, 45f)

        val alpha = cfg.smoothingAlpha.coerceIn(0f, 0.95f)
        smoothedYaw = alpha * smoothedYaw + (1f - alpha) * ty
        smoothedPitch = alpha * smoothedPitch + (1f - alpha) * tp
        smoothedRoll = alpha * smoothedRoll + (1f - alpha) * tr

        return OrientationSample(smoothedYaw, smoothedPitch, smoothedRoll, timestampNs, stale, didRecenter)
    }

    companion object {
        fun wrapAngleDeg(deg: Float): Float {
            var a = ((deg + 180f) % 360f + 360f) % 360f - 180f
            if (a == -180f) a = 180f
            return a
        }

        fun applyDeadZone(v: Float, dz: Float): Float {
            if (abs(v) <= dz) return 0f
            return if (v > 0f) v - dz else v + dz
        }
    }
}
