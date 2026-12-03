package com.vrheadmovement.video

import android.content.Context
import android.view.Surface
import com.vrheadmovement.render.HeadsetRenderBridge
import org.json.JSONObject
import org.webrtc.DataChannel
import org.webrtc.DefaultVideoDecoderFactory
import org.webrtc.DefaultVideoEncoderFactory
import org.webrtc.EglBase
import org.webrtc.EglRenderer
import org.webrtc.GlRectDrawer
import org.webrtc.IceCandidate
import org.webrtc.MediaConstraints
import org.webrtc.MediaStream
import org.webrtc.PeerConnection
import org.webrtc.PeerConnectionFactory
import org.webrtc.RtpReceiver
import org.webrtc.RtpTransceiver
import org.webrtc.SdpObserver
import org.webrtc.SessionDescription
import org.webrtc.VideoFrame
import org.webrtc.VideoSink
import org.webrtc.VideoTrack
import java.io.BufferedReader
import java.io.InputStreamReader
import java.io.OutputStreamWriter
import java.net.HttpURLConnection
import java.net.URL
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean

/**
 * Coordinates safe attach/detach/teardown of Surface <-> EglRenderer without races.
 */
internal class SurfaceLifecycleGuard<T : Any>(
    private val isSurfaceValid: (T) -> Boolean
) {
    private val lock = Any()
    private var attachedSurface: T? = null
    private var rendererActive = false

    fun onRendererReady() {
        synchronized(lock) { rendererActive = true }
    }

    fun attachOrUpdate(
        surface: T?,
        releasePrevious: () -> Unit,
        attachNew: (T) -> Unit
    ) {
        synchronized(lock) {
            if (!rendererActive) return
            if (attachedSurface === surface) return
            if (attachedSurface != null) {
                releasePrevious()
                attachedSurface = null
            }
            if (surface != null && isSurfaceValid(surface)) {
                attachNew(surface)
                attachedSurface = surface
            }
        }
    }

    fun onRendererStopping(releasePrevious: () -> Unit) {
        synchronized(lock) {
            rendererActive = false
            if (attachedSurface != null) {
                releasePrevious()
                attachedSurface = null
            }
        }
    }

    fun currentSurface(): T? = synchronized(lock) { attachedSurface }
}

/**
 * Real WebRTC receiver using org.webrtc (io.github.webrtc-sdk:android) with local-only ICE,
 * MediaCodec H.264 decoding, and direct EglRenderer output onto DuplicatedMonoRenderer's Surface.
 */
class WebRtcVideoClient(
    private val context: Context,
    private val onRemoteRecenter: (() -> Unit)? = null,
    private val onRemoteOptics: ((com.vrheadmovement.render.OpticalParams) -> Unit)? = null
) {

    private val running = AtomicBoolean(false)
    private val surfaceGuard = SurfaceLifecycleGuard<Surface> { it.isValid }
    private var workerThread: Thread? = null
    private var opticsThread: Thread? = null
    @Volatile private var activeHttpConn: HttpURLConnection? = null
    @Volatile private var eglBase: EglBase? = null
    @Volatile private var factory: PeerConnectionFactory? = null
    @Volatile private var peerConnection: PeerConnection? = null
    @Volatile private var eglRenderer: EglRenderer? = null
    private val hardwareProbe = HardwareH264Decoder()

    @Volatile var streamState: String = "DISCONNECTED"
        private set
    @Volatile var lastError: String? = null
        private set
    @Volatile var framesRendered: Long = 0
        private set
    @Volatile var framesDecoded: Long = 0
        private set
    @Volatile var videoWidth: Int = 0
        private set
    @Volatile var videoHeight: Int = 0
        private set
    @Volatile var decoderInfo: DecoderSelection? = null
        private set
    @Volatile var decoderSource: String = "NONE" // "WEBRTC_ACTIVE" | "CAPABILITY_PROBE" | "NONE"
        private set

    private val surfaceListener: (Surface?) -> Unit = { surface ->
        attachSurface(surface)
    }

    private fun attachSurface(surface: Surface?) {
        val renderer = eglRenderer ?: return
        surfaceGuard.attachOrUpdate(
            surface = surface,
            releasePrevious = {
                val done = CountDownLatch(1)
                renderer.releaseEglSurface { done.countDown() }
                done.await(500, TimeUnit.MILLISECONDS)
            },
            attachNew = { validSurface ->
                renderer.createEglSurface(validSurface)
            }
        )
    }

    fun refreshStats() {
        val pc = peerConnection ?: return
        if (!running.get()) return
        try {
            pc.getStats { report ->
                val active = WebRtcStatsParser.extractInboundVideoStats(report) ?: return@getStats
                framesDecoded = active.framesDecoded
                if (active.frameWidth > 0) videoWidth = active.frameWidth
                if (active.frameHeight > 0) videoHeight = active.frameHeight
                if (!active.decoderImplementation.isNullOrBlank()) {
                    val isHw = WebRtcStatsParser.isLikelyHardwareImplementation(active.decoderImplementation)
                    decoderInfo = DecoderSelection(active.decoderImplementation, isHw)
                    decoderSource = "WEBRTC_ACTIVE"
                }
            }
        } catch (_: Exception) {
        }
    }

    fun start(pcHostIp: String, signalingPort: Int, pairingToken: String): Boolean {
        stop()
        if (pcHostIp.isBlank() || pairingToken.isBlank()) {
            streamState = "ERROR"
            lastError = "PC Host IP and pairing token are required"
            return false
        }

        running.set(true)
        streamState = "CONNECTING"
        lastError = null
        framesRendered = 0
        framesDecoded = 0
        videoWidth = 0
        videoHeight = 0

        val probed = hardwareProbe.selectBestH264Decoder()
        decoderInfo = probed
        decoderSource = if (probed != null) "CAPABILITY_PROBE" else "NONE"

        workerThread = Thread({
            try {
                PeerConnectionFactory.initialize(
                    PeerConnectionFactory.InitializationOptions.builder(context.applicationContext)
                        .createInitializationOptions()
                )
                val egl = EglBase.create()
                eglBase = egl

                val renderer = EglRenderer("VrHeadsetSink").apply {
                    init(egl.eglBaseContext, EglBase.CONFIG_PLAIN, GlRectDrawer())
                }
                eglRenderer = renderer
                surfaceGuard.onRendererReady()
                HeadsetRenderBridge.addSurfaceListener(surfaceListener)

                val decFactory = DefaultVideoDecoderFactory(egl.eglBaseContext)
                val encFactory = DefaultVideoEncoderFactory(egl.eglBaseContext, true, true)
                val pcf = PeerConnectionFactory.builder()
                    .setVideoDecoderFactory(decFactory)
                    .setVideoEncoderFactory(encFactory)
                    .createPeerConnectionFactory()
                factory = pcf

                // Local-only ICE: empty iceServers (no STUN/TURN relays)
                val rtcConfig = PeerConnection.RTCConfiguration(emptyList()).apply {
                    sdpSemantics = PeerConnection.SdpSemantics.UNIFIED_PLAN
                }

                val gatherLatch = CountDownLatch(1)
                val pcObserver = object : PeerConnection.Observer {
                    override fun onIceGatheringChange(state: PeerConnection.IceGatheringState) {
                        if (state == PeerConnection.IceGatheringState.COMPLETE) {
                            gatherLatch.countDown()
                        }
                    }

                    override fun onIceConnectionChange(state: PeerConnection.IceConnectionState) {
                        when (state) {
                            PeerConnection.IceConnectionState.CONNECTED,
                            PeerConnection.IceConnectionState.COMPLETED -> {
                                streamState = "CONNECTED"
                                lastError = null
                            }
                            PeerConnection.IceConnectionState.DISCONNECTED -> {
                                if (running.get()) streamState = "RECONNECTING"
                            }
                            PeerConnection.IceConnectionState.FAILED -> {
                                streamState = "ERROR"
                                lastError = "WebRTC ICE connection failed (check hotspot/firewall)"
                            }
                            PeerConnection.IceConnectionState.CLOSED -> {
                                if (running.get()) streamState = "DISCONNECTED"
                            }
                            else -> {}
                        }
                    }

                    override fun onAddTrack(receiver: RtpReceiver, mediaStreams: Array<out MediaStream>) {
                        val track = receiver.track()
                        if (track is VideoTrack) {
                            track.addSink(VideoSink { frame: VideoFrame ->
                                if (!running.get()) return@VideoSink
                                framesRendered++
                                val fw = frame.rotatedWidth
                                val fh = frame.rotatedHeight
                                if (fw > 0 && fh > 0 && (videoWidth != fw || videoHeight != fh)) {
                                    videoWidth = fw
                                    videoHeight = fh
                                    HeadsetRenderBridge.updateVideoSize(fw, fh)
                                }
                                eglRenderer?.onFrame(frame)
                            })
                        }
                    }

                    override fun onSignalingChange(p0: PeerConnection.SignalingState) {}
                    override fun onIceConnectionReceivingChange(p0: Boolean) {}
                    override fun onIceCandidate(p0: IceCandidate) {}
                    override fun onIceCandidatesRemoved(p0: Array<out IceCandidate>) {}
                    override fun onAddStream(p0: MediaStream) {}
                    override fun onRemoveStream(p0: MediaStream) {}
                    override fun onDataChannel(p0: DataChannel) {}
                    override fun onRenegotiationNeeded() {}
                }

                val pc = pcf.createPeerConnection(rtcConfig, pcObserver)
                if (pc == null) {
                    streamState = "ERROR"
                    lastError = "PeerConnection creation failed"
                    return@Thread
                }
                peerConnection = pc

                pc.addTransceiver(
                    org.webrtc.MediaStreamTrack.MediaType.MEDIA_TYPE_VIDEO,
                    RtpTransceiver.RtpTransceiverInit(RtpTransceiver.RtpTransceiverDirection.RECV_ONLY)
                )

                val offerLatch = CountDownLatch(1)
                var createdOffer: SessionDescription? = null
                var sdpError: String? = null
                pc.createOffer(object : SdpObserver {
                    override fun onCreateSuccess(desc: SessionDescription) {
                        createdOffer = desc
                        pc.setLocalDescription(object : SdpObserver {
                            override fun onSetSuccess() { offerLatch.countDown() }
                            override fun onSetFailure(err: String?) { sdpError = err; offerLatch.countDown() }
                            override fun onCreateSuccess(p0: SessionDescription?) {}
                            override fun onCreateFailure(p0: String?) {}
                        }, desc)
                    }
                    override fun onCreateFailure(err: String?) { sdpError = err; offerLatch.countDown() }
                    override fun onSetSuccess() {}
                    override fun onSetFailure(p0: String?) {}
                }, MediaConstraints())

                offerLatch.await(3, TimeUnit.SECONDS)
                gatherLatch.await(3, TimeUnit.SECONDS)
                if (!running.get()) return@Thread

                val localOffer = pc.localDescription ?: createdOffer
                if (localOffer == null || sdpError != null) {
                    streamState = "ERROR"
                    lastError = "Failed to create WebRTC offer: ${sdpError ?: "timeout"}"
                    return@Thread
                }

                val reqJson = JSONObject().apply {
                    put("type", "offer")
                    put("sdp", localOffer.description)
                }.toString()

                val url = URL("http://$pcHostIp:$signalingPort/offer")
                val conn = (url.openConnection() as HttpURLConnection).apply {
                    requestMethod = "POST"
                    connectTimeout = 3000
                    readTimeout = 4000
                    doOutput = true
                    setRequestProperty("Content-Type", "application/json")
                    setRequestProperty("X-VR-Token", pairingToken)
                }
                activeHttpConn = conn
                OutputStreamWriter(conn.outputStream).use { it.write(reqJson) }

                val code = conn.responseCode
                val stream = if (code in 200..299) conn.inputStream else conn.errorStream
                val respText = stream?.let { BufferedReader(InputStreamReader(it)).use { r -> r.readText() } } ?: ""
                conn.disconnect()
                activeHttpConn = null

                if (!running.get()) return@Thread
                if (code != 200) {
                    streamState = "ERROR"
                    lastError = when (code) {
                        401 -> "Invalid pairing token (HTTP 401)"
                        403 -> "Rejected: PC requires private LAN/hotspot IP (HTTP 403)"
                        409 -> "PC already paired to another device (HTTP 409)"
                        else -> "Signaling HTTP $code: $respText"
                    }
                    return@Thread
                }

                val answerSdp = JSONObject(respText).getString("sdp")
                val remoteLatch = CountDownLatch(1)
                pc.setRemoteDescription(object : SdpObserver {
                    override fun onSetSuccess() { remoteLatch.countDown() }
                    override fun onSetFailure(err: String?) {
                        lastError = "Remote SDP failed: $err"
                        streamState = "ERROR"
                        remoteLatch.countDown()
                    }
                    override fun onCreateSuccess(p0: SessionDescription?) {}
                    override fun onCreateFailure(p0: String?) {}
                }, SessionDescription(SessionDescription.Type.ANSWER, answerSdp))
                remoteLatch.await(3, TimeUnit.SECONDS)
            } catch (e: Exception) {
                if (running.get()) {
                    streamState = "ERROR"
                    lastError = e.message ?: "WebRTC connection error"
                }
            }
        }, "VrWebRtcThread").apply { start() }

        opticsThread = Thread({
            var lastVersion = 0L
            var lastRecenterSeq = 0L
            while (running.get()) {
                if (streamState == "CONNECTED") {
                    try {
                        val conn = (URL("http://$pcHostIp:$signalingPort/optics").openConnection() as HttpURLConnection).apply {
                            requestMethod = "GET"
                            connectTimeout = 1000
                            readTimeout = 1000
                            setRequestProperty("X-VR-Token", pairingToken)
                        }
                        val code = conn.responseCode
                        if (code == 200) {
                            val body = BufferedReader(InputStreamReader(conn.inputStream)).use { it.readText() }
                            val parsed = WebRtcStatsParser.parseRemoteOpticsJson(body)
                            if (parsed != null) {
                                if (parsed.version > lastVersion && parsed.version > 0L) {
                                    lastVersion = parsed.version
                                    val optical = com.vrheadmovement.render.OpticalParams(
                                        k1 = parsed.k1,
                                        k2 = parsed.k2,
                                        scale = parsed.scale,
                                        brightness = parsed.brightness,
                                        cropPercent = parsed.cropPercent.toFloat(),
                                        ipdOffsetPx = parsed.ipdOffsetPx.toFloat(),
                                        showTestGrid = parsed.showTestGrid
                                    )
                                    HeadsetRenderBridge.updateOpticalParams(optical)
                                    onRemoteOptics?.invoke(optical)
                                }
                                if (parsed.recenterSeq > lastRecenterSeq && parsed.recenterSeq > 0L) {
                                    lastRecenterSeq = parsed.recenterSeq
                                    onRemoteRecenter?.invoke()
                                }
                            }
                        }
                        conn.disconnect()
                    } catch (_: Exception) {}
                }
                try {
                    Thread.sleep(250)
                } catch (_: InterruptedException) {
                    break
                }
            }
        }, "VrOpticsPollThread").apply { start() }

        return true
    }

    fun unpair(pcHostIp: String, signalingPort: Int, pairingToken: String) {
        Thread({
            try {
                val conn = (URL("http://$pcHostIp:$signalingPort/unpair").openConnection() as HttpURLConnection).apply {
                    requestMethod = "POST"
                    connectTimeout = 2000
                    setRequestProperty("X-VR-Token", pairingToken)
                }
                conn.responseCode
                conn.disconnect()
            } catch (_: Exception) {}
        }, "VrUnpairThread").start()
        stop()
    }

    fun stop() {
        running.set(false)
        HeadsetRenderBridge.removeSurfaceListener(surfaceListener)
        try {
            activeHttpConn?.disconnect()
            activeHttpConn = null
        } catch (_: Exception) {}

        // Join signaling/setup worker BEFORE disposing PeerConnection/EglBase
        workerThread?.join(1500)
        workerThread = null
        opticsThread?.interrupt()
        opticsThread?.join(500)
        opticsThread = null

        val renderer = eglRenderer
        surfaceGuard.onRendererStopping {
            if (renderer != null) {
                val done = CountDownLatch(1)
                renderer.releaseEglSurface { done.countDown() }
                done.await(500, TimeUnit.MILLISECONDS)
            }
        }
        try {
            peerConnection?.close()
            peerConnection?.dispose()
            peerConnection = null
            eglRenderer?.release()
            eglRenderer = null
            factory?.dispose()
            factory = null
            eglBase?.release()
            eglBase = null
        } catch (_: Exception) {}

        if (streamState != "ERROR") {
            streamState = "DISCONNECTED"
        }
    }
}
