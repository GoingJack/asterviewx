# 图片文字识别（OCR）

[使用指南](USAGE.md#本地文字识别) · [构建说明](BUILD.md) · [测试记录](../TESTING.md)

## 方案选择

识别在本机执行。打开图片和浏览缩略图不启动识别。点击 OCR 后，当前查看器进入文字模式，翻图时继续识别新图片。退出文字模式后停止。应用不上传图片、下载模型或建立文字索引。

| 方案 | 适合的场景 | AsterViewX 的选择 |
| --- | --- | --- |
| [Windows.Media.Ocr](https://learn.microsoft.com/en-us/uwp/api/windows.media.ocr) | 已安装 OCR 语言包的 Windows 机器，可获得行、词和位置 | Windows 默认方案。微软仅正式支持具有包身份的桌面应用，本机 Windows 11 免安装版通过了测试。其他机器可使用下面的便携组件。 |
| [Apple Vision](https://developer.apple.com/documentation/vision/recognizing-text-in-images) | 本机多语言扫描、文字定位 | macOS 使用精确模式，支持自动语言检测。中文连续文本可能只返回整行的位置。 |
| [Tesseract 5](https://tesseract-ocr.github.io/tessdoc/Command-Line-Usage.html) | Linux 桌面和需要自带语言模型的离线环境 | 使用 PNG 输入和 TSV 输出，解析行和词框。Ubuntu 通过包管理器提供，Windows 可直接带在程序目录中。 |
| [PaddleOCR](https://paddlepaddle.github.io/PaddleX/3.3/en/module_usage/tutorials/ocr_modules/text_recognition.html) | 复杂排版、竖排字、手写和其他专门任务 | 需要额外的推理运行库、文字检测和识别模型。本次优先控制部署体积，未引入。 |

交互参考了 [Apple 实况文本](https://support.apple.com/en-lamr/guide/photos/pht6bc6bd5f5/mac)的图上拖选、[Windows 截图工具](https://support.microsoft.com/en-gb/windows/apps/use-snipping-tool-to-capture-screenshots)的局部复制与全文复制，以及 [PowerToys 文本提取器](https://learn.microsoft.com/zh-cn/windows/powertoys/text-extractor)的区域提取。对长截图、多栏文档或只有几行需要识别的表格，推荐直接框选目标区域。当前导出为纯文本，表格的行列结构不会保留。

## 安装与语言

### Windows

先在查看器点击 **OCR**。自动模式优先使用已安装的简体中文识别包来处理中文和拉丁字母混排。没有简体中文包时会尝试系统首选语言和其他已安装的语言。下拉列表可以手动切换。缺少目标语言时，可在 Windows 设置中添加该语言的 OCR 功能，参阅[微软的语言包说明](https://learn.microsoft.com/zh-cn/windows/powertoys/text-extractor)。

需要免安装部署时，可把 [Tesseract 5 x64](https://github.com/tesseract-ocr/tesseract/releases) 运行文件及 [tessdata_fast 模型](https://github.com/tesseract-ocr/tessdata_fast)放在以下位置。请保留配套 DLL 和许可文件。无需安装 Python、服务或设置 PATH。

```text
AsterViewX/
  asterviewx.exe
  ocr/
    tesseract.exe
    *.dll
    tessdata/
      chi_sim.traineddata
      eng.traineddata
```

程序检测到 `ocr/tesseract.exe` 时优先使用该副本。将整个 `ocr` 目录移出程序目录即可切回系统引擎。默认构建不下载或捆绑第三方 OCR 文件。Tesseract 自动模式在两个模型都存在时使用 `chi_sim+eng`，也可以手动切换。中文段落中夹杂少量英文时可比较“自动”和简体中文的识别效果。

### macOS 和 Ubuntu

macOS 13 及以上使用系统提供的 Vision。Ubuntu 的 DEB 包声明了 `tesseract-ocr`、`tesseract-ocr-chi-sim` 和 `tesseract-ocr-eng` 运行依赖。从源码构建时可以单独安装这些包。其他语言如日语可安装 `tesseract-ocr-jpn`，然后重新识别。安装所需软件和语言包后，识别期间可以断网。

## 实现和限制

- [OcrJob](../src/OcrJob.cpp) 在工作线程中按原始像素裁剪、旋转和缩放。小图最多放大两倍。单次识别的长边最多为 3960 像素，另加边距。放大查看器仅改变显示尺寸。框选后用原图区域重新计算，可保留更多小字细节。
- 高度超过 3960 像素且至少为宽度两倍的长截图按宽度选取缩放比例，再从上到下分段识别。每段边界向邻段多取 96 个原图像素，按文字所在行的位置拼接。单次任务最多分 16 段。特别长的图片仍会缩小，识别也需要更长时间。
- [OcrLayout](../src/OcrLayout.cpp) 根据词框、文字种类和间距拼接每行，按字素估算词内选区。字体宽度、倾斜和文字方向会影响选区边界。多栏顺序由引擎决定，竖排、手写和密集表格可能识别不全。
- [OcrOverlay](../src/OcrOverlay.cpp) 叠加可选文字，缩放和拖动画面会同步更新。复制图片和导出图片均使用原画面，不包含文字标记。
- [OcrPanel](../src/OcrPanel.cpp) 每个窗口同时运行一个任务。快速切图、旋转或切换语言时合并待处理请求，丢弃旧结果。GIF 在识别期间暂停，关闭面板后继续播放。
- 截图、贴图和剪贴板图片在内存中打开，不会自动保存或加入媒体库。视频帧使用播放器原有的取帧路径，VLC 原生渲染器取帧时会使用临时 PNG。只有主动复制或保存才会输出识别文本。校对窗口编辑独立副本，关闭前请先复制或保存。
- 使用 UTF-8 导出 TXT。程序检查源文件和硬链接，写入成功后才提交目标文件。请仔细核对识别出的金额、联系方式及大小写相近的字符。
