#!/usr/bin/env bash
# A release folder (and zip) with no game data: the player installs the game
# from their own Xbox disc image with the launcher.
#   bash port/tools/package.sh   ->  dist/Buffy Chaos Bleeds PC/ and dist/Buffy-Chaos-Bleeds-PC-v<version>-Windows-x64.zip
# (the version is BUFFY_VERSION in port/CMakeLists.txt; the launcher's updater
# takes the .zip of the newest GitHub release, so upload the zip as it is)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
BIN="$ROOT/port/build/Release"
OUT="$ROOT/dist/Buffy Chaos Bleeds PC"
VER="$(sed -n 's/^set(BUFFY_VERSION "\(.*\)")/\1/p' "$ROOT/port/CMakeLists.txt")"
ZIP="Buffy-Chaos-Bleeds-PC-v$VER-Windows-x64.zip"
rm -rf "$OUT"
mkdir -p "$OUT/ShaderCache"
cp -f "$BIN/Buffy Launcher.exe" "$BIN/buffy_chaos_bleeds.exe" "$OUT/"
cp -f "$BIN/buffy_chaos_bleeds.pdb" "$OUT/" 2>/dev/null || true
cp -f "$BIN/buffy_chaos_bleeds_usa.exe" "$BIN/buffy_chaos_bleeds_usa.pdb" "$OUT/" 2>/dev/null || true
cp -f "$ROOT/port/tools/ReadMe.txt" "$OUT/Read Me.txt"
# How RecompLauncher (and any launcher that reads the file) sets the game up:
# at the top of every release, beside the programs.
cp -f "$ROOT/recomplauncher.json" "$OUT/"
# Visual C++ runtime, app-local, for PCs without the redistributable.
CRT="$(ls -d "/c/Program Files (x86)/Microsoft Visual Studio/2019/BuildTools/VC/Redist/MSVC/"*/x64/Microsoft.VC142.CRT 2>/dev/null | tail -1)"
[ -n "$CRT" ] && cp -f "$CRT/vcruntime140.dll" "$CRT/vcruntime140_1.dll" "$OUT/" || echo "warning: VC++ runtime DLLs not found"
cp -f "$BIN/ShaderCache/"*.cso "$OUT/ShaderCache/" 2>/dev/null || true
cp -f "$BIN/ShaderCache/"*.spv "$OUT/ShaderCache/" 2>/dev/null || true
cp -f "$ROOT/GAME/ShaderCache/"*.cso "$OUT/ShaderCache/" 2>/dev/null || true
cp -f "$ROOT/GAME/ShaderCache/"*.spv "$OUT/ShaderCache/" 2>/dev/null || true   # (Vulkan's, compiled by glslang)
mkdir -p "$OUT/mods" && cp -r "$ROOT/port/mods/"* "$OUT/mods/"
[ -n "$VER" ] || { echo "no BUFFY_VERSION in port/CMakeLists.txt"; exit 1; }
# (Python, not Compress-Archive: that one writes the folders with backslashes,
# which unzip on Linux and the Steam Deck turns into a heap of odd file names)
( cd "$ROOT/dist" && python - "$ZIP" <<'EOF'
import os, sys, zipfile
top = 'Buffy Chaos Bleeds PC'
with zipfile.ZipFile(sys.argv[1], 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for d, _, files in sorted(os.walk(top)):
        for f in sorted(files):
            p = os.path.join(d, f)
            z.write(p, p.replace(os.sep, '/'))
EOF
)
echo "packaged v$VER: $OUT ($(du -sh "$OUT" | cut -f1)), dist/$ZIP $(du -h "$ROOT/dist/$ZIP" | cut -f1)"
