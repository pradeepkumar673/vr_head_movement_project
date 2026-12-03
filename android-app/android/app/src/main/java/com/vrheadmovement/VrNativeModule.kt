package com.vrheadmovement

import android.content.Context
import android.content.pm.ActivityInfo
import android.os.Build
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import com.facebook.react.bridge.Arguments
import com.facebook.react.bridge.Promise
import com.facebook.react.bridge.ReactApplicationContext
import com.facebook.react.bridge.ReactContextBaseJavaModule
import com.facebook.react.bridge.ReactMethod
import com.facebook.react.bridge.ReadableMap
import com.vrheadmovement.render.HeadsetRenderBridge
import com.vrheadmovement.render.OpticalParams
import com.vrheadmovement.tracking.HeadSensorTracker
import com.vrheadmovement.tracking.TrackingConfig
import com.vrheadmovement.usb.UsbTrackingServer
import com.vrheadmovement.video.WebRtcVideoClient
import org.json.JSONObject
import java.net.Inet4Address
import java.net.NetworkInterface

class VrNativeModule(private val reactCtx: ReactApplicationContext) :
    ReactContextBaseJavaModule(reactCtx) {

    private val prefs = reactCtx.getSharedPreferences("vr_settings", Context.MODE_PRIVATE)
    private val usbServer = UsbTrackingServer(27183)
    private val sensorTracker = HeadSensorTracker(reactCtx) { sample ->
        usbServer.sendOrientation(
            sample.timestampNs / 1000L,
            sample.yawDeg,
            sample.pitchDeg,
            sample.rollDeg,
            calibrated = true,
            recenter = sample.recenter
        )
    }
    private val webrtcClient = WebRtcVideoClient(
        reactCtx,
        onRemoteRecenter = { sensorTracker.recenter() },
        onRemoteOptics = { optical -> persistRemoteOptics(optical) }
    )

    private fun persistRemoteOptics(optical: OpticalParams) {
        try {
            val raw = prefs.getString("app_settings_json", null)
            val root = if (raw.isNullOrBlank()) JSONObject() else JSONObject(raw)
            val lens = root.optJSONObject("lens") ?: JSONObject()
            lens.put("ipdOffsetPx", optical.ipdOffsetPx.toInt())
            lens.put("scale", optical.scale.toDouble())
            lens.put("k1", optical.k1.toDouble())
            lens.put("k2", optical.k2.toDouble())
            lens.put("brightness", optical.brightness.toDouble())
            lens.put("cropPercent", optical.cropPercent.toInt())
            lens.put("showTestGrid", optical.showTestGrid)
            root.put("lens", lens)
            prefs.edit().putString("app_settings_json", root.toString()).apply()
        } catch (_: Exception) {}
    }
    private var lastError: String? = null

    override fun getName(): String = "VrNativeModule"

    private fun detectLocalPrivateIpv4(): String? {
        return try {
            val ifaces = NetworkInterface.getNetworkInterfaces()?.toList() ?: return null
            var fallback: String? = null
            for (iface in ifaces) {
                if (!iface.isUp || iface.isLoopback) continue
                for (addr in iface.inetAddresses.toList()) {
                    if (addr is Inet4Address && !addr.isLoopbackAddress && addr.isSiteLocalAddress) {
                        val ip = addr.hostAddress ?: continue
                        val name = iface.name.lowercase()
                        if (name.startsWith("wlan") || name.startsWith("ap") || name.startsWith("swlan")) {
                            return ip
                        }
                        if (fallback == null) fallback = ip
                    }
                }
            }
            fallback
        } catch (_: Exception) {
            null
        }
    }

    @ReactMethod
    fun getHardwareStatus(promise: Promise) {
        webrtcClient.refreshStats()
        val detectedMode = sensorTracker.detectSensorMode()
        val dec = webrtcClient.decoderInfo
        val err = webrtcClient.lastError ?: lastError
        val localIp = detectLocalPrivateIpv4()

        val map = Arguments.createMap().apply {
            if (localIp != null) putString("hotspotIp", localIp) else putNull("hotspotIp")
            putBoolean("usbConnected", usbServer.isClientConnected)
            putString("usbMode", if (usbServer.isClientConnected) "ADB_SOCKET" else "NONE")
            putString("streamState", webrtcClient.streamState)
            if (dec != null) putString("decoderName", dec.name) else putNull("decoderName")
            putBoolean("isHardwareDecoder", dec?.isHardware == true)
            putString("decoderSource", webrtcClient.decoderSource)
            putDouble("framesDecoded", webrtcClient.framesDecoded.toDouble())
            putDouble("framesRendered", webrtcClient.framesRendered.toDouble())
            putInt("videoWidth", webrtcClient.videoWidth)
            putInt("videoHeight", webrtcClient.videoHeight)
            putBoolean("sensorAvailable", detectedMode != "UNAVAILABLE")
            putString("sensorMode", detectedMode)
            putBoolean("trackingActive", sensorTracker.trackingActive)
            if (err != null) putString("lastError", err) else putNull("lastError")
        }
        promise.resolve(map)
    }

    private fun parseTrackingConfig(settings: ReadableMap): TrackingConfig {
        val mode = if (settings.hasKey("mode")) settings.getString("mode") else "DIRECT_1_TO_1"
        return TrackingConfig(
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
    }

    @ReactMethod
    fun updateTrackingSettings(settings: ReadableMap, promise: Promise) {
        sensorTracker.config = parseTrackingConfig(settings)
        promise.resolve(null)
    }

    @ReactMethod
    fun startTracking(settings: ReadableMap, promise: Promise) {
        sensorTracker.config = parseTrackingConfig(settings)
        usbServer.start()
        val started = sensorTracker.start()
        if (!started) {
            lastError = "No orientation sensor (RotationVector or Gyroscope) available on device"
            usbServer.stop()
        } else {
            lastError = null
        }
        promise.resolve(started)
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
    fun startVideoStream(pcHostIp: String, signalingPort: Int, pairingToken: String, promise: Promise) {
        promise.resolve(webrtcClient.start(pcHostIp, signalingPort, pairingToken))
    }

    @ReactMethod
    fun unpairVideoStream(pcHostIp: String, signalingPort: Int, pairingToken: String, promise: Promise) {
        webrtcClient.unpair(pcHostIp, signalingPort, pairingToken)
        promise.resolve(null)
    }

    @ReactMethod
    fun stopVideoStream(promise: Promise) {
        webrtcClient.stop()
        promise.resolve(null)
    }

    @ReactMethod
    fun updateLensSettings(settings: ReadableMap, promise: Promise) {
        val cur = HeadsetRenderBridge.opticalParams
        val next = OpticalParams(
            k1 = if (settings.hasKey("k1")) settings.getDouble("k1").toFloat() else cur.k1,
            k2 = if (settings.hasKey("k2")) settings.getDouble("k2").toFloat() else cur.k2,
            scale = if (settings.hasKey("scale")) settings.getDouble("scale").toFloat() else cur.scale,
            brightness = if (settings.hasKey("brightness")) settings.getDouble("brightness").toFloat() else cur.brightness,
            cropPercent = if (settings.hasKey("cropPercent")) settings.getDouble("cropPercent").toFloat() else cur.cropPercent,
            ipdOffsetPx = if (settings.hasKey("ipdOffsetPx")) settings.getDouble("ipdOffsetPx").toFloat() else cur.ipdOffsetPx,
            showTestGrid = if (settings.hasKey("showTestGrid")) settings.getBoolean("showTestGrid") else cur.showTestGrid
        )
        HeadsetRenderBridge.updateOpticalParams(next)
        promise.resolve(null)
    }

    @ReactMethod
    fun setImmersiveLandscape(enabled: Boolean, promise: Promise) {
        val activity = currentActivity
        activity?.runOnUiThread {
            activity.requestedOrientation = if (enabled) {
                // Reverse landscape (ROTATION_270) puts the bottom USB-C charging port on the LEFT side
                ActivityInfo.SCREEN_ORIENTATION_REVERSE_LANDSCAPE
            } else {
                ActivityInfo.SCREEN_ORIENTATION_PORTRAIT
            }
            val window = activity.window ?: return@runOnUiThread
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                val ctrl = window.insetsController
                if (enabled) {
                    ctrl?.hide(WindowInsets.Type.statusBars() or WindowInsets.Type.navigationBars())
                    ctrl?.systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
                } else {
                    ctrl?.show(WindowInsets.Type.statusBars() or WindowInsets.Type.navigationBars())
                }
            } else {
                @Suppress("DEPRECATION")
                window.decorView.systemUiVisibility = if (enabled) {
                    (View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or
                        View.SYSTEM_UI_FLAG_FULLSCREEN or
                        View.SYSTEM_UI_FLAG_HIDE_NAVIGATION)
                } else {
                    View.SYSTEM_UI_FLAG_VISIBLE
                }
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
