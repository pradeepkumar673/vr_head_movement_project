package com.vrheadmovement

import com.vrheadmovement.tracking.GyroIntegrator
import com.vrheadmovement.tracking.OrientationProcessor
import com.vrheadmovement.tracking.TrackingConfig
import com.vrheadmovement.video.RtpH264Depacketizer
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class SensorAndTransportTest {
    @Test
    fun gyroIntegratorComputesDegreesAndRejectsStale() {
        val gyro = GyroIntegrator()
        val first = gyro.integrate(0f, 0f, 0f, 1_000_000_000L)
        assertNotNull(first)
        // Stale / non-monotonic timestamp rejected
        assertNull(gyro.integrate(1f, 1f, 1f, 1_000_000_000L))
        assertNull(gyro.integrate(1f, 1f, 1f, 900_000_000L))

        // 0.1s at pi/2 rad/s on Y (yaw) -> 9.0 degrees
        val radPerSec = (Math.PI / 2.0).toFloat()
        val next = gyro.integrate(0f, radPerSec, 0f, 1_100_000_000L)!!
        assertEquals(9.0f, next[0], 0.05f)
    }

    @Test
    fun orientationProcessorHandlesModesInvertDeadzoneClampAndRecenter() {
        val proc = OrientationProcessor()
        val cfg = TrackingConfig(
            directMode = false,
            yawSensitivity = 2.0f,
            pitchSensitivity = 1.5f,
            deadZoneDeg = 1.0f,
            smoothingAlpha = 0.0f,
            invertPitch = true
        )
        proc.recenter(0f, 0f, 0f)
        val out = proc.process(11f, 11f, 0f, 10_000_000L, cfg, 10_000_000L)
        // (11 - 1 deadzone) * 2.0 = 20.0; -(11 - 1) * 1.5 = -15.0
        assertEquals(20.0f, out.yawDeg, 0.01f)
        assertEquals(-15.0f, out.pitchDeg, 0.01f)

        // Recenter returns to 0
        proc.recenter(11f, 11f, 0f)
        val recentered = proc.process(11f, 11f, 0f, 20_000_000L, cfg, 20_000_000L)
        assertEquals(0.0f, recentered.yawDeg, 0.01f)
        assertEquals(0.0f, recentered.pitchDeg, 0.01f)
    }

    @Test
    fun depacketizerHandlesMalformedAndSequenceGaps() {
        val dep = RtpH264Depacketizer()
        // Short malformed packet ignored
        assertNull(dep.pushRtpPacket(ByteArray(8), 8))
        // Orphan FU-A continuation without start bit ignored
        val orphanFu = byteArrayOf(0x80.toByte(), 96, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0x7C, 0x45, 0x22)
        assertNull(dep.pushRtpPacket(orphanFu, orphanFu.size))

        // Valid SPS single NAL (type 7)
        val spsPkt = byteArrayOf(0x80.toByte(), 96, 0, 5, 0, 0, 0, 0, 0, 0, 0, 1, 0x67, 0x42, 0x00, 0x1F)
        val out = dep.pushRtpPacket(spsPkt, spsPkt.size)
        assertNotNull(out)
        assertArrayEquals(byteArrayOf(0, 0, 0, 1, 0x67, 0x42, 0x00, 0x1F), out)
        assertTrue(dep.droppedPackets > 0)
    }
}
