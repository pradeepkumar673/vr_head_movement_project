package com.vrheadmovement.render

import android.opengl.GLSurfaceView
import com.facebook.react.uimanager.SimpleViewManager
import com.facebook.react.uimanager.ThemedReactContext
import com.facebook.react.uimanager.annotations.ReactProp

class VrHeadsetViewManager : SimpleViewManager<GLSurfaceView>() {
    override fun getName(): String = "VrHeadsetView"

    override fun createViewInstance(reactContext: ThemedReactContext): GLSurfaceView {
        val renderer = DuplicatedMonoRenderer { surface ->
            HeadsetRenderBridge.setSurface(surface)
        }
        return GLSurfaceView(reactContext).apply {
            tag = renderer
            setEGLContextClientVersion(2)
            setRenderer(renderer)
            renderMode = GLSurfaceView.RENDERMODE_CONTINUOUSLY
        }
    }

    override fun onDropViewInstance(view: GLSurfaceView) {
        view.onPause()
        HeadsetRenderBridge.setSurface(null)
        (view.tag as? DuplicatedMonoRenderer)?.release()
        super.onDropViewInstance(view)
    }

    @ReactProp(name = "showTestGrid")
    fun setShowTestGrid(@Suppress("UNUSED_PARAMETER") view: GLSurfaceView, show: Boolean) {
        val cur = HeadsetRenderBridge.opticalParams
        HeadsetRenderBridge.updateOpticalParams(cur.copy(showTestGrid = show))
    }
}
