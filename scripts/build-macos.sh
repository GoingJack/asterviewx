#!/bin/sh
set -eu

project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
build_dir=${BUILD_DIR:-"$project_dir/build"}

if [ -z "${QT_PREFIX:-}" ]; then
  if command -v qmake6 >/dev/null 2>&1; then
    QT_PREFIX=$(qmake6 -query QT_INSTALL_PREFIX)
  elif command -v qmake >/dev/null 2>&1; then
    QT_PREFIX=$(qmake -query QT_INSTALL_PREFIX)
  else
    echo "Set QT_PREFIX to your Qt installation directory." >&2
    exit 1
  fi
fi

if [ -z "${VLC_ROOT:-}" ]; then
  if [ -d /Applications/VLC.app/Contents/MacOS ]; then
    VLC_ROOT=/Applications/VLC.app/Contents/MacOS
  else
    echo "Set VLC_ROOT to a libVLC SDK containing include, library, and plugins." >&2
    exit 1
  fi
fi

cmake -S "$project_dir" -B "$build_dir" \
  -DCMAKE_PREFIX_PATH="$QT_PREFIX" \
  -DVLC_ROOT="$VLC_ROOT" \
  -DCMAKE_BUILD_TYPE="${BUILD_TYPE:-Release}"
cmake --build "$build_dir" -j "${BUILD_JOBS:-8}"
