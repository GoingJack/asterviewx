<img src="resources/app-mark.png" width="72" align="right" alt="">

# AsterViewX

[简体中文](README.md) · **English**

[![Latest release](https://img.shields.io/github/v/release/GoingJack/asterviewx?label=release&color=5262ea)](https://github.com/GoingJack/asterviewx/releases/latest)
[![Build status](https://github.com/GoingJack/asterviewx/actions/workflows/release.yml/badge.svg)](https://github.com/GoingJack/asterviewx/actions/workflows/release.yml)

AsterViewX is a desktop media player for Windows, macOS, and Linux. Step through a video frame by frame, compare files in separate windows, annotate screenshots, and record your screen. You can also extract text from images and find earlier copies in clipboard history.

[Download](#download-and-install) · [Clipboard history](#clipboard-history) · [Image OCR](#copy-text-from-images) · [Keyboard shortcuts](#keyboard-shortcuts) · [User guide (中文)](docs/USAGE.md) · [Build guide (中文)](docs/BUILD.md) · [Issues](https://github.com/GoingJack/asterviewx/issues)

![AsterViewX paused at 01:23 with thumbnails, durations, and favorites in the library](docs/images/player-en.png)

## Download and install

| Platform | Download | Setup |
| --- | --- | --- |
| Windows x64 | [ZIP archive][windows] | Extract the entire archive and run `asterviewx.exe`. Screen recording requires Windows 10 version 1903 or later. |
| macOS 13+ · Apple Silicon | [App bundle][macos] | Unzip and move `AsterViewX.app` to Applications. The app is ad hoc signed and has not been notarized by Apple. Grant screen recording and microphone permissions as needed. |
| Ubuntu 24.04 · x86_64 | [DEB package][linux] | In the download directory, run `sudo apt install ./AsterViewX-linux-amd64.deb`. Use an X11 session for screenshots, recording, and global shortcuts. |

[SHA-256 checksums][checksums] · [All releases](https://github.com/GoingJack/asterviewx/releases)

**Upgrading** — Choose **Quit AsterViewX** from the system tray or menu bar before starting the new version. On Windows, extract the full archive into a new folder and keep the `ocr` directory with both offline language models. To check the version, right-click `asterviewx.exe` and choose **Properties → Details**.

## Quick start

- **Find local files.** Press `Ctrl+Shift+F` on Windows or `⌘⇧F` on macOS. Type part of a file name, select a match with the arrow keys and press Return. File search saves a local name index on first use and checks for changes when reopened. The location menu lets you change folders, turn off local storage or clear the index.
- **Browse your library.** Drop files or folders into the window. Click a video to preview it or double-click to play. Search by filename, mark favorites, and resume playback. Removing an item from the library leaves the original file on disk.
- **Control playback.** Hover over the speaker to adjust volume or click to mute. Right-click the video to change playback speed or toggle full screen. Go to **Application settings → Video playback** to choose a renderer, set autoplay, and show the frame rate or video information.
- **Compare frames.** Press `Ctrl+N` to open the current video or image in a separate window. Open the same file more than once to compare playback positions or zoom levels. You can also change speed, switch audio tracks, and load external subtitles.
- **Transcribe audio or video offline.** Press `Ctrl+Shift+T`, right-click the video and choose **Current video → Transcribe audio or video…**, or drop an audio file into the window. If the file has multiple audio tracks, choose one to transcribe. **Enhance speech** is off by default. It can reduce steady background noise but may miss quiet speech and cannot reliably isolate a single speaker. Double-click text to edit it. Uncheck unwanted rows before copying or saving the rest as TXT or SRT. Keep the bundled `speech` folder. Transcription on x64 requires AVX2.
- **[Extract text](#copy-text-from-images).** Click **OCR** in the image viewer or press `E` after selecting a screenshot region. Copy a few words or save the full text as a TXT file.
- **[Clipboard history](#clipboard-history).** Press `Ctrl+Alt+V` to find copied text, links, or file names. Select a copied image to extract text.
- **Annotate a screenshot.** Click a window or control, or drag across displays to capture one image. Add arrows, text, or pixelation. Press `Enter` to save a PNG and copy it, or `Ctrl+T` to pin it on screen.
- **[Take a scrolling screenshot](#scrolling-screenshots).** Press `S` after selecting a region to capture a whole conversation, document, or web page.
- **Record your screen.** Capture a region or the entire screen. MP4 supports 30 or 60 fps for up to 30 minutes, with optional system and microphone audio. Silent GIFs run at 10 fps for up to 3 minutes.

<p>
  <img src="docs/images/annotation-en.png" width="58%" alt="Screenshot annotations pointing to the button that opens a new window">
  <img src="docs/images/record-en.png" width="40%" alt="Screen recording settings for capture area, format, audio, and destination">
</p>

## Scrolling screenshots

Press `Ctrl+Shift+A` (`⌘⇧A` on macOS), select the content, then click the up-down arrow icon on the toolbar or press `S`. Move the pointer inside and scroll up or down. Press `A` to start or stop automatic scrolling. The green outline tracks the visible part of the image.

<img src="docs/images/scroll-en.png" width="720" alt="Three days of events in a single screenshot with the second day outlined in green in the live preview">

Scroll back to review what you have captured. Press `J` to trim everything above the current view, `K` to trim below, or `Ctrl+Z` (`⌘Z` on macOS) to undo. If the outline turns amber, return to a section you already captured. Resume when the outline turns green. Press `Enter` to save and copy a PNG, or click the preview to inspect and annotate it.

## Clipboard history

Clipboard history starts automatically and records new copies from all apps, even when the player is hidden. Turn it off in **Application settings → Clipboard history**. Press `Ctrl+Alt+V` (`⌘⌥V` on macOS) or choose **Clipboard history** from the tray or menu bar to view it.

<p>
  <img src="docs/images/clipboard-split-en.png" width="61%" alt="Split view with a list of copies on the left and a poster preview with an OCR action on the right">
  <img src="docs/images/clipboard-compact-en.png" width="36%" alt="Compact view with buttons to preview, pin, or copy the selected item">
</p>

- **Classic window** lets you switch between split and compact views in the top right. Press `Ctrl+F` (`⌘F` on macOS) to search, use the arrow keys to select an item, then double-click or press `Enter` to copy it again. Clearing history keeps your pins.
- **Quick popup** opens near the pointer. Select it under **Application settings → Clipboard history → Display style**. Type to filter, then click once or press `Enter` to copy. Use `Ctrl+1` through `Ctrl+9` (`⌘1` through `⌘9` on macOS) for the first nine results.
- **Paste directly.** Enable **Show Paste for the previous window** in **Application settings → Clipboard history**. Place the cursor in the destination app, open history with the global shortcut, then click **Paste** or press `Ctrl+Enter` (`⌘Return` on macOS). Double-clicking always copies.
- **Storage and privacy.** By default, history keeps up to 100 items in memory and clears them on quit, including pins. **Keep history after quitting** saves unencrypted copies on this device. Unpinned items expire after seven days by default. Pause recording before copying passwords or verification codes.

## Copy text from images

Press `Ctrl+T` in the image viewer to open **OCR**. For example, to find the meeting point on a poster, press `Ctrl+F` and search for “north gate”. The viewer highlights the match on the image and in the text panel. Drag across the address and press `Ctrl+C` to copy it, or double-click to select the whole line.

![The image viewer highlights “north gate” on the poster and in the recognized text](docs/images/ocr-en.png)

- **Read part of an image.** Click **Area** and draw a box. The viewer automatically scans long screenshots in sections and combines the results in one panel.
- **Save the full text.** Click the pencil to edit a copy, then press `Ctrl+S` in the editor to save a UTF-8 text file. To keep the original result, click **Save TXT…** in the panel.
- **Read another source.** Press `Ctrl+V` to paste a clipboard image into the main window or a separate image window. You can also right-click a pinned screenshot, or right-click a video and choose **Current video → Extract text from frame**.

Recognition runs locally without uploading images. On Windows, AsterViewX tries Windows OCR first. If it is unavailable, lacks the selected language or fails, the viewer switches to the bundled Tesseract engine with Simplified Chinese and English models. To use one engine exclusively, open **Application settings → General → OCR engine**. The text panel shows which engine handled the image.

macOS uses Apple Vision. Linux uses Tesseract 5. See [language packs and offline setup (中文)](docs/OCR.md#安装与语言).

## Keyboard shortcuts

| Action | Windows / Linux | macOS |
| --- | --- | --- |
| Open files / Search library | `Ctrl+O` / `Ctrl+F` | `⌘O` / `⌘F` |
| Search local files | `Ctrl+Shift+F` (Windows only) | `⌘⇧F` |
| Transcribe audio or video | `Ctrl+Shift+T` | `⌘⇧T` |
| Open in a new window | `Ctrl+N` | `⌘N` |
| Image OCR / Extract from a clipboard image | `Ctrl+T` / `Ctrl+V` | `⌘T` / `⌘V` |
| Show or hide clipboard history | `Ctrl+Alt+V` | `⌘⌥V` |
| Find / Copy / Save all text in OCR mode | `Ctrl+F` / `Ctrl+C` / `Ctrl+S` | `⌘F` / `⌘C` / `⌘S` |
| Extract text from a screenshot selection | `E` | `E` |
| Play / Pause | `Space` | `Space` |
| Seek back / forward 5 seconds | `←` / `→` | `←` / `→` |
| Volume up / down by 5 percentage points | `↑` / `↓` | `↑` / `↓` |
| Previous / Next frame | `D` / `F` | `D` / `F` |
| Take a screenshot | `Ctrl+Shift+A` | `⌘⇧A` |
| Start scrolling capture after selecting an area / Toggle auto scroll | `S` / `A` | `S` / `A` |
| Trim above / Trim below / Undo trim while capturing | `J` / `K` / `Ctrl+Z` | `J` / `K` / `⌘Z` |
| Open recording setup / Stop and save | `Ctrl+Shift+R` | `⌘⇧R` |
| Application settings | `Ctrl+,` | `⌘,` |

Screenshot, recording and clipboard history shortcuts work globally while AsterViewX is running. Change them in **Application settings**. If another app intercepts a shortcut, use the keyboard button beside the field to check for conflicts. By default, closing the main window keeps the app running. Choose **Quit AsterViewX** from the system tray or menu bar to exit.

**Interface language** — In v1.1.0 and later, open **Application settings → General → Language** and select **System default**, **简体中文**, or **English**. Choose **Save and restart** to switch now, or **Save** to apply the change on the next launch.

## Development and feedback

AsterViewX is built with C++17, Qt, libVLC, and FFmpeg. See [third-party components](docs/THIRD_PARTY.md) and the Chinese [build guide](docs/BUILD.md), [test results](TESTING.md), and [roadmap](ROADMAP.md).

When [reporting an issue](https://github.com/GoingJack/asterviewx/issues/new), include the app version, operating system, steps to reproduce, and what happened. Remove personal information from screenshots and logs before sharing them.

[windows]: https://github.com/GoingJack/asterviewx/releases/latest/download/AsterViewX-windows-x64.zip
[macos]: https://github.com/GoingJack/asterviewx/releases/latest/download/AsterViewX-macos-arm64.zip
[linux]: https://github.com/GoingJack/asterviewx/releases/latest/download/AsterViewX-linux-amd64.deb
[checksums]: https://github.com/GoingJack/asterviewx/releases/latest/download/SHA256SUMS
