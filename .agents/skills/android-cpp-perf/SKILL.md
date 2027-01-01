---
name: android-cpp-perf
description: Performance, low-power rendering, audio, 16 KiB alignment, and NixOS build rules for the White Eternity Android C++20 engine.
---

# Android C++20 Performance & Build Rules

## 1. NixOS Build Caveats (Critical)
- `nix-ld` is NOT enabled on this host. Always run Gradle/CMake inside `nix develop`.
- `flake.nix` injects `-Dorg.gradle.project.android.aapt2FromMavenOverride=$ANDROID_HOME/build-tools/35.0.0/aapt2` via `GRADLE_OPTS` so AGP never runs unpatched Maven `aapt2`.
- Keep `native/CMakeLists.txt` dual-target: `we_core` must have **zero** Android/JNI/GLES/Oboe headers so host `ctest` runs in `<2s`.
- Always pass `-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON` and `-Wl,-z,max-page-size=16384` + `packaging.jniLibs.useLegacyPackaging = false` for Android 15 / Xiaomi 15 16 KiB page-size compliance.

## 2. OpenGL ES 3.0 + Demand-Driven Power Loop
- Render all primitives (`0..4095`) to a virtual `1920×1080` `GL_RGBA8` FBO (with a second snapshot FBO for `Dissolve` and `160×90` save thumbnails), then blit once preserving 16:9 inside 20:9 Xiaomi screens (OLED pure-black default sidebars).
- Premultiply alpha on texture upload: `blend=0` uses `glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA)`; `blend=1` uses `glBlendFunc(GL_ONE, GL_ONE)`.
- **5 GLSL ES 3.00 shaders:** `sprite_quad`, `dissolve_rule` (`GL_R8`), `text_glyph` (`GL_R8`), `video_oes` (`GL_OES_EGL_image_external_essl3`), `present_blit`. Render snow particles via `glDrawArraysInstanced`.
- **Zero-burn idle loop:**
  - When `ACTIVE_ANIMATING` (motion, dissolve, typewriter, snow, video frame): draw + `SwappyGL_swap()` (default 60 Hz cap; title video redraws only on `onFrameAvailable` ~30 Hz).
  - When `IDLE_STATIC`: **skip render & skip `eglSwapBuffers()`**, sleep in `ALooper_pollOnce(next_wakeup_ms)` so Xiaomi LTPO OLED drops to 1–10 Hz. Wake immediately via `ALooper_wake()` on touch/Kotlin/video events.
- Texture LRU VRAM cap: `256 MiB` (`160 MiB` on `<= 4 GiB` RAM), trim on `onTrimMemory`. Decode `type=2` multi-frame WebP per-frame on demand (`WepkFrameSlice`) on 2 worker threads.

## 3. Oboe Audio Engine (Real-Time Safe)
- Open Oboe at `48000 Hz`, `Float`, stereo, `PerformanceMode::LowLatency` (matches Opus native rate — zero OS resampling).
- **Audio callback thread:** zero locks, zero allocations, zero I/O. Pull from lock-free SPSC ring buffers (`16,384` frames/stream) with per-sample gain ramps (master × category × channel × fade) to prevent pops.
- Decode `OggOpus` from `mmap`'d `.pak` on a dedicated decode thread via `libopusfile`; loop gaplessly (`op_pcm_seek(of, 0)` in same fill cycle). Cache short SE (`<2.5s`, e.g. `se_sys`) as decoded PCM (16 MiB LRU).
- Pause/resume cleanly on `onPause`/`onResume`, `AudioFocus`, and `ACTION_AUDIO_BECOMING_NOISY`.

## 4. Dynamic Page-Size `mmap`
- Never assume 4096-byte pages for `AssetFileDescriptor.startOffset`: always align `mmap()` offset down with `sysconf(_SC_PAGESIZE)` (`4096` or `16384`) as implemented in `WepkArchive::MountFromFd`.
