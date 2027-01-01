# Keep native JNI entry points and Jetpack GameActivity classes
-keep class com.whiteeternity.game.MainActivity { *; }
-keep class com.whiteeternity.game.LauncherActivity { *; }
-keep class com.whiteeternity.game.AssetLocator { *; }
-keep class com.whiteeternity.game.AssetPackMount { *; }
-keep class com.whiteeternity.game.VideoPlayerBridge { *; }
-keep class com.google.androidgamesdk.** { *; }
-keepclasseswithmembernames class * {
    native <methods>;
}
