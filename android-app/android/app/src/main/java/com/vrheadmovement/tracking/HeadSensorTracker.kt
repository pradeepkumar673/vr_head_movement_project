package com.vrheadmovement.tracking

import android.content.Context
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.os.Handler
import android.os.HandlerThread

class HeadSensorTracker(
    context: Context,
    private val onOrientation: (OrientationSample) -> Unit
) : SensorEventListener {

    private val sensorManager = context.getSystemService(Context.SENSOR_SERVICE) as SensorManager
    private val processor = OrientationProcessor()
    private val gyroIntegrator = GyroIntegrator()
    private var thread: HandlerThread? = null
    private val rotMatrix = FloatArray(9)
    private val orientRad = FloatArray(3)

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
        processor.recenter(lastRawYaw, lastRawPitch, lastRawRoll)
    }

    fun stop() {
        trackingActive = false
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
                SensorManager.getOrientation(rotMatrix, orientRad)
                val yaw = Math.toDegrees(orientRad[0].toDouble()).toFloat()
                val pitch = Math.toDegrees(orientRad[1].toDouble()).toFloat()
                val roll = Math.toDegrees(orientRad[2].toDouble()).toFloat()
                emitOrientation(yaw, pitch, roll, event.timestamp)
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
        val sample = processor.process(yaw, pitch, roll, timestampNs, config, System.nanoTime())
        if (!sample.stale) {
            onOrientation(sample)
        }
    }

    override fun onAccuracyChanged(sensor: Sensor?, accuracy: Int) {}
}
