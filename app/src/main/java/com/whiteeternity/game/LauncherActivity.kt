package com.whiteeternity.game

import android.content.Intent
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue

class LauncherActivity : ComponentActivity() {
    private lateinit var assetMount: AssetPackMount
    private var statusState by mutableStateOf<AssetMountStatus?>(null)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        assetMount = AssetPackMount(this)

        val current = assetMount.checkStatus()
        if (current.allRequiredReady) {
            launchGameImmediate()
            return
        }

        statusState = current
        setContent {
            MaterialTheme {
                val status = statusState ?: current
                SetupScreen(
                    status = status,
                    onRecheck = { recheckAndLaunchIfReady() },
                    onContinueAnyway = { launchGameImmediate() },
                )
            }
        }
    }

    override fun onResume() {
        super.onResume()
        if (statusState != null) {
            recheckAndLaunchIfReady()
        }
    }

    private fun recheckAndLaunchIfReady() {
        val refreshed = assetMount.checkStatus()
        statusState = refreshed
        if (refreshed.allRequiredReady) {
            launchGameImmediate()
        }
    }

    private fun launchGameImmediate() {
        val intent =
            Intent(this, MainActivity::class.java).apply {
                addFlags(Intent.FLAG_ACTIVITY_NO_ANIMATION)
            }
        startActivity(intent)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            overrideActivityTransition(OVERRIDE_TRANSITION_OPEN, 0, 0)
            overrideActivityTransition(OVERRIDE_TRANSITION_CLOSE, 0, 0)
        } else {
            @Suppress("DEPRECATION")
            overridePendingTransition(0, 0)
        }
        finish()
    }
}
