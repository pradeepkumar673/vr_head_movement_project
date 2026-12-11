package com.vrheadmovement.tracking

import android.content.Context
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.hardware.display.DisplayManager
import android.os.Handler
import android.os.HandlerThread
import android.view.Display
import android.view.Surface
import kotlin.math.atan2
import kotlin.math.hypot

class HeadSensorTracker(
    context: Context,
    private val onOrientation: (OrientationSample) -> Unit
) : SensorEventListener {

    private val sensorManager = context.getSystemService(Context.SENSOR_SERVICE) as SensorManager
    private val displayManager = context.getSystemService(Context.DISPLAY_SERVICE) as? DisplayManager
    private val processor = OrientationProcessor()
    private val gyroIntegrator = GyroIntegrator()
    private var thread: HandlerThread? = null
    private val rotMatrix = FloatArray(9)
    private val lastRotMatrix = FloatArray(9)
    private val neutralRotMatrix = FloatArray(9)
    @Volatile private var hasNeutralMatrix = false
    @Volatile private var pendingRecenterMatrix = false
    @Volatile private var lastDisplayRotation = -1

    @Volatile var config: TrackingConfig = TrackingConfig()
    @Volatile var lastRawYaw = 0f
    @Volatile var lastRawPitch = 0f
    @Volatile var lastRawRoll = 0f
    @Volatile var sensorAvailable = false
        private set
    @Volatile var sensorMode: String = "UNAVAILABLE"
        private set
    @Volatile var trackingActive = false
        private set

    fun detectSensorMode(): String {
        return when {
            sensorManager.getDefaultSensor(Sensor.TYPE_ROTATION_VECTOR) != null -> "ROTATION_VECTOR"
            sensorManager.getDefaultSensor(Sensor.TYPE_GAME_ROTATION_VECTOR) != null -> "GAME_ROTATION_VECTOR"
            sensorManager.getDefaultSensor(Sensor.TYPE_GYROSCOPE) != null -> "GYROSCOPE_FALLBACK"
            else -> "UNAVAILABLE"
        }
    }

    fun start(): Boolean {
        stop()
        val sensor: Sensor?
        val rv = sensorManager.getDefaultSensor(Sensor.TYPE_ROTATION_VECTOR)
        val grv = sensorManager.getDefaultSensor(Sensor.TYPE_GAME_ROTATION_VECTOR)
        val gyro = sensorManager.getDefaultSensor(Sensor.TYPE_GYROSCOPE)

        when {
            rv != null -> { sensor = rv; sensorMode = "ROTATION_VECTOR" }
            grv != null -> { sensor = grv; sensorMode = "GAME_ROTATION_VECTOR" }
            gyro != null -> { sensor = gyro; sensorMode = "GYROSCOPE_FALLBACK" }
            else -> {
                sensorAvailable = false
                sensorMode = "UNAVAILABLE"
                trackingActive = false
                return false
            }
        }

        sensorAvailable = true
        lastDisplayRotation = -1
        hasNeutralMatrix = false
        pendingRecenterMatrix = false
        processor.reset()
        gyroIntegrator.reset()
        val ht = HandlerThread("VrSensorThread").apply { start() }
        thread = ht
        val ok = sensorManager.registerListener(this, sensor, SensorManager.SENSOR_DELAY_GAME, Handler(ht.looper))
        trackingActive = ok
        if (!ok) {
            stop()
        }
        return ok
    }

    fun recenter() {
        pendingRecenterMatrix = true
        if (sensorMode == "GYROSCOPE_FALLBACK") {
            processor.recenter(lastRawYaw, lastRawPitch, lastRawRoll)
        } else {
            processor.recenter(0f, 0f, 0f)
        }
    }

    fun stop() {
        trackingActive = false
        lastDisplayRotation = -1
        hasNeutralMatrix = false
        pendingRecenterMatrix = false
        sensorManager.unregisterListener(this)
        thread?.quitSafely()
        thread = null
        processor.reset()
        gyroIntegrator.reset()
    }

    override fun onSensorChanged(event: SensorEvent) {
        if (!trackingActive) return
        when (event.sensor.type) {
            Sensor.TYPE_ROTATION_VECTOR,
            Sensor.TYPE_GAME_ROTATION_VECTOR -> {
                SensorManager.getRotationMatrixFromVector(rotMatrix, event.values)
                System.arraycopy(rotMatrix, 0, lastRotMatrix, 0, 9)
                val rotation = displayManager?.getDisplay(Display.DEFAULT_DISPLAY)?.rotation
                    ?: Surface.ROTATION_270
                if (!hasNeutralMatrix || pendingRecenterMatrix ||
                    (lastDisplayRotation != -1 && lastDisplayRotation != rotation)
                ) {
                    System.arraycopy(rotMatrix, 0, neutralRotMatrix, 0, 9)
                    hasNeutralMatrix = true
                    pendingRecenterMatrix = false
                    lastDisplayRotation = rotation
                    processor.recenter(0f, 0f, 0f)
                }
                val rel = extractRelativeHeadsetAngles(neutralRotMatrix, rotMatrix, rotation)
                emitOrientation(rel[0], rel[1], rel[2], event.timestamp)
            }
            Sensor.TYPE_GYROSCOPE -> {
                val integrated = gyroIntegrator.integrate(
                    event.values[0], event.values[1], event.values[2], event.timestamp
                ) ?: return
                emitOrientation(integrated[0], integrated[1], integrated[2], event.timestamp)
            }
        }
    }

    private fun emitOrientation(yaw: Float, pitch: Float, roll: Float, timestampNs: Long) {
        lastRawYaw = yaw
        lastRawPitch = pitch
        lastRawRoll = roll
        val sample = processor.process(yaw, pitch, roll, timestampNs, config, timestampNs)
        if (!sample.stale) {
            onOrientation(sample)
        }
    }

    override fun onAccuracyChanged(sensor: Sensor?, accuracy: Int) {}

    companion object {
        // Maps upright phone screen facing the user's eyes into (X=Right, Y=Forward=-Z_dev, Z=Up).
        fun headsetAxesForDisplayRotation(rotation: Int): Pair<Int, Int> {
            return when (rotation) {
                Surface.ROTATION_90 -> SensorManager.AXIS_MINUS_Y to SensorManager.AXIS_MINUS_Z
                Surface.ROTATION_270 -> SensorManager.AXIS_Y to SensorManager.AXIS_MINUS_Z
                Surface.ROTATION_180 -> SensorManager.AXIS_MINUS_X to SensorManager.AXIS_MINUS_Z
                else -> SensorManager.AXIS_X to SensorManager.AXIS_MINUS_Z
            }
        }

        /**
         * Computes relative 3D headset rotation R_rel = R_neutral^T * R_current directly in the
         * headset frame (Right, Up, Back) so upright phone tilt never hits Euler gimbal lock.
         * Returns floatArrayOf(yawDeg [+right], pitchDeg [+up], rollDeg [+rightEarDown]).
         */
        fun extractRelativeHeadsetAngles(
            neutralMatrix: FloatArray,
            currentMatrix: FloatArray,
            displayRotation: Int
        ): FloatArray {
            val rel = FloatArray(9)
            for (r in 0..2) {
                for (c in 0..2) {
                    rel[r * 3 + c] =
                        neutralMatrix[0 * 3 + r] * currentMatrix[0 * 3 + c] +
                        neutralMatrix[1 * 3 + r] * currentMatrix[1 * 3 + c] +
                        neutralMatrix[2 * 3 + r] * currentMatrix[2 * 3 + c]
                }
            }

            val b: FloatArray = when (displayRotation) {
                Surface.ROTATION_270 -> floatArrayOf( // REVERSE_LANDSCAPE (USB-C left)
                    0f, -1f, 0f,
                    1f,  0f, 0f,
                    0f,  0f, 1f
                )
                Surface.ROTATION_90 -> floatArrayOf( // LANDSCAPE (USB-C right)
                    0f,  1f, 0f,
                   -1f,  0f, 0f,
                    0f,  0f, 1f
                )
                Surface.ROTATION_180 -> floatArrayOf( // REVERSE_PORTRAIT
                   -1f,  0f, 0f,
                    0f, -1f, 0f,
                    0f,  0f, 1f
                )
                else -> floatArrayOf( // PORTRAIT (ROTATION_0)
                    1f,  0f, 0f,
                    0f,  1f, 0f,
                    0f,  0f, 1f
                )
            }

            val tmp = FloatArray(9)
            for (r in 0..2) {
                for (c in 0..2) {
                    tmp[r * 3 + c] =
                        rel[r * 3 + 0] * b[0 * 3 + c] +
                        rel[r * 3 + 1] * b[1 * 3 + c] +
                        rel[r * 3 + 2] * b[2 * 3 + c]
                }
            }
            val head = FloatArray(9)
            for (r in 0..2) {
                for (c in 0..2) {
                    head[r * 3 + c] =
                        b[0 * 3 + r] * tmp[0 * 3 + c] +
                        b[1 * 3 + r] * tmp[1 * 3 + c] +
                        b[2 * 3 + r] * tmp[2 * 3 + c]
                }
            }

            val fwdRight = -head[0 * 3 + 2].toDouble()
            val fwdUp = -head[1 * 3 + 2].toDouble()
            val fwdFwd = head[2 * 3 + 2].toDouble()

            val yawDeg = Math.toDegrees(atan2(fwdRight, fwdFwd)).toFloat()
            val pitchDeg = Math.toDegrees(atan2(fwdUp, hypot(fwdRight, fwdFwd))).toFloat()
            val rollDeg = Math.toDegrees(atan2(-head[1 * 3 + 0].toDouble(), head[1 * 3 + 1].toDouble())).toFloat()
            return floatArrayOf(yawDeg, pitchDeg, rollDeg)
        }
    }
}
