# Third-party software

AsterViewX uses the following components. The Windows and macOS archives ship shared libraries and plugins. The Ubuntu package uses libraries installed by the package manager.

| Component | Upstream sources and notices |
| --- | --- |
| Offline speech recognition | [whisper.cpp v1.9.6 and ggml](https://github.com/ggml-org/whisper.cpp/tree/v1.9.6), [OpenAI Whisper](https://github.com/openai/whisper) [quantized multilingual weights](https://huggingface.co/ggerganov/whisper.cpp/tree/main), [Silero VAD](https://github.com/snakers4/silero-vad) [6.2.0 weights](https://huggingface.co/ggml-org/whisper-vad/tree/main). MIT notices are included in `speech/LICENSE-whisper.txt`. |
| Qt | [Qt 6.8.3 sources](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/) · [Qt licensing](https://www.qt.io/licensing/open-source-lgpl-obligations) |
| libVLC and VLC plugins | [VideoLAN 3.0.23 distribution and sources](https://download.videolan.org/pub/videolan/vlc/3.0.23/) · [VideoLAN licensing](https://www.videolan.org/legal.html) |
| FFmpeg for Windows | [Gyan 7.1.1 shared build](https://github.com/GyanD/codexffmpeg/releases/tag/7.1.1) · [FFmpeg source](https://github.com/FFmpeg/FFmpeg/tree/db69d06eee) · See `FFmpeg-README.txt` for build configuration and license. |
| FFmpeg for macOS | [FFmpeg 7.1.1](https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz) · [dav1d 1.5.4](https://download.videolan.org/pub/videolan/dav1d/1.5.4/) · [Build script](https://github.com/GoingJack/asterviewx/blob/main/scripts/build-ffmpeg-macos.sh) |
| Microsoft Visual C++ runtime | [Visual Studio 2022 redistributable files](https://learn.microsoft.com/en-us/visualstudio/releases/2022/redistribution) |
| Tesseract OCR | Windows bundles [Tesseract 5.5.6](https://github.com/tesseract-ocr/tesseract/tree/5.5.6) under [Apache-2.0](https://github.com/tesseract-ocr/tesseract/blob/5.5.6/LICENSE). See `ocr/doc/LICENSE` and `ocr/doc/AUTHORS`. Ubuntu installs Tesseract through the system package manager. |
| Tesseract models for Windows | [tessdata_fast](https://github.com/tesseract-ocr/tessdata_fast/tree/87416418657359cb625c412a48b6e1d6d41c29bd), Simplified Chinese (`chi_sim`) and English (`eng`). [Apache-2.0](https://github.com/tesseract-ocr/tessdata_fast/blob/87416418657359cb625c412a48b6e1d6d41c29bd/LICENSE) is included in `ocr/tessdata/LICENSE`. |
| Leptonica for Windows | [Leptonica 1.87.0](https://github.com/DanBloomberg/leptonica/tree/1.87.0), statically linked into the OCR executable. See the [BSD 2-Clause license](https://github.com/DanBloomberg/leptonica/blob/1.87.0/leptonica-license.txt) and the copyright notice, conditions and disclaimer in `ocr/doc/leptonica-license.txt`. |

The [Windows OCR build script](https://github.com/GoingJack/asterviewx/blob/main/scripts/build-ocr-windows.ps1) compiles unmodified upstream sources with the LSTM engine enabled. The standalone executable receives pixels through standard input. The build disables optional image codec libraries, URL retrieval and archive support. Keep the notices above with the OCR files when redistributing the Windows package.

[GNU LGPL 2.1](https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html) · [GNU LGPL 3](https://www.gnu.org/licenses/lgpl-3.0.html) · [GNU GPL 2](https://www.gnu.org/licenses/old-licenses/gpl-2.0.html) · [GNU GPL 3](https://www.gnu.org/licenses/gpl-3.0.html)
