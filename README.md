<img src="resources/app-mark.png" width="72" align="right" alt="">

# AsterViewX

跨平台桌面媒体播放器，集本地视频播放、图片浏览、截图标注和录屏于一体。基于 C++17、Qt、libVLC 和 FFmpeg 构建。

[下载最新版本](https://github.com/GoingJack/asterviewx/releases/latest) · [使用指南](docs/USAGE.md) · [构建与发布](docs/BUILD.md) · [测试记录](TESTING.md) · [开发计划](ROADMAP.md)

## 主要功能

- **播放与浏览**　支持逐帧定位、倍速播放、音轨与字幕切换，可在多个独立窗口中对比视频或图片。
- **媒体库**　拖入文件或文件夹即可导入，支持搜索、收藏、分组和断点续播。
- **截图**　自动识别窗口和控件，也可手动框选。支持标注、马赛克、取色和置顶贴图。
- **录屏**　录制全屏或选区，导出 MP4 或 GIF。MP4 支持系统声音与麦克风混音。

## 安装

从 [Releases](https://github.com/GoingJack/asterviewx/releases) 下载对应平台的文件。

| 平台 | 安装方式 |
| --- | --- |
| Windows x64 | 解压 [AsterViewX-windows-x64.zip](https://github.com/GoingJack/asterviewx/releases/latest/download/AsterViewX-windows-x64.zip)，保留完整目录，运行 `asterviewx.exe`。 |
| macOS 13+ · Apple Silicon | 解压 [AsterViewX-macos-arm64.zip](https://github.com/GoingJack/asterviewx/releases/latest/download/AsterViewX-macos-arm64.zip)，将 `AsterViewX.app` 移入“应用程序”。当前版本仅本地签名，未经 Apple 公证。 |
| Ubuntu 24.04 · x86_64 | 下载 [DEB 包](https://github.com/GoingJack/asterviewx/releases/latest/download/AsterViewX-linux-amd64.deb)，执行 `sudo apt install ./AsterViewX-linux-amd64.deb`。截图、录屏和全局快捷键请使用 X11 会话。 |

## 快速上手

将视频或图片拖入窗口，按 `Ctrl+N` 在独立窗口打开。播放时按 `Space` 暂停或继续，按 `D` / `F` 查看上一帧或下一帧。

默认全局快捷键为 `Ctrl+Shift+A` 截图、`Ctrl+Shift+R` 打开录屏设置或停止录制。可在应用设置中修改，macOS 以菜单显示为准。
