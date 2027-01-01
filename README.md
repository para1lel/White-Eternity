# 星辰恋曲的白色永恒 FHD Android 移植版 (White Eternity Android Port)

基于自研 **C++20 FVP 引擎**将 FAVORITE 视觉小说《星辰恋曲的白色永恒 FHD Re:Eternity》（**本体**）与《星辰恋曲的白色永恒 FHD Finale -白き星の夢-》（**FD**）完整移植至 Android 平台。

## 特性亮点

- **原生 C++20 FVP 引擎**：完整实现 HCB 字节码虚拟机、148 项 FVP 系统调用、多线程协程、6 模式 Dissolve 淡入淡出/遮罩转场、多帧立绘差分（`PartsSelect` / `PartsMotion`）、雪花粒子与原版字节级兼容的 `save.bin` 存档格式。
- **低功耗高性能渲染**：OpenGL ES 3.0 + SwappyGL 帧率同步 + `ALooper` 事件驱动，静态画面自动进入 **0 FPS LTPO 待机**；支持 **Android 15 / 16 / 17+ 16 KiB ELF 页对齐**。
- **原生低延迟音频与硬解视频**：Oboe AAudio 48 kHz 混音器 + Ogg Opus 解码，完整保留可运行时切换的 4 路音频库（`bgm`/`bgm2`、`voice`/`voice_sv`）；`MediaCodec` 零拷贝硬解影片与过场特效。
- **排版与设置界面中文化**：集成 **霞鹜文楷（LXGW WenKai）** FreeType 渲染（含注音/禁则/外字），本体（125 项）与 FD（139 项）系统设置、确认弹窗、快捷栏、鉴赏与系统菜单全面中文化。
- **本体与 FD 独立共存**：独立包名（`com.whiteeternity.game` / `com.whiteeternity.fd.game`）与独立自适应图标，可同时安装在同一台设备上；采用“主程序 + 双资源伴随包”架构，双版本总包体均 ≤ 4 GiB。

---

## 安装与增量更新（GitHub Releases）

前往本仓库的 [Releases](https://github.com/para1lel/White-Eternity/releases) 下载对应版本的 APK（可对照 `SHA256SUMS.txt` 校验）：

| 版本 | 文件名 | 大小 | 说明 |
| :--- | :--- | ---: | :--- |
| **本体**（合计 3.27 GiB） | `WhiteEternity-Base-v1.0-incremental-app.apk` | 28.9 MiB | 主程序 APK（含引擎、字体、脚本、汉化补丁） |
| | `WhiteEternity-Base-v1.0-full-assets-graphics.apk` | 1.52 GiB | 图像与视频资源伴随包（无代码，仅首次安装） |
| | `WhiteEternity-Base-v1.0-full-assets-audio.apk` | 1.72 GiB | 音频与语音资源伴随包（无代码，仅首次安装） |
| **FD**（合计 2.54 GiB） | `WhiteEternity-FD-v1.0-incremental-app.apk` | 27.8 MiB | 主程序 APK（含引擎、字体、脚本、汉化补丁） |
| | `WhiteEternity-FD-v1.0-full-assets-graphics.apk` | 1.04 GiB | 图像与视频资源伴随包（无代码，仅首次安装） |
| | `WhiteEternity-FD-v1.0-full-assets-audio.apk` | 1.46 GiB | 音频与语音资源伴随包（无代码，仅首次安装） |

### 首次全量安装

按需选择 **本体** 或 **FD**（或两者同时安装），将对应版本的 **全部 3 个 APK** 安装到手机即可（资源伴随包无桌面图标，安装完成后直接启动主程序）：

```bash
adb install WhiteEternity-Base-v1.0-full-assets-graphics.apk
adb install WhiteEternity-Base-v1.0-full-assets-audio.apk
adb install WhiteEternity-Base-v1.0-incremental-app.apk
```

### 后续增量覆盖更新

引擎修复或界面优化发布新版本时，**仅需下载约 28 MiB 的 `*-incremental-app.apk` 直接覆盖安装**，无需重新下载或重装 GB 级资源伴随包，所有游戏存档与已读记录完整保留。

- **小米 / HyperOS 提示**：使用同签名 Release 包直接覆盖安装（或 `adb install -r`）即可保留存档与资源；若通过 USB 安装，请在开发者选项中开启 *USB 调试* 与 *USB 安装*。

### 触控手势

| 操作 | 功能 |
| :--- | :--- |
| 单指点击 | 推进对话 / 立即显示整句 / 确认选项 |
| 双指点击 / 系统返回键 | 打开系统菜单 / 取消 |
| 单指上滑 | 打开历史对话记录（Backlog） |
| 单指下滑 | 隐藏 / 恢复对话框 |
| 单指长按（≥ 0.25s） | 极速快进（松手或遇到选项/未读边界立即停止） |

---

## 从源码构建与资源打包

本项目使用 Nix Flake 锁定完整工具链（Android NDK r29、CMake、Ninja、Python/Pillow、FFmpeg、libwebp、Opus、clang-format/clang-tidy 等）。请在仓库根目录进入 `nix develop` 后执行以下命令：

### 1. 生成中文化补丁与打包游戏资源

请准备您合法拥有的 PC 原版游戏目录（脚本以严格只读方式读取，不会修改源目录）：

```bash
nix develop

# 本体（Base）
python3 tools/l10n/generate_l10n.py --edition base
python3 tools/packer/pack_assets.py --edition base --src /path/to/PC_Base --out build_assets
python3 tools/packer/pack_patch.py  --edition base --src /path/to/PC_Base

# Finale（FD）
python3 tools/l10n/generate_l10n.py --edition fd
python3 tools/packer/pack_assets.py --edition fd --src /path/to/PC_FD --out build_assets_fd
python3 tools/packer/pack_patch.py  --edition fd --src /path/to/PC_FD
```

### 2. 构建 Android APK

Release 签名配置读取自仓库外的 `~/.config/white-eternity/keystore.properties`（或通过 `WE_KEYSTORE_*` 环境变量传入；未配置时自动回退至 Debug 签名）：

```bash
# 仅构建增量主程序 APK（~28 MiB）
./gradlew :app:assembleBaseRelease :app:assembleFdRelease

# 构建全量资源伴随 APK（本体 / FD）
./gradlew --no-parallel :assets-graphics:assembleBaseRelease :assets-audio:assembleBaseRelease
./gradlew --no-parallel :assets-graphics:assembleFdRelease   :assets-audio:assembleFdRelease
```

### 3. 静态检查与单元测试

```bash
# 一键运行 clang-format、宿主机 C++20 GoogleTest、clang-tidy、ktlint 与 Android Lint
./scripts/check.sh
```

---

## 仓库结构

- `native/` — C++20 核心引擎（`we_core` 跨平台静态库 + `libwhite_eternity.so` Android 适配层与单元测试）
- `app/` — 主程序模块（`base` / `fd` 双 Flavor、Kotlin/Compose 启动器与视频桥接、自适应图标、字符映射表）
- `assets-graphics/`、`assets-audio/` — 无代码数据伴随 APK 模块（`hasCode="false"`）
- `tools/` — WEPK v1 资源转码打包工具（`tools/packer/`）与简中 UI 位图生成脚本（`tools/l10n/`）

## 声明

- 本仓库**仅包含**自研引擎源码、构建配置、资源打包/中文化脚本及字符映射表，**不包含任何受版权保护的游戏原始素材（图像、音频、视频、脚本 `.hcb`、字体文件）、已打包 APK 或签名密钥**。
- 原作《アストラエアの白き永遠》及《Finale -白き星の夢-》版权归 FAVORITE 所有，请支持正版。
