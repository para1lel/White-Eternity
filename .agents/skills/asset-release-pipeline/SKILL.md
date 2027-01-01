---
name: asset-release-pipeline
description: WEPK v1 pack format, <= 4 GiB transcoding profiles, 2-Companion-APK + Incremental-APK release & Xiaomi overwrite workflow.
---

# Asset & Release Pipeline

## 1. `WEPK` v1 Pack Format (`native/include/we/wepk.h`)
- **`WepkHeader` (exact 64 B, LE, `alignas(16)`):** `magic="WEPK"`, `version=1`, `domain_id` (`1=GRAPH,2=BGM,3=VOICE,4=SE,5=PATCH`), `entry_count`, `flags=0`, `index_offset=64`, `names_offset`, `names_size`, `data_offset` (64B aligned), `content_hash[16]`.
- **`WepkEntry` (exact 40 B):** sorted ascending by `(name_hash64 = XXH3_64bits(canonical_key), canonical_key)` for O(log N) binary search with exact key verification. Preserves `nvsg_type`, `width`, `height`, `offset_x`, `offset_y`, `frame_count`, `flags`.
- **`WepkCodec::kWebPMultiFrame` (`type=2`):** NEVER stack vertically (exceeds WebP 16,383 px & `GL_MAX_TEXTURE_SIZE`). Store `WepkFrameSlice[frame_count]` (8 B each) followed by `frame_count` standalone WebP blobs.
- **3-Layer VFS priority:**
  - `0`: `/Android/data/com.whiteeternity.game/files/override/` (dev hot-reload)
  - `1`: `:app` `assets/patch/patch.pak` (uncompressed via `noCompress += ["pak"]`; localized Chinese UI overrides & asset hotfixes)
  - `2`: Companion APKs mounted zero-copy via `<queries>` + `createPackageContext(pkg, 0).assets.openFd(...)` (with external `files/paks/` & SAF fallback).

## 2. Transcoding Profiles & Hard Budget Guardrails
- **Graphics (`:assets-graphics`, `<= 1.88 GiB` / `< 2.00 GB`):**
  - `graph.bin` + 5 loose `graph/startmoji_t1..t5` → `cwebp -lossless -z 6 -exact` (types 0/1/2); Zstd-19 raw `R8` (types 3/4) → `paks/graph_ui.pak`
  - `graph_bg` & 4K `graph_sd`/`graph_vis{,2,3}` → `cwebp -q 92 -m 5 -sharp_yuv` (full native resolution) → `paks/graph_bg.pak`, `paks/graph_cg.pak`
  - `graph_bs` → `cwebp -q 92 -m 5 -sharp_yuv -alpha_q 100 -alpha_method 1` (per-frame `type=2`) → `paks/graph_bs.pak`
  - `movie/01,02.wmv` & `meffect/001.wmv` → H.264 High@L4.1 `yuv420p` `-crf 20 -preset slow -movflags +faststart` (+ AAC 192k for 01/02) → `video/*.mp4`
- **Audio (`:assets-audio`, `<= 1.88 GiB` / `< 2.00 GB`):**
  - `bgm` + `bgm2` → Ogg Opus 96k stereo `-vbr on -application audio` (auto-step to 88k if audio APK > `1.85 GiB`) → `paks/audio_bgm.pak`
  - `voice` + `voice_sv` → Ogg Opus 40k mono **`-application audio`** (NEVER `voip`) → `paks/audio_voice.pak`
  - `se`, `se_env`, `se_sys` → Ogg Opus 96k stereo → `paks/audio_se.pak`
- **Combined total (all 3 APKs):** target `~3.51 GiB`, hard fail `> 3.90 GiB`.

## 3. Releases v1.0 Full + Incremental Overwrite (`覆盖安装`)
- Sign all 3 APKs with the **same persistent Release Keystore** (`keystore.properties` or `WE_KEYSTORE_*` env vars), **v2 + v3 signing only** (`v1=false`), never `sharedUserId`.
- **`v1.0.0` Full Release (3 APKs, all `< 2.0 GB`):**
  1. `WhiteEternity-v1.0.0.apk` (`:app`, ~30 MiB)
  2. `WhiteEternity-Assets-Graphics-v1.0.apk` (`:assets-graphics`, ~1.62 GiB)
  3. `WhiteEternity-Assets-Audio-v1.0.apk` (`:assets-audio`, ~1.86 GiB)
- **`v1.x.y` Incremental Updates:** publish **ONLY `WhiteEternity-v1.x.y.apk` (~30 MiB)**. One-tap Xiaomi overwrite install updates code/HCB/font/localized UI `patch.pak` in ~2s while Companion Asset APKs and `/files/saves/` stay untouched.
