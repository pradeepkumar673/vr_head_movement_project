package com.vrheadmovement.usb

import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.atomic.AtomicBoolean
import java.util.zip.CRC32

/**
 * Local-only ADB-over-USB TCP server bound to 127.0.0.1:27183.
 * Sends 36-byte little-endian TrackingPacketWire frames to the Windows client.
 */
class UsbTrackingServer(private val port: Int = 27183) {
    private val running = AtomicBoolean(false)
    private var serverSocket: ServerSocket? = null
    @Volatile private var clientSocket: Socket? = null
    private var acceptThread: Thread? = null
    private var sequence: Long = 0L

    @Volatile var isClientConnected: Boolean = false
        private set

    fun start() {
        stop()
        running.set(true)
        acceptThread = Thread({
            try {
                val ss = ServerSocket(port, 1, InetAddress.getByName("127.0.0.1"))
                serverSocket = ss
                while (running.get()) {
                    val sock = ss.accept()
                    clientSocket?.close()
                    clientSocket = sock
                    isClientConnected = true
                }
            } catch (_: Exception) {
            } finally {
                isClientConnected = false
            }
        }, "VrUsbTrackingServer").apply { start() }
    }

    @Synchronized
    fun sendOrientation(
        timestampUs: Long,
        yawDeg: Float,
        pitchDeg: Float,
        rollDeg: Float,
        calibrated: Boolean,
        recenter: Boolean
    ): Boolean {
        val sock = clientSocket ?: return false
        return try {
            val buf = ByteBuffer.allocate(36).order(ByteOrder.LITTLE_ENDIAN)
            buf.putInt(0x56525431) // "VRT1"
            buf.putShort(1)
            val flags = (if (calibrated) 1 else 0) or (if (recenter) 2 else 0)
            buf.putShort(flags.toShort())
            buf.putInt((sequence++ and 0xFFFFFFFFL).toInt())
            buf.putLong(timestampUs)
            buf.putFloat(yawDeg)
            buf.putFloat(pitchDeg)
            buf.putFloat(rollDeg)

            val crc = CRC32().apply { update(buf.array(), 0, 32) }.value.toInt()
            buf.putInt(crc)

            sock.getOutputStream().write(buf.array())
            true
        } catch (_: Exception) {
            isClientConnected = false
            clientSocket?.close()
            clientSocket = null
            false
        }
    }

    fun stop() {
        running.set(false)
        isClientConnected = false
        try { clientSocket?.close() } catch (_: Exception) {}
        try { serverSocket?.close() } catch (_: Exception) {}
        clientSocket = null
        serverSocket = null
        acceptThread?.join(300)
        acceptThread = null
    }
}
