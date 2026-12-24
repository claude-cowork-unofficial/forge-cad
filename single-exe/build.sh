#!/bin/bash
# Makes the one-file ForgeCAD.exe in the repository root from the published Windows build.
# Needs the .NET 8 SDK, curl, unzip and 7z. Refuses a build whose self-test did not pass.
set -euo pipefail
cd "$(dirname "$0")"
base=https://github.com/claude-cowork-unofficial/forge-cad/releases/download/native-latest
rm -rf payload work bin obj out
mkdir payload work
curl -fsSL -o work/report.txt "$base/report-windows.txt"
curl -fsSL -o work/app.zip "$base/ForgeCAD-native-windows-x64.zip"
grep -q "RESULT PASS" work/report.txt || { echo "The Windows self-test did not pass."; exit 1; }
build=$(sed -n '1s/.*build \([0-9a-f]*\).*/\1/p' work/report.txt)
[ -n "$build" ]
unzip -q work/app.zip -d work/x
grep -aq "$build" "work/x/Forge CAD/ForgeCAD.exe" || { echo "Report and program are from different builds."; exit 1; }
(cd "work/x/Forge CAD" && 7z a -tzip -mx=9 -bso0 -bsp0 ../../../payload/app.zip .)
printf %s "$build" > payload/build.txt
dotnet build -c Release -o out --nologo -v quiet
cp out/ForgeCAD.exe ../ForgeCAD.exe
rm -rf work
echo "ForgeCAD.exe holds build $build"
