import java.util.Properties

plugins {
    alias(libs.plugins.android.application)
}

val keystoreProps =
    Properties().apply {
        val candidates =
            listOf(
                file(
                    "${System.getProperty("user.home")}/.config/white-eternity/keystore.properties",
                ),
                rootProject.file("keystore.properties"),
            )
        candidates.firstOrNull { it.exists() }?.inputStream()?.use { load(it) }
    }

android {
    namespace = "com.whiteeternity.assets.graphics"
    compileSdk = 35

    defaultConfig {
        applicationId = "com.whiteeternity.assets.graphics"
        minSdk = 26
        targetSdk = 35
        versionCode = 1
        versionName = "1.0.0"
    }

    signingConfigs {
        val storePath = keystoreProps.getProperty("storeFile") ?: System.getenv("WE_KEYSTORE_PATH")
        if (!storePath.isNullOrBlank() && file(storePath).exists()) {
            create("release") {
                storeFile = file(storePath)
                storePassword =
                    keystoreProps.getProperty("storePassword")
                        ?: System.getenv("WE_KEYSTORE_PASSWORD")
                keyAlias = keystoreProps.getProperty("keyAlias") ?: System.getenv("WE_KEY_ALIAS")
                keyPassword =
                    keystoreProps.getProperty("keyPassword") ?: System.getenv("WE_KEY_PASSWORD")
                enableV1Signing = false
                enableV2Signing = true
                enableV3Signing = true
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig =
                signingConfigs.findByName("release") ?: signingConfigs.getByName("debug")
        }
    }

    androidResources {
        noCompress += listOf("pak", "mp4")
    }

    packaging {
        jniLibs {
            useLegacyPackaging = false
        }
    }

    sourceSets {
        getByName("main") {
            val stagedDir = rootProject.file("build_assets/graphics")
            if (stagedDir.isDirectory) {
                assets.srcDir(stagedDir)
            }
        }
    }
}
