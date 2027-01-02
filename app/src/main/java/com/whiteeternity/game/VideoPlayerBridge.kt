package com.whiteeternity.game

import android.graphics.SurfaceTexture
import android.media.MediaPlayer
import android.opengl.EGL14
import android.os.Handler
import android.os.Looper
import android.util.Log
import android.view.Surface
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger

class VideoPlayerBridge(
    private val assetMount: AssetPackMount,
    private val onFrameReady: () -> Unit,
) {
    private val lock = Any()
    private val mainHandler = Handler(Looper.getMainLooper())
    private var mediaPlayer: MediaPlayer? = null
    private var surfaceTexture: SurfaceTexture? = null
    private var surface: Surface? = null
    private val completed = AtomicBoolean(true)
    private val frameDirty = AtomicBoolean(false)
    private val frameAvailableSeen = AtomicBoolean(false)
    private val renderingStarted = AtomicBoolean(false)
    private val firstFrameReady = AtomicBoolean(false)
    private val movieGeneration = AtomicInteger(0)
    private val frameDirtyGeneration = AtomicInteger(0)
    private var lastFrameTimestamp: Long = 0L
    private var currentAssetName: String = ""
    private var loggedFirstFrame: Boolean = false
    private val transformMatrix = FloatArray(16)
    private var oesTextureId: Int = 0
    private var pausedByLifecycle: Boolean = false

    fun bindExternalTexture(textureId: Int) {
        synchronized(lock) {
            releaseSurfaceLocked()
            oesTextureId = textureId
            if (textureId != 0) {
                val st =
                    SurfaceTexture(textureId).apply {
                        setOnFrameAvailableListener(
                            {
                                frameDirtyGeneration.set(movieGeneration.get())
                                if (!completed.get()) {
                                    frameAvailableSeen.set(true)
                                }
                                frameDirty.set(true)
                                onFrameReady()
                            },
                            mainHandler,
                        )
                    }
                surfaceTexture = st
                surface = Surface(st)
                lastFrameTimestamp = st.timestamp
                mediaPlayer?.setSurface(surface)
            }
        }
    }

    fun openMovie(
        mp4AssetName: String,
        @Suppress("UNUSED_PARAMETER") flags: Int,
    ): Boolean {
        synchronized(lock) {
            stopPlayerLocked()
            val afd = assetMount.openVideoAssetFd(mp4AssetName)
            if (afd == null) {
                Log.i(TAG, "VideoPlayerBridge: $mp4AssetName not present; skipping")
                return false
            }
            return try {
                val mp = MediaPlayer()
                mp.setDataSource(afd.fileDescriptor, afd.startOffset, afd.length)
                afd.close()
                movieGeneration.incrementAndGet()
                firstFrameReady.set(false)
                frameAvailableSeen.set(false)
                renderingStarted.set(false)
                frameDirty.set(false)
                completed.set(false)
                pausedByLifecycle = false
                currentAssetName = mp4AssetName
                loggedFirstFrame = false
                surface?.let { mp.setSurface(it) }
                mp.setOnInfoListener { _, what, _ ->
                    if (what == MediaPlayer.MEDIA_INFO_VIDEO_RENDERING_START && !completed.get()) {
                        renderingStarted.set(true)
                        onFrameReady()
                    }
                    false
                }
                mp.setOnCompletionListener {
                    completed.set(true)
                    Log.i(TAG, "VideoPlayerBridge: completed $mp4AssetName")
                    onFrameReady()
                }
                mp.setOnErrorListener { _, what, extra ->
                    completed.set(true)
                    Log.w(TAG, "VideoPlayerBridge: error $mp4AssetName (what=$what extra=$extra)")
                    onFrameReady()
                    true
                }
                mp.prepare()
                mp.start()
                mediaPlayer = mp
                Log.i(
                    TAG,
                    "VideoPlayerBridge: playing $mp4AssetName (${mp.videoWidth}x${mp.videoHeight}, flags=$flags)",
                )
                true
            } catch (e: Exception) {
                Log.w(TAG, "VideoPlayerBridge: failed to open $mp4AssetName", e)
                try {
                    afd.close()
                } catch (_: Exception) {
                }
                completed.set(true)
                false
            }
        }
    }

    // FVP MovieState(mode) semantics (verified in WhiteEternity.hcb 0x064c87 & 0x064ce0):
    // - mode == 0: ready to present (first video frame decoded, or completed so caller never hangs)
    // - mode != 0 (mode == 1): playback completed
    fun getMovieState(mode: Int): Int =
        if (mode == 0) {
            val ready =
                firstFrameReady.get() ||
                    frameAvailableSeen.get() ||
                    renderingStarted.get() ||
                    completed.get()
            if (ready) 1 else 0
        } else {
            if (completed.get()) 1 else 0
        }

    fun stopMovie() {
        synchronized(lock) {
            stopPlayerLocked()
        }
    }

    fun pause() {
        synchronized(lock) {
            val mp = mediaPlayer
            if (mp != null && mp.isPlaying) {
                mp.pause()
                pausedByLifecycle = true
            }
        }
    }

    fun resume() {
        synchronized(lock) {
            val mp = mediaPlayer
            if (mp != null && pausedByLifecycle && !completed.get()) {
                mp.start()
                pausedByLifecycle = false
            }
        }
    }

    fun hasRenderedFrame(): Boolean = firstFrameReady.get() && !completed.get()

    fun updateTextureOnGlThread(): Boolean {
        val dirty = frameDirty.getAndSet(false)
        synchronized(lock) {
            val st = surfaceTexture ?: return false
            if (completed.get()) {
                if (dirty) {
                    try {
                        st.updateTexImage()
                        lastFrameTimestamp = st.timestamp
                    } catch (_: Exception) {
                    }
                }
                return false
            }
            val prevTs = lastFrameTimestamp
            try {
                st.updateTexImage()
            } catch (e: Exception) {
                Log.w(TAG, "VideoPlayerBridge: updateTexImage failed for $currentAssetName", e)
                return false
            }
            val newTs = st.timestamp
            val tsChanged = newTs != prevTs
            if (!tsChanged && !dirty) {
                return false
            }
            lastFrameTimestamp = newTs
            st.getTransformMatrix(transformMatrix)
            val currentGenMatches = frameDirtyGeneration.get() == movieGeneration.get()
            val fromCurrentMovie =
                (currentGenMatches && (dirty || frameAvailableSeen.get())) ||
                    (tsChanged && (renderingStarted.get() || newTs != 0L))
            if (fromCurrentMovie) {
                firstFrameReady.set(true)
                if (!loggedFirstFrame) {
                    loggedFirstFrame = true
                    Log.i(
                        TAG,
                        "VideoPlayerBridge: first frame rendered for $currentAssetName (ts=$newTs)",
                    )
                }
            }
            return firstFrameReady.get()
        }
    }

    fun getTransformMatrix(): FloatArray = transformMatrix

    fun release() {
        synchronized(lock) {
            stopPlayerLocked()
            releaseSurfaceLocked()
        }
    }

    private fun stopPlayerLocked() {
        movieGeneration.incrementAndGet()
        completed.set(true)
        firstFrameReady.set(false)
        frameAvailableSeen.set(false)
        renderingStarted.set(false)
        frameDirty.set(false)
        pausedByLifecycle = false
        currentAssetName = ""
        loggedFirstFrame = false
        mediaPlayer?.let { mp ->
            try {
                if (mp.isPlaying) {
                    mp.stop()
                }
            } catch (_: Exception) {
            }
            try {
                mp.release()
            } catch (_: Exception) {
            }
        }
        mediaPlayer = null
        // Drain any unacquired buffers left in SurfaceTexture's BufferQueue so the next
        // MediaPlayer connecting to this Surface always receives onFrameAvailable callbacks.
        drainSurfaceTextureLocked()
    }

    private fun drainSurfaceTextureLocked() {
        val st = surfaceTexture ?: return
        if (EGL14.eglGetCurrentContext() == EGL14.EGL_NO_CONTEXT) {
            return
        }
        try {
            var prevTs = st.timestamp
            for (i in 0 until 8) {
                st.updateTexImage()
                val nextTs = st.timestamp
                if (nextTs == prevTs && i > 0) {
                    break
                }
                prevTs = nextTs
            }
            lastFrameTimestamp = prevTs
        } catch (_: Exception) {
        }
    }

    private fun releaseSurfaceLocked() {
        firstFrameReady.set(false)
        frameAvailableSeen.set(false)
        renderingStarted.set(false)
        frameDirty.set(false)
        lastFrameTimestamp = 0L
        surface?.release()
        surface = null
        surfaceTexture?.release()
        surfaceTexture = null
        oesTextureId = 0
    }

    companion object {
        private const val TAG = "WhiteEternity"
    }
}
