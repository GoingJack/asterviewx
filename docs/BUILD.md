# 构建与发布

[返回首页](../README.md) · [使用指南](USAGE.md) · [测试记录](../TESTING.md)

构建中英文双语版本时，请安装与 Qt 版本匹配的 LinguistTools。CMake 使用 `lrelease` 编译[简体中文翻译](../resources/asterviewx_zh_CN.ts)，并将译文嵌入程序。英语使用源码原文。缺少该组件时仍可构建英文版，设置中的简体中文选项不可用。

默认语言跟随系统。可在“应用设置”中切换语言，重启后生效。维护译文时，请同时扫描 `src` 目录和 macOS 的 `.mm` 文件，保留消息中的参数占位符和快捷键。

需要 CMake 3.21+、C++17、Qt Widgets、OpenGL 和 Network、libVLC 3.x SDK 及插件、FFmpeg SDK。已验证 Qt 5.15 和 6.5、FFmpeg 5.1 和 7.1 的组合见[测试记录](../TESTING.md)。FFmpeg 需提供 `avcodec`、`avformat`、`avutil` 和 `swscale`，录制还需要 GIF、AAC 及适用的 H.264 编码器。AV1 预览建议使用带 dav1d 的 FFmpeg。

OCR 是按需调用的本地功能。Windows 优先使用系统 SDK，打包时内置 Tesseract。macOS 链接系统 Vision 框架。Linux 运行时调用 Tesseract 5，无需开发头文件。详见[引擎选型和目录结构](OCR.md)。

## 单独构建通用组件

[Components.cmake](../cmake/Components.cmake) 定义以下静态库。用 `-DASTER_BUILD_APP=OFF` 可跳过播放器、录屏编码、OCR 与转写的构建，无需准备 VLC、FFmpeg 和语音模型。完整应用默认开启，`asterviewx_core` 和测试直接链接这些库。

| 目标 | 代码和依赖 |
| --- | --- |
| `asterviewx_base` | [文件保护与复制](../src/base/FileUtils.h)、[时间与大小格式化](../src/base/Format.h)，仅依赖 Qt Core |
| `asterviewx_platform` | [全局快捷键](../src/platform/GlobalShortcut.h)与系统窗口适配，使用 Qt Gui 和系统接口 |
| `asterviewx_ui` | [主题](../src/ui/AppStyle.h)、图标资源、窗口、菜单、控件和提示，使用 Qt Widgets，内部链接 `asterviewx_platform` |
| `asterviewx_media_common` | 文件类型、图片导出、播放列表、目录扫描、播放顺序和会话读写，依赖 Qt Gui 和 `asterviewx_base` |

Windows 示例使用同一个 Qt 套件的运行库、Qt Test、平台和 SVG 插件。Linux X11 还需安装 `pkg-config`、`xcb` 和 `xcb-keysyms` 开发包。

```powershell
$qt = 'C:\Qt\6.5.10\msvc2019_64'
$env:Path = "$qt\bin;$env:Path"
$env:QT_PLUGIN_PATH = "$qt\plugins"
cmake -S . -B build/components -G 'Visual Studio 17 2022' -A x64 `
  "-DCMAKE_PREFIX_PATH=$qt" -DASTER_BUILD_APP=OFF -DBUILD_TESTING=ON
cmake --build build/components --config Release --parallel
ctest --test-dir build/components -C Release --output-on-failure
```

只需界面库时可指定 `--target asterviewx_ui`。应用或测试链接该目标后可调用 `applyAppStyle` 初始化字体与样式。`AppIcons::get` 会自动注册库内图标。

## 离线转写组件

发布构建需要 FFmpeg 的 `swresample` 开发库和 C 编译器。在首次配置前，在有网络的构建机上运行一次以下命令。它只准备固定版本的源码和模型，逐项校验 SHA-256。

```sh
cmake -P scripts/prepare-speech.cmake
```

离线构建机可直接接收整个 `third_party/speech` 目录，也可以仅复制已校验的源码压缩包和两个模型，再运行同一命令解压。常规 CMake 配置、编译和播放器均不会尝试下载这些依赖。重新配置时若找到源码，默认启用转写。发布脚本显式指定 `-DASTER_SPEECH=ON`，缺少组件时会停止打包。仅开发其他功能时可用 `-DASTER_SPEECH=OFF`。

构建脚本仅打包 Tiny 和人声检测模型。开发阶段如需比较 Base，可用 `cmake -DWITH_BASE=ON -P scripts/prepare-speech.cmake` 额外准备其权重。详见[部署位置及自测](SPEECH.md)。

## Windows x64

使用 Visual Studio 2022 的 C++ 桌面开发工具及含 C++/WinRT 的 Windows SDK。脚本默认查找下列依赖。

| 依赖 | 默认位置 |
| --- | --- |
| Qt MSVC x64 | `C:\Qt\5.15.16\msvc2019_64` |
| VLC SDK 和运行库 | `third_party\vlc-3.0.23`，含 `sdk`、`plugins` 和两个 VLC DLL |
| FFmpeg MSVC x64 共享库 | `third_party\ffmpeg-7.1.1-msvc-x64`，含 `include`、`lib` 和 `bin` |

Windows 的 VLC SDK 请使用 [VideoLAN 的 7z 包](https://download.videolan.org/pub/videolan/vlc/3.0.23/win64/vlc-3.0.23-win64.7z)。同版本 ZIP 缺少编译所需的 `sdk` 目录。

在项目根目录运行 PowerShell。

```powershell
.\scripts\build-windows.ps1 -Test -Package
.\scripts\run-windows.ps1
# 也可以直接启动发布目录中的程序
.\dist\AsterViewX\asterviewx.exe
```

Windows 上可用 `-DesktopTest` 在编译部署后打开真实窗口，播放合成样本。`-Test` 运行常规 CTest，两者可一起使用。详见[前台测试](../TESTING.md#桌面集成)。

[Windows OCR 脚本](../scripts/build-ocr-windows.ps1)会在首次构建时用 `curl.exe` 获取 Tesseract 5.5.6、Leptonica 1.87.0 源码及简体中文、英文模型和许可，逐项校验 SHA-256。之后可以断网构建，也可提前将 `third_party\ocr-sources` 缓存复制到离线构建机。引擎使用 MSVC 独立静态编译，不依赖已安装的 Tesseract。程序运行时不联网下载组件。

开发时可用 `-SkipOcrBuild` 跳过组件构建，已有的 `ocr` 目录保持不变。直接使用 CMake 构建主程序时，也可以单独执行 `.\scripts\build-ocr-windows.ps1 -Destination .\build-vs\Release` 补齐引擎和模型。打包请保留整个 `ocr` 目录及[许可说明](THIRD_PARTY.md)。

默认构建目录为 `build-vs`。构建和启动脚本都支持 `-QtRoot`、`-VlcRoot`、`-FfmpegRoot` 和 `-BuildDirectory`。FFmpeg 也可通过 `FFMPEG_ROOT` 指定。切换 Qt 主版本或 SDK 时使用新的构建目录。例如使用 Qt 6 并传入相对媒体路径。

```powershell
$kit = @{ QtRoot = 'C:\Qt\6.5.10\msvc2019_64'; BuildDirectory = 'build\qt6' }
.\scripts\build-windows.ps1 @kit -Test
.\scripts\run-windows.ps1 @kit -Media @('.\示例.mp4', '.\图片')
```

`-Package` 用于 Release，部署运行库和插件到 `dist\AsterViewX`。目标机需有匹配的 Visual C++ x64 运行库。屏幕采集使用 Windows Graphics Capture，要求 Windows 10 1903 或更新版本。建议 2004 及以上版本，以支持排除录制控件和控制鼠标指针。系统无法排除控制条且它与选区重叠时，应用会提示使用快捷键并隐藏控制条。系统声音和麦克风使用 WASAPI，MP4 优先使用 FFmpeg 的 `h264_mf` 编码器。

## Linux X11

Debian 12 的依赖和构建示例见下方。其他发行版请使用对应的开发包。

```bash
sudo apt install build-essential cmake ninja-build pkg-config qtbase5-dev qttools5-dev \
  libqt5opengl5-dev libqt5svg5 libvlc-dev vlc-plugin-base vlc-plugin-video-output \
  libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libswresample-dev \
  libx11-dev libxcb1-dev libxcb-xfixes0-dev libxcb-keysyms1-dev libpulse-dev \
  tesseract-ocr tesseract-ocr-eng tesseract-ocr-chi-sim
cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build/linux --parallel
./build/linux/asterviewx
```

使用 XCB 采集和注册全局快捷键。录屏时若控制条会挡住画面，它会自动隐藏，请使用[录屏快捷键](USAGE.md#快捷键)。声音需要 PulseAudio 或兼容的 PipeWire Pulse 服务。FFmpeg 需有 `libx264` 或 `libopenh264`。原生 Wayland 会话尚未接入桌面门户，录屏与全局快捷键需要登录 X11 会话。

长截图与录屏共用 XCB 采集。自动滚动会按需加载 `libXtst.so.6`（Debian 和 Ubuntu 上的 `libxtst6`），无需安装 XTest 开发包。没有该库时可以手动滚动。

## macOS

使用包含 macOS 13 及以上 SDK 的 Xcode。应用使用 [ScreenCaptureKit](https://developer.apple.com/documentation/screencapturekit/capturing-screen-content-in-macos) 采集屏幕，要求 macOS 12.3+，系统声音要求 macOS 13+。麦克风使用 AVFoundation，MP4 优先使用 `h264_videotoolbox`。首次使用请在系统设置中授予对应权限，并从应用包启动以加载权限说明。

```bash
export QT_PREFIX=/path/to/qt
export VLC_ROOT=/path/to/vlc-sdk
export FFMPEG_ROOT=/path/to/ffmpeg-sdk
cmake -S . -B build/mac -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$QT_PREFIX" -DVLC_ROOT="$VLC_ROOT" -DFFMPEG_ROOT="$FFMPEG_ROOT"
cmake --build build/mac --parallel
open build/mac/asterviewx.app
./scripts/package-macos.sh
```

打包脚本需要 `VLC_ROOT/lib/libvlc.dylib`、`VLC_ROOT/plugins` 和可用的 VLC 头文件。CMake 也能查找 `lib/macOS-arm64` 或 `lib/macOS-x64` 下的库。需要指定插件目录时可设置 `VLC_PLUGIN_PATH`。脚本部署 Qt、VLC、FFmpeg 和插件，重写动态库路径，默认进行本地 ad-hoc 签名，生成 `dist/AsterViewX.app`。可用 `CODESIGN_IDENTITY` 指定签名身份。

可用 `FFMPEG_PREFIX=/path/to/new-sdk ./scripts/build-ffmpeg-macos.sh` 构建 FFmpeg 7.1.1 和静态集成的 dav1d 1.5.4。与系统权限、声音和屏幕录制相关的功能需要在真实桌面环境中验证。

### macOS 本地开发版

需要反复调试录屏权限时，先按上文设置 Qt、VLC 和 FFmpeg 路径并准备离线转写组件。钥匙串中只有一个有效的 Apple Development 签名身份时，脚本会自动选用它。若有多个，请用 `security find-identity -v -p codesigning` 查找目标证书，将其 SHA-1 指纹通过环境变量 `CODESIGN_IDENTITY` 传给脚本。开发版签名失败时不会退回临时签名。

```bash
./scripts/package-macos.sh --dev
open "dist/AsterViewX Dev.app"
```

后续构建会复用 `build/package-macos-dev` 缓存的 SDK 路径。只有最终签名的开发版使用 `com.asterviewx.player.dev`，构建和安装暂存目录中的应用使用 `com.asterviewx.player.dev.build`。首次使用录屏时，请在“系统设置 → 隐私与安全性 → 录屏与系统录音”中授权 **AsterViewX Dev**。开发版有独立的偏好设置、本地数据目录和单实例锁。两版使用相同的全局快捷键时，先退出另一版再测试。

## 发布版本

[Release packages](../.github/workflows/release.yml) 使用三个独立的 GitHub 托管环境构建。Windows 和 macOS 使用 Qt 6，Ubuntu 24.04 使用系统提供的 Qt 5 和媒体库。

1. 更新 `CMakeLists.txt` 中的项目版本并推送到主分支。在 **Actions → Release packages → Run workflow** 选择分支和目标平台试构建，默认构建全部平台。手动运行只生成保留 5 天的构建产物。
2. 在 **Releases → Draft a new release** 选择已验证的提交，创建对应标签（如 `v1.0.0`），填写说明并发布。工作流监听 [release.published](https://docs.github.com/en/actions/reference/workflows-and-actions/events-that-trigger-workflows#release)，草稿和单独推送标签不会触发。
3. 三个平台都通过检查后，工作流会把下列文件上传到对应版本。只有上传任务需要 `contents: write`，使用仓库自带的 `GITHUB_TOKEN`。如遇临时故障，在该次运行中选择 **Re-run failed jobs**。重新执行上传会覆盖该版本中的同名文件。

| 文件 | 内容 |
| --- | --- |
| `AsterViewX-windows-x64.zip` | Windows x64 程序、Qt、VLC 插件、FFmpeg、VC++ 运行库、Tesseract 及中英文模型 |
| `AsterViewX-macos-arm64.zip` | macOS 13+ Apple Silicon 应用包，本地签名，未经 Apple 公证 |
| `AsterViewX-linux-amd64.deb` | Ubuntu 24.04 x86_64 安装包，使用 X11 桌面会话 |
| `AsterViewX-Speech-Base-Q5_1.zip` | 可选的多语言离线模型包。三种系统可共用，不影响主安装包体积。参见[安装位置](SPEECH.md#离线部署) |
| `SHA256SUMS` | 三个程序包和可选模型包的 SHA-256 校验值 |

校验下载时可使用 Windows 的 `Get-FileHash`、macOS 的 `shasum -a 256` 或 Linux 的 `sha256sum`，核对对应文件的散列值。[第三方组件说明](THIRD_PARTY.md)列出了依赖来源。

## 代码入口

`src/app` 负责应用启动、主窗口和设置，`media`、`capture`、`clipboard`、`ocr`、`speech` 和 `filesearch` 按功能组织。业务专用控件与对应功能放在一起，多个功能共用的控件放在 `src/ui`，跨功能的原生系统操作放在 `src/platform`。例如录屏和长截图都使用 [ScreenCaptureSource](../src/capture/source/ScreenCaptureSource.h)，采集实现仍放在 `capture/source`。

同目录的头文件直接按文件名引用，跨目录引用从 `src` 起写，例如 `#include "ui/controls/AppControls.h"`。新增源文件需按所属目标加入 [Components.cmake](../cmake/Components.cmake)、[CMakeLists.txt](../CMakeLists.txt) 或 [Speech.cmake](../cmake/Speech.cmake)，Visual Studio 会按同一目录结构显示。

| 模块 | 职责 |
| --- | --- |
| [AppControls](../src/ui/controls/AppControls.h)、[AppIcons](../src/ui/AppIcons.h)、[AppCheckBox](../src/ui/controls/AppCheckBox.h)、[AppRadioButton](../src/ui/controls/AppRadioButton.h) | 搜索框、图标按钮、提示与无障碍名称、整行复选和单选控件 |
| [CommonWindow](../src/ui/window/CommonWindow.h)、[AppMenu](../src/ui/menu/AppMenu.h)、[AppToolTip](../src/ui/feedback/AppToolTip.h)、[AppItemView](../src/ui/views/AppItemView.h) | 窗口与对话框边框、菜单、浮动提示和列表交互 |
| [GlobalShortcut](../src/platform/GlobalShortcut.h)、[WindowsMonitor](../src/platform/WindowsMonitor.h)、[MacWindow](../src/platform/MacWindow.h) | 全局快捷键、Windows 显示器与 macOS 窗口操作 |
| [MainWindow](../src/app/MainWindow.cpp)、[界面](../src/app/MainWindowUi.cpp)、[事件](../src/app/MainWindowEvents.cpp)、[菜单](../src/app/MainWindowMenus.cpp) | 应用服务接线、窗口生命周期、布局、输入与菜单 |
| [LibraryController](../src/media/library/LibraryController.cpp)、[PlaylistPanel](../src/media/library/PlaylistPanel.cpp)、[主窗口媒体库](../src/app/MainWindowLibrary.cpp) | 媒体分流、异步扫描、录制结果恢复、分组搜索与选中项 |
| [PlayerSession](../src/media/PlayerSession.cpp)、[PlaylistNavigation](../src/media/library/PlaylistNavigation.cpp) | 播放列表、收藏、续播位置和播放顺序 |
| [PlaybackController](../src/media/player/PlaybackController.cpp)、[主窗口播放控件](../src/app/MainWindowPlayback.cpp)、[AppSlider](../src/ui/controls/AppSlider.h) | 播放和预览切换、逐帧、跳转与滑块交互 |
| [CaptureController](../src/capture/CaptureController.cpp)、[主窗口截图录屏](../src/app/MainWindowCapture.cpp)、[RecordingOutput](../src/capture/recording/RecordingOutput.cpp) | 选区生命周期、截图写入、录屏输出验证和入库通知 |
| [MainWindowPreview](../src/app/MainWindowPreview.cpp)、[SingleInstance](../src/app/SingleInstance.cpp) | 独立预览窗口与单实例启动 |
| [AppSettings](../src/app/settings/AppSettings.cpp)、[AppSettingsDialog](../src/app/settings/AppSettingsDialog.cpp)、[MainWindowTray](../src/app/MainWindowTray.cpp) | 快捷键注册、冲突检查、应用设置与托盘菜单 |
| [ClipboardHistory](../src/clipboard/ClipboardHistory.cpp)、[ClipboardStore](../src/clipboard/ClipboardStore.cpp)、[ClipboardDialog](../src/clipboard/ClipboardDialog.cpp)、[ClipboardPlatform](../src/clipboard/ClipboardPlatform.h) | 剪贴板监听、容量与保留策略、历史预览和直接粘贴 |
| [VideoEngine](../src/media/player/VideoEngine.cpp)、[VideoPreviewLoader](../src/media/VideoPreviewLoader.cpp) | libVLC 播放、帧队列、FFmpeg 预览与逐帧定位 |
| [FileUtils](../src/base/FileUtils.cpp)、[ImageExport](../src/media/ImageExport.cpp)、[ImageViewerWindow](../src/media/viewer/ImageViewerWindow.cpp) | 文件保护、原件复制、图片浏览与导出 |
| [OcrEngine](../src/ocr/OcrEngine.h)、[OcrJob](../src/ocr/OcrJob.cpp)、[OcrLayout](../src/ocr/OcrLayout.cpp)、[OcrOverlay](../src/ocr/OcrOverlay.cpp)、[OcrPanel](../src/ocr/OcrPanel.cpp) | 离线识别、文字位置映射、图上选取、查找和文本导出 |
| [ScreenshotPicker](../src/capture/screenshot/ScreenshotPicker.cpp)、[ScreenSelectionOverlay](../src/capture/ScreenSelectionOverlay.cpp)、[ScreenshotToolbar](../src/capture/screenshot/ScreenshotToolbar.cpp)、[ScreenshotEditor](../src/capture/screenshot/ScreenshotEditor.cpp)、[PinnedScreenshot](../src/media/viewer/PinnedScreenshot.cpp) | 选区、放大镜、工具栏、截图标注和贴图 |
| [ScrollCapture](../src/capture/scroll/ScrollCapture.cpp)、[ScrollAlignment](../src/capture/scroll/ScrollAlignment.cpp)、[ScrollStitcher](../src/capture/scroll/ScrollStitcher.cpp)、[ScrollWheel](../src/capture/scroll/ScrollWheel.cpp)、[ScrollCapturePanel](../src/capture/scroll/ScrollCapturePanel.cpp) | 长截图采集线程、位移复核、分块拼接、自动滚动和实时裁剪 |
| [ScreenRecorderService](../src/capture/recording/ScreenRecorderService.cpp)、[RecordingWriter](../src/capture/recording/RecordingWriter.cpp)、[RecordingAudio](../src/capture/source/RecordingAudio.cpp) | 采集生命周期、暂停计时、编码与混音 |
| [FileSearchDialog](../src/filesearch/FileSearchDialog.cpp)、[Engine](../src/filesearch/Engine.cpp)、[Index](../src/filesearch/Index.cpp) | 文件搜索界面、检索调度和索引 |
| [SpeechDialog](../src/speech/SpeechDialog.cpp)、[SpeechAudio](../src/speech/SpeechAudio.cpp) | 本地语音转写和音频处理 |
| [tests](../tests) | 样本生成、Qt 回归、桌面集成和长时间录制验证 |
