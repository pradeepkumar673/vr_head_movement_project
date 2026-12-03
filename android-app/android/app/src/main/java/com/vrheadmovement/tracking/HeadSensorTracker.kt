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
    private var thread: HandlerThread? = null
    private val rotMatrix = FloatArray(9)
    private val orientRad = FloatArray(3)

    @Volatile var config: TrackingConfig = TrackingConfig()
    @Volatile var lastRawYaw = 0f
    @Volatile var lastRawPitch = 0f
    @Volatile var lastRawRoll = 0f
    @Volatile var sensorAvailable = false
        private set

    fun start(): Boolean {
        stop()
        val sensor = sensorManager.getDefaultSensor(Sensor.TYPE_ROTATION_VECTOR)
            ?: sensorManager.getDefaultSensor(Sensor.TYPE_GAME_ROTATION_VECTOR)
            ?: sensorManager.getDefaultSensor(Sensor.TYPE_GYROSCOPE)
        if (sensor == null) {
            sensorAvailable = false
            return false
        }
        sensorAvailable = true
        processor.reset()
        val ht = HandlerThread("VrSensorThread").apply { start() }
        thread = ht
        sensorManager.registerListener(this, sensor, SensorManager.SENSOR_DELAY_GAME, Handler(ht.looper))
        return true
    }

    fun recenter() {
        processor.recenter(lastRawYaw, lastRawPitch, lastRawRoll)
    }

    fun stop() {
        sensorManager.unregisterListener(this)
        thread?.quitSafely()
        thread = null
        processor.reset()
    }

    override fun onSensorChanged(event: SensorEvent) {
        if (event.sensor.type == Sensor.TYPE_ROTATION_VECTOR ||
            event.sensor.type == Sensor.TYPE_GAME_ROTATION_VECTOR
        ) {
            SensorManager.getRotationMatrixFromVector(rotMatrix, event.values)
            SensorManager.getOrientation(rotMatrix, orientRad)
            val yaw = Math.toDegrees(orientRad[0].toDouble()).toFloat()
            val pitch = Math.toDegrees(orientRad[1].toDouble()).toFloat()
            val roll = Math.toDegrees(orientRad[2].toDouble()).toFloat()
            lastRawYaw = yaw
            lastRawPitch = pitch
            lastRawRoll = roll
            val sample = processor.process(yaw, pitch, roll, event.timestamp, config, System.nanoTime())
            if (!sample.stale) {
                onOrientation(sample)
            }
        }
    }

    override fun onAccuracyChanged(sensor: Sensor?, accuracy: Int) {}
}
