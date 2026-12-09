#!/bin/sh
# Runs in the container of build-appimage.sh: /src is the source tree (read-only),
# /out receives OpenHantek6xx4-<version>-x86_64.AppImage.
set -eu

LINUXDEPLOY_TAG=1-alpha-20251107-1
LINUXDEPLOY_SHA256=c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d
QT_PLUGIN_TAG=1-alpha-20250213-1
QT_PLUGIN_SHA256=15106be885c1c48a021198e7e1e9a48ce9d02a86dd0a1848f00bdbf3c1c92724

VERSION=$(sed -n 's/^project(OpenHantek6xx4 VERSION \([0-9.]*\).*/\1/p' /src/CMakeLists.txt)
[ -n "$VERSION" ] || { echo "no project version in CMakeLists.txt" >&2; exit 1; }

cd /tmp
wget -q "https://github.com/linuxdeploy/linuxdeploy/releases/download/$LINUXDEPLOY_TAG/linuxdeploy-x86_64.AppImage"
wget -q "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/$QT_PLUGIN_TAG/linuxdeploy-plugin-qt-x86_64.AppImage"
printf '%s  %s\n%s  %s\n' "$LINUXDEPLOY_SHA256" linuxdeploy-x86_64.AppImage \
    "$QT_PLUGIN_SHA256" linuxdeploy-plugin-qt-x86_64.AppImage | sha256sum -c -
chmod +x linuxdeploy-x86_64.AppImage linuxdeploy-plugin-qt-x86_64.AppImage

cmake -S /src -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build /build
ctest --test-dir /build --output-on-failure
DESTDIR=/AppDir cmake --install /build
# Installing a udev rule needs root on the host; the README describes it.
rm -rf /AppDir/usr/lib/udev

# libsigrokdecode runs its decoders in the Python it links; the AppImage brings
# that Python's standard library and the decoders along.
PY=$(python3 -c 'import sys; print("python%d.%d" % sys.version_info[:2])')
mkdir -p /AppDir/usr/lib /AppDir/usr/share/libsigrokdecode /AppDir/apprun-hooks
cp -a "/usr/lib/$PY" /AppDir/usr/lib/
(cd "/AppDir/usr/lib/$PY" \
    && rm -rf test idlelib tkinter turtledemo ensurepip lib2to3 pydoc_data dist-packages site-packages config-* \
    && find . -name __pycache__ -prune -exec rm -rf {} +)
cp -a /usr/share/libsigrokdecode/decoders /AppDir/usr/share/libsigrokdecode/
# Sourced by linuxdeploy's AppRun, which sets this_dir also when it runs unpacked (no $APPDIR).
cat > /AppDir/apprun-hooks/openhantek6xx4.sh <<'EOF'
export PYTHONHOME="$this_dir/usr"
export PYTHONDONTWRITEBYTECODE=1
export SIGROKDECODE_DIR="$this_dir/usr/share/libsigrokdecode/decoders"
EOF

export APPIMAGE_EXTRACT_AND_RUN=1 # no FUSE in the container
export QMAKE=/usr/lib/qt6/bin/qmake
export LINUXDEPLOY_OUTPUT_VERSION="$VERSION"
export LDAI_OUTPUT="/out/OpenHantek6xx4-$VERSION-x86_64.AppImage"
./linuxdeploy-x86_64.AppImage --appdir /AppDir \
    -e /AppDir/usr/bin/openhantek6xx4 -e /AppDir/usr/bin/h6xx4-cli \
    -d /AppDir/usr/share/applications/openhantek6xx4.desktop \
    -i /AppDir/usr/share/icons/hicolor/256x256/apps/openhantek6xx4.png \
    -i /AppDir/usr/share/icons/hicolor/scalable/apps/openhantek6xx4.svg \
    --plugin qt --output appimage
ls -l "$LDAI_OUTPUT"
