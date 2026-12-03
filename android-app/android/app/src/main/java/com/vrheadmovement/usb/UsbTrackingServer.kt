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
    private val socketLock = Any()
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
                synchronized(socketLock) {
                    if (!running.get()) {
                        try { ss.close() } catch (_: Exception) {}
                        return@Thread
                    }
                    serverSocket = ss
                }
                while (running.get()) {
                    val sock = ss.accept()
                    synchronized(socketLock) {
                        if (!running.get()) {
                            try { sock.close() } catch (_: Exception) {}
                            return@Thread
                        }
                        try { clientSocket?.close() } catch (_: Exception) {}
                        clientSocket = sock
                        isClientConnected = true
                    }
                }
            } catch (_: Exception) {
            } finally {
                synchronized(socketLock) {
                    isClientConnected = false
                }
            }
        }, "VrUsbTrackingServer").apply { start() }
    }

    fun sendOrientation(
        timestampUs: Long,
        yawDeg: Float,
        pitchDeg: Float,
        rollDeg: Float,
        calibrated: Boolean,
        recenter: Boolean
    ): Boolean {
        val sock = synchronized(socketLock) { clientSocket } ?: return false
        return try {
            val payload = synchronized(socketLock) {
                encodeTrackingPacket(sequence++, timestampUs, yawDeg, pitchDeg, rollDeg, calibrated, recenter)
            }
            sock.getOutputStream().write(payload)
            true
        } catch (_: Exception) {
            synchronized(socketLock) {
                if (clientSocket === sock) {
                    isClientConnected = false
                    try { sock.close() } catch (_: Exception) {}
                    clientSocket = null
                }
            }
            false
        }
    }

    fun stop() {
        running.set(false)
        synchronized(socketLock) {
            isClientConnected = false
            try { clientSocket?.close() } catch (_: Exception) {}
            try { serverSocket?.close() } catch (_: Exception) {}
            clientSocket = null
            serverSocket = null
        }
        acceptThread?.join(300)
        acceptThread = null
    }

    companion object {
        fun encodeTrackingPacket(
            sequence: Long,
            timestampUs: Long,
            yawDeg: Float,
            pitchDeg: Float,
            rollDeg: Float,
            calibrated: Boolean,
            recenter: Boolean
        ): ByteArray {
            val buf = ByteBuffer.allocate(36).order(ByteOrder.LITTLE_ENDIAN)
            buf.putInt(0x56525431) // "VRT1"
            buf.putShort(1)
            val flags = (if (calibrated) 1 else 0) or (if (recenter) 2 else 0)
            buf.putShort(flags.toShort())
            buf.putInt((sequence and 0xFFFFFFFFL).toInt())
            buf.putLong(timestampUs)
            buf.putFloat(yawDeg)
            buf.putFloat(pitchDeg)
            buf.putFloat(rollDeg)
            val crc = CRC32().apply { update(buf.array(), 0, 32) }.value.toInt()
            buf.putInt(crc)
            return buf.array()
        }
    }
}
