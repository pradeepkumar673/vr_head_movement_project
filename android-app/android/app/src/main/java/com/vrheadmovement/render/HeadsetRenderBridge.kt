package com.vrheadmovement.render

import android.view.Surface
import java.util.concurrent.CopyOnWriteArrayList

object HeadsetRenderBridge {
    @Volatile var opticalParams: OpticalParams = OpticalParams()
        private set

    @Volatile var activeSurface: Surface? = null
        private set

    private val surfaceListeners = CopyOnWriteArrayList<(Surface?) -> Unit>()

    fun updateOpticalParams(params: OpticalParams) {
        opticalParams = params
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
