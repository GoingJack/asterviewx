# 图片文字识别（OCR）

[使用指南](USAGE.md#本地文字识别) · [构建说明](BUILD.md) · [测试记录](../TESTING.md)

## 方案选择

识别在本机执行。打开图片和浏览缩略图不启动识别。点击 OCR 后，当前查看器进入文字模式，翻图时继续识别新图片。退出文字模式后停止。应用不上传图片、下载模型或建立文字索引。

| 方案 | 适合的场景 | AsterViewX 的选择 |
| --- | --- | --- |
| [Windows.Media.Ocr](https://learn.microsoft.com/en-us/uwp/api/windows.media.ocr) | 已安装 OCR 语言包的 Windows 机器，可获得行、词和位置 | Windows 首选引擎。微软仅正式支持具有包身份的桌面应用，本机 Windows 11 免安装版通过了测试。不可用时自动切换到 Tesseract。 |
| [Apple Vision](https://developer.apple.com/documentation/vision/recognizing-text-in-images) | 本机多语言扫描、文字定位 | macOS 使用精确模式，支持自动语言检测。中文连续文本可能只返回整行的位置。 |
| [Tesseract 5](https://tesseract-ocr.github.io/tessdoc/Command-Line-Usage.html) | Linux 桌面和需要自带语言模型的离线环境 | 解析 TSV 中的行和词框。Ubuntu 通过包管理器提供，Windows 版内置独立程序及中英文模型。 |
| [PaddleOCR](https://paddlepaddle.github.io/PaddleX/3.3/en/module_usage/tutorials/ocr_modules/text_recognition.html) | 复杂排版、竖排字、手写和其他专门任务 | 需要额外的推理运行库、文字检测和识别模型。本次优先控制部署体积，未引入。 |

交互参考了 [Apple 实况文本](https://support.apple.com/en-lamr/guide/photos/pht6bc6bd5f5/mac)的图上拖选、[Windows 截图工具](https://support.microsoft.com/en-gb/windows/apps/use-snipping-tool-to-capture-screenshots)的局部复制与全文复制，以及 [PowerToys 文本提取器](https://learn.microsoft.com/zh-cn/windows/powertoys/text-extractor)的区域提取。对长截图、多栏文档或只有几行需要识别的表格，推荐直接框选目标区域。当前导出为纯文本，表格的行列结构不会保留。

## 安装与语言

### Windows

在主窗口按 `Ctrl+,` 打开 **应用设置 → 常规 → OCR 识别引擎**。保存后立即生效，恢复默认会重新选中自动模式。

| 引擎设置 | 行为 |
| --- | --- |
| 自动（优先使用 Windows） | 每次先检查 Windows。系统组件不可用、缺少所选语言、创建引擎失败、识别报错或单次系统识别超过 30 秒，尝试本地 Tesseract。 |
| 仅使用 Windows OCR | 只列出系统已安装的识别语言。不可用时提示检查系统组件，不启动 Tesseract。 |
| 仅使用 Tesseract | 只使用程序目录中的模型，可在没有 Windows OCR 的电脑上运行。缺失时提示恢复 `ocr` 文件夹。 |

查看器面板的“自动”控制**识别语言**。Windows 优先使用已安装的简体中文包来处理中文和拉丁字母混排，其次尝试系统首选语言和其他已安装的语言。Tesseract 的自动模式在两个模型都存在时使用 `chi_sim+eng`。如果系统只有英文包而图片含中文，请在识别面板中选简体中文，自动引擎会调用对应的本地模型。还可在 Windows 设置中添加更多 [OCR 语言包](https://learn.microsoft.com/zh-cn/windows/powertoys/text-extractor)。

自动模式合并两套引擎的语言列表。指定语言后，只会使用能处理该语言的模型，例如 `en-US` 对应 `eng`，简体和繁体中文分别匹配。切换引擎设置时保留识别区域，语言恢复为自动。面板顶部显示实际引擎，悬停可查看自动切换的原因。窄小窗口也可悬停在语言框上查看。长截图中途出错会用备用引擎重识别整页，避免混合不同引擎的行和坐标。取消操作和正常返回空白结果都不会触发切换。

Windows x64 打包脚本会生成以下目录。完整解压即可使用，无需安装 Python、服务或设置 PATH。只从应用目录启动 Tesseract，运行期间不下载引擎或模型。

```text
AsterViewX/
  asterviewx.exe
  ocr/
    tesseract.exe
    doc/
      AUTHORS
      LICENSE
      leptonica-license.txt
    tessdata/
      LICENSE
      chi_sim.traineddata
      eng.traineddata
```

Windows 包中的 Tesseract 静态链接 Leptonica，接收内存中的灰度 PGM 图像，不需要额外图像编解码 DLL。Linux 仍使用 PNG 输入。程序通过标准输入和输出传递图像和 TSV 结果。需要重新生成组件时见[构建说明](BUILD.md#windows-x64)及[第三方许可](THIRD_PARTY.md)。

### macOS 和 Ubuntu

macOS 13 及以上使用系统提供的 Vision。Ubuntu 的 DEB 包声明了 `tesseract-ocr`、`tesseract-ocr-chi-sim` 和 `tesseract-ocr-eng` 运行依赖。从源码构建时可以单独安装这些包。其他语言如日语可安装 `tesseract-ocr-jpn`，然后重新识别。安装所需软件和语言包后，识别期间可以断网。

## 实现和限制

- [OcrJob](../src/ocr/OcrJob.cpp) 在工作线程中按原始像素裁剪、旋转和缩放。小图最多放大两倍。单次识别的长边最多为 3960 像素，另加边距。放大查看器仅改变显示尺寸。框选后用原图区域重新计算，可保留更多小字细节。
- 高度超过 3960 像素且至少为宽度两倍的长截图按宽度选取缩放比例，再从上到下分段识别。每段边界向邻段多取 96 个原图像素，按文字所在行的位置拼接。单次任务最多分 16 段。特别长的图片仍会缩小，识别也需要更长时间。
- [OcrLayout](../src/ocr/OcrLayout.cpp) 根据词框、文字种类和间距拼接每行，按字素估算词内选区。字体宽度、倾斜和文字方向会影响选区边界。多栏顺序由引擎决定，竖排、手写和密集表格可能识别不全。
- [OcrOverlay](../src/ocr/OcrOverlay.cpp) 叠加可选文字，缩放和拖动画面会同步更新。复制图片和导出图片均使用原画面，不包含文字标记。
- [OcrPanel](../src/ocr/OcrPanel.cpp) 每个窗口同时运行一个任务。快速切图、旋转或切换语言时合并待处理请求，丢弃旧结果。GIF 在识别期间暂停，关闭面板后继续播放。
- 截图、贴图和剪贴板图片在内存中打开，不会自动保存或加入媒体库。视频帧使用播放器原有的取帧路径，VLC 原生渲染器取帧时会使用临时 PNG。只有主动复制或保存才会输出识别文本。校对窗口编辑独立副本，关闭前请先复制或保存。
- 使用 UTF-8 导出 TXT。程序检查源文件和硬链接，写入成功后才提交目标文件。请仔细核对识别出的金额、联系方式及大小写相近的字符。
