#!/usr/bin/env bash
set -euo pipefail

REPO="cipheroute/CaelestiaGram"
INSTALL_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/caelestiagram"
BIN_DIR="${HOME}/.local/bin"
CONFIG_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/caelestiagram"
APP_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
ICON_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/icons/hicolor"

AUTOUPDATE=""
VERSION=""
FROM_SOURCE=0
UNINSTALL=0
YES=0

usage() {
  cat <<'EOF'
CaelestiaGram Linux Installer

Usage:
  install.sh [options]

Options:
  --autoupdate         Enable automatic update checks (no prompt)
  --no-autoupdate      Disable automatic update checks (no prompt)
  --version <tag>      Install a specific release tag (e.g. v7.4.7.2)
  --from-source        Clone and compile from source instead of downloading binary
  --uninstall          Remove CaelestiaGram binary, launcher, icons, and updater config
  -y, --yes            Accept defaults without prompting
  -h, --help           Show this help message
EOF
}

while [ "$#" -gt 0 ]; do
  case "$1" in
    --autoupdate)
      AUTOUPDATE="true"
      shift
      ;;
    --no-autoupdate)
      AUTOUPDATE="false"
      shift
      ;;
    --version)
      VERSION="${2:?--version requires a value}"
      shift 2
      ;;
    --version=*)
      VERSION="${1#*=}"
      [ -n "$VERSION" ] || { echo "--version requires a value" >&2; exit 1; }
      shift
      ;;
    --from-source)
      FROM_SOURCE=1
      shift
      ;;
    --uninstall)
      UNINSTALL=1
      shift
      ;;
    -y|--yes)
      YES=1
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "Unknown option: $1" >&2
      usage >&2
      exit 1
      ;;
  esac
done

if [ -n "$VERSION" ] && [[ "$VERSION" != v* ]]; then
  VERSION="v${VERSION}"
fi

log() {
  printf '\033[1;34m[caelestiagram]\033[0m %s\n' "$*"
}

warn() {
  printf '\033[1;33m[warning]\033[0m %s\n' "$*" >&2
}

die() {
  printf '\033[1;31m[error]\033[0m %s\n' "$*" >&2
  exit 1
}

if [ "$UNINSTALL" = "1" ]; then
  log "Removing CaelestiaGram..."
  rm -rf "$INSTALL_DIR"
  rm -f "$BIN_DIR/caelestia-gram"
  rm -f "$APP_DIR/io.github.cipheroute.CaelestiaGram.desktop"
  rm -f "$APP_DIR/caelestiagram.desktop"
  rm -f "$ICON_DIR/scalable/apps/io.github.cipheroute.CaelestiaGram.svg"
  rm -f "$ICON_DIR/scalable/apps/caelestiagram.svg"
  rm -f "$ICON_DIR/256x256/apps/io.github.cipheroute.CaelestiaGram.png"
  rm -f "$ICON_DIR/256x256/apps/caelestiagram.png"
  rm -f "$CONFIG_DIR/updater.json"
  rmdir "$CONFIG_DIR" 2>/dev/null || true
  command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$APP_DIR" >/dev/null 2>&1 || true
  log "Uninstalled. Telegram account data in ~/.local/share/CaelestiaGram (tdata) was kept untouched."
  exit 0
fi

if [ "$FROM_SOURCE" = "1" ]; then
  for cmd in git cmake ninja clang clang++ ccache; do
    command -v "$cmd" >/dev/null 2>&1 || die "Required build tool not found for --from-source: $cmd"
  done
  if ! command -v ld.mold >/dev/null 2>&1 && ! command -v mold >/dev/null 2>&1; then
    die "Required linker not found for --from-source: mold"
  fi
else
  for cmd in curl tar sha256sum; do
    command -v "$cmd" >/dev/null 2>&1 || die "Required tool not found: $cmd"
  done
fi

if [ -z "$AUTOUPDATE" ]; then
  if [ "$YES" = "1" ]; then
    AUTOUPDATE="true"
  elif [ -r /dev/tty ]; then
    printf '\nEnable automatic update checks from GitHub Releases? [Y/n]: ' > /dev/tty
    IFS= read -r reply < /dev/tty || reply=""
    case "${reply,,}" in
      n|no|н|нет)
        AUTOUPDATE="false"
        ;;
      *)
        AUTOUPDATE="true"
        ;;
    esac
  else
    AUTOUPDATE="false"
  fi
fi

install_assets() {
  local src_root="$1"
  mkdir -p "$BIN_DIR" "$APP_DIR" "$ICON_DIR/scalable/apps" "$ICON_DIR/256x256/apps" "$CONFIG_DIR"

  cat > "$BIN_DIR/caelestia-gram" <<EOF
#!/usr/bin/env bash
if [ -d "${INSTALL_DIR}/lib" ]; then
  export LD_LIBRARY_PATH="${INSTALL_DIR}/lib\${LD_LIBRARY_PATH:+:\$LD_LIBRARY_PATH}"
fi
if [ -d "${INSTALL_DIR}/plugins" ]; then
  export QT_PLUGIN_PATH="${INSTALL_DIR}/plugins"
fi
exec "${INSTALL_DIR}/caelestia-gram" "\$@"
EOF
  chmod +x "$BIN_DIR/caelestia-gram"

  if [ -f "$src_root/io.github.cipheroute.CaelestiaGram.svg" ]; then
    cp -f "$src_root/io.github.cipheroute.CaelestiaGram.svg" "$ICON_DIR/scalable/apps/io.github.cipheroute.CaelestiaGram.svg"
  elif [ -f "$src_root/caelestiagram.svg" ]; then
    cp -f "$src_root/caelestiagram.svg" "$ICON_DIR/scalable/apps/io.github.cipheroute.CaelestiaGram.svg"
  elif [ -f "$src_root/branding/caelestiagram-mark-transparent.svg" ]; then
    cp -f "$src_root/branding/caelestiagram-mark-transparent.svg" "$ICON_DIR/scalable/apps/io.github.cipheroute.CaelestiaGram.svg"
  fi
  rm -f "$ICON_DIR/scalable/apps/caelestiagram.svg"

  if [ -f "$src_root/io.github.cipheroute.CaelestiaGram.png" ]; then
    cp -f "$src_root/io.github.cipheroute.CaelestiaGram.png" "$ICON_DIR/256x256/apps/io.github.cipheroute.CaelestiaGram.png"
  elif [ -f "$src_root/caelestiagram.png" ]; then
    cp -f "$src_root/caelestiagram.png" "$ICON_DIR/256x256/apps/io.github.cipheroute.CaelestiaGram.png"
  elif [ -f "$src_root/branding/caelestiagram-mark-transparent.png" ]; then
    cp -f "$src_root/branding/caelestiagram-mark-transparent.png" "$ICON_DIR/256x256/apps/io.github.cipheroute.CaelestiaGram.png"
  fi
  rm -f "$ICON_DIR/256x256/apps/caelestiagram.png"

  local desktop_src=""
  for candidate in \
    "$src_root/io.github.cipheroute.CaelestiaGram.desktop" \
    "$src_root/caelestiagram.desktop" \
    "$src_root/packaging/caelestiagram.desktop"; do
    if [ -f "$candidate" ]; then
      desktop_src="$candidate"
      break
    fi
  done
  if [ -n "$desktop_src" ]; then
    local desktop_dst="$APP_DIR/io.github.cipheroute.CaelestiaGram.desktop"
    awk -v exec_bin="$BIN_DIR/caelestia-gram" '
      /^Exec=/ { print "Exec=\"" exec_bin "\" -- %u"; next }
      /^Icon=/ { print "Icon=io.github.cipheroute.CaelestiaGram"; next }
      /^StartupWMClass=/ { print "StartupWMClass=io.github.cipheroute.CaelestiaGram"; next }
      { print }
    ' "$desktop_src" > "$desktop_dst"
    chmod 0644 "$desktop_dst"
  fi
  rm -f "$APP_DIR/caelestiagram.desktop"

  cat > "$CONFIG_DIR/updater.json" <<EOF
{
  "auto_update": ${AUTOUPDATE}
}
EOF

  command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$APP_DIR" >/dev/null 2>&1 || true
  command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -f -t "$ICON_DIR" >/dev/null 2>&1 || true
}

if [ "$FROM_SOURCE" = "1" ]; then
  SRC_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/caelestiagram-src"
  if [ -d "$SRC_DIR/.git" ]; then
    log "Updating source tree in $SRC_DIR..."
    git -C "$SRC_DIR" pull --ff-only
    git -C "$SRC_DIR" submodule update --init --recursive
  else
    log "Cloning $REPO into $SRC_DIR..."
    git clone --recursive "https://github.com/${REPO}.git" "$SRC_DIR"
  fi
  MISSING_DEPS=()
  [ -d "$SRC_DIR/.deps/td/install/lib/cmake/tde2e" ] || MISSING_DEPS+=(".deps/td/install/lib/cmake/tde2e")
  [ -d "$SRC_DIR/.deps/wallet-engine-0.0.7/install" ] || MISSING_DEPS+=(".deps/wallet-engine-0.0.7/install")
  HAS_TG_OWT=0
  for tg_owt_dir in \
    "$SRC_DIR/.deps/tg_owt-r500/usr/lib/cmake/tg_owt" \
    /usr/lib/cmake/tg_owt \
    /usr/lib64/cmake/tg_owt \
    /usr/local/lib/cmake/tg_owt \
    /usr/lib/x86_64-linux-gnu/cmake/tg_owt; do
    if [ -d "$tg_owt_dir" ]; then
      HAS_TG_OWT=1
      break
    fi
  done
  [ "$HAS_TG_OWT" = "1" ] || MISSING_DEPS+=(".deps/tg_owt-r500/usr/lib/cmake/tg_owt (or system tg_owt)")
  if [ "${#MISSING_DEPS[@]}" -gt 0 ]; then
    printf '\033[1;31m[error]\033[0m Missing required prebuilt dependencies in %s:\n' "$SRC_DIR" >&2
    printf '  - %s\n' "${MISSING_DEPS[@]}" >&2
    die ".deps/ is excluded from git (.gitignore) and must be populated before building with --from-source."
  fi
  log "Building CaelestiaGram from source (release)..."
  (cd "$SRC_DIR" && ./scripts/build.sh --release)
  mkdir -p "$INSTALL_DIR"
  rm -rf "$INSTALL_DIR/lib" "$INSTALL_DIR/plugins" "$INSTALL_DIR/qt.conf"
  cp -f "$SRC_DIR/build/caelestia-gram" "$INSTALL_DIR/caelestia-gram"
  chmod +x "$INSTALL_DIR/caelestia-gram"
  install_assets "$SRC_DIR"
else
  ARCH="$(uname -m)"
  [ "$ARCH" = "x86_64" ] || die "Prebuilt binaries currently target x86_64 (detected: $ARCH). Use --from-source."

  API_URL="https://api.github.com/repos/${REPO}/releases/latest"
  if [ -n "$VERSION" ]; then
    API_URL="https://api.github.com/repos/${REPO}/releases/tags/${VERSION}"
  fi

  log "Fetching release metadata from GitHub..."
  RELEASE_JSON="$(curl -fsSL -H 'Accept: application/vnd.github+json' "$API_URL")" || die "Failed to fetch release info from $API_URL"

  TAG="$(printf '%s\n' "$RELEASE_JSON" | sed -n 's/.*"tag_name":[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)"
  ASSET_URL="$(printf '%s\n' "$RELEASE_JSON" | grep -oE 'https://[^"]+linux-x86_64\.tar\.xz' | head -n1 || true)"
  if [ -z "$ASSET_URL" ]; then
    ASSET_URL="$(printf '%s\n' "$RELEASE_JSON" | grep -oE 'https://[^"]+linux-x86_64\.tar\.zst' | head -n1 || true)"
  fi
  SHA_URL="$(printf '%s\n' "$RELEASE_JSON" | grep -oE 'https://[^"]+/SHA256SUMS' | head -n1 || true)"

  [ -n "$ASSET_URL" ] || die "Could not find linux-x86_64.tar.xz or .tar.zst asset in release ${TAG:-unknown}. Try --from-source."

  TMP_DIR="$(mktemp -d)"
  trap 'rm -rf "$TMP_DIR"' EXIT

  ARCHIVE_NAME="$(basename "$ASSET_URL")"
  log "Downloading ${ARCHIVE_NAME} (${TAG})..."
  curl -fL --progress-bar "$ASSET_URL" -o "$TMP_DIR/$ARCHIVE_NAME"

  if [ -n "$SHA_URL" ]; then
    log "Verifying SHA-256 checksum..."
    curl -fsSL "$SHA_URL" -o "$TMP_DIR/SHA256SUMS"
    (cd "$TMP_DIR" && grep -F "$ARCHIVE_NAME" SHA256SUMS | sha256sum -c -)
  else
    warn "SHA256SUMS not found in release; skipping checksum verification."
  fi

  log "Extracting to $INSTALL_DIR..."
  mkdir -p "$TMP_DIR/extract"
  case "$ARCHIVE_NAME" in
    *.tar.xz)
      command -v xz >/dev/null 2>&1 || die "Required tool not found to extract .tar.xz: xz"
      tar -xJf "$TMP_DIR/$ARCHIVE_NAME" -C "$TMP_DIR/extract"
      ;;
    *.tar.zst)
      command -v zstd >/dev/null 2>&1 || die "Required tool not found to extract .tar.zst: zstd"
      tar --zstd -xf "$TMP_DIR/$ARCHIVE_NAME" -C "$TMP_DIR/extract"
      ;;
    *)
      tar -xf "$TMP_DIR/$ARCHIVE_NAME" -C "$TMP_DIR/extract"
      ;;
  esac

  BIN_FOUND="$(find "$TMP_DIR/extract" -type f -name 'caelestia-gram' | head -n1 || true)"
  [ -n "$BIN_FOUND" ] || die "caelestia-gram binary not found inside archive"
  STAGE_ROOT="$(dirname "$BIN_FOUND")"

  mkdir -p "$INSTALL_DIR"
  cp -f "$BIN_FOUND" "$INSTALL_DIR/caelestia-gram.new"
  chmod +x "$INSTALL_DIR/caelestia-gram.new"
  mv -f "$INSTALL_DIR/caelestia-gram.new" "$INSTALL_DIR/caelestia-gram"

  rm -rf "$INSTALL_DIR/lib"
  if [ -d "$STAGE_ROOT/lib" ]; then
    mkdir -p "$INSTALL_DIR/lib"
    cp -af "$STAGE_ROOT/lib/." "$INSTALL_DIR/lib/"
  fi

  rm -rf "$INSTALL_DIR/plugins"
  if [ -d "$STAGE_ROOT/plugins" ]; then
    mkdir -p "$INSTALL_DIR/plugins"
    cp -af "$STAGE_ROOT/plugins/." "$INSTALL_DIR/plugins/"
  fi

  rm -f "$INSTALL_DIR/qt.conf"
  if [ -f "$STAGE_ROOT/qt.conf" ]; then
    cp -f "$STAGE_ROOT/qt.conf" "$INSTALL_DIR/qt.conf"
  fi

  install_assets "$STAGE_ROOT"
fi

if command -v ldd >/dev/null 2>&1; then
  MISSING_LIBS="$(LD_LIBRARY_PATH="${INSTALL_DIR}/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LC_ALL=C ldd "$INSTALL_DIR/caelestia-gram" 2>/dev/null | grep 'not found' || true)"
  if [ -n "$MISSING_LIBS" ]; then
    warn "Some shared libraries are missing on this system:"
    printf '%s\n' "$MISSING_LIBS" >&2
    warn "Install missing dependencies or rebuild locally with: curl -fsSL https://raw.githubusercontent.com/${REPO}/main/scripts/install.sh | bash -s -- --from-source"
  fi
fi

log "Installed CaelestiaGram to $INSTALL_DIR"
log "Auto-update checks: $AUTOUPDATE (change anytime in Settings -> CaelestiaGram -> System)"
if [[ ":$PATH:" != *":$BIN_DIR:"* ]]; then
  warn "$BIN_DIR is not in your PATH. Add: export PATH=\"$BIN_DIR:\$PATH\""
fi
log "Run: caelestia-gram"
