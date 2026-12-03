package com.vrheadmovement.render

import android.graphics.SurfaceTexture
import android.opengl.GLES11Ext
import android.opengl.GLES20
import android.opengl.GLSurfaceView
import android.opengl.Matrix
import android.util.Log
import android.view.Surface
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.FloatBuffer
import java.util.concurrent.atomic.AtomicBoolean
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10

data class OpticalParams(
    val k1: Float = 0.10f,
    val k2: Float = 0.04f,
    val scale: Float = 1.75f,
    val brightness: Float = 1.0f,
    val cropPercent: Float = 0.0f,
    val ipdOffsetPx: Float = 112.0f,
    val showTestGrid: Boolean = false
)

/**
 * OpenGL ES 2.0 renderer presenting the SAME decoded camera texture to both eyes
 * (duplicated mono) with Brown-Conrady radial lens distortion and alignment controls.
 */
class DuplicatedMonoRenderer(
    private val onSurfaceReady: (Surface) -> Unit
) : GLSurfaceView.Renderer {

    private var programId = 0
    private var oesTextureId = 0
    private var surfaceTexture: SurfaceTexture? = null
    private var outputSurface: Surface? = null
    private val frameAvailable = AtomicBoolean(false)

    private var surfaceWidth = 1920
    private var surfaceHeight = 1080
    private var texBufWidth = 1920
    private var texBufHeight = 1080
    private var loggedFirstFrame = false

    // Pre-allocated buffers (zero per-frame allocations)
    private val texMatrix = FloatArray(16).apply { Matrix.setIdentityM(this, 0) }
    private val quadVertices: FloatBuffer = ByteBuffer.allocateDirect(16 * 4)
        .order(ByteOrder.nativeOrder())
        .asFloatBuffer()
        .put(floatArrayOf(
            -1f, -1f, 0f, 0f,
             1f, -1f, 1f, 0f,
            -1f,  1f, 0f, 1f,
             1f,  1f, 1f, 1f
        )).apply { position(0) }

    private var aPosLoc = 0
    private var aUvLoc = 0
    private var uTexLoc = 0
    private var uTexMatrixLoc = 0
    private var uK1Loc = 0
    private var uK2Loc = 0
    private var uScaleLoc = 0
    private var uBrightnessLoc = 0
    private var uCropLoc = 0
    private var uShowGridLoc = 0
    private var uAspectFixLoc = 0

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        release()
        loggedFirstFrame = false
        GLES20.glClearColor(0f, 0f, 0f, 1f)
        programId = buildProgram(VERTEX_SHADER, FRAGMENT_SHADER)
        aPosLoc = GLES20.glGetAttribLocation(programId, "aPos")
        aUvLoc = GLES20.glGetAttribLocation(programId, "aUv")
        uTexLoc = GLES20.glGetUniformLocation(programId, "uTex")
        uTexMatrixLoc = GLES20.glGetUniformLocation(programId, "uTexMatrix")
        uK1Loc = GLES20.glGetUniformLocation(programId, "uK1")
        uK2Loc = GLES20.glGetUniformLocation(programId, "uK2")
        uScaleLoc = GLES20.glGetUniformLocation(programId, "uScale")
        uBrightnessLoc = GLES20.glGetUniformLocation(programId, "uBrightness")
        uCropLoc = GLES20.glGetUniformLocation(programId, "uCrop")
        uShowGridLoc = GLES20.glGetUniformLocation(programId, "uShowGrid")
        uAspectFixLoc = GLES20.glGetUniformLocation(programId, "uAspectFix")

        val tex = IntArray(1)
        GLES20.glGenTextures(1, tex, 0)
        oesTextureId = tex[0]
        GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, oesTextureId)
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR)
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR)
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE)
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE)

        texBufWidth = HeadsetRenderBridge.videoWidth.coerceAtLeast(1280)
        texBufHeight = HeadsetRenderBridge.videoHeight.coerceAtLeast(720)
        surfaceTexture = SurfaceTexture(oesTextureId).apply {
            // Crucial: set non-1x1 BufferQueue size before EglRenderer calls eglCreateWindowSurface()
            setDefaultBufferSize(texBufWidth, texBufHeight)
            setOnFrameAvailableListener { frameAvailable.set(true) }
        }
        Log.i("DuplicatedMono", "Created SurfaceTexture (${texBufWidth}x${texBufHeight}), texId=$oesTextureId")
        outputSurface = Surface(surfaceTexture).also(onSurfaceReady)
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        surfaceWidth = width
        surfaceHeight = height
    }

    override fun onDrawFrame(gl: GL10?) {
        val st = surfaceTexture
        val vw = HeadsetRenderBridge.videoWidth
        val vh = HeadsetRenderBridge.videoHeight
        if (st != null && vw > 0 && vh > 0 && (vw != texBufWidth || vh != texBufHeight)) {
            texBufWidth = vw
            texBufHeight = vh
            st.setDefaultBufferSize(vw, vh)
            Log.i("DuplicatedMono", "Updated SurfaceTexture buffer size to ${vw}x${vh}")
        }
        if (st != null && frameAvailable.compareAndSet(true, false)) {
            st.updateTexImage()
            st.getTransformMatrix(texMatrix)
            if (!loggedFirstFrame) {
                loggedFirstFrame = true
                Log.i("DuplicatedMono", "First video frame updated; texMatrix=${texMatrix.joinToString(",") { "%.2f".format(it) }}")
            }
        }

        GLES20.glDisable(GLES20.GL_SCISSOR_TEST)
        GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT)
        GLES20.glUseProgram(programId)

        val p = HeadsetRenderBridge.opticalParams
        val halfW = (surfaceWidth / 2).coerceAtLeast(240)
        val ipd = p.ipdOffsetPx.toInt()
        // Symmetric eye viewport inside each half-screen so Left and Right eyes match identically around their centers
        val leftCenter = (halfW / 2 + ipd).coerceIn(120, halfW - 120)
        val eyeHalfSpan = minOf(leftCenter, halfW - leftCenter).coerceAtLeast(120)
        val eyeW = eyeHalfSpan * 2
        val leftX = leftCenter - eyeHalfSpan
        val rightX = (surfaceWidth - leftCenter) - eyeHalfSpan

        val eyeAspect = eyeW.toFloat() / surfaceHeight.coerceAtLeast(1).toFloat()
        val videoAspect = texBufWidth.toFloat() / texBufHeight.coerceAtLeast(1).toFloat()
        val aspectFix = (videoAspect / eyeAspect).coerceIn(0.5f, 3.0f)

        GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
        GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, oesTextureId)
        GLES20.glUniform1i(uTexLoc, 0)
        GLES20.glUniformMatrix4fv(uTexMatrixLoc, 1, false, texMatrix, 0)
        GLES20.glUniform1f(uK1Loc, p.k1)
        GLES20.glUniform1f(uK2Loc, p.k2)
        GLES20.glUniform1f(uScaleLoc, p.scale)
        GLES20.glUniform1f(uBrightnessLoc, p.brightness)
        GLES20.glUniform1f(uCropLoc, p.cropPercent / 100f)
        GLES20.glUniform1f(uShowGridLoc, if (p.showTestGrid) 1.0f else 0.0f)
        GLES20.glUniform1f(uAspectFixLoc, aspectFix)

        quadVertices.position(0)
        GLES20.glVertexAttribPointer(aPosLoc, 2, GLES20.GL_FLOAT, false, 16, quadVertices)
        GLES20.glEnableVertexAttribArray(aPosLoc)

        quadVertices.position(2)
        GLES20.glVertexAttribPointer(aUvLoc, 2, GLES20.GL_FLOAT, false, 16, quadVertices)
        GLES20.glEnableVertexAttribArray(aUvLoc)

        // Left eye viewport (duplicated mono, symmetric around left lens center)
        GLES20.glViewport(leftX, 0, eyeW, surfaceHeight)
        GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)

        // Right eye viewport (duplicated mono, symmetric around right lens center)
        GLES20.glViewport(rightX, 0, eyeW, surfaceHeight)
        GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)
    }

    fun release() {
        frameAvailable.set(false)
        outputSurface?.release()
        outputSurface = null
        surfaceTexture?.release()
        surfaceTexture = null
        if (oesTextureId != 0) {
            val tex = intArrayOf(oesTextureId)
            GLES20.glDeleteTextures(1, tex, 0)
            oesTextureId = 0
        }
    }

    private fun buildProgram(vs: String, fs: String): Int {
        val vShader = compileShader(GLES20.GL_VERTEX_SHADER, vs)
        val fShader = compileShader(GLES20.GL_FRAGMENT_SHADER, fs)
        return GLES20.glCreateProgram().also { prog ->
            GLES20.glAttachShader(prog, vShader)
            GLES20.glAttachShader(prog, fShader)
            GLES20.glLinkProgram(prog)
            val linkStatus = IntArray(1)
            GLES20.glGetProgramiv(prog, GLES20.GL_LINK_STATUS, linkStatus, 0)
            if (linkStatus[0] == 0) {
                Log.e("DuplicatedMono", "Program link error: ${GLES20.glGetProgramInfoLog(prog)}")
            }
        }
    }

    private fun compileShader(type: Int, src: String): Int {
        return GLES20.glCreateShader(type).also { s ->
            GLES20.glShaderSource(s, src)
            GLES20.glCompileShader(s)
            val status = IntArray(1)
            GLES20.glGetShaderiv(s, GLES20.GL_COMPILE_STATUS, status, 0)
            if (status[0] == 0) {
                Log.e("DuplicatedMono", "Shader compile error ($type): ${GLES20.glGetShaderInfoLog(s)}")
            }
        }
    }

    companion object {
        private const val VERTEX_SHADER = """
            attribute vec2 aPos;
            attribute vec2 aUv;
            varying vec2 vUv;
            void main() {
                gl_Position = vec4(aPos, 0.0, 1.0);
                vUv = aUv;
            }
        """

        private const val FRAGMENT_SHADER = """
            #extension GL_OES_EGL_image_external : require
            precision highp float;
            varying vec2 vUv;
            uniform samplerExternalOES uTex;
            uniform mat4 uTexMatrix;
            uniform float uK1;
            uniform float uK2;
            uniform float uScale;
            uniform float uBrightness;
            uniform float uCrop;
            uniform float uShowGrid;
            uniform float uAspectFix;

            void main() {
                vec2 centered = (vUv - 0.5) * 2.0 / max(uScale, 0.1);
                float r2 = dot(centered, centered);
                float distort = 1.0 + uK1 * r2 + uK2 * r2 * r2;
                vec2 distorted = centered * distort;
                distorted.y *= uAspectFix;
                vec2 uv = distorted * 0.5 + 0.5;
                uv = uv * (1.0 - 2.0 * uCrop) + uCrop;

                if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
                    gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);
                    return;
                }

                if (uShowGrid > 0.5) {
                    vec2 g = abs(fract(uv * 10.0 - 0.5) - 0.5) / 0.04;
                    float line = 1.0 - min(min(g.x, g.y), 1.0);
                    bool crossH = abs(uv.y - 0.5) < 0.01 && abs(uv.x - 0.5) < 0.08;
                    bool crossV = abs(uv.x - 0.5) < 0.006 && abs(uv.y - 0.5) < 0.14;
                    vec3 base = mix(vec3(0.08, 0.14, 0.24), vec3(0.2, 0.9, 0.5), line);
                    if (crossH || crossV) base = vec3(1.0, 0.92, 0.2);
                    gl_FragColor = vec4(base, 1.0);
                    return;
                }

                vec2 mappedUv = (uTexMatrix * vec4(uv, 0.0, 1.0)).xy;
                vec4 col = texture2D(uTex, mappedUv);
                gl_FragColor = vec4(col.rgb * uBrightness, 1.0);
            }
        """
    }
}
