package com.vrheadmovement

import com.vrheadmovement.tracking.OrientationProcessor
import com.vrheadmovement.tracking.TrackingConfig
import com.vrheadmovement.usb.UsbTrackingServer
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.CRC32

class UsbTrackingProtocolTest {

    @Test
    fun encodeTrackingPacketMatches36ByteWireContractAndCrc32() {
        val pkt = UsbTrackingServer.encodeTrackingPacket(
            sequence = 0x1_0000_002AL,
            timestampUs = 123_456_789L,
            yawDeg = -18.5f,
            pitchDeg = 9.25f,
            rollDeg = 1.5f,
            calibrated = true,
            recenter = true
        )
        assertEquals(36, pkt.size)

        val buf = ByteBuffer.wrap(pkt).order(ByteOrder.LITTLE_ENDIAN)
        assertEquals(0x56525431, buf.getInt(0))
        assertEquals(1.toShort(), buf.getShort(4))
        assertEquals(3.toShort(), buf.getShort(6))
        assertEquals(42, buf.getInt(8))
        assertEquals(123_456_789L, buf.getLong(12))
        assertEquals(-18.5f, buf.getFloat(20), 0.0001f)
        assertEquals(9.25f, buf.getFloat(24), 0.0001f)
        assertEquals(1.5f, buf.getFloat(28), 0.0001f)

        val expectedCrc = CRC32().apply { update(pkt, 0, 32) }.value.toInt()
        assertEquals(expectedCrc, buf.getInt(32))
    }

    @Test
    fun orientationProcessorAppliesSmoothingWraparoundAndRecenterFlag() {
        val proc = OrientationProcessor()
        val cfg = TrackingConfig(
            directMode = true,
            deadZoneDeg = 0.0f,
            smoothingAlpha = 0.5f
        )
        proc.recenter(175f, 0f, 0f)
        // Crossing +-180 wraparound: 175 -> -175 is +10 degrees delta
        val s1 = proc.process(-175f, 0f, 0f, 1_000_000L, cfg, 1_000_000L)
        assertTrue(s1.recenter)
        assertEquals(5.0f, s1.yawDeg, 0.01f) // smoothed from 0 toward +10 with alpha=0.5

        val s2 = proc.process(-175f, 0f, 0f, 2_000_000L, cfg, 2_000_000L)
        assertFalse(s2.recenter)
        assertEquals(7.5f, s2.yawDeg, 0.01f)
    }
}
