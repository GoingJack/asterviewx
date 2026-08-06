#!/bin/sh
set -eu

fail() {
  echo "build-ffmpeg-macos: $*" >&2
  exit 1
}

require_command() {
  command -v "$1" >/dev/null 2>&1 || fail "Required command not found: $1"
}

[ "$(uname -s)" = "Darwin" ] || fail "This script must run on macOS."

ffmpeg_prefix=${FFMPEG_PREFIX:-}
[ -n "$ffmpeg_prefix" ] || fail "Set FFMPEG_PREFIX to a new FFmpeg SDK directory."
case "$ffmpeg_prefix" in
  /*) ;;
  *) fail "FFMPEG_PREFIX must be an absolute path." ;;
esac
[ ! -e "$ffmpeg_prefix" ] || fail "Refusing to overwrite existing path: $ffmpeg_prefix"

for command in git meson ninja pkg-config clang make; do
  require_command "$command"
done

ffmpeg_version=${FFMPEG_VERSION:-7.1.1}
dav1d_version=${DAV1D_VERSION:-1.5.4}
build_jobs=${BUILD_JOBS:-8}
build_root=$(mktemp -d "${TMPDIR:-/tmp}/asterviewx-ffmpeg.XXXXXX")

cleanup() {
  case "$build_root" in
    "${TMPDIR:-/tmp}"/asterviewx-ffmpeg.*) rm -rf -- "$build_root" ;;
  esac
}
trap cleanup EXIT HUP INT TERM

git clone --depth 1 --branch "$dav1d_version" \
  https://code.videolan.org/videolan/dav1d.git "$build_root/dav1d"
git clone --depth 1 --branch "n$ffmpeg_version" \
  https://git.ffmpeg.org/ffmpeg.git "$build_root/ffmpeg"

dav1d_prefix="$build_root/dav1d-install"
meson setup "$build_root/dav1d-build" "$build_root/dav1d" \
  --buildtype=release \
  --default-library=static \
  -Denable_tools=false \
  -Denable_tests=false \
  -Denable_examples=false \
  --prefix="$dav1d_prefix"
meson compile -C "$build_root/dav1d-build" -j "$build_jobs"
meson install -C "$build_root/dav1d-build"

cd "$build_root/ffmpeg"
PKG_CONFIG_PATH="$dav1d_prefix/lib/pkgconfig" ./configure \
  --prefix="$ffmpeg_prefix" \
  --arch=arm64 \
  --target-os=darwin \
  --cc=clang \
  --enable-shared \
  --disable-static \
  --disable-programs \
  --disable-doc \
  --disable-autodetect \
  --enable-libdav1d \
  --enable-videotoolbox \
  --enable-audiotoolbox \
  --pkg-config-flags=--static \
  --extra-cflags="-I$dav1d_prefix/include" \
  --extra-ldflags="-L$dav1d_prefix/lib"
make -j "$build_jobs"
make install

echo "FFmpeg $ffmpeg_version with dav1d $dav1d_version installed at:"
echo "$ffmpeg_prefix"
