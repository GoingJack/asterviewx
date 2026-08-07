# AsterViewX

独立的 Qt/libVLC 媒体工具，提供视频播放、图片查看、录屏和截图能力。

## 功能

- libVLC 解封装、解码和音频播放
- 两种视频输出：VLC 原生窗口、I420 回调 + `QOpenGLWidget`
- GPU Shader 完成 BT.709 YUV → RGB
- 播放、暂停、停止、进度跳转
- 上一帧、下一帧
- 0～100 音量、静音恢复
- 可折叠媒体列表：视频播放列表与图片查看列表可切换，支持添加文件/文件夹、拖放导入、拖拽排序、删除和清空
- 顺序播放、单曲循环、列表循环和随机播放，上一个/下一个视频
- 自动续播、播放位置与播放列表持久化
- 视频帧截图到剪贴板、视频帧截图另存为
- 桌面区域截图：拖选、调整选区后自动保存 PNG 并复制到剪贴板
- 内嵌图片查看器：支持 JPG、PNG、GIF、WebP、TIFF、HEIC/HEIF（取决于 Qt 图像插件），多图切换、缩放、拖拽、旋转、复制和另存为
- 复制视频文件、视频另存为、系统播放器打开
- 拖放打开、命令行打开、全屏和全屏控制栏自动隐藏
- 保持视频宽高比
- libVLC 状态、错误、首帧和进度通知
- Windows、macOS、Linux 平台窗口绑定
- macOS 与 Windows 选区录屏为 H.264 MP4；完成后自动加入播放列表与 Recordings 分组

不包含下载进度等依赖外部消息业务的界面状态。

## 依赖

- CMake 3.21+
- C++17 编译器
- Qt 6（推荐）或 Qt 5.12+
- libVLC 3.x SDK，必须同时具备头文件、动态库和 `plugins` 目录

## macOS 构建

先安装 Qt 和 VLC，或者通过 `QT_PREFIX`、`VLC_ROOT` 指定现有 SDK：

```bash
cmake -S . -B build \
  -DCMAKE_PREFIX_PATH="$QT_PREFIX" \
  -DVLC_ROOT="$VLC_ROOT" \
  -DCMAKE_BUILD_TYPE=Release

cmake --build build -j
./build/asterviewx /path/to/video.mp4
```

生成可复制到其他 Mac 运行的独立 App Bundle：

```bash
QT_PREFIX=/path/to/qt \
VLC_ROOT=/path/to/vlc-sdk \
FFMPEG_ROOT=/path/to/ffmpeg-sdk \
./scripts/package-macos.sh
```

产物位于 `dist/AsterViewX.app`。脚本会打包 Qt、VLC、FFmpeg 运行库与 VLC
插件，重写动态库路径并执行本地 ad-hoc 签名。正式分发时可额外设置
`CODESIGN_IDENTITY="Developer ID Application: ..."`。

AV1 预览需要 FFmpeg 带有 dav1d 解码器。macOS 可以用项目脚本构建一个
不依赖 Homebrew 运行库的 SDK：

```bash
FFMPEG_PREFIX=/path/to/ffmpeg-7.1.1-dav1d-macos-arm64 \
./scripts/build-ffmpeg-macos.sh
```

脚本构建 FFmpeg 7.1.1 与 dav1d 1.5.4；dav1d 会静态链接进 FFmpeg 的
动态库，因此打包应用时不需要额外携带 `libdav1d.dylib`。

`VLC_ROOT` 需要采用以下任一布局：

```text
VLC_ROOT/
├── include/libvlc.h
└── lib/
    ├── libvlc.dylib
    └── plugins/
```

或者兼容的多架构 SDK 布局：

```text
VLC_ROOT/
├── include/
└── lib/
    ├── macOS-arm64/
    └── macOS-x64/
```

构建时发现的插件目录会写入程序默认配置；也可以在运行前手动设置：

```bash
export VLC_PLUGIN_PATH=/path/to/vlc/plugins
```

## Windows/Linux

Windows 可以将 `VLC_ROOT` 指向 VLC SDK 或 VLC 安装目录。Linux 推荐安装发行版的
`libvlc-dev`/`vlc-devel`，然后直接运行 CMake；也可以显式传入 `VLC_ROOT`。
Windows 录屏需要 Windows 10 1903（build 18362）或更新版本，以及对应版本的
Windows SDK（含 C++/WinRT 头文件）。

## 录屏

点击控制栏红色录制按钮后，会先打开录制初始化窗口：可选择区域/全屏录制，
并通过右上角设置按钮配置鼠标指针、隐藏播放器、3 秒倒计时和 30/60 fps。确认后
进入透明选区遮罩；拖拽后可在右下角工具栏开始、取消或停止录制。录制文件保存到
系统“影片/AsterViewX Recordings”目录（不可用时保存到用户主目录），并会自动加入
播放列表；Videos 面板的 Recordings 分组会按最新优先展示这些文件。

macOS 使用 `ScreenCaptureKit` 采集屏幕，并由 `AVAssetWriter` 使用系统 H.264
编码器写入 MP4；Windows 使用 Windows Graphics Capture（Windows 10 1903+）采集，
并由 Media Foundation 写入 H.264 MP4。GIF 录制复用相同的屏幕采集流程，使用项目
内置的 FFmpeg GIF 编码器以 10 fps 写入 `.gif` 文件，并自动归入 Images 的
Screenshots 分组。首次使用时需要在系统设置中授予该应用“屏幕录制”权限。系统音频暂未实现；旧项目的 WASAPI + FFmpeg 音频混流
依赖并未引入这个独立工程。

## 桌面截图

在视频区域右键选择“Take screenshot”，或按 `Ctrl + Shift + A`。播放器会暂时隐藏，
随后显示与录屏共用的选区遮罩；拖选后可调整区域，确认后会自动保存 PNG 到系统
“图片/AsterViewX Screenshots”目录并复制到剪贴板。Images 面板的 Screenshots 分组会
按最新优先显示这些文件。macOS 首次使用同样需要授予“屏幕录制”权限。

## 快捷键

| 快捷键 | 功能 |
|---|---|
| Space | 播放/暂停 |
| D / F | 上一帧/下一帧 |
| ← / → | 上一个/下一个视频 |
| F10 | 静音/恢复 |
| F11 / F12 | 减小/增大音量 |
| Esc | 退出全屏 |
| Ctrl + Shift + A | 桌面区域截图 |

## 代码结构

- `VideoEngine`：libVLC 生命周期、播放控制、事件和 I420 帧池
- `YuvOpenGLWidget`：Y/U/V 纹理上传、Shader 转换和宽高比适配
- `PlaylistModel` / `PlaylistPanel`：播放列表数据、排序和侧边栏 UI
- `MainWindow`：播放器 UI、播放流程、快捷键和文件操作
