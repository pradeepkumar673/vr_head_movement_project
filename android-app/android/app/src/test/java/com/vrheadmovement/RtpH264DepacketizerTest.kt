package com.vrheadmovement

import com.vrheadmovement.video.RtpH264Depacketizer
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test

class RtpH264DepacketizerTest {
    @Test
    fun singleNalProducesAnnexB() {
        val dep = RtpH264Depacketizer()
        val pkt = ByteArray(16)
        pkt[2] = 0; pkt[3] = 1 // seq=1
        pkt[12] = 0x65 // IDR NAL type 5
        pkt[13] = 0x11; pkt[14] = 0x22; pkt[15] = 0x33
        val out = dep.pushRtpPacket(pkt, pkt.size)
        assertNotNull(out)
        assertArrayEquals(byteArrayOf(0, 0, 0, 1, 0x65, 0x11, 0x22, 0x33), out)
    }

    @Test
    fun fuaReassemblesAcrossTwoPackets() {
        val dep = RtpH264Depacketizer()
        val p1 = byteArrayOf(
            0x80.toByte(), 96, 0, 10, 0, 0, 0, 0, 0, 0, 0, 1,
            0x7C, 0x85.toByte(), 0xAA.toByte()
        )
        val p2 = byteArrayOf(
            0x80.toByte(), 0xE0.toByte(), 0, 11, 0, 0, 0, 0, 0, 0, 0, 1,
            0x7C, 0x45, 0xBB.toByte()
        )
        assertNull(dep.pushRtpPacket(p1, p1.size))
        val out = dep.pushRtpPacket(p2, p2.size)
        assertNotNull(out)
        assertArrayEquals(byteArrayOf(0, 0, 0, 1, 0x65, 0xAA.toByte(), 0xBB.toByte()), out)
    }
}
