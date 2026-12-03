package com.vrheadmovement

import com.facebook.react.soloader.OpenSourceMergedSoMapping
import com.vrheadmovement.video.SurfaceLifecycleGuard
import com.vrheadmovement.video.WebRtcStatsParser
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.webrtc.RTCStats
import org.webrtc.RTCStatsReport

class ViewerAndDecoderStatusTest {

    @Test
    fun webRtcStatsParserExtractsActiveVideoDecoderStats() {
        val inboundAudio = RTCStats(
            1000L,
            "inbound-rtp",
            "audio-1",
            mapOf("kind" to "audio", "framesDecoded" to 999L)
        )
        val inboundVideo = RTCStats(
            2000L,
            "inbound-rtp",
            "video-1",
            mapOf(
                "kind" to "video",
                "decoderImplementation" to "MediaCodec (c2.qti.avc.decoder)",
                "framesDecoded" to 142L,
                "frameWidth" to 1280,
                "frameHeight" to 720
            )
        )
        val report = RTCStatsReport(2000L, mapOf("a1" to inboundAudio, "v1" to inboundVideo))

        val parsed = WebRtcStatsParser.extractInboundVideoStats(report)
        assertNotNull(parsed)
        assertEquals("MediaCodec (c2.qti.avc.decoder)", parsed!!.decoderImplementation)
        assertEquals(142L, parsed.framesDecoded)
        assertEquals(1280, parsed.frameWidth)
        assertEquals(720, parsed.frameHeight)
        assertTrue(WebRtcStatsParser.isLikelyHardwareImplementation(parsed.decoderImplementation))
    }

    @Test
    fun webRtcStatsParserDistinguishesSoftwareFromHardwareDecoders() {
        assertFalse(WebRtcStatsParser.isLikelyHardwareImplementation(null))
        assertFalse(WebRtcStatsParser.isLikelyHardwareImplementation(""))
        assertFalse(WebRtcStatsParser.isLikelyHardwareImplementation("libopenh264"))
        assertFalse(WebRtcStatsParser.isLikelyHardwareImplementation("FFmpeg"))
        assertFalse(WebRtcStatsParser.isLikelyHardwareImplementation("c2.android.avc.decoder"))
        assertFalse(WebRtcStatsParser.isLikelyHardwareImplementation("OMX.google.h264.decoder"))

        assertTrue(WebRtcStatsParser.isLikelyHardwareImplementation("MediaCodec"))
        assertTrue(WebRtcStatsParser.isLikelyHardwareImplementation("c2.qti.avc.decoder"))
        assertTrue(WebRtcStatsParser.isLikelyHardwareImplementation("OMX.Exynos.avc.dec"))
    }

    @Test
    fun surfaceLifecycleGuardPreventsAttachAfterStopAndReleasesOrderly() {
        val events = mutableListOf<String>()
        val guard = SurfaceLifecycleGuard<String> { it != "invalid" }

        // Ignored before renderer ready
        guard.attachOrUpdate("surface-0", { events.add("release") }, { events.add("attach:$it") })
        assertNull(guard.currentSurface())
        assertTrue(events.isEmpty())

        guard.onRendererReady()
        guard.attachOrUpdate("invalid", { events.add("release") }, { events.add("attach:$it") })
        assertNull(guard.currentSurface())

        guard.attachOrUpdate("surface-1", { events.add("release") }, { events.add("attach:$it") })
        assertEquals("surface-1", guard.currentSurface())

        // Identical surface does not detach/reattach
        guard.attachOrUpdate("surface-1", { events.add("release") }, { events.add("attach:$it") })
        // Replacing surface releases previous first
        guard.attachOrUpdate("surface-2", { events.add("release") }, { events.add("attach:$it") })
        assertEquals("surface-2", guard.currentSurface())

        guard.onRendererStopping { events.add("release") }
        assertNull(guard.currentSurface())

        // Attaching after stop is ignored
        guard.attachOrUpdate("surface-3", { events.add("release") }, { events.add("attach:$it") })
        assertNull(guard.currentSurface())

        assertEquals(
            listOf("attach:surface-1", "release", "attach:surface-2", "release"),
            events
        )
    }

    @Test
    fun openSourceMergedSoMappingResolvesHermesExecutorToHermesTooling() {
        assertEquals("hermestooling", OpenSourceMergedSoMapping.mapLibName("hermes_executor"))
        assertEquals("hermestooling", OpenSourceMergedSoMapping.mapLibName("hermesinstancejni"))
        assertEquals("reactnative", OpenSourceMergedSoMapping.mapLibName("reactnativejni"))
    }

    @Test
    fun parseRemoteOpticsJsonParsesAndClampsPcControls() {
        assertNull(WebRtcStatsParser.parseRemoteOpticsJson("{}"))
        val parsed = WebRtcStatsParser.parseRemoteOpticsJson(
            """{"version":4,"ipdOffsetPx":136,"scale":1.95,"k1":0.14,"k2":0.06,"brightness":1.15,"cropPercent":5,"showTestGrid":true,"recenterSeq":2}"""
        )
        assertNotNull(parsed)
        assertEquals(4L, parsed!!.version)
        assertEquals(136, parsed.ipdOffsetPx)
        assertEquals(1.95f, parsed.scale, 0.001f)
        assertEquals(0.14f, parsed.k1, 0.001f)
        assertEquals(0.06f, parsed.k2, 0.001f)
        assertEquals(1.15f, parsed.brightness, 0.001f)
        assertEquals(5, parsed.cropPercent)
        assertTrue(parsed.showTestGrid)
        assertEquals(2L, parsed.recenterSeq)
    }
}
