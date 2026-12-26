#!/usr/bin/env bash
set -euo pipefail
test "$(uname -m)" = arm64

dmg="$RUNNER_TEMP/vlc.dmg"
mount="$RUNNER_TEMP/vlc-image"
curl --fail --location --retry 4 --output "$dmg" \
  https://download.videolan.org/pub/videolan/vlc/3.0.23/macosx/vlc-3.0.23-arm64.dmg
echo "fc6fac08d87f538517d44aca0c5e7a244b67c8c4cb589bf478363a7315fd5e0d  $dmg" | shasum -a 256 --check
hdiutil attach "$dmg" -readonly -nobrowse -mountpoint "$mount"
trap 'hdiutil detach "$mount"' EXIT
export VLC_ROOT="$RUNNER_TEMP/vlc"
ditto "$mount/VLC.app/Contents/MacOS" "$VLC_ROOT"
hdiutil detach "$mount"
trap - EXIT

export QT_PREFIX="$QT_ROOT_DIR"
export FFMPEG_ROOT="$PWD/third_party/ffmpeg"
./scripts/package-macos.sh

mkdir -p packages
archive=packages/AsterViewX-macos-arm64.zip
ditto -c -k --sequesterRsrc --keepParent dist/AsterViewX.app "$archive"
check="$RUNNER_TEMP/check-macos"
ditto -x -k "$archive" "$check"
app="$check/AsterViewX.app"
lipo "$app/Contents/MacOS/asterviewx" -verify_arch arm64
test -f "$app/Contents/PlugIns/vlc/libdummy_plugin.dylib"
codesign --verify --deep --strict "$app"
python3 .github/scripts/smoke.py "$app/Contents/MacOS/asterviewx"
