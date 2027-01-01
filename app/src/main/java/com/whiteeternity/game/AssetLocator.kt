package com.whiteeternity.game

import android.content.Context
import android.content.pm.PackageManager
import android.content.res.AssetFileDescriptor
import android.os.Build

data class MountedAssetFd(
    val fd: Int,
    val startOffset: Long,
    val length: Long,
)

class AssetLocator(
    private val context: Context,
) {
    fun isPackageInstalled(packageName: String): Boolean =
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                context.packageManager.getPackageInfo(
                    packageName,
                    PackageManager.PackageInfoFlags.of(0),
                )
            } else {
                @Suppress("DEPRECATION")
                context.packageManager.getPackageInfo(packageName, 0)
            }
            true
        } catch (_: PackageManager.NameNotFoundException) {
            false
        }

    fun openCompanionAssetFd(
        packageName: String,
        assetPath: String,
    ): MountedAssetFd? =
        try {
            val peerContext = context.createPackageContext(packageName, 0)
            peerContext.assets.openFd(assetPath).use { afd ->
                detachAssetFd(afd)
            }
        } catch (_: Exception) {
            null
        }

    fun openLocalAssetFd(assetPath: String): MountedAssetFd? =
        try {
            context.assets.openFd(assetPath).use { afd ->
                detachAssetFd(afd)
            }
        } catch (_: Exception) {
            null
        }

    private fun detachAssetFd(afd: AssetFileDescriptor): MountedAssetFd =
        MountedAssetFd(
            fd = afd.parcelFileDescriptor.detachFd(),
            startOffset = afd.startOffset,
            length = afd.length,
        )

    companion object {
        const val PKG_GRAPHICS = "com.whiteeternity.assets.graphics"
        const val PKG_AUDIO = "com.whiteeternity.assets.audio"
    }
}
