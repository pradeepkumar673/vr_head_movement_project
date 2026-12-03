package com.vrheadmovement.video

import org.webrtc.RTCStatsReport

data class ActiveDecoderStats(
    val decoderImplementation: String? = null,
    val framesDecoded: Long = 0,
    val frameWidth: Int = 0,
    val frameHeight: Int = 0
)

data class RemoteOpticsUpdate(
    val version: Long,
    val ipdOffsetPx: Int,
    val scale: Float,
    val k1: Float,
    val k2: Float,
    val brightness: Float,
    val cropPercent: Int,
    val showTestGrid: Boolean,
    val recenterSeq: Long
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

    private fun extractNumber(json: String, key: String): Double? {
        val m = Regex(""""$key"\s*:\s*(-?\d+(?:\.\d+)?)""").find(json) ?: return null
        return m.groupValues[1].toDoubleOrNull()
    }

    private fun extractBoolean(json: String, key: String): Boolean? {
        val m = Regex(""""$key"\s*:\s*(true|false)""").find(json) ?: return null
        return m.groupValues[1] == "true"
    }

    fun parseRemoteOpticsJson(json: String): RemoteOpticsUpdate? {
        val version = extractNumber(json, "version")?.toLong() ?: return null
        return RemoteOpticsUpdate(
            version = version,
            ipdOffsetPx = (extractNumber(json, "ipdOffsetPx")?.toInt() ?: 112).coerceIn(-120, 240),
            scale = (extractNumber(json, "scale")?.toFloat() ?: 1.75f).coerceIn(0.5f, 2.5f),
            k1 = (extractNumber(json, "k1")?.toFloat() ?: 0.10f).coerceIn(0f, 0.8f),
            k2 = (extractNumber(json, "k2")?.toFloat() ?: 0.04f).coerceIn(0f, 0.8f),
            brightness = (extractNumber(json, "brightness")?.toFloat() ?: 1.0f).coerceIn(0.4f, 1.5f),
            cropPercent = (extractNumber(json, "cropPercent")?.toInt() ?: 0).coerceIn(0, 20),
            showTestGrid = extractBoolean(json, "showTestGrid") ?: false,
            recenterSeq = extractNumber(json, "recenterSeq")?.toLong() ?: 0L
        )
    }
}
