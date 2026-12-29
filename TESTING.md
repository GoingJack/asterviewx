# AsterViewX 自测记录

## 跨显示器截图

Windows 单屏高分屏复测可在空闲桌面设置 `ASTERVIEWX_TEST_DESKTOP=1`，单独运行 `asterviewx_desktop_tests.exe screenshotNativeScale`。测试会短暂显示全屏色卡，在内存中核对截图窗口的物理大小、16 个标记的像素位置和拖选输出，随后模拟把物理尺寸误当作逻辑尺寸的情况。Windows 11 的 3840 × 2160 屏幕在 150% 缩放下应使用 2560 × 1440 的逻辑画布，覆盖原有 3840 × 2160 像素。Qt 5.15.16 和 Qt 6.5.10 均通过此项验证。

另在 Windows 11 单屏上实际切换了分辨率。保持 Qt 5.15.16 版播放器运行，依次切换 3840 × 2160（150%）→ 2560 × 1440（100%）→ 1920 × 1080（100%）→ 3840 × 2160（150%）。每次向播放器发送 F1 对应的 `WM_HOTKEY`，截图窗口均覆盖整个桌面，避开取色放大镜后，16 个色块的位置和边缘均与截图前一致。测试结束后核对了原分辨率、160 Hz 刷新率和 150% 缩放。

在另一轮测试中，独立的 Qt 5 测试进程在 1920 × 1080、100% 下启动。切到 4K 后，`QScreen::geometry()` 返回 3840 × 2160，同时设备像素比已经变为 1.5。截图浮层按截图像素尺寸和像素比算出 2560 × 1440 的逻辑画布，实际窗口为 3840 × 2160。拖选 160 × 100 个逻辑像素得到 240 × 150 像素的图像，内容与原图对应区域逐像素一致。

Windows 扩展桌面有两块或三块屏幕时，可在桌面空闲时单独运行[跨屏用例](tests/DesktopTests.cpp)。用例会在每块屏幕上短暂显示带定位标记的色卡，从播放器截图入口抓取各屏，检查预览位置、四角命中和接缝处的双向拖选，逐像素比较输出。图像只在内存中比较，不写入剪贴板。常规 CTest 不会运行此项。

```powershell
$env:ASTERVIEWX_TEST_DESKTOP = '1'
.\build-vs\Release\asterviewx_desktop_tests.exe screenshotAcrossDisplays
```

2026-12-30 在 Windows 11 x64 上用 MSVC Release 复测。测试进程专用的 Qt Windows 平台插件将一块 3840 × 2160 屏幕分区，模拟显示器枚举、窗口所在屏幕和各屏 DPI。窗口、抓屏和鼠标消息仍使用 Win32 和 GDI。Qt 5.15.16 和 Qt 6.5.10 各通过 23 种双屏和 13 种三屏布局，覆盖横排、竖排、错位、竖屏、T 形、仅相接一个物理像素的边缘及 100% 至 300% 缩放。未改动系统显示设置，未接入多台实体显示器。测试插件不随程序发布。

在启用 `BUILD_TESTING=ON` 的 Qt 6.5 及以上构建中，可以只用一块显示器复测。以下命令以 `build/multiscreen` 为构建目录。Qt 离屏插件只在测试进程里创建虚拟桌面，不需要录屏权限。

```sh
cmake --build build/multiscreen --target asterviewx_multiscreen_tests
ctest --test-dir build/multiscreen -R '^screenshot_(horizontal|vertical|triple)$' --output-on-failure
```

[双屏用例](tests/MultiScreenTests.cpp)使用[左右排列](tests/virtual-screens.json)的 100% 和 200% 色卡，以及[上下排列](tests/virtual-screens-vertical.json)的 100% 和 150% 色卡。分别检查正反向拖选、负坐标、取色、标注、撤销重做、贴图坐标、单屏原始像素、全选与空白区域。另用物理像素原点模拟缩放后相邻的显示器，逐像素核对小选区的接缝。设置 `ASTERVIEWX_TEST_UI` 为已有目录的绝对路径可导出两张合成色卡。

两组布局都故意错开了屏幕。用例从两个方向拖选，让左上角和右下角同时落在桌面空白处，逐像素比较合成结果。界面用例检查缩放圆点是否位于可见边段、工具栏能否换屏和上下翻转、展开选项是否遮挡尺寸标签，以及方向键是否会把选区移出所有屏幕。

`roundedDisplayEdge` 检查最后一行或一列因坐标取整越界时，拖选端点能否停在当前屏幕边缘。`roundedLogicalSize` 模拟 1280 × 720 屏幕在 175% 下取整为 731 × 411 个逻辑像素。横向跨屏选取 800 × 320 个逻辑像素，应输出 1400 × 560 像素，单独截取该屏仍应保留原始分辨率。

[三屏用例](tests/virtual-screens-triple.json)把 1× 左屏下移，1.5× 右屏上移，2× 主屏居中。依次让三块屏幕承载初始窗口，检查跨屏拖选、标注与撤销、贴图、展开的工具栏在三屏间往返、窄屏换行及悬浮提示。另用色卡逐像素检查 1.5× 屏放在左侧、上方和 T 形交点两侧时的拼接。

macOS 原生测试需要将桌面扩展到两块或三块显示器，并已有录屏权限。它会在每块屏幕短暂显示不同颜色的测试卡，通过播放器截图入口采集各屏，在进程内发送 AppKit 鼠标事件，只在内存中检查输出。常规 CTest 不运行此项。

```sh
cmake --build build/multiscreen --target asterviewx_desktop_tests
ASTERVIEWX_TEST_DESKTOP=1 build/multiscreen/asterviewx_desktop_tests screenshotAcrossDisplays
```

复测三种缩放时，可保留 2× 内屏，连接两块 1× 副屏。下面的命令只对测试进程中名为 `Aster B` 的副屏应用 Qt 1.5× 缩放。该屏的 macOS 原生缩放仍为 1×。

```sh
QT_SCREEN_SCALE_FACTORS='Aster B=1.5' ASTERVIEWX_TEST_DESKTOP=1 \
  build/multiscreen/asterviewx_desktop_tests screenshotAcrossDisplays
```

2026-12-29，macOS 26.6.2、Apple Silicon、Qt 6.5.4。内置屏幕为 1800 × 1169 pt，缩放 2×。测试使用临时系统虚拟屏，Windows 和 Linux 的原生多屏采集本轮未实测。

- 1280 × 800 pt 的副屏放在左侧，分别以 1× 和 2× 测试。两个方向拖选 192 × 144 pt 均得到 384 × 288 px 的图像。副屏放在上下方时，192 × 256 pt 选区导出 384 × 512 px。
- 1× 副屏在左右两侧分别上移、下移，再在上下两侧分别左移、右移。两屏只共用 32 或 128 pt 的边。双向拖选 424 × 464 pt，检查 848 × 928 px 的输出、两侧颜色、空白角填黑及全局贴图坐标。原生事件还会拖动展开的工具栏到另一屏，核对手柄位置，点击马赛克和贴图按钮。
- 三屏共测 16 类布局、19 组配置，包括左右错位、上下错位、T 形、阶梯、600 pt 窄屏和共用边只有 32 或 48 pt 的布局。5 组保留系统倍率（1× / 1× / 2× 或 1× / 2× / 2×），14 组使用 Qt 1× / 1.5× / 2×。全部通过双向拖选、三屏色卡、空白角、贴图位置及工具栏换屏检查。
- 另在 5 组布局中将展开的工具栏依次拖到三块屏幕和边角。检查 1,635 次可用按钮的中心命中，同时核对 Qt 控件和 AppKit 最前方窗口。回读 65 次复制按钮和 100 次悬浮提示的屏幕像素，未发现错位或裁切。
- 1.5× 屏处于负坐标时，用 AppKit 的屏幕尺寸核对实际接缝。横向、纵向连续色带分别得到 4000 × 520 和 520 × 2738 px。另在两种 T 形交点截取 520 × 400 或 400 × 520 px，交点各方向均无多余黑色像素。
- 副屏按 Esc 会关闭所有选区窗口。设置 `ASTERVIEWX_TEST_DISPLAY_REMOVAL=1` 后在 10 秒内移除副屏，会自动取消截图。

## 滚动长截图

2026-12-27，Windows 11 x64，MSVC Release，Qt 5.15.16 和 6.5.10。两套构建分别在简体中文和英文下运行[长截图专项](tests/ScrollTests.cpp)，开启 4K 样本后每次 43 项通过，含初始化和清理。另在 125%、150%、175% 和 200% 缩放运行面板布局、实时裁剪、撤销、回滚定位、编辑和跨屏裁剪测试。说明中的日程图由 `schedulePreview` 使用合成内容和实际界面生成。

### 正确性

| 验收项目 | 实测结果 |
| --- | --- |
| [原调研](docs/SCROLL_CAPTURE_RESEARCH.md)的三批合成画面 | 696 对有效重叠的纵向位移与横向补偿均正确，360 对不相连画面均未误接。另检查两端新增区域的实际像素。 |
| 新增的聊天、重复表格、深色编辑器、相册、中文正文 | 5 种尺寸，从 328 × 329 到 1920 × 1080。第一轮发现 10 组宽表误拼、4 组单排标题被拒。修正后 750 对正例的成图与预期逐像素一致，750 对负例均未误接或改写成图。两类问题都加入了项目回归。 |
| 固定按钮 | 重跑 960 × 540 选区的 13 帧实验。距离顶部 360 像素时，差异从 53,248 降到 256 像素。距离顶部 420 像素时，从 18,304 降到 4,096 像素。剩余范围从未露出。半透明圆形按钮另测 10、50、125 像素三种步长，成图差异均为 0。 |
| 延迟加载 | 分别验证静止、停止送帧、边滚动边加载、同时有固定控件。小范围连续变化的动画不会覆盖已确认像素。 |
| 历史位置和裁剪 | 从 1,800 像素处跳出内容，再返回从未单独停留过的 709 像素处。位置、方向和原图正确。用面板和 `J`、`K`、`Ctrl+Z` 反复裁两端、撤销、继续滚动，最后快速按键并立即回车。核对预览和输出像素。 |

合成样本用于开发回归，包含调参过程中发现的问题，不能据此推算真实用户的成功率。正式测试不需要下载截图或上传屏幕内容。

### 性能

对改动前和改动后的拼接器进行同机交替测量。Qt 5.15.16，每轮 4 份列表，每份 101 帧，1080p 每次前进 120 像素，4K 每次 64 像素。每帧交替两版的执行顺序，每 3 帧生成最大 300 × 800 的预览。每份完成后都逐像素核对。下表是 3 轮各自中位数和 P95 的中位数，单位为毫秒。时间含匹配、写入、间歇预览，不含样本准备、系统采集、最终合成、PNG 编码或剪贴板操作。

| 选区 | 成图 | 原单帧中位数 | 新单帧中位数 | 原 P95 | 新 P95 |
| --- | --- | ---: | ---: | ---: | ---: |
| 1920 × 1080 | 1920 × 13080 | 2.08 | 1.75 | 3.25 | 2.91 |
| 3840 × 2160 | 3840 × 8560 | 5.52 | 4.39 | 9.38 | 7.25 |

4K 下三轮新版 P95 分别为 7.25、7.05、10.06 毫秒。两版都出现过慢帧，1,212 帧中处理时间超过 34 毫秒的旧版有 25 帧，新版有 22 帧。实测随页面、机器和同时运行的任务变化。后台采集按最新画面处理，界面只取最新预览。

### 桌面与浏览器

- `scrollingScreenshotNative` 在 150% 缩放下通过 Windows Graphics Capture 采集测试程序自己的色卡。手动滚动、回退、自动滚到底、停止，603 × 363 的选区得到 603 × 868 的图片，逐像素一致。测试不移动系统指针，自动滚动只在指针位于测试窗口内且遮罩有焦点时执行。macOS 和 Linux 暂未实机验证。
- 独立的 WebView2 测试窗口加载本地三天日程，向下和向上分别得到 798 × 4294 的图片。选区高 762 像素，页面实际位移 3,532 像素，两次增高误差都为 0。这个样本只比较位移和成图尺寸。
- 用已知原图构造 WebView2 页面，叠加固定顶底栏、悬浮按钮和延迟加载占位块。上下两个方向均由 810 × 762 拼成 810 × 2850，和预期逐像素一致。
- 缩小到 810 × 270 的选区后，固定顶底栏之间还剩 186 像素正文。让页面把滚轮输入积压 1.37 秒再同时处理。原先累计跳过 187 像素而失去重叠，按实际响应限制补发后只前进 75 像素，自动滚到顶，810 × 1110 的成图逐像素一致。另在同样布局上离线回放 21,228 次画面输入，两个方向、15 种步长均通过。
- 两套 CTest 均有 9 组通过，0 组失败。Windows 原生剪贴板隔离用例因 `CreateWindowStation` 返回错误 5 而跳过。独立的 `scroll_output` 使用临时目录及 Qt 离屏剪贴板，1441 × 9123 的样本分别在约 220 和 261 毫秒完成，核对 PNG、媒体库、复制、取消另存、写入失败后保留编辑内容。

可在构建目录运行 `ctest -C Release -R "^scroll" --output-on-failure`。将 `ASTERVIEWX_TEST_SCROLL_4K` 设为 `1` 可加入 4K 负载，设 `ASTERVIEWX_TEST_UI` 为已有输出目录可导出示例。真实采集单独在测试桌面运行，设置 `ASTERVIEWX_TEST_DESKTOP=1` 后执行 `asterviewx_desktop_tests scrollingScreenshotNative`。额外的同机对比、批量回放和 WebView2 实验不属于默认 CTest。

## 本地文字识别

在 Windows 11 x64 上用 Qt 5.15.16 和 Qt 6.5.10 分别构建双引擎 Release。每个版本的 `ocr_layout` 10 项、`ocr_overlay` 5 项、`ocr_viewer` 18 项、`ocr_windows` 8 项、`media` 41 项全部通过。另按自动、仅 Windows 和仅 Tesseract 三种偏好分别运行查看器和桌面专项，每组 18 + 11 项全部通过。使用合成屏幕、独立配置和 Qt 离屏剪贴板。统计包含各组初始化和清理。macOS 和 Linux 尚未在本轮实机验证。

| 测试 | 覆盖范围 |
| --- | --- |
| [文字位置](tests/OcrLayoutTests.cpp) | 中英文和标点间距、字素、从右到左的文字、倾斜行相交、短行末尾与跨行拖选 |
| [图上操作](tests/OcrOverlayTests.cpp) | 四个旋转方向、缩放、双向拖选、双击整行、平移、定位匹配、越界框选和切图 |
| [查看器](tests/OcrViewerTests.cpp) | 真正调用引擎识别透明白字、旋转裁剪、简体中文和数字，检查语言切换、图内搜索、复制、校对粘贴、UTF-8 保存、并发、GIF 暂停和旧结果丢弃 |
| [Windows 双引擎](tests/OcrWindowsTests.cpp) | 默认优先级、语言匹配、失败重试、空白页、取消、长截图中途出错、设置保存和恢复、运行中切换 |
| [桌面](tests/DesktopTests.cpp) | `ocrKeyboard`、`ocrEngineChange`、`screenshotToText`、`screenshotSelection`、`captureToolbars`、`extractVideoFrame`、`previewMenus`、`shortcutEntry` |
| [媒体回归](tests/MediaTests.cpp) | 41 项通过，含源文件和 TXT 硬链接保护 |

本机安装了 Windows 简体中文 OCR 语言包。修复后每个 Qt 版本用系统引擎额外运行了 15 轮查看器测试，中英文界面交替，覆盖 100%、125%、150%、175% 和 200% 缩放。每轮包括三组并发任务、十次快速切图和四个启动识别后立即关闭的窗口。30 轮均通过。把 Tesseract 5.5.6 中英文组件放入带有中文和空格的目录后，两套 Qt 的查看器与桌面专项也全部通过。

### 双引擎和离线包

- 通过替换测试任务中的 Windows 接口模拟组件缺失、缺少英语包、调用失败。三种情况下均由随包的真实 Tesseract 读出数字和坐标。实际机器只安装了简体中文 Windows OCR，手动选英文也验证了自动切换。没有卸载系统组件。
- 系统识别正常返回空白页时不重试。模拟长图第二段失败时，首段的旧结果也被丢弃。主窗口与独立预览同时打开时修改设置，验证主窗口的框选范围保留、预览仍按整图识别。
- 单独验证缺少可执行文件、模型缺失和模型损坏的目录，确认手动选择 Tesseract 时清空旧结果并禁用复制。对以上三种目录和完整包各快速切换 25 次，最终均能恢复系统识别。
- 在独立测试构建中屏蔽 WinRT 完成通知，模拟系统识别没有返回。自动模式在 30.13 秒内切换至 Tesseract 并读出数字，同时运行的仅 Windows 模式提示超时。主动取消时未调用备用引擎。
- Qt 5 ZIP 解压到含中文和空格的路径，PATH 仅保留 Windows 系统目录。验证模型、许可证和引擎依赖，运行 Windows 专项 8 项及三种模式各 29 项，共 95 项通过。

### 本轮复现并修复的问题

| 复现操作 | 原有表现 | 修复后的检查 |
| --- | --- | --- |
| 在 800 × 12800 的截图中重复绘制五行 28 像素数字 | 整图压缩后识别为空或数字残缺 | 两套引擎均读出五行，逐行检查文字位置，并检查分段交界处的文字 |
| 适应窗口后关闭 OCR、旋转横图或查看长截图 | 面板收起后图像仍偏小，旋转或长图时边缘被裁切 | 按实际可用区域重新适配，长图允许低于 10% 缩放 |
| 手动放大后开关 OCR | 缩放比例重置 | 检查开关前后视图变换一致 |
| 小窗口以英文界面打开 OCR | 自动语言名称被挤掉 | 检查组合框文字区域宽度和每个按钮边界 |
| 搜索并按回车或用“下一处”定位，然后复制 | 焦点在查找框或按钮时，剪贴板保留原内容 | 校验当前匹配、搜索框局部选区及校对副本的复制粘贴行为 |

Qt 5 离屏测试另有一项环境问题。200% 缩放下，创建原生标题栏使校对窗口丢失焦点，保存快捷键未触发。通过信号日志定位后，原生标题栏只在 Windows 平台插件下启用。相同的独立用例从 18 次失败变为 18 次通过。

密集长图专项另用 680 × 8900 合成图，按 40、45、52 像素行距分别绘制 221、197、170 行相同的八位数字。Windows 系统引擎和 Tesseract 分别按原方向和旋转 90° 裁剪识别。共检查 2352 行，逐行对照纵坐标，未发现漏行或重行。这项检查针对拼接和位置映射，不代表实际文档的文字准确率。

### 识别效果抽测

Windows 系统引擎使用微软雅黑和 Segoe UI 合成五行文字，含中文、中英混排、浅色和深色英文界面，字号为 12、16、22 和 42 像素。两个 Qt 版本各测 16 张图。参考文本和结果均经过 Unicode NFKC 规范化并移除空白，字符错误率按编辑距离总和除以参考字符总数计算。

当前缩放策略产生 192 次编辑，参考字符共 4472 个，字符错误率 4.3%。保留原始尺寸时为 8.9%。当前策略在 12 像素文字上的错误率为 7.5%，可见形近字和小数点误读。每张图缩放、识别和位置映射合计平均约 45 毫秒。样本只有四种内容，两个 Qt 版本重复了相同文本。此结果仅用于比较本机预处理方案，无法预测照片、手写、倾斜或多栏文档的表现。

### 复测

按[构建说明](docs/BUILD.md)启用 `BUILD_TESTING` 并准备运行库。带有真实识别和剪贴板操作的测试通过环境变量启用，简体中文测试还需要中文字体及语言包。下面以 Windows 构建目录为例。

```powershell
$env:ASTERVIEWX_TEST_OCR = '1'
$env:QT_QPA_PLATFORM = 'offscreen'
$env:QT_QPA_FONTDIR = "$env:SystemRoot\Fonts"
$env:QT_FORCE_STDERR_LOGGING = '1'
$build = 'build/ocr-qa/qt6'
ctest --test-dir $build -C Release -R '^ocr_' --output-on-failure
foreach ($scale in '1','1.25','1.5','1.75','2') {
  $env:QT_SCALE_FACTOR = $scale
  foreach ($language in 'zh_CN','en') {
    $env:ASTERVIEWX_TEST_LANGUAGE = $language
    & "$build/Release/asterviewx_ocr_viewer_tests.exe" -silent
    if ($LASTEXITCODE) { throw "OCR failed at $scale ($language)" }
  }
}
```

Windows 构建脚本会部署 `ocr` 目录。若直接构建 CMake 目标，请先按[部署说明](docs/OCR.md)准备组件。可将测试环境变量 `ASTERVIEWX_TEST_OCR_ENGINE` 分别设为 `auto`、`windows`、`tesseract` 重跑查看器和桌面专项。此变量只影响测试进程的临时配置。检查输出中的 `SKIP`，可用 `ctest -V` 查看每个用例的结果。

## v1.1.0 语言与设置页

- Windows 11 x64 上分别使用 Qt 5.15.16 和 Qt 6.5.10 运行媒体回归。两组均为 41 项通过，0 失败，0 跳过。设置页专项测试覆盖快捷键冲突、恢复默认和保存。
- 在 100%、125%、150%、200% 缩放下检查简体中文和英文界面。三个语言选项等宽，最长的标签选中后仍有留白，切换选项时窗口尺寸保持稳定。
- 使用独立配置连续完成“简体中文 → English → 简体中文”两次重启。每次启动后均能重新注册截图和录屏快捷键。

## v1.0.0 发布验证

[发布工作流](.github/workflows/release.yml) 在独立环境中构建，解压或安装成品后启动程序，再次启动并检查主窗口是否响应。各平台的具体结果见 [Actions 运行记录](https://github.com/GoingJack/asterviewx/actions/workflows/release.yml)。

| 环境 | 检查内容 |
| --- | --- |
| Windows x64 · Qt 6.8.3 | 生成测试视频与字幕，运行媒体回归，解压 ZIP 并在仅保留 Windows 系统路径的环境中启动。 |
| macOS 15 · Apple Silicon · Qt 6.8.3 | 原生编译，核对 ARM64、动态库、VLC 插件和本地签名，文件保护、截图标注、音频混合与 GIF 相关的 7 项测试均通过。 |
| Ubuntu 24.04 · x86_64 · Qt 5 | 生成媒体样本，在 Xvfb 中运行回归，验证桌面入口，使用 APT 安装 DEB 后启动。 |

本地使用 Qt 6.5.10、VLC 3.0.23 和发布所用的 Windows FFmpeg 7.1.1 共享库，解压精简后的 ZIP 并运行 Qt Test，39 项通过，0 失败，0 跳过。

## 本地与虚拟机测试

本轮于 2026-12-26 完成。测试用临时媒体、临时配置和独立输出目录。Qt Test 的统计包括 `initTestCase` 和 `cleanupTestCase`，同一用例的不同输入按行计数。不同构建运行的是同一批用例。

### 结果

| 环境 | 媒体回归 | 桌面集成 |
| --- | --- | --- |
| Windows 11 x64，Qt 5.15.16，libVLC 3.0.23，FFmpeg 7.1.1 | 34 通过，0 失败，0 跳过 | 6 通过，0 失败，0 跳过 |
| Windows 11 x64，Qt 6.5.10，同一套 VLC 和 FFmpeg | 34 通过，0 失败，0 跳过 | 6 通过，0 失败，0 跳过 |
| Debian 12 隔离虚拟机，Qt 5.15.8，GCC 12.2，libVLC 3，FFmpeg 5.1，Xvfb 双屏 | 34 通过，0 失败，0 跳过 | 15 通过，0 失败，0 跳过 |
| Windows Qt 5 Release 发布目录的独立副本 | 34 通过，0 失败，0 跳过 | 复制测试程序和 Qt Test DLL，清除 VLC、Qt 插件环境变量，PATH 仅保留 Windows 系统目录 |

- 文件操作覆盖原路径、硬链接、已有目标、取消、源读取失败、录屏同名冲突、截断 GIF、设备中断、重启扫描。隔离 Linux 环境另用 64 KiB 的临时文件系统触发真实写满，检查已有 PNG 保持不变，MP4 和 GIF 未发布。
- 媒体库覆盖拖放、文件对话框、独立进程命令行、重复导入、中文路径、目录扫描、300 张图、筛选和分组、顺序 / 循环 / 随机、移除与清空。验证 A 播放中预览 B 时的原件、像素和交给系统的文件路径。系统打开请求由测试拦截。
- 播放覆盖双音轨、内嵌和外挂字幕、倍速、跳转、快切文件、短时阻塞界面、渲染器切换、暂停恢复及模拟着色器失败。60 fps 和变帧率样本通过像素条码验证连续 31 次前后逐帧，还检查了进度条预览、旋转元数据、两小时以上的视频与片尾。
- Windows 实际调用 WGC 录制受控色卡，显示缩放 125%，320 × 180 逻辑选区按边缘向内取整并对齐到偶数像素，测试输出 398 × 224。解码验证首尾颜色、左右朝向、暂停和两扇遮挡窗口的排除。另用合成画面测试小选区移动、标注和撤销。4K 60 fps、竖屏及小区域覆盖编码器尺寸兼容性，未测 4K 持续实时吞吐。
- Linux 测试在无外部网络的私有 X11 会话完成。主屏 1366 × 768，副屏 1920 × 1080。覆盖两屏分区采集、全局热键、剪贴板、标注结果、虚拟声音输入、从首页启动全屏录制、热键暂停 / 继续 / 停止和录制中关闭主窗口。两种格式的全屏输出均解码为 1366 × 768。
- Windows 实机声音探测单独执行一次，约 2 秒。收到系统回环 96,480 个采样帧，麦克风 95,040 个采样帧，仅统计数量，未保存或上传音频。此次探测证明默认端点能提供数据，实际音质与物理设备长期漂移没有据此判定。

### 时长和声画同步

`asterviewx_soak` 通过与应用相同的录制服务和编码器写入，再由 PyAV 19.1 和 NumPy 独立解码。这里使用合成画面和测试脉冲，全程不打开桌面、扬声器或麦克风。

| 60 秒样本 | MP4 时长 | GIF 时长 |
| --- | ---: | ---: |
| 仅首帧后无更新 | 60.0333 秒 | 60.1000 秒 |
| 持续运动 | 60.0333 秒 | 60.1000 秒 |
| 每 23 次轮询阻塞 180 毫秒 | 60.0000 秒 | 60.0000 秒 |

计时验收线为误差不超过 1 秒。表中结果为明确设置 GIF 末帧停留时长后重跑的 6 个样本，最大绝对误差 0.10 秒。另检查了单调帧时间戳、首尾帧、无声轨及 GIF 最后一帧的 100 毫秒延时。

10 分钟 MP4 单独核对。第 120 秒起暂停 3 秒，输出有效时长 600.0000 秒。两路输入分别用 48 kHz 与 44.1 kHz，通过同一混音器输出 48 kHz 双声道 AAC。合成脉冲分别放在左右声道，每 5 秒和画面闪烁同时发生。检查实际编码后的事件数、暂停时段、音频连续性和每个同步点，最大允许偏差 150 毫秒。

| 合成输入 | 匹配事件 | 开头 | 结尾 | 最大绝对偏差 |
| --- | ---: | ---: | ---: | ---: |
| 系统声 | 120 | 10.10 ms | 9.00 ms | 10.10 ms |
| 麦克风 | 120 | 10.13 ms | 7.38 ms | 10.13 ms |

## 复现

### 样本及常规测试

按[构建指南](docs/BUILD.md)准备开发依赖。生成样本还需 Python 3 和带 lavfi、libx264、AAC、`geq`、`-display_rotation` 的 FFmpeg 命令行程序。本次使用 FFmpeg CLI 9.0.2。可用 `--ffmpeg` 传入程序路径。生成器会覆盖目标目录中的同名测试样本，请使用专用目录。

```powershell
python tests/make_media.py build/fixtures
$env:ASTERVIEWX_TEST_MEDIA = (Resolve-Path build/fixtures).Path
.\scripts\build-windows.ps1 -Test -Package
ctest --test-dir build-vs -C Release --output-on-failure
```

没有 FFmpeg 命令行程序时，也可以用 Python 的 `imageio-ffmpeg` 包生成样本。

```powershell
python -m pip install imageio-ffmpeg
$ffmpeg = python -c "import imageio_ffmpeg as m; print(m.get_ffmpeg_exe())"
python tests/make_media.py build/fixtures --ffmpeg $ffmpeg
```

必须在测试进程继承的环境里设置 `ASTERVIEWX_TEST_MEDIA`。未设置时，依赖视频样本的测试会标记跳过。可在 `Testing/Temporary/LastTest.log` 查看逐项结果。常规 CTest 不会采集桌面或音频设备。设置 `ASTERVIEWX_TEST_UI` 为已有输出目录时可导出测试窗口的截图。

### 通用组件

按[独立构建步骤](docs/BUILD.md#单独构建通用组件)运行 `ctest`，或在完整构建中使用 `ctest --test-dir build-vs -C Release -R "^(ui|media_common)$" --output-on-failure`。

- [ui](tests/UiTests.cpp) 单独链接界面库，检查静态图标资源、控件、水平和竖直滑块、提示、窗口和菜单定位。
- [media_common](tests/MediaCommonTests.cpp) 检查格式过滤、复制与导出保护、异步导入和中止、去重、播放顺序、旧版设置读取及会话保存。

### 视频进度条

运行 `asterviewx_tests timelinePixelMapping timelineClickAlignment playbackTransitions`。第一项直接检查渲染出的圆心和目标毫秒值，覆盖短片、长视频、轨道两端和超宽窗口，无需媒体样本。后两项使用上面的合成视频，验证点击、拖动、跨小时跳转和播放中旧进度延迟返回。可设置 `QT_SCALE_FACTOR` 复测不同缩放比例。

使用同一组合成视频运行 `asterviewx_tests playbackArrows`，检查播放和暂停时的 5 秒跳转、连续按键、片头片尾、拖动进度条时的按键处理和音量上下限。

### 剪贴板历史

在 Windows 11 x64 上分别用 Qt 5.15.16 和 Qt 6.5.10 验证了中英文界面、两种布局及退出后恢复。两组 `clipboard` 各通过 10 项，`clipboard_integration` 各通过 4 项，统计包含初始化和清理。原生设置页在多个缩放比例下验证了两个标签的文字高度、等宽布局和切换行为。本机不允许创建独立窗口站，`clipboard_windows` 跳过。

```powershell
ctest --test-dir build-vs -C Release -R '^clipboard' --output-on-failure
```

- `clipboard` 使用 Qt 离屏剪贴板和临时目录，覆盖首次开启、隐私标记、暂停、搜索、双栏和紧凑布局、双击复制、去重、固定、过期清理、容量限制及关闭持久化。直接粘贴使用模拟窗口，检查仅显式操作会触发粘贴，焦点或剪贴板变化会中止操作。
- `clipboard_integration` 用离屏主窗口检查托盘和右键入口、设置、图片预览及退出。两个离屏测试均不会读写桌面剪贴板。
- macOS 的 `macPlayerActivation` 检查弹窗在应用激活后立即关闭时主窗口仍保持隐藏，随后点击 Dock 可以正常恢复。桌面用例 `clipboardPopupKeepsOtherAppActive` 使用独立的前台测试进程，检查快捷弹窗能接收搜索输入，按 Esc 或再次触发快捷键后主窗口仍保持在后台、最小化或隐藏状态。
- Windows 的 `clipboard_windows` 用独立窗口站测试系统格式和隐私标记。若系统不允许创建独立窗口站，测试会跳过。可在隔离的交互会话中另行验证直接粘贴。将光标放在空白文档中，用全局快捷键打开历史，双击应只更新剪贴板。重新唤起后选择「粘贴」，应仅在原光标处插入一次。

### 桌面集成

Windows 下使用 `-DesktopTest` 可在编译部署后看到真实窗口依次打开、操作和关闭。测试使用临时配置，执行时请保持桌面解锁，不切换焦点。先按上文生成样本，然后运行以下命令。

```powershell
$env:ASTERVIEWX_TEST_MEDIA = (Resolve-Path build/fixtures).Path
$env:ASTERVIEWX_TEST_UI = (New-Item -ItemType Directory -Force build/ui-checks).FullName
.\scripts\build-windows.ps1 -DesktopTest
```

脚本临时使用 `windows` 平台插件并在退出时恢复环境设置。未设置 `ASTERVIEWX_TEST_MEDIA` 时仍会检查窗口、图片、文件搜索、设置和录屏配置。设置后还会测试视频预览、音轨、倍速、进度跳转与渲染切换。`ASTERVIEWX_TEST_UI` 可选，用于导出控件和窗口图像。该组用例不采集真实桌面或音频设备，也不写入系统剪贴板。

可在下面的倍速测试命令中追加界面用例名。这些用例均使用临时配置。

- `commonWindowFrame` 对比主窗口与文件搜索、剪贴板历史、转写、应用设置和录屏窗口的标题栏及按钮，检查全屏切换、双击还原和关闭行为。CTest 的 `window_frame` 使用离屏插件。用 Windows 原生插件运行同一用例，还会检查边角缩放、最大化工作区和关闭后重新打开的还原尺寸。
- `fileSearchIntegration` 在临时文件夹内检查文件搜索入口、最小化后还原、继续筛选和按回车打开结果。设置 `ASTERVIEWX_TEST_UI` 可导出 `file-search.png`。
- `minimumWindowSize` 覆盖主窗口收起、展开、再次收起侧栏，Windows 下检查实际的 `WM_GETMINMAXINFO` 并尝试将原生窗口缩到 120 × 80，再验证四边及四角的拖动命中区域。可设置 `QT_SCALE_FACTOR` 验证不同缩放倍率。
- `singleInstance` 启动独立进程唤起最小化和隐藏的窗口，转发带空格的中文路径，并发启动四次检查请求是否各送达一次。`concurrentLaunch` 让四个进程同时首次启动，检查只有一个主实例，并验证异常退出后可重新获取锁。使用临时目录隔离测试和正式应用。
- `independentImages`、`previewMenus`、`independentVideos` 验证工具栏快捷键、列表和文件夹右键菜单、同一张图同时打开十个窗口、同一视频同时播放、静音与进度隔离、关闭和资源回收。视频测试需要 `ASTERVIEWX_TEST_MEDIA`。

- `libraryLayout` 检查拖放提示、长文件名、搜索空状态和侧栏恢复。
- `librarySearchWidth` 在常规和最窄窗口下检查图片、视频和文件夹搜索。输入、筛选到一条或零条结果、点击清除、按退格或 Esc 时，侧栏、播放区、搜索框、排序框和列表内容区的位置与大小都应保持不变。
- `captureShortcutSettings` 检查快捷键、保留键、应用内回退与重启恢复，也检查关闭到托盘默认启用、手动禁用后重启仍生效。Windows 的 `globalShortcutTransaction` 用额外注册模拟占用，覆盖旧版未勾选全局的配置自动注册、两组快捷键互换、保存失败回退、启动冲突和重试。
- `settingsLayout` 检查设置入口、键盘与鼠标选键、错误提示、恢复默认和取消操作。`systemTray` 检查默认关闭到托盘、还原窗口、从托盘打开设置、暂停继续，以及退出前完成合成录屏并解码。桌面没有系统托盘时后者会跳过。
- Windows 的 `asterviewx_ui_tests trayMenuPlacement` 用负坐标副屏检查任务栏位于四边、图标在屏幕角落或折叠区时的菜单位置。能取得系统托盘图标位置时，`systemTray` 还会在播放器隐藏后弹出菜单，检查菜单留在工作区内且不遮挡图标，按 Esc 后正常关闭。
- Windows 的 `contextMenuPlacement` 覆盖屏幕边缘、按钮、二级菜单和高缩放下的狭小工作区。`menuWorkArea` 打开播放器菜单、标准菜单和倍速子菜单，验证它们避开任务栏，并在收到工作区或缩放变化通知后关闭。测试只在进程内模拟通知，不修改系统显示设置。
- `shiftedDigitKeys` 检查 Shift 与数字行 0–9 的组合、数字小键盘区分及 Windows 键盘布局差异。`shortcutEntry` 检查逐键预览、松开修饰键、移开焦点、重复组合和取消编辑。
- Windows 的 `occupiedShortcutRelease` 在测试对话框内模拟被占用的 `Ctrl+Shift+M` 只收到松开消息的情形，验证先松开修饰键、切换输入框和撤销。交互测试 `occupiedShortcutEntry` 需设置 `ASTERVIEWX_TEST_HOTKEYS=1` 并确保 `Ctrl+Shift+K` 可用。测试会临时占用该组合。在测试输入框按一次该组合，检查提示、保存失败后保留原键位及释放后重试。
- Windows 交互测试 `digitShortcutDelivery` 需设置 `ASTERVIEWX_TEST_HOTKEYS=1`，并确保 `Ctrl+Shift+4` 未被占用。在测试设置窗口中依次按住 Ctrl、Shift，再按 4。测试会保存并重新加载临时配置。切换到独立测试窗口后再按一次该组合，验证后台截图入口收到请求，在采集桌面之前取消。
- Windows 交互测试 `globalShortcutDelivery` 需设置 `ASTERVIEWX_TEST_HOTKEYS=1` 并单独运行。待独立测试窗口出现后，依次按 `Ctrl+Shift+A`、`Ctrl+Shift+R`，等设置页自动关闭并开始合成录屏后再按一次 `Ctrl+Shift+R`。检查后台已进入截图流程、录屏设置可用、停止后 MP4 可解码。该测试不读取桌面或声音设备。
- `recordingLayout` 检查用键盘切换 MP4 / GIF 以及设置面板的大小。
- `menuAppearance` 检查视频右键菜单和播放速度子菜单的透明圆角、勾号尺寸及 Esc 逐层关闭。设置 `ASTERVIEWX_TEST_UI` 时会将两个菜单按实际位置导出为 `menu.png`。
- `recordingPreviewAfterStop` 用合成双路音频和 1394 × 952 的选区生成 MP4。停止后检查入库、122 × 84 缩略图的行跨度和末像素、自动播放首帧及原尺寸预览，无需读取麦克风或真实桌面。
- `videoThumbnailSelection` 使用合成 MP4 验证媒体库在片长 10% 附近选择关键帧，跳过黑场、黑底小标题和纯色画面，并检查极短录屏和整段纯色视频仍有缩略图。
- `screenshotToolbarStacking` 通过鼠标命中测试验证选中马赛克、绘制、拖动工具栏、贴近屏幕边缘和全屏选区时仍能操作复制按钮。`captureToolbars` 检查窄屏布局和独立录屏控制条。
- macOS 的 `screenshotKeepsOtherAppActive` 让独立测试进程位于前台，用合成图像打开截图面板。通过系统窗口命中测试确认面板可接收点击，模拟拖选时的应用激活，再检查另存或取消后前台进程和播放器可见性是否恢复。测试不读桌面，也不写系统剪贴板。
- Windows 的 `screenshotAutoSelection` 启动独立的测试窗口，验证跨进程按钮识别、Tab 切换、单击选区、右键重选、手动拖动和像素裁剪。截图内容来自合成图像。
- `screenshotSelection`、`screenshotEditing`、`screenshotMagnifier` 和 `screenshotOutput` 使用合成图像验证选区、标注、撤销重做、取色、另存及置顶贴图。测试不读取真实桌面内容，也不会写入系统剪贴板。另存文件写入测试临时目录。

设置好 `ASTERVIEWX_TEST_MEDIA` 后，可使用合成视频验证播放功能，无需采集桌面或音频设备。

- `playbackSettings` 检查旧版设置读取、恢复默认、取消及保存后重新打开。
- `playerControls` 检查播放条布局、音量浮条、静音恢复、进度跳转、右键菜单和独立窗口的偏好同步。设置 `ASTERVIEWX_TEST_UI` 时会导出 `player-volume.png`。
- `playbackArrowFocus` 检查进度条、搜索框和列表获得焦点时的方向键行为，以及双击视频后能否直接跳转和调节音量。
- `playbackTrackMenus` 检查未加载音轨时隐藏空菜单、播放中切换音轨和外挂字幕入口。
- `playbackRateControl` 检查最小窗口布局、右键菜单的 7 档倍速、取消选择、暂停状态和设置恢复。播放中还会比较 `2×` 和 `0.5×` 的媒体进度与实际耗时。

```powershell
$env:ASTERVIEWX_TEST_DESKTOP = '1'
.\build-vs\Release\asterviewx_desktop_tests.exe playbackSettings playerControls playbackArrowFocus playbackTrackMenus playbackRateControl
Remove-Item Env:\ASTERVIEWX_TEST_DESKTOP
```

Windows 选择解锁且无人操作的测试桌面，测试中会出现播放器、色卡、遮挡窗口和模拟截图选区。请勿在录制色卡时移动或遮挡测试窗口。

```powershell
$env:ASTERVIEWX_TEST_DESKTOP = '1'
.\build-vs\Release\asterviewx_desktop_tests.exe rendererTransitions nativeCapture screenshotSelection
Remove-Item Env:\ASTERVIEWX_TEST_DESKTOP
```

仅在明确允许访问默认系统声音和麦克风时，才额外设置 `ASTERVIEWX_TEST_WASAPI=both` 并单独运行 `wasapiInputs`。它使用无声输出维持回环时钟，约 2 秒后关闭设备。默认不会运行此探测。

Linux 可在独立虚拟机中运行以下命令。使用带两个 X 屏幕的 Xvfb、xdotool、软件 OpenGL 和私有剪贴板，确保显示会话与真实桌面隔离。`ASTERVIEWX_TEST_ISOLATED=1` 会允许测试向该会话发送按键、使用剪贴板并打开测试播放器。

```bash
export ASTERVIEWX_TEST_MEDIA="$PWD/build/fixtures"
export ASTERVIEWX_TEST_DESKTOP=1 ASTERVIEWX_TEST_ISOLATED=1
export QT_X11_NO_MITSHM=1 LIBGL_ALWAYS_SOFTWARE=1
xvfb-run -a -s '-screen 0 1366x768x24 -screen 1 1920x1080x24 -nolisten tcp' \
  sh -c 'ctest --test-dir build/linux --output-on-failure && build/linux/asterviewx_desktop_tests'
```

要覆盖全部 Linux 分支，在此隔离环境中再准备以下两个条件。未设置对应环境变量时，相应用例会跳过。

- `ASTERVIEWX_TEST_TINY_FS` 指向预先准备的、空的 64 KiB 临时文件系统，测试会尝试写满该文件系统。请勿指向实际用户数据卷。
- `ASTERVIEWX_TEST_VIRTUAL_AUDIO=1` 只用于独立的 PulseAudio 测试服务器。配置两个 `module-null-sink`，在各自的 `module-sine` 上生成 440 Hz 和 660 Hz。默认输出设为第一个虚拟设备，默认输入设为第二个虚拟设备的 monitor，不接真实设备。

### 长测

用全新的输出目录。完整测试约 10 分 3 秒。加 `--timing-only` 可只跑 6 个 60 秒样本。Linux 的测试程序位于对应构建目录下，无 `.exe` 后缀。

```powershell
python -m pip install av numpy
.\build-vs\Release\asterviewx_soak.exe build/soak
python tests/check_soak.py build/soak
.\build-vs\Release\asterviewx_soak.exe --timing-only build/timing
python tests/check_soak.py --timing-only build/timing
```

## 适用范围与待验证项

- 此前的 Windows 本地发布包使用 Qt 5，GitHub Release 使用 Qt 6。
- 快速切换或释放播放器过程中，libVLC / FFmpeg 偶有视频转换、解码缓冲及 D3D 缩略图诊断。无窗口管理器的 Xvfb 偶有焦点提示。首尾像素、播放状态和位置断言均通过。磁盘写满测试预期出现写入错误。
- macOS 的自动化检查未覆盖真实屏幕、麦克风授权、多显示器和录制设备。Linux 原生 Wayland 录屏与全局热键尚未支持。
