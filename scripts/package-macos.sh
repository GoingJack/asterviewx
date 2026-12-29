#!/bin/sh
set -eu

project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
dist_dir=${DIST_DIR:-"$project_dir/dist"}

fail() {
  echo "package-macos: $*" >&2
  exit 1
}

require_command() {
  command -v "$1" >/dev/null 2>&1 || fail "Required command not found: $1"
}

if [ "$(uname -s)" != "Darwin" ]; then
  fail "This script must run on macOS."
fi

dev=OFF
app_name=AsterViewX
codesign_identity=${CODESIGN_IDENTITY:--}
if [ "$#" -eq 1 ] && [ "$1" = "--dev" ]; then
  dev=ON
  app_name="AsterViewX Dev"
  build_dir=${BUILD_DIR:-"$project_dir/build/package-macos-dev"}
  # Select by fingerprint. Never silently fall back to an ad-hoc signature.
  codesign_identity=$(security find-identity -v -p codesigning |
    awk -v want="${CODESIGN_IDENTITY:-}" '/"Apple Development:/ && length($2) == 40 &&
      (want == "" || toupper($2) == toupper(want)) { print $2 }' | sort -u)
  [ "${#codesign_identity}" -eq 40 ] ||
    fail "Expected one valid Apple Development identity. Set CODESIGN_IDENTITY to its SHA-1 fingerprint."
  # Reuse SDK paths on subsequent local builds.
  if [ -f "$build_dir/CMakeCache.txt" ]; then
    cached_path() {
      sed -n "s|^$1:[^=]*=||p" "$build_dir/CMakeCache.txt"
    }
    QT_PREFIX=${QT_PREFIX:-$(cached_path CMAKE_PREFIX_PATH)}
    VLC_ROOT=${VLC_ROOT:-$(cached_path VLC_ROOT)}
    FFMPEG_ROOT=${FFMPEG_ROOT:-$(cached_path FFMPEG_ROOT)}
  fi
elif [ "$#" -eq 0 ]; then
  build_dir=${BUILD_DIR:-"$project_dir/build/package-macos"}
else
  fail "Usage: $0 [--dev]"
fi
stage_dir="$build_dir/install"
source_app="$stage_dir/asterviewx.app"
output_app="$dist_dir/$app_name.app"

if [ -z "${QT_PREFIX:-}" ]; then
  if command -v qmake6 >/dev/null 2>&1; then
    QT_PREFIX=$(qmake6 -query QT_INSTALL_PREFIX)
  elif command -v qmake >/dev/null 2>&1; then
    QT_PREFIX=$(qmake -query QT_INSTALL_PREFIX)
  else
    fail "Set QT_PREFIX to the Qt installation prefix."
  fi
fi

if [ -z "${VLC_ROOT:-}" ]; then
  if [ -d /Applications/VLC.app/Contents/MacOS ]; then
    VLC_ROOT=/Applications/VLC.app/Contents/MacOS
  else
    fail "Set VLC_ROOT to a libVLC SDK containing include, lib, and plugins."
  fi
fi

if [ -z "${FFMPEG_ROOT:-}" ]; then
  fail "Set FFMPEG_ROOT to the FFmpeg SDK containing include and lib."
fi

macdeployqt="$QT_PREFIX/bin/macdeployqt"
[ -x "$macdeployqt" ] || fail "macdeployqt not found at $macdeployqt"

vlc_lib_dir="$VLC_ROOT/lib"
vlc_plugin_dir="$VLC_ROOT/plugins"
[ -f "$vlc_lib_dir/libvlc.dylib" ] || fail "libvlc.dylib not found in $vlc_lib_dir"
[ -d "$vlc_plugin_dir" ] || fail "VLC plugins not found in $vlc_plugin_dir"
[ -d "$FFMPEG_ROOT/lib" ] || fail "FFmpeg libraries not found in $FFMPEG_ROOT/lib"

require_command cmake
require_command ditto
require_command install_name_tool
require_command otool
require_command codesign

cmake -S "$project_dir" -B "$build_dir" \
  -DCMAKE_BUILD_TYPE="${BUILD_TYPE:-Release}" \
  -DASTER_MACOS_DEV="$dev" \
  -DASTER_SPEECH=ON \
  -DCMAKE_PREFIX_PATH="$QT_PREFIX" \
  -DVLC_ROOT="$VLC_ROOT" \
  -DFFMPEG_ROOT="$FFMPEG_ROOT"
cmake --build "$build_dir" --parallel "${BUILD_JOBS:-8}"

# Installing first replaces development RPATHs with the bundle RPATH declared
# by CMake. The staging directory is owned by this packaging build.
if [ -d "$stage_dir" ]; then
  case "$stage_dir" in
    "$build_dir"/install) rm -rf -- "$stage_dir" ;;
    *) fail "Refusing to replace unexpected staging path: $stage_dir" ;;
  esac
fi
cmake --install "$build_dir" --prefix "$stage_dir"
[ -d "$source_app" ] || fail "Installed app not found at $source_app"

mkdir -p "$dist_dir"
if [ -e "$output_app" ]; then
  case "$output_app" in
    "$dist_dir/AsterViewX.app"|"$dist_dir/AsterViewX Dev.app")
      rm -rf -- "$output_app"
      ;;
    *) fail "Refusing to replace unexpected path: $output_app" ;;
  esac
fi
ditto "$source_app" "$output_app"
cp "$project_dir/docs/THIRD_PARTY.md" "$output_app/Contents/Resources/"

# Deploy Qt frameworks and its required platform/image plugins first.
"$macdeployqt" "$output_app" -always-overwrite

frameworks_dir="$output_app/Contents/Frameworks"
plugins_dir="$output_app/Contents/PlugIns"
mkdir -p "$frameworks_dir" "$plugins_dir/vlc"

# Preserve version aliases because linked libraries can request either the
# major-version name or the unversioned name.
cp -pPR "$vlc_lib_dir"/*.dylib "$frameworks_dir/"
for library_family in avcodec avformat avutil swscale swresample; do
  for library in "$FFMPEG_ROOT/lib/lib${library_family}"*.dylib; do
    [ -e "$library" ] || continue
    cp -pPR "$library" "$frameworks_dir/"
  done
done
ditto "$vlc_plugin_dir" "$plugins_dir/vlc"

# VLC's standalone interface and notification modules require Sparkle and
# Growl. AsterViewX uses its own UI and the separate macOS video output.
# Let libVLC discover the deployed set instead of loading VLC.app's cache.
rm -f -- "$plugins_dir/vlc/libmacosx_plugin.dylib" \
  "$plugins_dir/vlc/libosx_notifications_plugin.dylib" "$plugins_dir/vlc/plugins.dat"

# install_name_tool must be able to update copied, potentially read-only SDK
# binaries. Symlink targets are included by the find command below.
find "$frameworks_dir" "$plugins_dir" -type f -exec chmod u+w {} \;

is_macho() {
  otool -L "$1" >/dev/null 2>&1
}

# SDK libraries may themselves depend on non-system libraries (for example a
# locally built FFmpeg can link Homebrew X11 libraries). Recursively collect
# every absolute, non-system dependency so the bundle remains self-contained.
while :; do
  copied_dependency=0
  find "$output_app/Contents/MacOS" "$frameworks_dir" "$plugins_dir" -type f | \
  while IFS= read -r binary; do
    is_macho "$binary" || continue
    otool -L "$binary" | awk '/^[[:space:]]/{print $1}' | while IFS= read -r dependency; do
      case "$dependency" in
        /System/*|/usr/lib/*|@*) continue ;;
        /*) ;;
        *) continue ;;
      esac
      dependency_name=$(basename "$dependency")
      [ -e "$frameworks_dir/$dependency_name" ] && continue
      [ -e "$dependency" ] || fail "Dependency not found: $dependency (required by $binary)"
      cp -pL "$dependency" "$frameworks_dir/$dependency_name"
      echo "$dependency_name" >> "$build_dir/copied-dependencies.txt"
    done
  done
  if [ -f "$build_dir/copied-dependencies.txt" ]; then
    copied_dependency=$(wc -l < "$build_dir/copied-dependencies.txt" | tr -d ' ')
    rm -f -- "$build_dir/copied-dependencies.txt"
  fi
  [ "$copied_dependency" -eq 0 ] && break
done

# Give bundled top-level dylibs portable install IDs.
find "$frameworks_dir" -type f -name '*.dylib' | while IFS= read -r binary; do
  if is_macho "$binary"; then
    install_name_tool -id "@rpath/$(basename "$binary")" "$binary"
  fi
done

# Rewrite every dependency whose basename is now present in Frameworks. This
# covers FFmpeg's transitive links as well as VLC links, including absolute SDK
# paths embedded by locally built FFmpeg packages.
find "$output_app/Contents/MacOS" "$frameworks_dir" "$plugins_dir" -type f | \
while IFS= read -r binary; do
  is_macho "$binary" || continue
  otool -L "$binary" | awk '/^[[:space:]]/{print $1}' | while IFS= read -r dependency; do
    dependency_name=$(basename "$dependency")
    if [ -e "$frameworks_dir/$dependency_name" ]; then
      portable_dependency="@rpath/$dependency_name"
      if [ "$dependency" != "$portable_dependency" ]; then
        install_name_tool -change "$dependency" "$portable_dependency" "$binary"
      fi
    fi
  done
done

executable="$output_app/Contents/MacOS/asterviewx"
if ! otool -l "$executable" | awk '/LC_RPATH/{getline; getline; print $2}' | \
     grep -Fx '@executable_path/../Frameworks' >/dev/null; then
  install_name_tool -add_rpath '@executable_path/../Frameworks' "$executable"
fi

# Apply the development identity only to the finished package, not to the
# raw CMake output or the install tree that macOS may also discover.
if [ "$dev" = ON ]; then
  plist="$output_app/Contents/Info.plist"
  plutil -replace CFBundleIdentifier -string com.asterviewx.player.dev "$plist"
  plutil -replace CFBundleName -string "$app_name" "$plist"
  plutil -replace CFBundleDisplayName -string "$app_name" "$plist"
fi

if [ "$codesign_identity" = "-" ]; then
  # Hardened Runtime enables library validation, which rejects third-party
  # libraries when an ad-hoc signature has no Team ID. Use plain ad-hoc signing
  # for local portable builds; Developer ID builds below retain Runtime.
  codesign --force --deep --sign "$codesign_identity" "$output_app"
else
  codesign --force --deep --options runtime --sign "$codesign_identity" "$output_app"
  # Only the host application requests microphone input, not its plugins.
  codesign --force --options runtime --entitlements "$project_dir/cmake/AsterViewX.entitlements" \
    --sign "$codesign_identity" "$output_app"
fi
codesign --verify --deep --strict --verbose=1 "$output_app"

list_bad_dependencies() {
  find "$output_app/Contents/MacOS" "$frameworks_dir" "$plugins_dir" -type f | \
  while IFS= read -r binary; do
    is_macho "$binary" || continue
    # otool -L also lists the file's own install ID (often .libs/... for
    # VLC modules). Only load commands refer to files needed at runtime.
    otool -l "$binary" | awk '
      $1 == "cmd" { load = $2 ~ /^LC_(LOAD|LOAD_WEAK|REEXPORT|LOAD_UPWARD|LAZY_LOAD)_DYLIB$/ }
      load && $1 == "name" {
        sub(/^[[:space:]]*name /, "")
        sub(/ \(offset [0-9]+\)$/, "")
        print
      }
    ' | while IFS= read -r dependency; do
      case "$dependency" in
        /System/*|/usr/lib/*) continue ;;
        @rpath/*) target="$frameworks_dir/${dependency#@rpath/}" ;;
        @executable_path/*) target="$output_app/Contents/MacOS/${dependency#@executable_path/}" ;;
        @loader_path/*) target="${binary%/*}/${dependency#@loader_path/}" ;;
        *) echo "$binary: $dependency"; continue ;;
      esac
      if [ ! -e "$target" ]; then echo "$binary: $dependency"; fi
    done
  done
}

bad_dependencies=$(list_bad_dependencies | sort -u)
if [ -n "$bad_dependencies" ]; then
  echo "$bad_dependencies" >&2
  fail "Bundle contains unresolved or non-portable dependencies."
fi

echo "Packaged app: $output_app"
du -sh "$output_app"
