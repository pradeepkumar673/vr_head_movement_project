package com.vrheadmovement.video

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.media.MediaFormat
import android.os.Build
import android.view.Surface

data class DecoderSelection(
    val name: String,
    val isHardware: Boolean
)

class HardwareH264Decoder {
    private var codec: MediaCodec? = null
    var selection: DecoderSelection? = null
        private set
    var decodedFrames: Long = 0
        private set
    @Volatile var lastError: String? = null
        private set

    fun selectBestH264Decoder(): DecoderSelection? {
        val list = MediaCodecList(MediaCodecList.REGULAR_CODECS)
        var swFallback: DecoderSelection? = null
        for (info in list.codecInfos) {
            if (info.isEncoder) continue
            if (!info.supportedTypes.any { it.equals(MediaFormat.MIMETYPE_VIDEO_AVC, ignoreCase = true) }) {
                continue
            }
            val isHw = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                info.isHardwareAccelerated && !info.isSoftwareOnly
            } else {
                !info.name.startsWith("OMX.google.", ignoreCase = true) &&
                    !info.name.startsWith("c2.android.", ignoreCase = true)
            }
            if (isHw) {
                return DecoderSelection(info.name, true)
            } else if (swFallback == null) {
                swFallback = DecoderSelection(info.name, false)
            }
        }
        return swFallback
    }

    fun start(width: Int, height: Int, surface: Surface?): Boolean {
        stop()
        lastError = null
        val chosen = selectBestH264Decoder()
        if (chosen == null) {
            lastError = "No H.264 MediaCodec decoder available on device"
            return false
        }
        selection = chosen
        return try {
            val mc = MediaCodec.createByCodecName(chosen.name)
            val fmt = MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_AVC, width, height)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                fmt.setInteger(MediaFormat.KEY_LOW_LATENCY, 1)
            }
            mc.configure(fmt, surface, null, 0)
            mc.start()
            codec = mc
            true
        } catch (e: Exception) {
            lastError = "MediaCodec start failed: ${e.message}"
            stop()
            false
        }
    }

    fun queueAnnexBNal(nal: ByteArray, ptsUs: Long): Boolean {
        val mc = codec ?: return false
        return try {
            val inIdx = mc.dequeueInputBuffer(5000)
            if (inIdx >= 0) {
                val buf = mc.getInputBuffer(inIdx) ?: return false
                if (nal.size > buf.capacity()) {
                    lastError = "NAL size (${nal.size}) exceeds MediaCodec input buffer (${buf.capacity()})"
                    return false
                }
                buf.clear()
                buf.put(nal)
                mc.queueInputBuffer(inIdx, 0, nal.size, ptsUs, 0)
            }
            val info = MediaCodec.BufferInfo()
            var outIdx = mc.dequeueOutputBuffer(info, 0)
            while (outIdx >= 0) {
                mc.releaseOutputBuffer(outIdx, true)
                decodedFrames++
                outIdx = mc.dequeueOutputBuffer(info, 0)
            }
            true
        } catch (e: Exception) {
            lastError = "MediaCodec decode error: ${e.message}"
            false
        }
    }

    fun stop() {
        try {
            codec?.stop()
        } catch (_: Exception) {
        }
        try {
            codec?.release()
        } catch (_: Exception) {
        }
        codec = null
    }
}
