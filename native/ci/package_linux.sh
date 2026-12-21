#!/bin/bash
# Build an AppImage (plus a plain tar.gz) with linuxdeploy and its Qt plugin.
# usage: package_linux.sh <build dir> <arch: x86_64|aarch64> <output base name>
set -euo pipefail
BUILD="$1"
ARCH="$2"
NAME="$3"
TOOLS="$PWD/linux-tools"
mkdir -p "$TOOLS"
cd "$TOOLS"
for t in linuxdeploy linuxdeploy-plugin-qt; do
  if [ ! -x "$t-$ARCH.AppImage" ]; then
    curl -fsSL -o "$t-$ARCH.AppImage" "https://github.com/linuxdeploy/$t/releases/download/continuous/$t-$ARCH.AppImage"
    chmod +x "$t-$ARCH.AppImage"
  fi
done
if [ ! -x "appimagetool-$ARCH.AppImage" ]; then
  curl -fsSL -o "appimagetool-$ARCH.AppImage" "https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-$ARCH.AppImage"
  chmod +x "appimagetool-$ARCH.AppImage"
fi
cd - >/dev/null
APPDIR="$PWD/AppDir"
rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/share/applications" "$APPDIR/usr/share/icons/hicolor/512x512/apps"
cp "$BUILD/ForgeCAD" "$APPDIR/usr/bin/"
cp native/resources/forge.png "$APPDIR/usr/share/icons/hicolor/512x512/apps/forgecad.png"
cat > "$APPDIR/usr/share/applications/forgecad.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Forge CAD
Comment=3D CAD with real STEP export
Exec=ForgeCAD %f
Icon=forgecad
Categories=Graphics;Engineering;3DGraphics;
MimeType=application/x-forgecad;
EOF
export APPIMAGE_EXTRACT_AND_RUN=1
export LD_LIBRARY_PATH="$CONDA_PREFIX/lib"
export QMAKE="$(command -v qmake6 || command -v qmake)"
export EXTRA_QT_PLUGINS="svg"
export EXTRA_PLATFORM_PLUGINS="libqxcb.so"
"$TOOLS/linuxdeploy-$ARCH.AppImage" --appdir "$APPDIR" --plugin qt \
  -d "$APPDIR/usr/share/applications/forgecad.desktop" -i "$APPDIR/usr/share/icons/hicolor/512x512/apps/forgecad.png"
# the xcb platform plugin needs its own libraries from the env as well
for so in "$APPDIR"/usr/plugins/platforms/*.so "$APPDIR"/usr/plugins/xcbglintegrations/*.so; do
  [ -f "$so" ] || continue
  "$TOOLS/linuxdeploy-$ARCH.AppImage" --appdir "$APPDIR" -l "$so" >/dev/null 2>&1 || true
done
# The build needs a newer C++ runtime than some systems have (Ubuntu 22.04, Raspberry Pi OS 12).
# Ship it, but use it only when the system copy is older: graphics drivers need the newest one.
RT="$APPDIR/usr/optional/runtime"
mkdir -p "$RT"
cp -L "$CONDA_PREFIX/lib/libstdc++.so.6" "$CONDA_PREFIX/lib/libgcc_s.so.1" "$RT/"
rm -f "$APPDIR/AppRun" "$APPDIR/AppRun.wrapped"
cat > "$APPDIR/AppRun" <<'RUN'
#!/bin/bash
HERE="$(dirname "$(readlink -f "$0")")"
RT="$HERE/usr/optional/runtime"
newest() { grep -aoE 'GLIBCXX_3\.4\.[0-9]+' "$1" 2>/dev/null | sort -V | tail -1; }
SYS="$( (/sbin/ldconfig -p || ldconfig -p) 2>/dev/null | grep -E 'libstdc\+\+\.so\.6 .*(x86-64|AArch64)' | head -1 | sed 's/.*=> //')"
OURS="$(newest "$RT/libstdc++.so.6")"
if [ -z "$SYS" ] || [ "$(printf '%s\n%s\n' "$(newest "$SYS")" "$OURS" | sort -V | tail -1)" != "$(newest "$SYS")" ]; then
  export LD_LIBRARY_PATH="$RT${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
exec "$HERE/usr/bin/ForgeCAD" "$@"
RUN
chmod +x "$APPDIR/AppRun"
ARCH="$ARCH" "$TOOLS/appimagetool-$ARCH.AppImage" "$APPDIR" "$NAME.AppImage"
tar -czf "$NAME.tar.gz" -C "$PWD" AppDir
ls -la "$NAME.AppImage" "$NAME.tar.gz"
