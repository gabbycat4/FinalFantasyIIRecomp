#!/usr/bin/env bash
# Builds "Final Fantasy II - Easy on the Eyes" as an AppImage on this PC
# (for the plasma PC, and the GitHub release: gabbycat4/FinalFantasyIIRecomp).
#
#   bash tools/release/make_appimage.sh
#
# Builds build-port first (cmake --build), then writes
# FinalFantasyII-EasyOnTheEyes-<version>-x86_64.AppImage in the repository folder.
# Needs: a configured build-port (cmake -S . -B build-port -G Ninja ...), curl, strip.
#
# The program contains the game's code translated from the ROM (like the NES releases);
# the ROM itself is never put in: on first start the game asks for the player's own copy
# (launcher, checked against rom_identity.txt) and remembers it. The same way as
# Mystic Quest (Dec 13 2026, user's decision; the stricter route would be the setup pack,
# scripts/package_release.sh). SDL3 is bundled (the other PC may not have it); freetype, harfbuzz and
# OpenGL come from that system. Settings/saves: ~/.local/share/FF2EyeComfort there.
# In the Recomp AppImage Builder: leave "Build the game first" OFF (this script builds).
set -euo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD
BUILD=build-port
EXE="$BUILD/FinalFantasyIISNESRecomp"
VERSION=$(tr -d '[:space:]' < VERSION)
OUT="FinalFantasyII-EasyOnTheEyes-$VERSION-x86_64.AppImage"
APP=build-release/AppDir
SHARE="$APP/usr/share/ff2-eyecomfort"
DOC="$APP/usr/share/doc/ff2-eyecomfort"

[ ! -e "$OUT" ] || { echo "$OUT already exists; move it away first." >&2; exit 1; }
[ -f "$BUILD/CMakeCache.txt" ] || { echo "Configure first: cmake -S . -B $BUILD -G Ninja -DCMAKE_BUILD_TYPE=Release" >&2; exit 1; }
grep -q '^CMAKE_BUILD_TYPE:STRING=Release' "$BUILD/CMakeCache.txt" || { echo "$BUILD is not a Release build" >&2; exit 1; }

echo "== Building $BUILD"
cmake --build "$BUILD" > "$BUILD/build.log" 2>&1 || { tail -30 "$BUILD/build.log" >&2; echo "Build FAILED (see $BUILD/build.log)" >&2; exit 1; }
! grep -q "FAILED" "$BUILD/build.log" || { echo "Build log has FAILED lines" >&2; exit 1; }
[ -x "$EXE" ] || { echo "No $EXE" >&2; exit 1; }
ls -la "$EXE"

echo "== Staging"
rm -rf "$APP"
mkdir -p "$APP/usr/bin" "$APP/usr/lib" "$SHARE/mods/preloaded" "$DOC/licenses"
cp "$EXE" "$APP/usr/bin/"
strip --strip-unneeded "$APP/usr/bin/FinalFantasyIISNESRecomp"
cp -R "$BUILD/assets" "$APP/usr/bin/assets"
cp "$BUILD/mods/preloaded/state.toml" "$SHARE/mods/preloaded/state.toml"
# Default settings = the tested build-port config.ini (no personal paths in it).
cp "$BUILD/config.ini" "$SHARE/default-config.ini"
# No [Comfort] section: a new install starts with the menu's defaults (monitor, 240, ...),
# not whatever the last local test left there (Rare battles, 3x, ...).
python3 - "$SHARE/default-config.ini" <<'PY'
import sys
p = sys.argv[1]; out = []; skip = False
for line in open(p).read().splitlines(True):
    s = line.strip()
    if s.startswith('[') and s.endswith(']'):
        skip = s.lower() == '[comfort]'
    if not skip:
        out.append(line)
open(p + '.new', 'w').writelines(out)
PY
mv "$SHARE/default-config.ini.new" "$SHARE/default-config.ini"
! grep -qi '^\[Comfort\]' "$SHARE/default-config.ini" || { echo "default config still has [Comfort]" >&2; exit 1; }
! grep -q "/home/" "$SHARE/default-config.ini" || { echo "config.ini contains a /home path; refusing" >&2; exit 1; }
# Player 1 = gamepad (the launcher's controller row; 1 = keyboard switches the pads off).
grep -q '^SourceP1 *=' "$SHARE/default-config.ini" || { echo "default config has no SourceP1" >&2; exit 1; }
sed -i 's/^SourceP1 *=.*/SourceP1 = 2/' "$SHARE/default-config.ini"
grep -q '^EnableGamepad1 *= *true' "$SHARE/default-config.ini" || sed -i 's/^EnableGamepad1 *=.*/EnableGamepad1 = true/' "$SHARE/default-config.ini"

# Bundle SDL3 (the real file behind the soname the program needs).
SDL=$(ldd "$EXE" | awk '/libSDL3\.so/ {print $3}')
[ -n "$SDL" ] && [ -f "$SDL" ] || { echo "libSDL3 not found by ldd" >&2; exit 1; }
cp -L "$SDL" "$APP/usr/lib/libSDL3.so.0"

cp packaging/linux/AppRun "$APP/AppRun"
cp packaging/linux/ff2-eyecomfort.desktop packaging/linux/ff2-eyecomfort.svg "$APP/"
ln -s ff2-eyecomfort.svg "$APP/.DirIcon"
cp LICENSE "$DOC/FF2Recomp-LICENSE.txt"
cp snesrecomp/LICENSE "$DOC/licenses/snesrecomp-LICENSE.txt"
cp recomp-ui/LICENSE "$DOC/licenses/recomp-ui-LICENSE.txt" 2>/dev/null || true
cp snesrecomp/THIRD_PARTY_ATTRIBUTION.md "$DOC/licenses/" 2>/dev/null || true
{
    echo "Final Fantasy II - Easy on the Eyes $VERSION (AppImage; no ROM inside)"
    echo "source: $(git rev-parse --short HEAD)$(git diff --quiet || echo ' (dirty)')"
    echo "engine: $(git -C snesrecomp rev-parse --short HEAD)$(git -C snesrecomp diff --quiet || echo ' (dirty)')"
    echo "built:  $(date -u +%Y-%m-%dT%H:%M:%SZ) on $(uname -sm)"
} > "$DOC/BUILD-INFO.txt"
cat "$DOC/BUILD-INFO.txt"

# No ROM, saves, logs, captures or dumps.
bad=$(find "$APP" -type f \( -iname '*.sfc' -o -iname '*.smc' -o -iname '*.srm' -o -iname '*.log' \
      -o -iname '*.dmp' -o -iname 'cov*.json*' -o -iname 'rom.cfg' -o -iname '*.bin' \
      -o -iname 'last_run_report.json' -o -iname '*.state' -o -iname '*.sav' -o -iname '*.csv' -o -iname '*.ppu' \))
if [ -n "$bad" ]; then echo "Refusing: these must not be in the package:" >&2; echo "$bad" >&2; exit 1; fi
ROM="Final Fantasy II (U) (V1.1).smc"
if [ -f "$ROM" ]; then
    copy=$(find "$APP" -type f -size "$(stat -c %s "$ROM")c" -exec cmp -s {} "$ROM" \; -print)
    [ -z "$copy" ] || { echo "The ROM is in the package ($copy); stopping." >&2; exit 1; }
fi
chmod -R u+rwX,go+rX,go-w "$APP"
chmod 755 "$APP/AppRun" "$APP/usr/bin/FinalFantasyIISNESRecomp"

echo "== Packing"
# Pinned, checksum-verified appimagetool (same pins as the Genesis/Sega CD projects).
TOOLS=build-release/appimage-tools
mkdir -p "$TOOLS"
TOOL="$TOOLS/appimagetool-x86_64.AppImage"
SHA=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
if [ ! -f "$TOOL" ] || [ "$(sha256sum "$TOOL" | cut -d' ' -f1)" != "$SHA" ]; then
    curl -fL --retry 3 https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage -o "$TOOL.tmp"
    printf '%s  %s\n' "$SHA" "$TOOL.tmp" | sha256sum -c - >/dev/null
    mv "$TOOL.tmp" "$TOOL"
fi
chmod +x "$TOOL"
RUNTIME="$TOOLS/runtime-x86_64"
offset=$("$TOOL" --appimage-offset)
[[ "$offset" =~ ^[1-9][0-9]*$ ]] || { echo "appimagetool offset?" >&2; exit 1; }
head -c "$offset" "$TOOL" > "$RUNTIME"
ARCH=x86_64 "$TOOL" --appimage-extract-and-run --runtime-file "$RUNTIME" "$APP" "$OUT"
chmod +x "$OUT"
sha256sum "$OUT" | tee "$OUT.sha256"
echo
echo "Built $OUT"
echo "Contents:"; (cd "$APP" && find . \( -type f -o -type l \) | sort | sed 's/^/  /' | grep -v "/assets/" ; echo "  ./usr/bin/assets/... ($(find usr/bin/assets -type f | wc -l) files)")
