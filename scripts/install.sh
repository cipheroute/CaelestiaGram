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
  --version <tag>      Install a specific release tag (e.g. v1.0.0)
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
  rm -f "$APP_DIR/caelestiagram.desktop"
  rm -f "$ICON_DIR/scalable/apps/caelestiagram.svg"
  rm -f "$ICON_DIR/256x256/apps/caelestiagram.png"
  rm -f "$CONFIG_DIR/updater.json"
  rmdir "$CONFIG_DIR" 2>/dev/null || true
  command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$APP_DIR" >/dev/null 2>&1 || true
  log "Uninstalled. Telegram account data in ~/.local/share/CaelestiaGram (tdata) was kept untouched."
  exit 0
fi

for cmd in curl tar sha256sum; do
  command -v "$cmd" >/dev/null 2>&1 || die "Required tool not found: $cmd"
done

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
exec "${INSTALL_DIR}/caelestia-gram" "\$@"
EOF
  chmod +x "$BIN_DIR/caelestia-gram"

  if [ -f "$src_root/caelestiagram.svg" ]; then
    cp -f "$src_root/caelestiagram.svg" "$ICON_DIR/scalable/apps/caelestiagram.svg"
  elif [ -f "$src_root/branding/caelestiagram-mark-transparent.svg" ]; then
    cp -f "$src_root/branding/caelestiagram-mark-transparent.svg" "$ICON_DIR/scalable/apps/caelestiagram.svg"
  fi

  if [ -f "$src_root/caelestiagram.png" ]; then
    cp -f "$src_root/caelestiagram.png" "$ICON_DIR/256x256/apps/caelestiagram.png"
  elif [ -f "$src_root/branding/caelestiagram-mark-transparent.png" ]; then
    cp -f "$src_root/branding/caelestiagram-mark-transparent.png" "$ICON_DIR/256x256/apps/caelestiagram.png"
  fi

  if [ -f "$src_root/caelestiagram.desktop" ]; then
    cp -f "$src_root/caelestiagram.desktop" "$APP_DIR/caelestiagram.desktop"
  elif [ -f "$src_root/packaging/caelestiagram.desktop" ]; then
    cp -f "$src_root/packaging/caelestiagram.desktop" "$APP_DIR/caelestiagram.desktop"
  fi

  cat > "$CONFIG_DIR/updater.json" <<EOF
{
  "auto_update": ${AUTOUPDATE}
}
EOF

  command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$APP_DIR" >/dev/null 2>&1 || true
  command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -f -t "$ICON_DIR" >/dev/null 2>&1 || true
}

if [ "$FROM_SOURCE" = "1" ]; then
  command -v git >/dev/null 2>&1 || die "git is required for --from-source"
  SRC_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/caelestiagram-src"
  if [ -d "$SRC_DIR/.git" ]; then
    log "Updating source tree in $SRC_DIR..."
    git -C "$SRC_DIR" pull --ff-only
    git -C "$SRC_DIR" submodule update --init --recursive
  else
    log "Cloning $REPO into $SRC_DIR..."
    git clone --recursive "https://github.com/${REPO}.git" "$SRC_DIR"
  fi
  log "Building CaelestiaGram from source (release)..."
  (cd "$SRC_DIR" && ./scripts/build.sh --release)
  mkdir -p "$INSTALL_DIR"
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
  ASSET_URL="$(printf '%s\n' "$RELEASE_JSON" | grep -oE 'https://[^"]+linux-x86_64\.tar\.zst' | head -n1 || true)"
  SHA_URL="$(printf '%s\n' "$RELEASE_JSON" | grep -oE 'https://[^"]+/SHA256SUMS' | head -n1 || true)"

  [ -n "$ASSET_URL" ] || die "Could not find linux-x86_64.tar.zst asset in release ${TAG:-unknown}. Try --from-source."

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
  tar --zstd -xf "$TMP_DIR/$ARCHIVE_NAME" -C "$TMP_DIR/extract"

  BIN_FOUND="$(find "$TMP_DIR/extract" -type f -name 'caelestia-gram' | head -n1 || true)"
  [ -n "$BIN_FOUND" ] || die "caelestia-gram binary not found inside archive"
  STAGE_ROOT="$(dirname "$BIN_FOUND")"

  mkdir -p "$INSTALL_DIR"
  cp -f "$BIN_FOUND" "$INSTALL_DIR/caelestia-gram.new"
  chmod +x "$INSTALL_DIR/caelestia-gram.new"
  mv -f "$INSTALL_DIR/caelestia-gram.new" "$INSTALL_DIR/caelestia-gram"

  if [ -d "$STAGE_ROOT/lib" ]; then
    mkdir -p "$INSTALL_DIR/lib"
    cp -af "$STAGE_ROOT/lib/." "$INSTALL_DIR/lib/"
  fi

  install_assets "$STAGE_ROOT"
fi

if command -v ldd >/dev/null 2>&1; then
  MISSING_LIBS="$(LD_LIBRARY_PATH="${INSTALL_DIR}/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" ldd "$INSTALL_DIR/caelestia-gram" 2>/dev/null | grep 'not found' || true)"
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
