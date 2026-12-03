package com.vrheadmovement.video

import java.io.ByteArrayOutputStream

/**
 * RFC 6184 H.264 RTP depacketizer supporting Single NAL Unit (1..23) and FU-A (28).
 */
class RtpH264Depacketizer {
    private val fuBuffer = ByteArrayOutputStream(65536)
    private var inFu = false
    private var lastSeq = -1
    var droppedPackets: Long = 0
        private set

    fun pushRtpPacket(packet: ByteArray, length: Int): ByteArray? {
        if (length <= 12) return null
        val seq = ((packet[2].toInt() and 0xFF) shl 8) or (packet[3].toInt() and 0xFF)
        if (lastSeq != -1) {
            val expected = (lastSeq + 1) and 0xFFFF
            if (seq != expected) {
                droppedPackets += ((seq - expected) and 0xFFFF)
                inFu = false
                fuBuffer.reset()
            }
        }
        lastSeq = seq

        val payloadOffset = 12
        val payloadLen = length - payloadOffset
        if (payloadLen <= 0) return null

        val nalHeader = packet[payloadOffset].toInt() and 0xFF
        val nalType = nalHeader and 0x1F

        return when {
            nalType in 1..23 -> {
                inFu = false
                fuBuffer.reset()
                val out = ByteArray(4 + payloadLen)
                out[0] = 0; out[1] = 0; out[2] = 0; out[3] = 1
                System.arraycopy(packet, payloadOffset, out, 4, payloadLen)
                out
            }
            nalType == 28 && payloadLen >= 2 -> {
                val fuHeader = packet[payloadOffset + 1].toInt() and 0xFF
                val startBit = (fuHeader and 0x80) != 0
                val endBit = (fuHeader and 0x40) != 0
                val origNalHeader = (nalHeader and 0xE0) or (fuHeader and 0x1F)

                if (startBit) {
                    fuBuffer.reset()
                    fuBuffer.write(0); fuBuffer.write(0); fuBuffer.write(0); fuBuffer.write(1)
                    fuBuffer.write(origNalHeader)
                    inFu = true
                }
                if (!inFu) return null
                fuBuffer.write(packet, payloadOffset + 2, payloadLen - 2)
                if (endBit) {
                    inFu = false
                    val result = fuBuffer.toByteArray()
                    fuBuffer.reset()
                    result
                } else {
                    null
                }
            }
            else -> null
        }
    }

    fun reset() {
        inFu = false
        lastSeq = -1
        fuBuffer.reset()
    }
}
