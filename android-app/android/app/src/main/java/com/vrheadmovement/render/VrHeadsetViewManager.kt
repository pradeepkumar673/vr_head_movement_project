package com.vrheadmovement.render

import android.opengl.GLSurfaceView
import com.facebook.react.uimanager.SimpleViewManager
import com.facebook.react.uimanager.ThemedReactContext

class VrHeadsetViewManager : SimpleViewManager<GLSurfaceView>() {
    override fun getName(): String = "VrHeadsetView"

    override fun createViewInstance(reactContext: ThemedReactContext): GLSurfaceView {
        return GLSurfaceView(reactContext).apply {
            setEGLContextClientVersion(2)
            setRenderer(DuplicatedMonoRenderer { /* Surface wired to LocalStreamClient decoder */ })
            renderMode = GLSurfaceView.RENDERMODE_CONTINUOUSLY
        }
    }
}
