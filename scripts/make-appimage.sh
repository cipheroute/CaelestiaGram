#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -lt 2 ]; then
  echo "Usage: scripts/make-appimage.sh <stage-dir> <output-appimage>" >&2
  exit 1
fi

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
STAGE_DIR="$1"
OUTPUT="$2"

[ -x "$STAGE_DIR/caelestia-gram" ] || {
  echo "Error: missing executable binary in stage dir: $STAGE_DIR/caelestia-gram" >&2
  exit 1
}

TOOL="${APPIMAGETOOL:-}"
if [ -z "$TOOL" ]; then
  TOOL="$(command -v appimagetool || command -v appimagetool-x86_64.AppImage || true)"
fi
if [ -z "$TOOL" ] || [ ! -x "$TOOL" ]; then
  echo "Error: appimagetool not found (set APPIMAGETOOL or install appimagetool)" >&2
  exit 1
fi

APPDIR="$(mktemp -d)"
chmod 0755 "$APPDIR"
trap 'rm -rf "$APPDIR"' EXIT

mkdir -p \
  "$APPDIR/usr/bin" \
  "$APPDIR/usr/share/applications" \
  "$APPDIR/usr/share/icons/hicolor/scalable/apps" \
  "$APPDIR/usr/share/icons/hicolor/256x256/apps"

cp -f "$STAGE_DIR/caelestia-gram" "$APPDIR/usr/bin/caelestia-gram"
chmod 0755 "$APPDIR/usr/bin/caelestia-gram"

if [ -d "$STAGE_DIR/lib" ]; then
  cp -af "$STAGE_DIR/lib" "$APPDIR/usr/bin/lib"
fi
if [ -d "$STAGE_DIR/plugins" ]; then
  cp -af "$STAGE_DIR/plugins" "$APPDIR/usr/bin/plugins"
fi
if [ -f "$STAGE_DIR/qt.conf" ]; then
  cp -f "$STAGE_DIR/qt.conf" "$APPDIR/usr/bin/qt.conf"
fi

DESKTOP_SRC=""
for candidate in \
  "$STAGE_DIR/caelestiagram.desktop" \
  "$ROOT/packaging/caelestiagram.desktop"; do
  if [ -f "$candidate" ]; then
    DESKTOP_SRC="$candidate"
    break
  fi
done
[ -n "$DESKTOP_SRC" ] || {
  echo "Error: caelestiagram.desktop not found" >&2
  exit 1
}

awk '
  /^Exec=/ { print "Exec=caelestia-gram -- %u"; next }
  /^Icon=/ { print "Icon=io.github.cipheroute.CaelestiaGram"; next }
  /^StartupWMClass=/ { print "StartupWMClass=io.github.cipheroute.CaelestiaGram"; next }
  { print }
' "$DESKTOP_SRC" > "$APPDIR/io.github.cipheroute.CaelestiaGram.desktop"
chmod 0644 "$APPDIR/io.github.cipheroute.CaelestiaGram.desktop"
cp -f "$APPDIR/io.github.cipheroute.CaelestiaGram.desktop" "$APPDIR/usr/share/applications/io.github.cipheroute.CaelestiaGram.desktop"

PNG_SRC=""
for candidate in \
  "$STAGE_DIR/caelestiagram.png" \
  "$ROOT/branding/caelestiagram-mark-transparent.png"; do
  if [ -f "$candidate" ]; then
    PNG_SRC="$candidate"
    break
  fi
done
if [ -n "$PNG_SRC" ]; then
  cp -f "$PNG_SRC" "$APPDIR/io.github.cipheroute.CaelestiaGram.png"
  cp -f "$PNG_SRC" "$APPDIR/usr/share/icons/hicolor/256x256/apps/io.github.cipheroute.CaelestiaGram.png"
  ln -sf "io.github.cipheroute.CaelestiaGram.png" "$APPDIR/.DirIcon"
fi

SVG_SRC=""
for candidate in \
  "$STAGE_DIR/caelestiagram.svg" \
  "$ROOT/branding/caelestiagram-mark-transparent.svg"; do
  if [ -f "$candidate" ]; then
    SVG_SRC="$candidate"
    break
  fi
done
if [ -n "$SVG_SRC" ]; then
  cp -f "$SVG_SRC" "$APPDIR/io.github.cipheroute.CaelestiaGram.svg"
  cp -f "$SVG_SRC" "$APPDIR/usr/share/icons/hicolor/scalable/apps/io.github.cipheroute.CaelestiaGram.svg"
fi

cat > "$APPDIR/AppRun" <<'EOF'
#!/usr/bin/env bash
set -e
HERE="$(dirname "$(readlink -f "$0")")"
export CAELESTIA_ORIG_LD_LIBRARY_PATH="${LD_LIBRARY_PATH-}"
export CAELESTIA_ORIG_QT_PLUGIN_PATH="${QT_PLUGIN_PATH-}"
if [ -d "${HERE}/usr/bin/lib" ]; then
  export LD_LIBRARY_PATH="${HERE}/usr/bin/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
if [ -d "${HERE}/usr/bin/plugins" ]; then
  export QT_PLUGIN_PATH="${HERE}/usr/bin/plugins"
fi
exec "${HERE}/usr/bin/caelestia-gram" "$@"
EOF
chmod 0755 "$APPDIR/AppRun"

chmod -R a+rX "$APPDIR"
chmod 0755 "$APPDIR/AppRun" "$APPDIR/usr/bin/caelestia-gram"

mkdir -p "$(dirname "$OUTPUT")"
rm -f "$OUTPUT"
ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$TOOL" --no-appstream "$APPDIR" "$OUTPUT"
chmod 0755 "$OUTPUT"
