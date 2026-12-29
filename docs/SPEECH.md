# 离线音视频转文字

[使用步骤](USAGE.md#离线音视频转文字) · [离线构建](BUILD.md#离线转写组件) · [第三方许可](THIRD_PARTY.md)

发行包内置 **whisper.cpp 1.9.6、Whisper Tiny 多语言 Q5_1 和 Silero VAD 6.2.0**。第一次使用就能离线识别。下面是实际运行界面，示例来自本机合成的普通话会议录音。

![选择中文后，会议视频的识别结果按起始时间排列，可复制或保存为 TXT 和 SRT](images/speech-zh.png)

## 选型

目标是普通电脑用 CPU 处理本地视频和录音，中文、英文共用一份权重。在没有指定包体上限的情况下，优先选能直接打包、首次使用无需额外安装的最小多语言配置。

| 候选 | 公开模型大小 | 取舍 |
| --- | ---: | --- |
| [Whisper Tiny Q5_1](https://huggingface.co/ggerganov/whisper.cpp/blob/main/ggml-tiny-q5_1.bin) | 32.2 MB | 默认。多语言，模型提供段落时间，可直接导出字幕。小模型易错同音词。 |
| [Whisper Base Q5_1](https://huggingface.co/ggerganov/whisper.cpp/blob/main/ggml-base-q5_1.bin) | 59.7 MB | 可选。实测普通话长样本错字更少，耗时和内存更高。 |
| [Vosk Small](https://alphacephei.com/vosk/models) | 中文包 42 MB，美式英语包 40 MB | 可用于流式识别，中英文需要两份模型。 |
| [SenseVoice INT8，sherpa-onnx 2025-09-09](https://huggingface.co/csukuangfj/sherpa-onnx-sense-voice-zh-en-ja-ko-yue-int8-2025-09-09/blob/main/model.int8.onnx) | 237 MB | 覆盖中英粤日韩，模型单文件已超过本次完整 Windows ZIP。 |

表中 MB 使用上游公布的十进制大小，Vosk 列的是下载包。下面只对实际运行过的两个 Whisper 模型比较速度和识别结果。[whisper.cpp](https://github.com/ggml-org/whisper.cpp/tree/v1.9.6) 作为静态库编译，复用其 VAD 实现和 [885 KB 的 Silero 权重](https://huggingface.co/ggml-org/whisper-vad/blob/main/ggml-silero-v6.2.0.bin)，无需额外的 Python、ONNX、CUDA 或 FFmpeg 命令行程序。

## 运行路径

- [解码器](../src/speech/SpeechAudio.cpp)只打开一个本地文件，限制容器类型，禁止 FFmpeg 再打开外部资源。多轨时可选麦克风、原声或配音所在的音轨，自动模式使用默认或最佳音轨。只解码所选的一轨，通过已有的 swresample 转成 16 kHz 单声道浮点采样。保留音轨相对于视频的起始延迟和时间戳间隙。
- [后台任务](../src/speech/SpeechJob.cpp)按需加载并校验权重。每次最多缓存 30 秒待推理 PCM，约 1.83 MiB。模型工作区和已识别文本另计。推理使用 1 至 6 个 CPU 线程，结束即释放。人声检测跳过静音，优先在停顿处分段。长停顿前后分别识别，自动模式可重新判断语言。
- [人声增强](../src/speech/SpeechFocus.cpp)默认关闭。开启后，复用 FFmpeg 的频谱变换，以 32 毫秒为一帧，用相邻帧的低分位能量估计各频段的持续背景声，减弱伴奏和低频轰鸣。每个 30 秒窗口约增加 5.5 MiB 音频及频谱缓冲。语音检测和识别共用增强后的音频，停顿合并上限从 1.5 秒降到 0.9 秒。遇到异常长的循环文字时，较长片段会拆开重试一次，仍有循环的行会被跳过。
- [转写窗口](../src/speech/SpeechDialog.cpp)逐段接收结果，支持中途取消、手动校对和导出。取消勾选可跳过歌词或旁白，重新勾选即可恢复。导出字幕会重新编号，保留原始时间。识别全程不生成临时音频。选择保存时通过临时文件原子提交，禁止覆盖输入媒体。复制会写入系统剪贴板。
- 不接收网络地址或播放列表。应用没有转写服务端、在线回退或运行时模型下载。网络挂载卷、系统文件选择器、剪贴板同步等由操作系统管理。严格隔离时请使用本地磁盘，不要把结果复制到开启云同步的剪贴板。

## 测量结果

Windows 11 x64，Ryzen 9 9950X3D，MSVC Release，Qt 5.15.16，FFmpeg 7.1.1，只用 CPU。每行分别启动三个测试进程，取任务耗时中位数，包含权重校验、模型初始化、解码、识别和释放。峰值为采样到的测试进程最大工作集，含 Qt。操作系统文件缓存可能已预热。

| 输入 | 模型与语言 | 耗时 | 音频时长 ÷ 耗时 | 峰值工作集 |
| --- | --- | ---: | ---: | ---: |
| 79.72 秒普通话 WAV | Tiny，指定中文 | 1.099 秒 | 72.5 倍 | 154.9 MiB |
| 同一段 WAV | Tiny，自动 | 1.374 秒 | 58.0 倍 | 147.7 MiB |
| 同一段 WAV | Base，指定中文 | 1.825 秒 | 43.7 倍 | 203.6 MiB |
| 14.07 秒 MP4，48 kHz 双声道 AAC | Tiny，指定中文 | 0.390 秒 | 36.1 倍 | 151.3 MiB |
| 15.08 秒英语 MP3 | Tiny，自动 | 0.504 秒 | 29.9 倍 | 142.7 MiB |

使用本机 Windows SAPI 的 Huihui、Zira 合成清晰语音。79.72 秒样本有 6 段普通话，涉及会议、天气、图书馆等。去掉标点与空白、统一数字“10、3、9”的写法后，参考文字共 243 字。指定中文时，Tiny 的字符编辑距离为 13（5.35%），Base 为 7（2.88%）。例如 Tiny 把“湖边”写成“胡编”。另将长样本拼接成 318.88 秒，Tiny 指定中文单次耗时 3.855 秒，峰值工作集 154.8 MiB。测试不能代表真实会议、方言、音乐背景或其他硬件上的效果。自动模式有时会混用简繁体。

**包体对照**　用相同的 Windows Qt 5、VLC、FFmpeg、OCR 和运行库，以相同 ZIP 压缩设置打包。关闭转写为 104,286,478 字节（99.46 MiB），启用后为 135,552,451 字节（129.27 MiB），增加 29.82 MiB。两者均含原有的 OCR 模型，启用版只附带 Tiny 和 VAD。正式 CI 使用的 Qt 6 及其他平台的完整包大小会不同。

## 讲话与伴奏同时出现

普通话建议固定选择「中文」。麦克风或解说有独立音轨时，直接选这条音轨。只有一条混合音轨时可以试用「人声增强」。原声清晰时建议关闭，以免损失轻声或短句。合唱、其他说话人和目标人声在同一轨道时，无法可靠地只保留某一个人的声音。

在上述 79.72 秒合成语音上叠加一段原创无歌词伴奏，按整段均方根电平配比，保持不削波。另用 26 秒的合成车站通知复测。下表为指定中文后的字符错误率，越低越好。字符错误率把插入、删除和替换都算入，出现大量重复时可能超过 100%。

| 样本 | Tiny 原声 | Tiny 增强 | Base 原声 | Base 增强 |
| --- | ---: | ---: | ---: | ---: |
| 人声比伴奏响 10 dB | 8.2% | 6.6% | 4.5% | 4.1% |
| 人声与伴奏等强 | 27.2% | 18.5% | 14.0% | 14.4% |
| 伴奏比人声响 5 dB | 114.8% | 49.4% | 43.6% | 30.9% |
| 车站通知与伴奏等强 | 28.7% | 26.4% | 13.8% | 11.5% |

这组测试中，纯伴奏、带限噪声和扫频都未生成字幕，增强前后相同。中英文两人等强重叠时仍有严重漏识别和串词。增强并非每次都更准，尤其在强混响或很轻的声音上。以上只反映本机合成样本，不代表实际视频的准确率。

## 离线部署

保留整个 `speech` 目录，包括 `ggml-tiny-q5_1.bin`、`ggml-silero-v6.2.0.bin` 和 `LICENSE-whisper.txt`。Windows 下位于可执行文件旁，macOS 在应用包的 `Contents/Resources` 下，Ubuntu 在 `/usr/share/asterviewx` 下。x64 转写需要 AVX2、FMA、F16C。Apple Silicon 使用 ARM CPU 路径。

需要 Base 时，解压[可选模型包](https://github.com/GoingJack/asterviewx/releases/latest/download/AsterViewX-Speech-Base-Q5_1.zip)，用离线介质复制其中的 `ggml-base-q5_1.bin` 到下列位置之一，再重新打开转写窗口即可选择模型。文件名和 SHA-256 必须与[清单](../cmake/SpeechFiles.cmake)一致。Windows 便携版可直接放在随包的 `speech` 文件夹内。

| 系统 | 用户级可选模型目录（默认配置） |
| --- | --- |
| Windows | `%LOCALAPPDATA%\AsterViewX\AsterViewX\speech` |
| macOS | `~/Library/Application Support/AsterViewX/AsterViewX/speech` |
| Linux | `~/.local/share/AsterViewX/AsterViewX/speech` |

## 回归测试

构建时指定 `-DBUILD_TESTING=ON -DASTER_SPEECH=ON`。下例采用已部署 Qt、FFmpeg 和 VLC 运行库的 Windows Release 测试目录。在测试机上生成额外样本需要 FFmpeg 命令行工具，播放器本身不调用它。

```powershell
$env:ASTERVIEWX_TEST_MEDIA = "$PWD/build/speech-media"
python tests/make_media.py $env:ASTERVIEWX_TEST_MEDIA
ctest --test-dir build/speech-qt5 -C Release -R speech --output-on-failure
```

`speech_audio` 验证重采样、尾部排空、取消、无效文件及网络拒绝。测试在本机回环地址监听，直接 URL 和内嵌 HTTP 地址的 HLS 都必须返回错误且没有连接。`speech` 用固定源码包内的英语演讲样本验证真实推理，另测延迟音轨、多窗口分段、无音轨、静音、模型损坏、取消重试、界面入口、UTF-8 文本和跨 24 小时的 SRT。两套测试均不下载素材。

可单独运行 `asterviewx_speech_tests.exe benchmarkFile`，环境变量 `ASTERVIEWX_SPEECH_FILE` 指定绝对路径，`ASTERVIEWX_SPEECH_LANG` 填 `zh`、`en` 或 `auto`，设置 `ASTERVIEWX_SPEECH_BASE=1` 可选用开发目录内的 Base，设置 `ASTERVIEWX_SPEECH_FOCUS=1` 可开启增强。对照组需移除相应环境变量。该测量命令会在终端打印识别文本，请使用非敏感样本。
