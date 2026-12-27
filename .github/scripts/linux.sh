#!/usr/bin/env bash
set -euo pipefail
test "$(dpkg --print-architecture)" = amd64

build="$PWD/build/linux"
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON \
  -DASTER_SPEECH=ON -DCMAKE_DISABLE_FIND_PACKAGE_Qt6=ON -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$build" --parallel 2
export ASTERVIEWX_TEST_MEDIA="$build/fixtures"
python3 tests/make_media.py "$ASTERVIEWX_TEST_MEDIA"
xvfb-run -a ctest --test-dir "$build" --output-on-failure

root="$build/package"
DESTDIR="$root" cmake --install "$build" --strip
install -Dm644 resources/app-mark.png "$root/usr/share/icons/hicolor/256x256/apps/asterviewx.png"
install -Dm644 docs/THIRD_PARTY.md "$root/usr/share/doc/asterviewx/THIRD_PARTY.md"
desktop="$root/usr/share/applications/asterviewx.desktop"
mkdir -p "$(dirname "$desktop")"
cat > "$desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=AsterViewX
Comment=Browse local media, capture screenshots and record the screen
Comment[zh_CN]=浏览本地媒体、截图与录屏
Exec=asterviewx %F
Icon=asterviewx
Terminal=false
Categories=AudioVideo;Player;
EOF
desktop-file-validate "$desktop"

# Let the distribution resolve library SONAMEs, including Ubuntu's t64 packages.
mkdir -p "$build/debian" "$root/DEBIAN" packages
printf 'Source: asterviewx\n\nPackage: asterviewx\nArchitecture: amd64\n' > "$build/debian/control"
deps=$(cd "$build" && dpkg-shlibdeps -O "$root/usr/bin/asterviewx")
version=$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=//p' "$build/CMakeCache.txt")
dpkg --validate-version "$version"
cat > "$root/DEBIAN/control" <<EOF
Package: asterviewx
Version: $version
Architecture: amd64
Maintainer: AsterViewX <noreply@github.com>
Section: video
Priority: optional
Depends: ${deps#shlibs:Depends=}, vlc-plugin-base, vlc-plugin-video-output, libqt5svg5, qt5-image-formats-plugins, tesseract-ocr (>= 5), tesseract-ocr-eng, tesseract-ocr-chi-sim
Recommends: libxtst6
Description: Desktop media player, screenshot editor and screen recorder for X11
EOF

package=packages/AsterViewX-linux-amd64.deb
dpkg-deb --build --root-owner-group "$root" "$package"
dpkg-deb --info "$package"
sudo apt-get install -y "./$package"
xvfb-run -a python3 .github/scripts/smoke.py /usr/bin/asterviewx
