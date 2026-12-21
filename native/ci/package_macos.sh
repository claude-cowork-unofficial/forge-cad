#!/bin/bash
# Bundle Qt, OpenCascade and their libraries into ForgeCAD.app, sign it ad hoc and zip it.
# usage: package_macos.sh <build dir> <zip name>
set -euo pipefail
BUILD="$1"
ZIP="$2"
APP="$BUILD/ForgeCAD.app"
LIBDIR="$CONDA_PREFIX/lib"
DEPLOY=""
for c in "$CONDA_PREFIX/bin/macdeployqt6" "$CONDA_PREFIX/bin/macdeployqt" "$CONDA_PREFIX/lib/qt6/bin/macdeployqt"; do
  if [ -x "$c" ]; then DEPLOY="$c"; break; fi
done
if [ -n "$DEPLOY" ]; then
  "$DEPLOY" "$APP" -libpath="$LIBDIR" -verbose=1 || true
fi
# make sure every non-system library is inside the bundle (covers OpenCascade, TBB, freetype ...)
brew install dylibbundler >/dev/null 2>&1 || true
mkdir -p "$APP/Contents/Frameworks" "$APP/Contents/PlugIns"
for sub in platforms styles imageformats iconengines; do
  for root in "$CONDA_PREFIX/lib/qt6/plugins" "$CONDA_PREFIX/plugins"; do
    if [ -d "$root/$sub" ] && [ ! -d "$APP/Contents/PlugIns/$sub" ]; then cp -R "$root/$sub" "$APP/Contents/PlugIns/"; fi
  done
done
printf '[Paths]\nPlugins = PlugIns\n' > "$APP/Contents/Resources/qt.conf"
FIX=("$APP/Contents/MacOS/ForgeCAD")
while IFS= read -r -d '' f; do FIX+=("$f"); done < <(find "$APP/Contents/PlugIns" -name '*.dylib' -print0)
ARGS=()
for f in "${FIX[@]}"; do ARGS+=(-x "$f"); done
dylibbundler -of -b "${ARGS[@]}" -d "$APP/Contents/Frameworks" -p @executable_path/../Frameworks/ -s "$LIBDIR" -ns || true
# report anything still pointing outside the bundle
LEFT=0
while IFS= read -r -d '' f; do
  if otool -L "$f" 2>/dev/null | tail -n +2 | grep -E "$CONDA_PREFIX|/opt/homebrew|/usr/local" ; then LEFT=1; echo "  ^ in $f"; fi
done < <(find "$APP" -type f \( -name '*.dylib' -o -perm -111 \) -print0)
codesign --force --deep --sign - "$APP"
codesign --verify --deep --strict "$APP" && echo "signature ok"
ditto -c -k --keepParent "$APP" "$ZIP"
echo "left=$LEFT"
