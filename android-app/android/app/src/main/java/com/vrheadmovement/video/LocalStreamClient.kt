package com.vrheadmovement.video

import android.view.Surface
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.HttpURLConnection
import java.net.URL
import java.util.concurrent.atomic.AtomicBoolean

class LocalStreamClient {
    private val running = AtomicBoolean(false)
    private var workerThread: Thread? = null
    private var udpSocket: DatagramSocket? = null
    private val depacketizer = RtpH264Depacketizer()
    val decoder = HardwareH264Decoder()

    @Volatile var streamState: String = "DISCONNECTED"
        private set
    @Volatile var lastError: String? = null
        private set
    @Volatile var packetsReceived: Long = 0
        private set

    fun start(pcHostIp: String, signalingPort: Int, rtpPort: Int, surface: Surface? = null): Boolean {
        stop()
        running.set(true)
        streamState = "CONNECTING"
        lastError = null
        depacketizer.reset()

        workerThread = Thread({
            try {
                // Local-only signaling over phone hotspot
                val url = URL("http://$pcHostIp:$signalingPort/pair?rtp_port=$rtpPort")
                val conn = (url.openConnection() as HttpURLConnection).apply {
                    requestMethod = "POST"
                    connectTimeout = 2500
                    readTimeout = 2500
                }
                val code = conn.responseCode
                conn.disconnect()
                if (code != 200) {
                    streamState = "ERROR"
                    lastError = "Signaling HTTP $code from $pcHostIp:$signalingPort"
                    running.set(false)
                    return@Thread
                }

                if (!decoder.start(1280, 720, surface)) {
                    streamState = "ERROR"
                    lastError = "Failed to initialize MediaCodec H.264 decoder"
                    running.set(false)
                    return@Thread
                }

                val sock = DatagramSocket(rtpPort).apply {
                    soTimeout = 1000
                    receiveBufferSize = 512 * 1024
                }
                udpSocket = sock
                streamState = "CONNECTED"

                val buf = ByteArray(2048)
                val pkt = DatagramPacket(buf, buf.size)
                while (running.get()) {
                    try {
                        sock.receive(pkt)
                        packetsReceived++
                        val nal = depacketizer.pushRtpPacket(pkt.data, pkt.length)
                        if (nal != null) {
                            decoder.queueAnnexBNal(nal, System.nanoTime() / 1000L)
                        }
                    } catch (_: java.net.SocketTimeoutException) {
                        // Normal idle timeout; keep waiting while running
                    }
                }
            } catch (e: Exception) {
                if (running.get()) {
                    streamState = "ERROR"
                    lastError = e.message ?: "Stream error"
                }
            } finally {
                decoder.stop()
                udpSocket?.close()
                udpSocket = null
                if (!running.get() && streamState != "ERROR") {
                    streamState = "DISCONNECTED"
                }
            }
        }, "VrVideoReceiverThread").apply { start() }

        return true
    }

    fun stop() {
        running.set(false)
        udpSocket?.close()
        workerThread?.join(500)
        workerThread = null
        decoder.stop()
        streamState = "DISCONNECTED"
    }
}
