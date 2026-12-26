<img src="resources/app-mark.png" width="72" align="right" alt="">

# AsterViewX

[简体中文](README.md) · **English**

[![Latest release](https://img.shields.io/github/v/release/GoingJack/asterviewx?label=release&color=5262ea)](https://github.com/GoingJack/asterviewx/releases/latest)
[![Build status](https://github.com/GoingJack/asterviewx/actions/workflows/release.yml/badge.svg)](https://github.com/GoingJack/asterviewx/actions/workflows/release.yml)

AsterViewX is a desktop media player for Windows, macOS, and Linux. Step through a video frame by frame, compare local files in separate windows, annotate screenshots, and record your screen.

[Download](#download-and-install) · [Keyboard shortcuts](#keyboard-shortcuts) · [User guide (中文)](docs/USAGE.md) · [Build guide (中文)](docs/BUILD.md) · [Issues](https://github.com/GoingJack/asterviewx/issues)

![AsterViewX paused at 01:23 with thumbnails, durations, and favorites in the library](docs/images/player-en.png)

## Download and install

| Platform | Download | Setup |
| --- | --- | --- |
| Windows x64 | [ZIP archive][windows] | Extract the entire archive and run `asterviewx.exe`. Screen recording requires Windows 10 version 1903 or later. |
| macOS 13+ · Apple Silicon | [App bundle][macos] | Unzip and move `AsterViewX.app` to Applications. The app is ad hoc signed and has not been notarized by Apple. Grant screen recording and microphone permissions as needed. |
| Ubuntu 24.04 · x86_64 | [DEB package][linux] | In the download directory, run `sudo apt install ./AsterViewX-linux-amd64.deb`. Use an X11 session for screenshots, recording, and global shortcuts. |

[SHA-256 checksums][checksums] · [All releases](https://github.com/GoingJack/asterviewx/releases)

## Quick start

- **Browse your library.** Drop files or folders into the window. Click a video to preview it or double-click to play. Search by filename, mark favorites, and resume playback. Removing an item from the library leaves the original file on disk.
- **Compare frames.** Press `Ctrl+N` to open the current video or image in a separate window. Open the same file more than once to compare playback positions or zoom levels. You can also change speed, switch audio tracks, and load external subtitles.
- **Annotate a screenshot.** Hover over a window or control and click to select it, or drag to select an area. Add arrows, text, or pixelation. Press `Enter` to save a PNG and copy it, or `Ctrl+T` to pin it on screen.
- **Record your screen.** Capture a region or the entire screen. MP4 supports 30 or 60 fps for up to 30 minutes, with optional system and microphone audio. Silent GIFs run at 10 fps for up to 3 minutes.

<p>
  <img src="docs/images/annotation-en.png" width="58%" alt="Screenshot annotations pointing to the button that opens a new window">
  <img src="docs/images/record-en.png" width="40%" alt="Screen recording settings for capture area, format, audio, and destination">
</p>

## Keyboard shortcuts

| Action | Windows / Linux | macOS |
| --- | --- | --- |
| Open files / Search library | `Ctrl+O` / `Ctrl+F` | `⌘O` / `⌘F` |
| Open in a new window | `Ctrl+N` | `⌘N` |
| Play / Pause | `Space` | `Space` |
| Previous / Next frame | `D` / `F` | `D` / `F` |
| Take a screenshot | `Ctrl+Shift+A` | `⌘⇧A` |
| Open recording setup / Stop and save | `Ctrl+Shift+R` | `⌘⇧R` |
| Application settings | `Ctrl+,` | `⌘,` |

Screenshot and recording shortcuts work globally while AsterViewX is running. Change them in **Application settings**. If another app intercepts a shortcut, use the keyboard button beside the field to check for conflicts. By default, closing the main window keeps the app running. Choose **Quit AsterViewX** from the system tray or menu bar to exit.

**Interface language** — In v1.1.0 and later, open **Application settings → Language** and select **System default**, **简体中文**, or **English**. Choose **Save and restart** to switch now, or **Save** to apply the change on the next launch.

## Development and feedback

AsterViewX is built with C++17, Qt, libVLC, and FFmpeg. See [third-party components](docs/THIRD_PARTY.md) and the Chinese [build guide](docs/BUILD.md), [test results](TESTING.md), and [roadmap](ROADMAP.md).

When [reporting an issue](https://github.com/GoingJack/asterviewx/issues/new), include the app version, operating system, steps to reproduce, and what happened. Remove personal information from screenshots and logs before sharing them.

[windows]: https://github.com/GoingJack/asterviewx/releases/latest/download/AsterViewX-windows-x64.zip
[macos]: https://github.com/GoingJack/asterviewx/releases/latest/download/AsterViewX-macos-arm64.zip
[linux]: https://github.com/GoingJack/asterviewx/releases/latest/download/AsterViewX-linux-amd64.deb
[checksums]: https://github.com/GoingJack/asterviewx/releases/latest/download/SHA256SUMS
