package com.vrheadmovement.render

import android.view.Surface
import java.util.concurrent.CopyOnWriteArrayList

object HeadsetRenderBridge {
    @Volatile var opticalParams: OpticalParams = OpticalParams()
        private set

    @Volatile var activeSurface: Surface? = null
        private set

    @Volatile var videoWidth: Int = 1920
        private set
    @Volatile var videoHeight: Int = 1080
        private set

    private val surfaceListeners = CopyOnWriteArrayList<(Surface?) -> Unit>()

    fun updateOpticalParams(params: OpticalParams) {
        opticalParams = params
    }

    fun updateVideoSize(width: Int, height: Int) {
        if (width > 0 && height > 0) {
            videoWidth = width
            videoHeight = height
        }
    }

    fun setSurface(surface: Surface?) {
        activeSurface = surface
        for (listener in surfaceListeners) {
            listener(surface)
        }
    }

    fun addSurfaceListener(listener: (Surface?) -> Unit) {
        surfaceListeners.add(listener)
        listener(activeSurface)
    }

    fun removeSurfaceListener(listener: (Surface?) -> Unit) {
        surfaceListeners.remove(listener)
    }
}
