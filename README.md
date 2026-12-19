<div align="center">
  <img src="media/openttd.256.png" width="140" height="140" alt="OpenTTD logo">
  <h1>OpenTTD Android</h1>
  <p><b>Play OpenTTD 15.3 on Android — touch-first controls, physical mouse support, and multiplayer with official desktop servers.</b></p>

  [![Android build](https://github.com/Kenny2022enroll/OpenTTD-Android/actions/workflows/android-build.yml/badge.svg?branch=main)](https://github.com/Kenny2022enroll/OpenTTD-Android/actions/workflows/android-build.yml)
  [![Stable release](https://img.shields.io/github/v/release/Kenny2022enroll/OpenTTD-Android?label=stable&color=brightgreen)](https://github.com/Kenny2022enroll/OpenTTD-Android/releases/latest)
  [![Nightly](https://img.shields.io/badge/nightly-daily-blue?logo=github)](https://github.com/Kenny2022enroll/OpenTTD-Android/releases/tag/nightly)
  [![License: GPL v2](https://img.shields.io/badge/license-GPLv2-blue.svg)](COPYING.md)
  [![Android 7.0+](https://img.shields.io/badge/Android-7.0%2B-3DDC84?logo=android&logoColor=white)](#requirements)
  [![ABI](https://img.shields.io/badge/ABI-arm64--v8a%20%7C%20x86__64-6f42c1)](#requirements)
  [![Stars](https://img.shields.io/github/stars/Kenny2022enroll/OpenTTD-Android?style=social)](https://github.com/Kenny2022enroll/OpenTTD-Android/stargazers)
</div>

---

**English** | [简体中文](#简体中文)

An **unofficial Android port of [OpenTTD](https://www.openttd.org/) 15.3** — the open-source transport simulation game based on *Transport Tycoon Deluxe*. It is a full OpenTTD build for Android, not a clone or a web wrapper: build railways, roads, airports and harbours, run companies and join multiplayer games with desktop players.

> This project is not affiliated with or endorsed by the OpenTTD team. Please report Android-port issues in [this repository's Issues](https://github.com/Kenny2022enroll/OpenTTD-Android/issues), not upstream.

## Download

| Channel | Build from | Updated | Download |
| --- | --- | --- | --- |
| **Stable** (recommended) | `main` | Weekly, Mondays 04:00 UTC | [Latest stable release](https://github.com/Kenny2022enroll/OpenTTD-Android/releases/latest) |
| **Nightly** (newest features) | `android-15.3` | Daily, 03:00 UTC | [Nightly release](https://github.com/Kenny2022enroll/OpenTTD-Android/releases/tag/nightly) |
| **CI artifacts** | every push | on every build | [GitHub Actions](https://github.com/Kenny2022enroll/OpenTTD-Android/actions/workflows/android-build.yml) |

Each release contains an APK and `SHA256SUMS.txt` for verification. Tagged releases (`v*`) are also built by the same Android workflow.

### Requirements

- **Android 7.0+** (API 24; targetSdk 36)
- **arm64-v8a** (modern phones/tablets) or **x86_64** (emulators) — both ABIs are included in the APK
- About 41 MB of storage
- APK is **debug-signed** and distributed directly; install it by enabling "Install unknown apps" for your browser/file manager

## Features

- **Real OpenTTD 15.3** — full gameplay, NewGRF/add-on support and savegame compatibility from the OpenTTD codebase
- **Official-server multiplayer** — reports client revision `15.3` and can join OpenTTD 15.3 servers on macOS, Linux and Windows; supports lzma-compressed network maps
- **Ready to play** — bundles the free OpenGFX graphics and OpenTTD UI fonts; no manual base-set copy needed
- **Touch-first controls** — designed for phones and tablets (see the gesture table below)
- **Physical mouse support** — USB/Bluetooth mouse works with native SDL mouse behaviour; automatically switches between touch and mouse on connect/disconnect
- **Two Android ABIs** — arm64-v8a and x86_64 packaged in one APK
- **GitHub Actions builds** — reproducible release workflow with pinned SDL2/FreeType/liblzma versions

## Touch controls

| Gesture | Action |
| --- | --- |
| Single-finger tap | Left click (menus, buttons and the map) |
| Touch a widget | Sends mouse-button-down immediately; hold scrollbar arrows to repeat and drag sliders/scrollbars |
| Single-finger drag on the map | Disabled by design — prevents accidental map panning |
| Two-finger drag | Pan the map (synthesised right-button drag) |
| Two-finger pinch | Zoom the map in/out |
| Third finger | Cancels the current multi-touch gesture; no stray click is produced |
| Long press on the map (> 700 ms) | Released without generating a click |
| Two-finger tap | Does not generate a right click |
| USB / Bluetooth mouse | Original SDL mouse handling; touch-to-mouse synthesis is disabled while a mouse is active |

When a physical mouse is connected, Android's touch-to-mouse event synthesis is turned off and the original SDL mouse path is used. Disconnecting the mouse returns to touch gesture mode and clears any held buttons. If Android does not report the device immediately, the first real mouse event also switches modes.

## Multiplayer

- OpenTTD checks the game revision before joining. This port deliberately reports **15.3** so it matches official 15.3 desktop servers.
- Use the in-game server list or connect directly to `host:port`.
- On a fresh data directory the default player name is `Android Player` unless you set one.
- Servers may compress maps with lzma; the Android build includes liblzma so those maps load correctly.

## Compatibility and limitations

- **Experimental, debug-signed port** — not published on Google Play; expect occasional rough edges.
- **Version 15.3 focused** — joining servers or loading content that requires a different revision is not supported.
- **Graphics only out of the box** — OpenGFX graphics and fonts are bundled. Sound/music packs (OpenSFX/OpenMSX or original TTD data) are not included.
- **32-bit ARM is not built** — only arm64-v8a and x86_64 are packaged.
- **Mouse hot-plug** depends on Android reporting the input device; most USB/Bluetooth mice work, and the first real mouse event acts as a fallback.
- Uninstalling the app removes its private data directory; back up saves if you switch between debug builds with different signing keys.

## Build from source

GitHub Actions is the primary and recommended build path: see [`.github/workflows/android-build.yml`](.github/workflows/android-build.yml). A local build is optional.

Prerequisites used by CI:

- JDK 17
- Android SDK platform 36, build-tools 36.0.0, NDK `28.2.13676358`
- SDL2 `release-2.32.10`
- FreeType, liblzma (versions pinned in the workflow)

```bash
ANDROID_HOME=/path/to/android-sdk \
JAVA_HOME=/path/to/jdk-17 \
SDL2_SOURCE_DIR=/path/to/SDL \
FREETYPE_SOURCE_DIR=/path/to/freetype \
LIBLZMA_SOURCE_DIR=/path/to/xz \
OPENTTD_ANDROID_ABI=both \
./android/build-apk.sh
```

The APK is written to `android/app/build/outputs/apk/debug/app-debug.apk`. The build script defaults to revision override `15.3` so the client can join official 15.3 servers.

## 简体中文

**OpenTTD Android** 是开源交通模拟游戏 **OpenTTD 15.3** 的非官方 Android 移植版，完整支持修铁路、公路、机场和港口，可建设公司并与桌面端玩家联机。

### 下载安装

| 版本 | 来源分支 | 更新频率 | 下载 |
| --- | --- | --- | --- |
| **稳定版（推荐）** | `main` | 每周一 04:00 UTC | [最新稳定版](https://github.com/Kenny2022enroll/OpenTTD-Android/releases/latest) |
| **每日构建** | `android-15.3` | 每天 03:00 UTC | [nightly 版本](https://github.com/Kenny2022enroll/OpenTTD-Android/releases/tag/nightly) |
| **CI 临时产物** | 每次推送 | 保留 14 天 | [GitHub Actions](https://github.com/Kenny2022enroll/OpenTTD-Android/actions/workflows/android-build.yml) |

- 支持 **Android 7.0+**，同时包含 **arm64-v8a** 和 **x86_64** 两种架构。
- 安装包为 debug 签名，首次安装需允许"安装未知应用"。
- 已内置 OpenGFX 图形和字体，开箱即可运行；不包含 OpenSFX/OpenMSX 音效音乐包。

### 操作方式

- **单指轻点**：左键点击（菜单、按钮、地图）。
- **控件按住/拖动**：手指按下立即发送左键，可长按滚动条箭头、拖动滑块。
- **双指拖动**：平移地图。
- **双指捏合**：缩放地图。
- **三指加入**：取消当前手势，不会产生误点击。
- **地图长按超过 700 ms**：抬起时不触发点击。
- **单指拖动地图**：有意禁用，避免误操作。
- **实体鼠标**：接入 USB/蓝牙鼠标后自动切换为 SDL 原版鼠标操作，断开后恢复触控；双指轻点不会生成右键。

### 联机与构建

- 客户端版本号固定报告为 **15.3**，可加入官方 OpenTTD 15.3 桌面服务器；支持 lzma 压缩的联机地图。
- 项目使用 GitHub Actions 自动构建和发布，无需本地编译；如需本地构建，可运行 [`android/build-apk.sh`](android/build-apk.sh)。
- 使用的源码版本基于 OpenTTD 15.3，遵循 GPL v2 许可。

### 问题反馈

Android 移植相关问题请在本仓库的 [Issues](https://github.com/Kenny2022enroll/OpenTTD-Android/issues) 反馈，并附上设备型号、Android 版本和复现步骤。上游 OpenTTD 团队不负责本移植版的问题。

## Credits and license

OpenTTD is licensed under the **GNU General Public License v2.0**; see [COPYING.md](COPYING.md), [CREDITS.md](CREDITS.md) and [the upstream OpenTTD repository](https://github.com/OpenTTD/OpenTTD). Bundled OpenGFX graphics are also distributed under the GPL. Third-party components (SDL2, FreeType, liblzma and others) retain their own licenses.

*Transport Tycoon Deluxe* and related trademarks belong to their respective owners. This is an unofficial, community-made port.
