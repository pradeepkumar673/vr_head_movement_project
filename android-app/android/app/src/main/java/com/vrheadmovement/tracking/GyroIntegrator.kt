package com.vrheadmovement.tracking

/**
 * Pure-Kotlin gyroscope angular-velocity integrator used as fallback when
 * TYPE_ROTATION_VECTOR and TYPE_GAME_ROTATION_VECTOR are unavailable.
 *
 * Input angular velocities are rad/s; outputs cumulative (yawDeg, pitchDeg, rollDeg).
 * Rejects non-monotonic timestamps and clamps dt <= 0.1s to prevent drift spikes.
 */
class GyroIntegrator {
    private var lastTimestampNs = 0L
    private var yawDeg = 0f
    private var pitchDeg = 0f
    private var rollDeg = 0f

    fun reset() {
        lastTimestampNs = 0L
        yawDeg = 0f
        pitchDeg = 0f
        rollDeg = 0f
    }

    fun integrate(wxRadPerSec: Float, wyRadPerSec: Float, wzRadPerSec: Float, timestampNs: Long): FloatArray? {
        if (lastTimestampNs == 0L) {
            lastTimestampNs = timestampNs
            return floatArrayOf(yawDeg, pitchDeg, rollDeg)
        }
        if (timestampNs <= lastTimestampNs) {
            return null // stale or non-monotonic sample
        }
        val dtSec = ((timestampNs - lastTimestampNs) * 1e-9f).coerceIn(0f, 0.1f)
        lastTimestampNs = timestampNs

        val radToDeg = (180.0 / Math.PI).toFloat()
        // In landscape headset orientation: +wy -> yaw right, +wx -> pitch up, -wz -> roll right
        yawDeg += wyRadPerSec * dtSec * radToDeg
        pitchDeg += wxRadPerSec * dtSec * radToDeg
        rollDeg += -wzRadPerSec * dtSec * radToDeg

        return floatArrayOf(
            OrientationProcessor.wrapAngleDeg(yawDeg),
            OrientationProcessor.wrapAngleDeg(pitchDeg),
            OrientationProcessor.wrapAngleDeg(rollDeg)
        )
    }
}
