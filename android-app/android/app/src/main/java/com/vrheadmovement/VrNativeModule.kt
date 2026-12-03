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
import com.vrheadmovement.video.LocalStreamClient

class VrNativeModule(private val reactCtx: ReactApplicationContext) :
    ReactContextBaseJavaModule(reactCtx) {

    private val prefs = reactCtx.getSharedPreferences("vr_settings", Context.MODE_PRIVATE)
    private val streamClient = LocalStreamClient()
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
            putBoolean("usbConnected", false)
            putString("usbMode", "NONE")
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
        // Implemented in Prompt 7 & 8 on dedicated background executor
        promise.resolve(true)
    }

    @ReactMethod
    fun stopTracking(promise: Promise) {
        promise.resolve(null)
    }

    @ReactMethod
    fun recenterOrientation(promise: Promise) {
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
