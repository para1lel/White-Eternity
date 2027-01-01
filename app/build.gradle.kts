import java.util.Properties

plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.android)
    alias(libs.plugins.kotlin.compose)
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

val generatedCommonAssetsDir = layout.buildDirectory.dir("generated/we-assets-common")
val generatedBaseAssetsDir = layout.buildDirectory.dir("generated/we-assets-base")
val generatedFdAssetsDir = layout.buildDirectory.dir("generated/we-assets-fd")

val stageFontAssets by tasks.registering(Sync::class) {
    val lxgwDir = System.getenv("LXGW_WENKAI_FONT_DIR")
    if (!lxgwDir.isNullOrBlank()) {
        val regularFont = file("$lxgwDir/LXGWWenKai-Regular.ttf")
        if (regularFont.exists()) {
            from(regularFont) {
                into("fonts")
                filePermissions {
                    unix("0644")
                }
            }
        }
    }
    into(generatedCommonAssetsDir)
}

val stageBasePatchAssets by tasks.registering(Sync::class) {
    val patchDir = rootProject.file("build_assets/patch")
    if (patchDir.isDirectory) {
        from(patchDir) {
            into("patch")
            filePermissions {
                unix("0644")
            }
        }
    }
    into(generatedBaseAssetsDir)
}

val stageFdPatchAssets by tasks.registering(Sync::class) {
    val patchDir = rootProject.file("build_assets_fd/patch")
    if (patchDir.isDirectory) {
        from(patchDir) {
            into("patch")
            filePermissions {
                unix("0644")
            }
        }
    }
    into(generatedFdAssetsDir)
}

android {
    namespace = "com.whiteeternity.game"
    compileSdk = 35
    ndkVersion = "29.0.14206865"

    flavorDimensions += "edition"

    defaultConfig {
        minSdk = 26
        targetSdk = 35
        versionCode = 1
        versionName = "1.0.0"

        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"

        ndk {
            abiFilters += listOf("arm64-v8a", "x86_64")
        }

        externalNativeBuild {
            cmake {
                arguments +=
                    listOf(
                        "-DANDROID_STL=c++_shared",
                        "-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON",
                        "-DWE_BUILD_TESTS=OFF",
                    )
            }
        }
    }

    productFlavors {
        create("base") {
            dimension = "edition"
            applicationId = "com.whiteeternity.game"
            resValue("string", "app_name", "星辰恋曲的白色永恒")
            manifestPlaceholders["pkgGraphics"] = "com.whiteeternity.assets.graphics"
            manifestPlaceholders["pkgAudio"] = "com.whiteeternity.assets.audio"
            buildConfigField("String", "EDITION_ID", "\"base\"")
            buildConfigField("String", "EDITION_TITLE", "\"星辰恋曲的白色永恒 FHD\"")
            buildConfigField("String", "PKG_GRAPHICS", "\"com.whiteeternity.assets.graphics\"")
            buildConfigField("String", "PKG_AUDIO", "\"com.whiteeternity.assets.audio\"")
            buildConfigField("String", "HCB_ASSET_PATH", "\"patch/WhiteEternity.hcb\"")
            buildConfigField("String", "SNOW_TABLE_PATH", "\"tables/snow_sjis_to_chs.json\"")
            buildConfigField("String", "L10N_TABLE_PATH", "\"tables/l10n_strings.json\"")
        }
        create("fd") {
            dimension = "edition"
            applicationId = "com.whiteeternity.fd.game"
            resValue("string", "app_name", "星辰恋曲的白色永恒 Finale")
            manifestPlaceholders["pkgGraphics"] = "com.whiteeternity.fd.assets.graphics"
            manifestPlaceholders["pkgAudio"] = "com.whiteeternity.fd.assets.audio"
            buildConfigField("String", "EDITION_ID", "\"fd\"")
            buildConfigField("String", "EDITION_TITLE", "\"星辰恋曲的白色永恒 Finale\"")
            buildConfigField("String", "PKG_GRAPHICS", "\"com.whiteeternity.fd.assets.graphics\"")
            buildConfigField("String", "PKG_AUDIO", "\"com.whiteeternity.fd.assets.audio\"")
            buildConfigField("String", "HCB_ASSET_PATH", "\"patch/AstralAirFinale.hcb\"")
            buildConfigField("String", "SNOW_TABLE_PATH", "\"tables/snow_fd_sjis_to_chs.json\"")
            buildConfigField("String", "L10N_TABLE_PATH", "\"tables/l10n_fd_strings.json\"")
        }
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
        debug {
            isMinifyEnabled = false
        }
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            signingConfig =
                signingConfigs.findByName("release") ?: signingConfigs.getByName("debug")
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro",
            )
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_21
        targetCompatibility = JavaVersion.VERSION_21
    }

    kotlinOptions {
        jvmTarget = "21"
    }

    buildFeatures {
        prefab = true
        compose = true
        buildConfig = true
    }

    androidResources {
        noCompress += listOf("pak")
    }

    packaging {
        jniLibs {
            useLegacyPackaging = false
        }
    }

    sourceSets {
        getByName("main") {
            assets.srcDir(generatedCommonAssetsDir)
        }
        getByName("base") {
            assets.srcDir(generatedBaseAssetsDir)
        }
        getByName("fd") {
            assets.srcDir(generatedFdAssetsDir)
        }
    }

    externalNativeBuild {
        cmake {
            path = file("../native/CMakeLists.txt")
            version = "3.31.6"
        }
    }

    lint {
        lintConfig = file("lint.xml")
        abortOnError = true
        checkDependencies = false
    }
}

tasks.named("preBuild").configure {
    dependsOn(stageFontAssets, stageBasePatchAssets, stageFdPatchAssets)
}

dependencies {
    implementation(libs.androidx.core.ktx)
    implementation(libs.androidx.appcompat)
    implementation(libs.androidx.activity.compose)
    implementation(platform(libs.androidx.compose.bom))
    implementation(libs.androidx.compose.ui)
    implementation(libs.androidx.compose.ui.graphics)
    implementation(libs.androidx.compose.material3)
    implementation(libs.androidx.games.activity)
    implementation(libs.androidx.games.frame.pacing)
    implementation(libs.google.oboe)

    testImplementation(libs.junit)
    androidTestImplementation(libs.androidx.junit)
    androidTestImplementation(libs.androidx.espresso.core)
}
