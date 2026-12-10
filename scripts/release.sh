#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

PUBLISH=0
SKIP_BUILD=0
VERSION=""

for arg in "$@"; do
  case "$arg" in
    --publish)
      PUBLISH=1
      ;;
    --skip-build)
      SKIP_BUILD=1
      ;;
    -h|--help)
      cat <<'EOF'
Usage: scripts/release.sh [version] [--publish] [--skip-build]
EOF
      exit 0
      ;;
    *)
      if [ -z "$VERSION" ]; then
        VERSION="$arg"
      else
        echo "Unknown argument: $arg" >&2
        exit 1
      fi
      ;;
  esac
done

if [ -z "$VERSION" ]; then
  VERSION="$(awk '/^AppVersionStr[[:space:]]/ {print $2; exit}' "$ROOT/Telegram/build/version")"
  PATCH_REV="$(sed -n 's/.*kCaelestiaPatchRevision[[:space:]]*=[[:space:]]*\([0-9][0-9]*\).*/\1/p' "$ROOT/Telegram/SourceFiles/caelestia/caelestia_tools.cpp" | head -n1)"
  if [ -n "${PATCH_REV:-}" ] && [ "$PATCH_REV" -gt 0 ]; then
    VERSION="${VERSION}.${PATCH_REV}"
  fi
fi
VERSION="${VERSION#v}"
TAG="v${VERSION}"
BUILD_DIR="$ROOT/build"
PKG_NAME="CaelestiaGram-${TAG}-linux-x86_64"
STAGE_DIR="$ROOT/dist/${PKG_NAME}"
ARCHIVE="$ROOT/dist/${PKG_NAME}.tar.zst"

if [ "$SKIP_BUILD" != "1" ]; then
  if [ -f "$BUILD_DIR/CMakeCache.txt" ] && ! grep -q "tg_owt-r500" "$BUILD_DIR/CMakeCache.txt"; then
    rm -rf "$BUILD_DIR"
  fi
  if [ ! -f "$BUILD_DIR/build.ninja" ]; then
    API_ARGS=()
    if [ -f "$ROOT/.env.local" ]; then
      set -a
      # shellcheck disable=SC1091
      source "$ROOT/.env.local"
      set +a
    fi
    if [ -n "${TDESKTOP_API_ID:-}" ] && [ -n "${TDESKTOP_API_HASH:-}" ]; then
      API_ARGS=(
        "-DTDESKTOP_API_TEST=OFF"
        "-DTDESKTOP_API_ID=${TDESKTOP_API_ID}"
        "-DTDESKTOP_API_HASH=${TDESKTOP_API_HASH}"
      )
    else
      API_ARGS=("-DTDESKTOP_API_TEST=ON")
    fi

    EXTRA_CMAKE_ARGS=()
    if [ -d "$ROOT/.deps/tg_owt-r500/usr/lib/cmake/tg_owt" ]; then
      EXTRA_CMAKE_ARGS+=("-Dtg_owt_DIR=$ROOT/.deps/tg_owt-r500/usr/lib/cmake/tg_owt")
    fi

    cmake -B "$BUILD_DIR" -S "$ROOT" -G Ninja \
      -DCMAKE_C_COMPILER=clang \
      -DCMAKE_CXX_COMPILER=clang++ \
      -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
      -DCMAKE_C_COMPILER_LAUNCHER=ccache \
      -DCMAKE_EXE_LINKER_FLAGS="-fuse-ld=mold" \
      -DCMAKE_SHARED_LINKER_FLAGS="-fuse-ld=mold" \
      -DCMAKE_BUILD_TYPE=Release \
      -DDESKTOP_APP_ENABLE_LTO=OFF \
      -DDESKTOP_APP_DISABLE_AUTOUPDATE=ON \
      -DDESKTOP_APP_USE_PACKAGED_FONTS=ON \
      -Dtde2e_DIR="$ROOT/.deps/td/install/lib/cmake/tde2e" \
      -DCMAKE_PREFIX_PATH="$ROOT/.deps/wallet-engine-0.0.7/install" \
      "${EXTRA_CMAKE_ARGS[@]}" \
      "${API_ARGS[@]}"
  fi

  AVAIL_MB=$(awk '/^MemAvailable:/ {print int($2/1024)}' /proc/meminfo)
  BUDGET_MB=$((AVAIL_MB - 1536))
  if [ "$BUDGET_MB" -lt 1024 ]; then
    echo "Refusing build: only ${AVAIL_MB} MiB MemAvailable (< 2.5 GiB needed)" >&2
    exit 1
  fi

  systemd-run --user --scope --slice=caelestia-build.slice \
    -p MemoryMax="${BUDGET_MB}M" \
    -p MemorySwapMax=0 \
    -p ManagedOOMMemoryPressure=kill -- \
    env CCACHE_DEPEND=1 CCACHE_PCH_EXTSUM=1 \
    CCACHE_SLOPPINESS="pch_defines,time_macros,include_file_mtime,include_file_ctime" \
    cmake --build "$BUILD_DIR" --target Telegram -j"$(nproc)"
fi

[ -x "$BUILD_DIR/caelestia-gram" ] || {
  echo "Missing built binary: $BUILD_DIR/caelestia-gram" >&2
  exit 1
}

rm -rf "$STAGE_DIR" "$ARCHIVE"
mkdir -p "$STAGE_DIR/lib" "$ROOT/dist"

cp -f "$BUILD_DIR/caelestia-gram" "$STAGE_DIR/caelestia-gram"
strip --strip-all "$STAGE_DIR/caelestia-gram"
chmod +x "$STAGE_DIR/caelestia-gram"

if [ -f /usr/lib/libtlottie.so ]; then
  cp -L /usr/lib/libtlottie.so "$STAGE_DIR/lib/libtlottie.so"
fi

cp -f "$ROOT/branding/caelestiagram-mark-transparent.svg" "$STAGE_DIR/caelestiagram.svg"
cp -f "$ROOT/branding/caelestiagram-mark-transparent.png" "$STAGE_DIR/caelestiagram.png"
cp -f "$ROOT/packaging/caelestiagram.desktop" "$STAGE_DIR/caelestiagram.desktop"
cp -f "$ROOT/LICENSE" "$STAGE_DIR/LICENSE"
printf '%s\n' "$VERSION" > "$STAGE_DIR/VERSION"

tar --zstd -cf "$ARCHIVE" -C "$ROOT/dist" "$PKG_NAME"
(cd "$ROOT/dist" && sha256sum "$(basename "$ARCHIVE")" > SHA256SUMS)

ls -lh "$STAGE_DIR/caelestia-gram" "$ARCHIVE" "$ROOT/dist/SHA256SUMS"
cat "$ROOT/dist/SHA256SUMS"

if [ "$PUBLISH" = "1" ]; then
  command -v gh >/dev/null 2>&1 || {
    echo "gh CLI is required for --publish" >&2
    exit 1
  }
  REPO="cipheroute/CaelestiaGram"
  git tag -f "$TAG" HEAD
  git push -f origin "refs/tags/${TAG}"
  if gh release view "$TAG" --repo "$REPO" >/dev/null 2>&1; then
    gh release upload "$TAG" --repo "$REPO" "$ARCHIVE" "$ROOT/dist/SHA256SUMS" --clobber
  else
    gh release create "$TAG" --repo "$REPO" "$ARCHIVE" "$ROOT/dist/SHA256SUMS" \
      --title "CaelestiaGram ${TAG}" \
      --generate-notes
  fi
fi
