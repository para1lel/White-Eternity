package com.whiteeternity.game

import android.content.Context
import android.content.res.AssetFileDescriptor
import android.os.ParcelFileDescriptor
import java.io.File

data class AssetMountStatus(
    val graphicsApkInstalled: Boolean,
    val audioApkInstalled: Boolean,
    val externalGraphicsReady: Boolean,
    val externalAudioReady: Boolean,
    val patchPakPresent: Boolean,
    val externalPaksPath: String,
) {
    val graphicsReady: Boolean get() = graphicsApkInstalled || externalGraphicsReady
    val audioReady: Boolean get() = audioApkInstalled || externalAudioReady
    val allRequiredReady: Boolean get() = graphicsReady && audioReady
}

data class MountedPakEntry(
    val priority: Int,
    val label: String,
    val fd: Int,
    val startOffset: Long,
    val length: Long,
)

class AssetPackMount(
    private val context: Context,
) {
    private val locator = AssetLocator(context)

    fun externalOverrideDir(): File = File(context.getExternalFilesDir(null), "override")

    fun externalPaksDir(): File = File(context.getExternalFilesDir(null), "paks")

    fun checkStatus(): AssetMountStatus {
        val gfxApk = locator.isPackageInstalled(AssetLocator.PKG_GRAPHICS)
        val audApk = locator.isPackageInstalled(AssetLocator.PKG_AUDIO)
        val extDir = externalPaksDir()
        val extGfx = GRAPHICS_PAKS.all { File(extDir, it).isFile }
        val extAud = AUDIO_PAKS.all { File(extDir, it).isFile }
        val hasPatch =
            try {
                context.assets.openFd(PATCH_PAK_ASSET).use { true }
            } catch (_: Exception) {
                false
            }
        return AssetMountStatus(
            graphicsApkInstalled = gfxApk,
            audioApkInstalled = audApk,
            externalGraphicsReady = extGfx,
            externalAudioReady = extAud,
            patchPakPresent = hasPatch,
            externalPaksPath = extDir.absolutePath,
        )
    }

    // Collects all available WEPK archives in exact VFS priority order:
    // 0: external override/*.pak
    // 1: :app assets/patch/patch.pak (localized Chinese UI overrides)
    // 2: Companion APKs (assets-graphics & assets-audio), falling back to external files/paks/*.pak
    fun openAllMounts(): List<MountedPakEntry> {
        val mounts = mutableListOf<MountedPakEntry>()

        // Priority 0: External override/*.pak
        val overrideDir = externalOverrideDir()
        if (overrideDir.isDirectory) {
            overrideDir
                .listFiles { f -> f.isFile && f.name.endsWith(".pak") }
                ?.sortedBy { it.name }
                ?.forEach { file ->
                    openFileFd(file)?.let { afd ->
                        mounts.add(
                            MountedPakEntry(
                                priority = 0,
                                label = "override/${file.name}",
                                fd = afd.fd,
                                startOffset = afd.startOffset,
                                length = afd.length,
                            ),
                        )
                    }
                }
        }

        // Priority 1: Main APK built-in Layer-1 patch.pak
        locator.openLocalAssetFd(PATCH_PAK_ASSET)?.let { afd ->
            mounts.add(
                MountedPakEntry(
                    priority = 1,
                    label = PATCH_PAK_ASSET,
                    fd = afd.fd,
                    startOffset = afd.startOffset,
                    length = afd.length,
                ),
            )
        }

        // Priority 2: Companion graphics APK -> fallback to external files/paks/
        for (pak in GRAPHICS_PAKS) {
            val mounted =
                locator.openCompanionAssetFd(AssetLocator.PKG_GRAPHICS, pak)
                    ?: openFileFd(File(externalPaksDir(), pak))
            if (mounted != null) {
                mounts.add(
                    MountedPakEntry(
                        priority = 2,
                        label = "graphics/$pak",
                        fd = mounted.fd,
                        startOffset = mounted.startOffset,
                        length = mounted.length,
                    ),
                )
            }
        }

        // Priority 2: Companion audio APK -> fallback to external files/paks/
        for (pak in AUDIO_PAKS) {
            val mounted =
                locator.openCompanionAssetFd(AssetLocator.PKG_AUDIO, pak)
                    ?: openFileFd(File(externalPaksDir(), pak))
            if (mounted != null) {
                mounts.add(
                    MountedPakEntry(
                        priority = 2,
                        label = "audio/$pak",
                        fd = mounted.fd,
                        startOffset = mounted.startOffset,
                        length = mounted.length,
                    ),
                )
            }
        }

        return mounts
    }

    // Opens a zero-copy AssetFileDescriptor for companion MP4 videos (or external fallback).
    fun openVideoAssetFd(mp4AssetName: String): AssetFileDescriptor? {
        try {
            val peer = context.createPackageContext(AssetLocator.PKG_GRAPHICS, 0)
            return peer.assets.openFd(mp4AssetName)
        } catch (_: Exception) {
            // Fall through to external paks directory
        }
        val extFile = File(externalPaksDir(), mp4AssetName)
        if (extFile.isFile) {
            return try {
                val pfd = ParcelFileDescriptor.open(extFile, ParcelFileDescriptor.MODE_READ_ONLY)
                AssetFileDescriptor(pfd, 0L, extFile.length())
            } catch (_: Exception) {
                null
            }
        }
        return null
    }

    private fun openFileFd(file: File): MountedAssetFd? {
        if (!file.isFile) {
            return null
        }
        return try {
            val pfd = ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY)
            MountedAssetFd(
                fd = pfd.detachFd(),
                startOffset = 0L,
                length = file.length(),
            )
        } catch (_: Exception) {
            null
        }
    }

    companion object {
        const val PATCH_PAK_ASSET = "patch/patch.pak"
        val GRAPHICS_PAKS =
            listOf(
                "graphics_ui.pak",
                "graphics_bg.pak",
                "graphics_bs.pak",
                "graphics_cg.pak",
            )
        val AUDIO_PAKS =
            listOf(
                "audio_bgm.pak",
                "audio_voice.pak",
                "audio_se.pak",
            )
    }
}
