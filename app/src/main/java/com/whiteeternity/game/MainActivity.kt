package com.whiteeternity.game

import android.os.Bundle
import android.os.Process
import android.view.WindowManager
import androidx.activity.OnBackPressedCallback
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import com.google.androidgamesdk.GameActivity
import java.io.File

class MainActivity : GameActivity() {
    private lateinit var assetMount: AssetPackMount
    private lateinit var videoBridge: VideoPlayerBridge

    override fun onCreate(savedInstanceState: Bundle?) {
        assetMount = AssetPackMount(this)
        videoBridge =
            VideoPlayerBridge(assetMount) {
                nativeNotifyVideoFrame()
            }

        val savesDir = File(filesDir, "saves").apply { mkdirs() }
        nativeConfigureRuntime(
            savesDir.absolutePath,
            BuildConfig.HCB_ASSET_PATH,
            BuildConfig.SNOW_TABLE_PATH,
            BuildConfig.L10N_TABLE_PATH,
            videoBridge,
        )

        if (!nativeHasMountedPacks()) {
            for (mount in assetMount.openAllMounts()) {
                nativeMountWepkFd(mount.priority, mount.fd, mount.startOffset, mount.length)
            }
        }

        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        applyImmersiveMode()

        onBackPressedDispatcher.addCallback(
            this,
            object : OnBackPressedCallback(true) {
                override fun handleOnBackPressed() {
                    nativeOnBackPressed()
                }
            },
        )
    }

    override fun onPause() {
        videoBridge.pause()
        super.onPause()
    }

    override fun onResume() {
        super.onResume()
        applyImmersiveMode()
        videoBridge.resume()
    }

    override fun onDestroy() {
        videoBridge.release()
        super.onDestroy()
        if (nativeConsumeExitKillFlag()) {
            Process.killProcess(Process.myPid())
        }
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            applyImmersiveMode()
        }
    }

    private fun applyImmersiveMode() {
        WindowCompat.setDecorFitsSystemWindows(window, false)
        val controller = WindowInsetsControllerCompat(window, window.decorView)
        controller.systemBarsBehavior =
            WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        controller.hide(WindowInsetsCompat.Type.systemBars())
    }

    private external fun nativeConfigureRuntime(
        savesDir: String,
        hcbAssetPath: String,
        snowTablePath: String,
        l10nTablePath: String,
        videoBridge: VideoPlayerBridge,
    )

    private external fun nativeHasMountedPacks(): Boolean

    private external fun nativeMountWepkFd(
        priority: Int,
        fd: Int,
        startOffset: Long,
        length: Long,
    ): Boolean

    private external fun nativeNotifyVideoFrame()

    private external fun nativeOnBackPressed()

    private external fun nativeConsumeExitKillFlag(): Boolean

    companion object {
        init {
            System.loadLibrary("white_eternity")
        }
    }
}
