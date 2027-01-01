# AGENTS.md — White Eternity FHD Android Port

## Hard Rules
- **Source game directories** `/home/dwchen/下载/White-Eternity/本体` (Base) and `/home/dwchen/下载/White-Eternity/FD` (Finale FD) are **STRICTLY READ-ONLY**. Never modify them, and NEVER commit any game assets (`*.bin`, `*.pak`, `*.hcb`, `*.mp4`, `*.wmv`, `*.ttf`, `*.apk`, `build_assets/`, `build_assets_fd/`, `*.keystore`) to Git.
- Always run build/test/lint commands inside `nix develop` (from repo root). Do **not** assume `/lib64/ld-linux-x86-64.so.2` (`nix-ld` is absent on this NixOS host; `flake.nix` injects `android.aapt2FromMavenOverride` via `GRADLE_OPTS`).

## Repository Modules
- `native/` — Dual-target C++20 engine:
  - `we_core` (platform-agnostic static lib; compiles & tests on Linux x86_64 host with zero Android deps).
  - `white_eternity` (`libwhite_eternity.so`, Android NDK r29 `29.0.14206865`, CMake `3.31.6`, Prefab `game-activity` + `games-frame-pacing` + `oboe`, 16 KiB ELF alignment).
  - `native/include/we/` — Shared contracts (`types.h`, `wepk.h`, `vfs.h`, `engine_api.h`).
- `app/` — Main/Incremental APK (`base`: `com.whiteeternity.game`, `fd`: `com.whiteeternity.fd.game`, ~30 MiB). Holds C++20 `.so`, Kotlin/Compose UI, edition JSON tables, build-staged `LXGWWenKai-Regular.ttf`, edition `.hcb`, and uncompressed `patch/patch.pak`.
- `assets-graphics/` — Companion data-only APK (`base`: `com.whiteeternity.assets.graphics`, `fd`: `com.whiteeternity.fd.assets.graphics`, `hasCode="false"`, `<= 1.88 GiB`).
- `assets-audio/` — Companion data-only APK (`base`: `com.whiteeternity.assets.audio`, `fd`: `com.whiteeternity.fd.assets.audio`, `hasCode="false"`, `<= 1.88 GiB`).
- `tools/` — Asset packer (`tools/packer/`) & Chinese UI localization generator (`tools/l10n/`).

## Build, Test & Static Check Commands (inside `nix develop`)
```bash
# 1. Full static check + host GoogleTest + Android lint
./scripts/check.sh

# 2. Fast host C++20 build & GoogleTest (<2s)
cmake -S native -B build-host -G Ninja -DCMAKE_BUILD_TYPE=Debug -DWE_BUILD_TESTS=ON
cmake --build build-host && ctest --test-dir build-host --output-on-failure

# 3. Format C++ / check Kotlin formatting
clang-format -i $(find native/include native/src native/tests -name '*.h' -o -name '*.cpp')
./gradlew ktlintCheck

# 4. Build Android APKs by edition flavor (`base` or `fd`, v2+v3 signed Release)
./gradlew :app:assembleBaseRelease :app:assembleFdRelease
./gradlew --no-parallel :assets-graphics:assembleBaseRelease :assets-audio:assembleBaseRelease
./gradlew --no-parallel :assets-graphics:assembleFdRelease :assets-audio:assembleFdRelease
```

## Release Signing & Overwrite Updates
- Persistent Release Keystore lives **outside** Git at `~/.config/white-eternity/release.keystore` + `keystore.properties` (`chmod 600`; Gradle falls back to `WE_KEYSTORE_*` env vars or debug signing).
- Verify signatures & 16 KiB alignment before publishing: `apksigner verify --verbose <apk>` (v2+v3 only, `v1=false`). Never rotate the keystore so Xiaomi `覆盖安装` preserves assets and saves.

## Critical Engine & Packaging Invariants
- **Encoding split:** Asset keys (`GraphLoad`/`PartsLoad`/`AudioLoad`/`SoundLoad`/`Movie`/`GaijiLoad`) MUST stay raw CP932 with CP932-safe ASCII case-folding (`Cp932CaseFold`). Display text (`TextPrint`) decodes `CP932 → ui_strings_zh.json override → snow_sjis_to_chs.json (1,136 entries) → UTF-32` for LXGW WenKai.
- **VM opcode `0x1f`:** `BITTEST(val, bit_idx)` (`((val >> bit_idx) & 1) != 0`), NOT bitwise AND.
- **Globals split:** `G[0..1866]` volatile; `G[1867..3926]` non-volatile (persisted in byte-exact `1,065,347 B` `save.bin`).
- **All 4 audio bins are runtime-switchable:** `bgm`/`bgm2` (`G[3919]`) and `voice`/`voice_sv` (`G[3539 + char_id*6]`); preserve all four.
- **Incremental release rule:** Never exceed `1.88 GiB` (`< 2.00 GB`) per Companion Asset APK or `4.0 GiB` combined. Future updates ship ONLY `app` APK (`com.whiteeternity.game`) signed with the same v2+v3 Release Keystore so Xiaomi MIUI/HyperOS `覆盖安装` preserves assets and saves.

## Emulator & Xiaomi ADB Testing
- AVD `white_eternity_api35` (API 35, x86_64, 1080×2400, 4 GiB RAM, 12 GiB `/data`):
  ```bash
  emulator -avd white_eternity_api35 -no-window -no-audio -no-boot-anim -gpu swiftshader_indirect -no-snapshot -accel on &
  adb wait-for-device
  # ... adb install / instrumented tests ...
  adb emu kill
  ```
- Physical Xiaomi USB / Wireless ADB: systemd `70-uaccess.rules` already grants USB ADB access (no NixOS udev edit needed). Enable *USB debugging*, *Install via USB*, and *USB debugging (Security settings)* on phone; for Wireless ADB (`adb pair <ip>:<pair_port> <code> && adb connect <ip>:<port>`), ensure Wi-Fi has no AP client isolation (e.g. phone hotspot or home router).

## Project Skills (`.agents/skills/`)
- `fvp-engine` — HCB opcodes, syscalls, CP932/snow remap, NVSG & `save.bin` exact layout.
- `android-cpp-perf` — GLES 3.0 + SwappyGL + `ALooper` LTPO idle + Oboe + 16 KiB alignment + NixOS Gradle notes.
- `asset-release-pipeline` — WEPK v1 binary layout, transcoding budgets, Companion APK + incremental release workflow.
