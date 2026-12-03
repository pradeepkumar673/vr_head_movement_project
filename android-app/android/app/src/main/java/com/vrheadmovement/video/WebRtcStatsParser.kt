package com.vrheadmovement.video

import org.webrtc.RTCStatsReport

data class ActiveDecoderStats(
    val decoderImplementation: String? = null,
    val framesDecoded: Long = 0,
    val frameWidth: Int = 0,
    val frameHeight: Int = 0
)

/**
 * Pure parser for WebRTC RTCStatsReport inbound-rtp video metrics.
 * Keeps hardware/software decoder reporting honest based on what WebRTC actually instantiated.
 */
object WebRtcStatsParser {
    fun extractInboundVideoStats(report: RTCStatsReport): ActiveDecoderStats? {
        for (stats in report.statsMap.values) {
            if (stats.type == "inbound-rtp") {
                val members = stats.members
                val kind = (members["kind"] ?: members["mediaType"])?.toString()
                if (kind == "video") {
                    val impl = members["decoderImplementation"]?.toString()?.takeIf { it.isNotBlank() }
                    val decoded = (members["framesDecoded"] as? Number)?.toLong() ?: 0L
                    val w = (members["frameWidth"] as? Number)?.toInt() ?: 0
                    val h = (members["frameHeight"] as? Number)?.toInt() ?: 0
                    return ActiveDecoderStats(impl, decoded, w, h)
                }
            }
        }
        return null
    }

    fun isLikelyHardwareImplementation(implName: String?): Boolean {
        if (implName.isNullOrBlank()) return false
        val low = implName.lowercase()
        if (low.contains("libopenh264") || low.contains("openh264") ||
            low.contains("ffmpeg") || low.contains("sw") ||
            low.contains("c2.android.") || low.contains("omx.google.")) {
            return false
        }
        return low.contains("mediacodec") || low.contains("hardware") ||
            low.contains("omx.") || low.contains("c2.")
    }
}
