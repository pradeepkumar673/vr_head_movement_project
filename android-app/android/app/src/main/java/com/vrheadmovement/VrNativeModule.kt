package com.vrheadmovement

import android.content.Context
import android.content.pm.ActivityInfo
import android.hardware.Sensor
import android.hardware.SensorManager
import com.facebook.react.bridge.Arguments
import com.facebook.react.bridge.Promise
import com.facebook.react.bridge.ReactApplicationContext
import com.facebook.react.bridge.ReactContextBaseJavaModule
import com.facebook.react.bridge.ReactMethod
import com.facebook.react.bridge.ReadableMap
import com.vrheadmovement.tracking.HeadSensorTracker
import com.vrheadmovement.tracking.TrackingConfig
import com.vrheadmovement.usb.UsbTrackingServer
import com.vrheadmovement.video.LocalStreamClient

class VrNativeModule(private val reactCtx: ReactApplicationContext) :
    ReactContextBaseJavaModule(reactCtx) {

    private val prefs = reactCtx.getSharedPreferences("vr_settings", Context.MODE_PRIVATE)
    private val streamClient = LocalStreamClient()
    private val usbServer = UsbTrackingServer(27183)
    private val sensorTracker = HeadSensorTracker(reactCtx) { sample ->
        usbServer.sendOrientation(
            sample.timestampNs / 1000L,
            sample.yawDeg,
            sample.pitchDeg,
            sample.rollDeg,
            calibrated = true,
            recenter = false
        )
    }
    private var lastError: String? = null

    override fun getName(): String = "VrNativeModule"

    @ReactMethod
    fun getHardwareStatus(promise: Promise) {
        val sensorMgr = reactCtx.getSystemService(Context.SENSOR_SERVICE) as? SensorManager
        val hasRotVec = sensorMgr?.getDefaultSensor(Sensor.TYPE_ROTATION_VECTOR) != null
        val hasGyro = sensorMgr?.getDefaultSensor(Sensor.TYPE_GYROSCOPE) != null

        val dec = streamClient.decoder.selection
        val err = streamClient.lastError ?: lastError
        val map = Arguments.createMap().apply {
            putNull("hotspotIp")
            putBoolean("usbConnected", usbServer.isClientConnected)
            putString("usbMode", if (usbServer.isClientConnected) "ADB_SOCKET" else "NONE")
            putString("streamState", streamClient.streamState)
            if (dec != null) putString("decoderName", dec.name) else putNull("decoderName")
            putBoolean("isHardwareDecoder", dec?.isHardware == true)
            putBoolean("sensorAvailable", hasRotVec || hasGyro)
            if (err != null) putString("lastError", err) else putNull("lastError")
        }
        promise.resolve(map)
    }

    @ReactMethod
    fun startTracking(settings: ReadableMap, promise: Promise) {
        val mode = if (settings.hasKey("mode")) settings.getString("mode") else "DIRECT_1_TO_1"
        sensorTracker.config = TrackingConfig(
            directMode = mode != "SENSITIVITY",
            yawSensitivity = if (settings.hasKey("yawSensitivity")) settings.getDouble("yawSensitivity").toFloat() else 1.0f,
            pitchSensitivity = if (settings.hasKey("pitchSensitivity")) settings.getDouble("pitchSensitivity").toFloat() else 1.0f,
            rollSensitivity = if (settings.hasKey("rollSensitivity")) settings.getDouble("rollSensitivity").toFloat() else 1.0f,
            deadZoneDeg = if (settings.hasKey("deadZoneDeg")) settings.getDouble("deadZoneDeg").toFloat() else 0.3f,
            smoothingAlpha = if (settings.hasKey("smoothingAlpha")) settings.getDouble("smoothingAlpha").toFloat() else 0.25f,
            invertYaw = settings.hasKey("invertYaw") && settings.getBoolean("invertYaw"),
            invertPitch = settings.hasKey("invertPitch") && settings.getBoolean("invertPitch"),
            invertRoll = settings.hasKey("invertRoll") && settings.getBoolean("invertRoll")
        )
        usbServer.start()
        promise.resolve(sensorTracker.start())
    }

    @ReactMethod
    fun stopTracking(promise: Promise) {
        sensorTracker.stop()
        usbServer.stop()
        promise.resolve(null)
    }

    @ReactMethod
    fun recenterOrientation(promise: Promise) {
        sensorTracker.recenter()
        promise.resolve(null)
    }

    @ReactMethod
    fun startVideoStream(pcHostIp: String, signalingPort: Int, rtpPort: Int, promise: Promise) {
        promise.resolve(streamClient.start(pcHostIp, signalingPort, rtpPort))
    }

    @ReactMethod
    fun stopVideoStream(promise: Promise) {
        streamClient.stop()
        promise.resolve(null)
    }

    @ReactMethod
    fun updateLensSettings(settings: ReadableMap, promise: Promise) {
        promise.resolve(null)
    }

    @ReactMethod
    fun setImmersiveLandscape(enabled: Boolean, promise: Promise) {
        val activity = currentActivity
        activity?.runOnUiThread {
            activity.requestedOrientation = if (enabled) {
                ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE
            } else {
                ActivityInfo.SCREEN_ORIENTATION_PORTRAIT
            }
        }
        promise.resolve(null)
    }

    @ReactMethod
    fun saveSettingsJson(json: String, promise: Promise) {
        prefs.edit().putString("app_settings_json", json).apply()
        promise.resolve(null)
    }

    @ReactMethod
    fun loadSettingsJson(promise: Promise) {
        promise.resolve(prefs.getString("app_settings_json", null))
    }
}
