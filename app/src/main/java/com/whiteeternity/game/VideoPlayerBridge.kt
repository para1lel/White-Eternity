package com.whiteeternity.game

import android.graphics.SurfaceTexture

class VideoPlayerBridge {
    private var surfaceTexture: SurfaceTexture? = null

    fun attachExternalTexture(oesTextureId: Int): SurfaceTexture {
        release()
        return SurfaceTexture(oesTextureId).also { surfaceTexture = it }
    }

    fun release() {
        surfaceTexture?.release()
        surfaceTexture = null
    }
}
