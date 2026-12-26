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

for command in curl shasum tar meson ninja pkg-config clang make; do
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

fetch_source() {
  name=$1
  url=$2
  digest=$3
  archive="$build_root/$name.tar.xz"
  curl --fail --location --retry 4 --output "$archive" "$url"
  printf '%s  %s\n' "$digest" "$archive" | shasum -a 256 --check
  mkdir "$build_root/$name"
  tar -xf "$archive" --strip-components=1 -C "$build_root/$name"
}

if [ "$dav1d_version" = 1.5.4 ]; then
  fetch_source dav1d \
    "https://download.videolan.org/pub/videolan/dav1d/$dav1d_version/dav1d-$dav1d_version.tar.xz" \
    686616b7c69eb88d44459391ab25cac13b6647a3b288835c5784e71c1514a5c5
else
  git clone --depth 1 --branch "$dav1d_version" \
    https://code.videolan.org/videolan/dav1d.git "$build_root/dav1d"
fi
if [ "$ffmpeg_version" = 7.1.1 ]; then
  fetch_source ffmpeg "https://ffmpeg.org/releases/ffmpeg-$ffmpeg_version.tar.xz" \
    733984395e0dbbe5c046abda2dc49a5544e7e0e1e2366bba849222ae9e3a03b1
else
  git clone --depth 1 --branch "n$ffmpeg_version" \
    https://git.ffmpeg.org/ffmpeg.git "$build_root/ffmpeg"
fi

dav1d_prefix="$build_root/dav1d-install"
meson setup "$build_root/dav1d-build" "$build_root/dav1d" \
  --buildtype=release \
  --default-library=static \
  --libdir=lib \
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
  --disable-debug \
  --disable-avdevice \
  --disable-avfilter \
  --disable-postproc \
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
