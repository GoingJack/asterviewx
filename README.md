<img src="resources/app-mark.png" width="72" align="right" alt="">

# AsterViewX

**简体中文** · [English](README.en.md)

[![最新版本](https://img.shields.io/github/v/release/GoingJack/asterviewx?label=release&color=5262ea)](https://github.com/GoingJack/asterviewx/releases/latest)
[![构建状态](https://github.com/GoingJack/asterviewx/actions/workflows/release.yml/badge.svg)](https://github.com/GoingJack/asterviewx/actions/workflows/release.yml)

AsterViewX 是一款适用于 Windows、macOS 和 Linux 的本地媒体播放器。你可以逐帧查看视频，在多个窗口中对比画面，直接从图片中复制文字，也可以截图标注、录制屏幕。

[下载安装](#下载安装) · [图片文字识别](#图片文字识别) · [常用快捷键](#常用快捷键) · [使用指南](docs/USAGE.md) · [从源码构建](docs/BUILD.md) · [反馈问题](https://github.com/GoingJack/asterviewx/issues)

![AsterViewX 暂停在视频的 01:23，右侧媒体库显示缩略图、时长和收藏状态](docs/images/player-zh.png)

## 下载安装

| 平台 | 下载 | 安装与使用 |
| --- | --- | --- |
| Windows x64 | [ZIP 压缩包][windows] | 完整解压后运行 `asterviewx.exe`。录屏需要 Windows 10 1903 或更高版本。 |
| macOS 13+ · Apple Silicon | [应用包][macos] | 解压后将 `AsterViewX.app` 移入“应用程序”。应用采用本地签名，未经 Apple 公证。首次录屏或使用麦克风时请授予相应权限。 |
| Ubuntu 24.04 · x86_64 | [DEB 安装包][linux] | 在下载目录运行 `sudo apt install ./AsterViewX-linux-amd64.deb`。截图、录屏和全局快捷键请使用 X11 会话。 |

[SHA-256 校验值][checksums] · [查看所有版本](https://github.com/GoingJack/asterviewx/releases)

## 快速上手

- **浏览媒体**　拖入文件或文件夹。单击视频预览，双击播放。可按名称搜索、收藏、分组和断点续播。从媒体库移除条目会保留磁盘上的原文件。
- **对比画面**　按 `Ctrl+N` 将当前视频或图片放进独立窗口。同一文件可以多次打开，分别控制进度或缩放。视频支持逐帧查看、变速、切换音轨和加载外挂字幕。
- **[提取文字](#图片文字识别)**　在图片查看器中点击 **OCR**，或在截图框选后按 `E`。可以直接拖选文字复制，也可以将全文保存为 TXT。
- **截图标注**　悬停预选窗口或控件，单击确认，也可拖动框选。用箭头、文字或马赛克标注，按 `Enter` 保存 PNG 并复制，或按 `Ctrl+T` 将选区贴到屏幕上。
- **录制屏幕**　选择全屏或选区。MP4 支持 30 / 60 fps，最长 30 分钟，可混录系统声音和麦克风。GIF 为 10 fps、无声，最长 3 分钟。

<p>
  <img src="docs/images/annotation-zh.png" width="58%" alt="用截图工具的箭头和矩形标出独立窗口按钮">
  <img src="docs/images/record-zh.png" width="40%" alt="录屏设置中的区域、格式、音源与保存位置">
</p>

## 图片文字识别

在图片查看器按 `Ctrl+T` 打开 **OCR**。例如，要从活动海报里复制集合地点，按 `Ctrl+F` 搜索“市美术馆北门”，在原图和右侧文字中确认匹配后，按 `Ctrl+C` 复制。也可以直接在图上拖选文字，或双击选中整行。

![查看器在活动海报和右侧识别结果中同步高亮“市美术馆北门”](docs/images/ocr-zh.png)

- **只识别一部分**　点击“框选”后拖出区域。长截图会自动分段识别，结果合并在同一面板中。
- **保存全文**　点铅笔校对副本，在校对窗口按 `Ctrl+S` 保存为 UTF-8 文本。无需修改时，直接在识别面板点击“保存 TXT…”。
- **从其他画面提取**　在主窗口或独立图片窗口按 `Ctrl+V` 粘贴图片。也可以右键点击贴图，或在视频的右键菜单中选择“当前视频 → 提取当前帧文字”。

识别在本机完成，图片不会上传。Windows 默认优先使用系统 OCR。系统组件不可用、缺少所选语言或识别失败时，会自动切换到随包提供的 Tesseract，内置简体中文和英文模型。在 **应用设置 → OCR 识别引擎** 中也能指定只用其中一个引擎。面板顶部显示本次实际使用的引擎。

macOS 使用 Apple Vision，Linux 使用 Tesseract 5。详见[识别语言和离线部署](docs/OCR.md#安装与语言)。如果下载的版本还没有双引擎选项，可以[从 `main` 分支构建](docs/BUILD.md)。

## 常用快捷键

| 操作 | Windows / Linux | macOS |
| --- | --- | --- |
| 打开文件 / 搜索媒体库 | `Ctrl+O` / `Ctrl+F` | `⌘O` / `⌘F` |
| 在独立窗口打开 | `Ctrl+N` | `⌘N` |
| 图片文字识别 / 识别剪贴板图片 | `Ctrl+T` / `Ctrl+V` | `⌘T` / `⌘V` |
| OCR 面板内查找 / 复制 / 保存全文 | `Ctrl+F` / `Ctrl+C` / `Ctrl+S` | `⌘F` / `⌘C` / `⌘S` |
| 提取截图选区中的文字 | `E` | `E` |
| 播放 / 暂停 | `Space` | `Space` |
| 上一帧 / 下一帧 | `D` / `F` | `D` / `F` |
| 截图 | `Ctrl+Shift+A` | `⌘⇧A` |
| 打开录屏设置 / 停止并保存 | `Ctrl+Shift+R` | `⌘⇧R` |
| 应用设置 | `Ctrl+,` | `⌘,` |

截图和录屏快捷键默认全局生效，可在**应用设置**中修改。若按键被其他应用拦截，可点击输入框右侧的小键盘检查占用。默认关闭主窗口后应用会留在托盘或菜单栏，选择“退出 AsterViewX”即可完全退出。

**界面语言**　从 v1.1.0 起，可在应用设置中选择“跟随系统”“简体中文”或“English”。点击“保存并重启”立即切换，或点击“保存”在下次启动时生效。

## 开发与反馈

AsterViewX 使用 C++17、Qt、libVLC 和 FFmpeg 构建。参阅[构建与发布](docs/BUILD.md)、[测试记录](TESTING.md)、[开发计划](ROADMAP.md)和[第三方组件说明](docs/THIRD_PARTY.md)。

[提交问题](https://github.com/GoingJack/asterviewx/issues/new)时，请附上应用版本、操作系统、复现步骤和实际结果。分享截图或日志前请遮盖个人信息。

[windows]: https://github.com/GoingJack/asterviewx/releases/latest/download/AsterViewX-windows-x64.zip
[macos]: https://github.com/GoingJack/asterviewx/releases/latest/download/AsterViewX-macos-arm64.zip
[linux]: https://github.com/GoingJack/asterviewx/releases/latest/download/AsterViewX-linux-amd64.deb
[checksums]: https://github.com/GoingJack/asterviewx/releases/latest/download/SHA256SUMS
