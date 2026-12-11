package com.vrheadmovement

import android.hardware.SensorManager
import android.view.Surface
import com.vrheadmovement.tracking.GyroIntegrator
import com.vrheadmovement.tracking.HeadSensorTracker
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

    @Test
    fun headsetAxisRemapMatchesDisplayOrientation() {
        assertEquals(
            SensorManager.AXIS_Y to SensorManager.AXIS_MINUS_Z,
            HeadSensorTracker.headsetAxesForDisplayRotation(Surface.ROTATION_270)
        )
        assertEquals(
            SensorManager.AXIS_MINUS_Y to SensorManager.AXIS_MINUS_Z,
            HeadSensorTracker.headsetAxesForDisplayRotation(Surface.ROTATION_90)
        )
        assertEquals(
            SensorManager.AXIS_X to SensorManager.AXIS_MINUS_Z,
            HeadSensorTracker.headsetAxesForDisplayRotation(Surface.ROTATION_0)
        )
        assertEquals(
            SensorManager.AXIS_MINUS_X to SensorManager.AXIS_MINUS_Z,
            HeadSensorTracker.headsetAxesForDisplayRotation(Surface.ROTATION_180)
        )
    }

    @Test
    fun relativeHeadsetAnglesAvoidUprightGimbalLock() {
        // Upright phone in REVERSE_LANDSCAPE (USB-C left, facing North):
        // X_dev = Down (0, 0, -1), Y_dev = East (1, 0, 0), Z_dev = South (0, -1, 0)
        val neutralUpright = floatArrayOf(
            0f,  1f,  0f,
            0f,  0f, -1f,
           -1f,  0f,  0f
        )

        // 1. Neutral == (0, 0, 0)
        val zero = HeadSensorTracker.extractRelativeHeadsetAngles(
            neutralUpright, neutralUpright, Surface.ROTATION_270
        )
        assertEquals(0f, zero[0], 0.01f)
        assertEquals(0f, zero[1], 0.01f)
        assertEquals(0f, zero[2], 0.01f)

        // 2. Pitch UP 30 deg: X_dev tilts forward (0, +0.5, -0.866025), Y_dev = East, Z_dev = (0, -0.866025, -0.5)
        val c30 = 0.8660254f
        val s30 = 0.5f
        val pitchUp30 = floatArrayOf(
            0f,  1f,   0f,
            s30, 0f, -c30,
           -c30, 0f, -s30
        )
        val upOut = HeadSensorTracker.extractRelativeHeadsetAngles(
            neutralUpright, pitchUp30, Surface.ROTATION_270
        )
        assertEquals(0f, upOut[0], 0.05f)
        assertEquals(30f, upOut[1], 0.05f)
        assertEquals(0f, upOut[2], 0.05f)

        // 3. Yaw RIGHT 30 deg around world Up: X_dev = Down, Y_dev = (c30, -s30, 0), Z_dev = (-s30, -c30, 0)
        val yawRight30 = floatArrayOf(
            0f,  c30, -s30,
            0f, -s30, -c30,
           -1f,  0f,   0f
        )
        val rightOut = HeadSensorTracker.extractRelativeHeadsetAngles(
            neutralUpright, yawRight30, Surface.ROTATION_270
        )
        assertEquals(30f, rightOut[0], 0.05f)
        assertEquals(0f, rightOut[1], 0.05f)
        assertEquals(0f, rightOut[2], 0.05f)
    }
}
