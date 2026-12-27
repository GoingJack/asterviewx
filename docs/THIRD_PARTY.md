# Third-party software

AsterViewX uses the following components. The Windows and macOS archives ship shared libraries and plugins. The Ubuntu package uses libraries installed by the package manager.

| Component | Upstream sources and notices |
| --- | --- |
| Qt | [Qt 6.8.3 sources](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/) · [Qt licensing](https://www.qt.io/licensing/open-source-lgpl-obligations) |
| libVLC and VLC plugins | [VideoLAN 3.0.23 distribution and sources](https://download.videolan.org/pub/videolan/vlc/3.0.23/) · [VideoLAN licensing](https://www.videolan.org/legal.html) |
| FFmpeg for Windows | [Gyan 7.1.1 shared build](https://github.com/GyanD/codexffmpeg/releases/tag/7.1.1) · [FFmpeg source](https://github.com/FFmpeg/FFmpeg/tree/db69d06eee) · See `FFmpeg-README.txt` for build configuration and license. |
| FFmpeg for macOS | [FFmpeg 7.1.1](https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz) · [dav1d 1.5.4](https://download.videolan.org/pub/videolan/dav1d/1.5.4/) · [Build script](https://github.com/GoingJack/asterviewx/blob/main/scripts/build-ffmpeg-macos.sh) |
| Microsoft Visual C++ runtime | [Visual Studio 2022 redistributable files](https://learn.microsoft.com/en-us/visualstudio/releases/2022/redistribution) |
| Tesseract OCR (Ubuntu package, optional Windows runtime) | [Tesseract sources and license](https://github.com/tesseract-ocr/tesseract) · [tessdata_fast language models and license](https://github.com/tesseract-ocr/tessdata_fast) · [Deployment notes](OCR.md) |

[GNU LGPL 2.1](https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html) · [GNU LGPL 3](https://www.gnu.org/licenses/lgpl-3.0.html) · [GNU GPL 2](https://www.gnu.org/licenses/old-licenses/gpl-2.0.html) · [GNU GPL 3](https://www.gnu.org/licenses/gpl-3.0.html)
