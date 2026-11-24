#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Paczki .deb i AppImage w kontenerze Debian 13 (podman), wynik w packaging/dist/.
# Wymaga obrazu z packaging/container/Containerfile.debian i narzędzi linuxdeploy w katalogu
# LINUXDEPLOY_DIR (linuxdeploy-x86_64.AppImage, linuxdeploy-plugin-qt-x86_64.AppImage).
# Użycie: LINUXDEPLOY_DIR=/ścieżka mainwindow/packaging/build-packages.sh
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
: "${LINUXDEPLOY_DIR:?Ustaw LINUXDEPLOY_DIR}"
IMAGE=linuxscp-build-debian
podman image exists $IMAGE || podman build -t $IMAGE -f "$HERE/container/Containerfile.debian" "$HERE/container"
mkdir -p "$HERE/dist"
podman run --rm -e LANG=C.UTF-8 -v "$REPO":/src:Z -v "$LINUXDEPLOY_DIR":/tools:ro,Z -w /src/mainwindow $IMAGE bash -euo pipefail -c '
  cmake -S . -B build-debian -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null
  cmake --build build-debian --target linuxscp
  # .deb
  (cd build-debian && cpack -G DEB >/dev/null && cp linuxscp_*_amd64.deb ../packaging/dist/)
  # AppImage: instalacja do AppDir, ikony AdwaitaLegacy i Liberation Sans w środku, Qt przez linuxdeploy
  rm -rf /tmp/AppDir
  DESTDIR=/tmp/AppDir cmake --install build-debian --prefix /usr >/dev/null
  mkdir -p /tmp/AppDir/usr/share/icons /tmp/AppDir/usr/share/fonts/linuxscp
  cp -a /usr/share/icons/AdwaitaLegacy /tmp/AppDir/usr/share/icons/
  cp /usr/share/fonts/truetype/liberation/LiberationSans-*.ttf /tmp/AppDir/usr/share/fonts/linuxscp/
  cp /tools/linuxdeploy-x86_64.AppImage /tools/linuxdeploy-plugin-qt-x86_64.AppImage /tmp/
  chmod +x /tmp/linuxdeploy*.AppImage
  cd /tmp
  export APPIMAGE_EXTRACT_AND_RUN=1 ARCH=x86_64 QMAKE=/usr/lib/qt6/bin/qmake
  export EXTRA_QT_MODULES="svg" EXTRA_PLATFORM_PLUGINS="libqwayland-egl.so;libqwayland-generic.so;libqoffscreen.so"   # offscreen: tryb skryptowy
  export LDAI_OUTPUT=LinuxSCP-$(grep -m1 -oP "project\(linuxscp VERSION \K[0-9.]+" /src/mainwindow/CMakeLists.txt)-x86_64.AppImage
  ./linuxdeploy-x86_64.AppImage --appdir AppDir --plugin qt --output appimage \
    -d AppDir/usr/share/applications/linuxscp.desktop -i AppDir/usr/share/icons/hicolor/256x256/apps/linuxscp.png >/tmp/ld.log 2>&1 \
    || { tail -40 /tmp/ld.log; exit 1; }
  cp "$LDAI_OUTPUT" /src/mainwindow/packaging/dist/
'
ls -la "$HERE/dist"
