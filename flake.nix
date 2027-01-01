{
  description = "White Eternity FHD Android port development environment";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixpkgs-unstable";
  };

  outputs =
    { self, nixpkgs }:
    let
      system = "x86_64-linux";
      pkgs = import nixpkgs {
        inherit system;
        config = {
          allowUnfree = true;
          android_sdk.accept_license = true;
        };
      };

      androidBuildToolsVersion = "35.0.0";
      androidNdkVersion = "29.0.14206865";
      androidCmakeVersion = "3.31.6";
      androidPlatformVersion = "35";

      androidComposition = pkgs.androidenv.composeAndroidPackages {
        cmdLineToolsVersion = "latest";
        platformToolsVersion = "37.0.3";
        buildToolsVersions = [
          androidBuildToolsVersion
          "36.0.0"
        ];
        platformVersions = [ androidPlatformVersion ];
        includeEmulator = true;
        emulatorVersion = "latest";
        includeSystemImages = true;
        systemImageTypes = [ "google_apis" ];
        abiVersions = [ "x86_64" ];
        includeNDK = true;
        ndkVersions = [ androidNdkVersion ];
        includeCmake = true;
        cmakeVersions = [ androidCmakeVersion ];
        includeSources = false;
        useGoogleAPIs = false;
        useGoogleTVAddOns = false;
        extraLicenses = [
          "android-googletv-license"
          "android-sdk-arm-dbt-license"
          "android-sdk-license"
          "android-sdk-preview-license"
          "google-gdk-license"
          "intel-android-extra-license"
          "intel-android-sysimage-license"
          "mips-android-sysimage-license"
        ];
      };

      androidSdk = androidComposition.androidsdk;
      androidSdkRoot = "${androidSdk}/libexec/android-sdk";

      pythonEnv = pkgs.python3.withPackages (
        ps: with ps; [
          pillow
        ]
      );
    in
    {
      devShells.${system}.default = pkgs.mkShell {
        name = "white-eternity-android";

        packages = with pkgs; [
          # Java & Android build toolchain
          jdk21
          gradle
          androidSdk
          ktlint

          # Native C++ host & lint/format tools
          clang-tools
          cmake
          ninja
          gtest
          pkg-config
          zlib

          # Media, asset re-encoding & font tools
          ffmpeg
          libwebp
          opus-tools
          pythonEnv
          lxgw-wenkai

          # Utilities & USB diagnostics
          usbutils
          zip
          unzip
          jq
        ];

        JAVA_HOME = "${pkgs.jdk21.home}";
        ANDROID_HOME = androidSdkRoot;
        ANDROID_SDK_ROOT = androidSdkRoot;
        ANDROID_NDK_HOME = "${androidSdkRoot}/ndk/${androidNdkVersion}";
        ANDROID_NDK_ROOT = "${androidSdkRoot}/ndk/${androidNdkVersion}";
        LXGW_WENKAI_FONT_DIR = "${pkgs.lxgw-wenkai}/share/fonts/truetype";

        shellHook = ''
          export ANDROID_AVD_HOME="''${ANDROID_AVD_HOME:-$HOME/.android/avd}"
          export PATH="$ANDROID_HOME/cmdline-tools/latest/bin:$ANDROID_HOME/platform-tools:$ANDROID_HOME/emulator:$ANDROID_HOME/build-tools/${androidBuildToolsVersion}:$PATH"

          # Override Maven-downloaded unpatched aapt2 with NixOS-patched build-tools aapt2
          AAPT2_OVERRIDE="-Dorg.gradle.project.android.aapt2FromMavenOverride=$ANDROID_HOME/build-tools/${androidBuildToolsVersion}/aapt2"
          case "''${GRADLE_OPTS:-}" in
            *android.aapt2FromMavenOverride*) ;;
            *) export GRADLE_OPTS="$AAPT2_OVERRIDE ''${GRADLE_OPTS:-}" ;;
          esac

          # Forward http_proxy/https_proxy into JVM proxy properties for Gradle/wrapper
          PROXY_URL="''${https_proxy:-''${HTTPS_PROXY:-''${http_proxy:-''${HTTP_PROXY:-}}}}"
          if [ -n "$PROXY_URL" ]; then
            PROXY_NO_SCHEME="''${PROXY_URL#http://}"
            PROXY_NO_SCHEME="''${PROXY_NO_SCHEME#https://}"
            PROXY_NO_SCHEME="''${PROXY_NO_SCHEME%%/*}"
            PROXY_HOST="''${PROXY_NO_SCHEME%:*}"
            PROXY_PORT="''${PROXY_NO_SCHEME##*:}"
            if [ -n "$PROXY_HOST" ] && [ -n "$PROXY_PORT" ] && [ "$PROXY_HOST" != "$PROXY_PORT" ]; then
              case "''${GRADLE_OPTS:-}" in
                *-Dhttps.proxyHost=*) ;;
                *) export GRADLE_OPTS="-Dhttp.proxyHost=$PROXY_HOST -Dhttp.proxyPort=$PROXY_PORT -Dhttps.proxyHost=$PROXY_HOST -Dhttps.proxyPort=$PROXY_PORT ''${GRADLE_OPTS:-}" ;;
              esac
            fi
          fi

          # Keep ~/Android/Sdk linked to the NixOS-managed SDK for external tools
          if [ ! -e "$HOME/Android/Sdk" ] || [ -L "$HOME/Android/Sdk" ]; then
            mkdir -p "$HOME/Android"
            ln -sfn "$ANDROID_HOME" "$HOME/Android/Sdk"
          fi
        '';
      };
    };
}
