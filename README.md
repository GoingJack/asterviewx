# AsterViewX

AsterViewX 是一个本地桌面媒体工具。它用 Qt 构建界面，用 libVLC 播放视频，用 FFmpeg 解码预览、定位视频帧和写入录屏。支持多窗口预览视频和图片、标注截图、录制带声音的 MP4 或无声 GIF。

已有 Windows 发布目录时，直接运行 `dist\AsterViewX\asterviewx.exe`。移动程序时请保留整个 `AsterViewX` 文件夹。源码构建见[构建与运行](#构建与运行)，功能完成情况见[开发计划](ROADMAP.md)，测试环境和复现步骤见[测试记录](TESTING.md)。

## 日常使用

### 视频和媒体库

- 同一用户的同一桌面会话只运行一个主播放器。再次启动会唤起原来的窗口，包括最小化或隐藏到托盘的窗口。带文件或文件夹启动时，路径会交给原窗口打开。
- 从首页打开媒体，或将文件和文件夹拖入窗口。命令行也能接收多个本地路径。重复打开已入库的文件会直接切换到它。文件夹在后台扫描，分批加入列表。
- 在媒体库的“视频”或“图片”中切换全部、收藏、文件夹、录屏或截图分组。可按文件名搜索、按名称或修改时间排序。视频封面和图片缩略图按需生成。返回全部、清空搜索并选“默认排序”可恢复手动顺序和拖拽排序。
- 连续播放和翻图遵循当前搜索结果、分组和顺序。视频支持顺序、单曲循环、列表循环和随机播放。播放列表、收藏、续播位置和部分播放设置会保存在本机。移除条目或清空列表仅修改媒体库，不会删除磁盘文件。
- 右键点击媒体列表、文件夹中的文件或当前画面，选“在独立窗口打开”。也可以点击工具栏的右上箭头按钮，或按 `Ctrl+N`（macOS 为 `⌘N`）。同一文件可反复打开，窗口数量只受系统资源限制。
- 视频独立窗口默认停在当前帧或上次播放位置，点击播放后可独立控制进度、倍速和音量。图片窗口各自缩放、旋转和导出。关闭预览不会修改主媒体库或主窗口的播放位置。主窗口隐藏到托盘时预览仍可用，退出应用会关闭所有预览。
- 在列表中单击视频预览，双击播放。悬停进度条可预览，拖动可跳转。在右键菜单的“跳转”中可以逐帧查看，播放器按实际显示时间戳定位，支持变帧率视频。
- 控制栏最右侧的按钮可切换全屏。点击进度条右侧的倍速按钮（默认 `1×`），可在弹出菜单中选择 `0.5×` 到 `2×` 共 7 档速度。按钮显示当前倍速，与右键菜单同步，重启后保留上次选择。
- 右键点击视频画面，在“音轨”中切换声音，在“字幕”中选择字幕或点击“加载外挂字幕…”导入字幕文件。字幕文件也可拖入。
- 右键打开“当前视频”可复制视频文件、另存原片、用系统播放器打开，或复制和保存当前画面。切换预览期间会暂时禁用截帧。“显示设置”可控制帧率和视频信息的显示，并在 VLC 原生和 I420 + OpenGL 渲染器之间切换。OpenGL 初始化失败时会尝试原生输出。

### 图片和截图

- 图片查看器支持缩放、拖动、旋转及复制。“另存原图”保留原始字节和 GIF 动画。“导出旋转后的图片或 GIF 当前帧…”可导出旋转后的静态图或 GIF 当前帧，可选 PNG、JPEG、BMP 和 WebP。WebP、TIFF、HEIC 等格式的支持取决于 Qt 图像插件。
- 另存和图片导出会检查源文件身份，包括硬链接。目标先写入临时文件，成功后提交。请为导出结果选择与原件不同的文件名。
- 首页的截图按钮、右键菜单或 `Ctrl+Shift+A` 可截取鼠标所在屏幕。框选前，放大镜显示光标附近的像素。按 `C` 可复制当前色值，按 `Ctrl+A` 可选取全屏。

#### 截图标注和贴图

悬停时预选鼠标下的控件或窗口。单击锁定选区后可以调整边界和标注，操作不会传给下方应用。按 `Tab` 在控件和整窗之间切换，滚轮可逐级选择父区域。识别不到控件时会退回到可见窗口。直接拖动可自由框选，按住 `Shift` 可以手动选取很小的区域。选区模式下右键返回预选。

尺寸标签显示实际导出的像素数。可拖动工具栏左侧的六个点，把工具栏移到不挡画面的位置。截图只包含选区内的图像和标注。自动识别只用于定位，导出的是截图时屏幕上可见的内容，包含遮挡。Windows 会查询原生窗口和辅助功能控件的边界，macOS 仅在已有辅助功能授权时查询控件，X11 支持原生子窗口。

| 操作 | 用法 |
| --- | --- |
| 调整选区 | 按 `V` 或在标注时右键回到选区工具，拖动内部移动，拖动边缘缩放。方向键微调位置，`Shift` 加方向键微调大小。 |
| 图形 | 矩形 `R`、椭圆 `O`、直线 `L`、箭头 `A`。按住 `Shift` 可画正方形、圆或按 45° 间隔约束角度。 |
| 标记 | 画笔 `P`、荧光笔 `H`、序号 `N`。在选项栏选颜色，滚轮或 `[` / `]` 调整大小。 |
| 文字 | 按 `T` 后单击输入，`Shift+Enter` 换行，`Enter` 确认文字，`Esc` 放弃当前文字。 |
| 遮挡 | 按 `M` 后选择像素化、模糊或纯色遮盖，再拖动框选。需要完全遮住信息时使用纯色遮盖。 |
| 编辑 | `Ctrl+Z` 撤销，`Ctrl+Shift+Z` 重做，`Esc` 取消正在绘制的笔画或退出截图。 |
| 保存和复制 | 按 `Enter`、`Ctrl+C` 或在选区模式下双击，将截图保存为 PNG 并复制到剪贴板。`Ctrl+S` 另存为指定文件，取消对话框可继续编辑。 |
| 贴到屏幕 | `Ctrl+T` 将截图置顶显示。拖动移动，滚轮缩放，`Ctrl` 加滚轮调整透明度，`0` 重置。贴图中 `Ctrl+C` 复制，`Ctrl+S` 另存，双击或按 `Esc` 关闭。 |

贴图保留标注后的原始像素，缩放和透明度只影响屏幕上的显示。贴图本身不会自动保存到磁盘，退出播放器前请另存需要保留的内容。

### 录屏

首页、播放器控制栏红点或右键菜单都能打开录屏设置。选择格式、区域或全屏，再按需配置声音和保存目录。齿轮菜单可设置鼠标指针、隐藏播放器、倒计时和 MP4 帧率。确认选区后，在工具栏开始、暂停、继续或停止。

| 格式 | 帧率和时长 | 声音 | 默认目录与分组 |
| --- | --- | --- | --- |
| MP4 | 30 或 60 fps，最长 30 分钟 | 默认静音。可选择系统声、麦克风或两者混音，输出 H.264 + 可选 AAC | 系统视频目录下的 `AsterViewX Recordings`，归入“视频 → 录屏” |
| GIF | 固定 10 fps，最长 3 分钟 | 始终无声 | 系统图片目录下的 `AsterViewX Screenshots`，归入“图片 → 截图”，与 PNG 截图同组 |

- 自定义目录使用绝对路径，清空后恢复默认。程序记住使用过的保存位置，只从自定义目录自动发现以 `AsterViewX Recording ` 开头的 MP4 和 GIF。若系统未提供图片或视频路径，会使用用户主目录下的同名文件夹。
- 开始前检查至少 512 MiB 可用空间。实际文件大小取决于时长、分辨率和画面变化，长时间录制请多留空间。录屏按有效经过时间计时，暂停时长不计入成片。控制条上的停止操作会等待编码器写完。
- 录制期间只写同目录下的私有临时文件。封装、关闭和媒体校验成功后才使用正式文件名并入库。遇到同名冲突时保留已完成的临时文件，并提示恢复路径。异常退出留下的 `.part` 文件不会作为媒体导入。
- 声音取自系统默认设备。请确认声音选项后再开始录制，应用会记住上次确认的 MP4 设置。设备不可用时可关闭对应选项重试。

### 应用设置与托盘

- 从标题栏齿轮、右键菜单或托盘菜单打开“应用设置”。macOS 可从菜单栏图标进入。
- 截图和录屏快捷键默认全局生效。AsterViewX 运行时，即使其他应用在前台也能使用。保存后立即生效，旧版本的自定义组合也会自动注册。
- 点击快捷键输入框，按住修饰键再按字母或数字。按键会逐个显示，例如按下 `Ctrl`、`Shift` 和数字行的 `4` 会录入 `Ctrl+Shift+4`。只按修饰键就松手会恢复原组合。也可以点输入框右侧的小键盘用鼠标选键。
- 编辑时会检查重复、保留键和系统占用。Windows 下，按下被占用的组合后松开主键即可看到提示。如果其他应用抢走焦点或完全拦截了按键，可用右侧小键盘选键检查占用，这样不会触发其他应用的操作。保存未成功时，原来的两项快捷键都保留。下次启动时若某个全局键已被占用，会提示该项暂时仅在应用内生效。释放占用后重新打开设置并保存即可重试。
- 录屏快捷键先打开录制设置。录制中或暂停时再按一次会停止并保存。托盘菜单可显示主窗口、截图、录屏、暂停或继续，退出时会等待录屏文件保存完毕。
- 默认关闭主窗口会隐藏到系统托盘，录屏和全局快捷键仍可使用。单击 Windows 托盘图标可恢复窗口，右键菜单中选择“退出 AsterViewX”可关闭应用。在应用设置中取消勾选“关闭主窗口后继续在后台运行”，以后关闭窗口就会退出。桌面不支持托盘时也会正常退出。

### 快捷键

| 操作 | 默认按键 |
| --- | --- |
| 打开媒体 / 搜索媒体库 | `Ctrl+O` / `Ctrl+F` |
| 在独立窗口打开当前视频或图片 | `Ctrl+N` |
| 关闭独立预览（全屏时先退出全屏） | `Esc` |
| 播放或暂停 | `Space` |
| 上一帧 / 下一帧 | `D` / `F` |
| 上一个 / 下一个文件 | `←` / `→` |
| 后退 / 前进 10 秒 | `Shift+←` / `Shift+→` |
| 静音或恢复 / 减小或增大音量 | `F10` / `F11`、`F12` |
| 退出全屏或取消选区 | `Esc` |
| 应用设置 | `Ctrl+,` |
| 桌面区域截图 | `Ctrl+Shift+A` |
| 打开录屏设置 / 停止并保存 | `Ctrl+Shift+R` |
| 隐藏录屏控制条时暂停或继续 / 停止 | `Ctrl+Alt+Shift+P` / `Ctrl+Alt+Shift+X` |

macOS 以菜单显示的系统快捷键为准。搜索框输入文字时，字母、空格和光标键用于编辑。

## 构建与运行

中文系统下，媒体库、菜单和工具提示使用中文。自行构建时可安装对应 Qt 版本的 LinguistTools，CMake 会自动将中文翻译编入程序。缺少该组件时保留源码中的原文。

需要 CMake 3.21+、C++17、Qt Widgets、OpenGL 和 Network、libVLC 3.x SDK 及插件、FFmpeg SDK。已验证 Qt 5.15 和 6.5、FFmpeg 5.1 和 7.1 的组合见[测试记录](TESTING.md)。FFmpeg 需提供 `avcodec`、`avformat`、`avutil` 和 `swscale`，录制还需要 GIF、AAC 及适用的 H.264 编码器。AV1 预览建议使用带 dav1d 的 FFmpeg。

### Windows x64

使用 Visual Studio 2022 的 C++ 桌面开发工具及含 C++/WinRT 的 Windows SDK。脚本默认查找下列依赖。

| 依赖 | 默认位置 |
| --- | --- |
| Qt MSVC x64 | `C:\Qt\5.15.16\msvc2019_64` |
| VLC SDK 和运行库 | `third_party\vlc-3.0.23`，含 `sdk`、`plugins` 和两个 VLC DLL |
| FFmpeg MSVC x64 共享库 | `third_party\ffmpeg-7.1.1-msvc-x64`，含 `include`、`lib` 和 `bin` |

在项目根目录运行 PowerShell。

```powershell
.\scripts\build-windows.ps1 -Test -Package
.\scripts\run-windows.ps1
# 也可以直接启动发布目录中的程序
.\dist\AsterViewX\asterviewx.exe
```

默认构建目录为 `build-vs`。构建和启动脚本都支持 `-QtRoot`、`-VlcRoot`、`-FfmpegRoot` 和 `-BuildDirectory`。FFmpeg 也可通过 `FFMPEG_ROOT` 指定。切换 Qt 主版本或 SDK 时使用新的构建目录。例如使用 Qt 6 并传入相对媒体路径。

```powershell
$kit = @{ QtRoot = 'C:\Qt\6.5.10\msvc2019_64'; BuildDirectory = 'build\qt6' }
.\scripts\build-windows.ps1 @kit -Test
.\scripts\run-windows.ps1 @kit -Media @('.\示例.mp4', '.\图片')
```

`-Package` 用于 Release，部署运行库和插件到 `dist\AsterViewX`。目标机需有匹配的 Visual C++ x64 运行库。屏幕采集使用 Windows Graphics Capture，要求 Windows 10 1903 或更新版本。建议 2004 及以上版本，以支持排除录制控件和控制鼠标指针。系统无法排除控制条且它与选区重叠时，应用会提示使用快捷键并隐藏控制条。系统声音和麦克风使用 WASAPI，MP4 优先使用 FFmpeg 的 `h264_mf` 编码器。

### Linux X11

Debian 12 的依赖和构建示例见下方。其他发行版请使用对应的开发包。

```bash
sudo apt install build-essential cmake ninja-build pkg-config qtbase5-dev \
  libqt5opengl5-dev libqt5svg5 libvlc-dev vlc-plugin-base vlc-plugin-video-output \
  libavcodec-dev libavformat-dev libavutil-dev libswscale-dev \
  libx11-dev libxcb1-dev libxcb-xfixes0-dev libxcb-keysyms1-dev libpulse-dev
cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build/linux --parallel
./build/linux/asterviewx
```

使用 XCB 采集和注册全局快捷键。录屏时若控制条会挡住画面，它会自动隐藏，请使用表中的暂停和停止组合键。声音需要 PulseAudio 或兼容的 PipeWire Pulse 服务。FFmpeg 需有 `libx264` 或 `libopenh264`。原生 Wayland 会话尚未接入桌面门户，录屏与全局快捷键需要登录 X11 会话。

### macOS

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

可用 `FFMPEG_PREFIX=/path/to/new-sdk ./scripts/build-ffmpeg-macos.sh` 构建 FFmpeg 7.1.1 和静态集成的 dav1d 1.5.4。当前开发环境未执行 macOS 原生构建，发布前需要在 Mac 上验证打包、权限、声音和录屏。

## 代码入口

| 模块 | 职责 |
| --- | --- |
| [MainWindow](src/MainWindow.cpp)、[PlaylistPanel](src/PlaylistPanel.cpp) | 交互、媒体选择、分组、搜索和续播 |
| [AppSettings](src/AppSettings.cpp)、[AppSettingsDialog](src/AppSettingsDialog.cpp)、[MainWindowTray](src/MainWindowTray.cpp) | 快捷键注册、冲突检查、应用设置与托盘菜单 |
| [VideoEngine](src/VideoEngine.cpp)、[VideoPreviewLoader](src/VideoPreviewLoader.cpp) | libVLC 播放、帧队列、FFmpeg 预览与逐帧定位 |
| [MediaFiles](src/MediaFiles.cpp)、[ImageViewerWindow](src/ImageViewerWindow.cpp) | 文件保护、原件复制、图片浏览与导出 |
| [ScreenshotPicker](src/ScreenshotPicker.cpp)、[ScreenSelectionOverlay](src/ScreenSelectionOverlay.cpp)、[ScreenshotToolbar](src/ScreenshotToolbar.cpp)、[ScreenshotEditor](src/ScreenshotEditor.cpp)、[PinnedScreenshot](src/PinnedScreenshot.cpp) | 选区、放大镜、工具栏、截图标注和贴图 |
| [ScreenRecorderService](src/ScreenRecorderService.cpp)、[RecordingWriter](src/RecordingWriter.cpp)、[RecordingAudio](src/RecordingAudio.cpp) | 采集生命周期、暂停计时、编码与混音 |
| [tests](tests) | 样本生成、Qt 回归、桌面集成和长时间录制验证 |
