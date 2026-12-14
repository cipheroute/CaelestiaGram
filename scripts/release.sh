#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

PUBLISH=0
SKIP_BUILD=0
REQUIRE_APPIMAGE=0
NO_ZST=0
CUSTOM_BINARY=""
VERSION=""

while [ "$#" -gt 0 ]; do
  case "$1" in
    --publish)
      PUBLISH=1
      shift
      ;;
    --skip-build)
      SKIP_BUILD=1
      shift
      ;;
    --require-appimage)
      REQUIRE_APPIMAGE=1
      shift
      ;;
    --no-zst)
      NO_ZST=1
      shift
      ;;
    --binary)
      CUSTOM_BINARY="${2:?--binary requires a path}"
      SKIP_BUILD=1
      shift 2
      ;;
    --binary=*)
      CUSTOM_BINARY="${1#*=}"
      [ -n "$CUSTOM_BINARY" ] || { echo "--binary requires a path" >&2; exit 1; }
      SKIP_BUILD=1
      shift
      ;;
    -h|--help)
      cat <<'EOF'
Usage: scripts/release.sh [version] [--publish] [--skip-build] [--binary <path>] [--require-appimage] [--no-zst]
EOF
      exit 0
      ;;
    *)
      if [ -z "$VERSION" ]; then
        VERSION="$1"
        shift
      else
        echo "Unknown argument: $1" >&2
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
ARCHIVE_XZ="$ROOT/dist/${PKG_NAME}.tar.xz"
ARCHIVE_ZST="$ROOT/dist/${PKG_NAME}.tar.zst"
APPIMAGE_OUT="$ROOT/dist/${PKG_NAME}.AppImage"
SRC_BIN="${CUSTOM_BINARY:-$BUILD_DIR/caelestia-gram}"

if [ "$SKIP_BUILD" != "1" ]; then
  for cmd in cmake ninja; do
    command -v "$cmd" >/dev/null 2>&1 || {
      echo "Error: required build tool not found: $cmd" >&2
      exit 1
    }
  done

  if [ -f "$BUILD_DIR/CMakeCache.txt" ] && ! grep -q "tg_owt-r500" "$BUILD_DIR/CMakeCache.txt"; then
    rm -rf "$BUILD_DIR"
  fi
  if [ ! -f "$BUILD_DIR/build.ninja" ]; then
    MISSING_TOOLS=()
    for cmd in clang clang++ ccache; do
      command -v "$cmd" >/dev/null 2>&1 || MISSING_TOOLS+=("$cmd")
    done
    if ! command -v ld.mold >/dev/null 2>&1 && ! command -v mold >/dev/null 2>&1; then
      MISSING_TOOLS+=("mold")
    fi
    if [ "${#MISSING_TOOLS[@]}" -gt 0 ]; then
      echo "Error: missing build toolchain tools: ${MISSING_TOOLS[*]}" >&2
      exit 1
    fi

    MISSING_DEPS=()
    [ -d "$ROOT/.deps/td/install/lib/cmake/tde2e" ] || MISSING_DEPS+=(".deps/td/install/lib/cmake/tde2e")
    [ -d "$ROOT/.deps/wallet-engine-0.0.7/install" ] || MISSING_DEPS+=(".deps/wallet-engine-0.0.7/install")
    HAS_TG_OWT=0
    for tg_owt_dir in \
      "$ROOT/.deps/tg_owt-r500/usr/lib/cmake/tg_owt" \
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
      echo "Error: missing required prebuilt dependencies in .deps/:" >&2
      printf '  - %s\n' "${MISSING_DEPS[@]}" >&2
      exit 1
    fi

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
      -DCMAKE_BUILD_RPATH="\$ORIGIN/lib" \
      -DCMAKE_INSTALL_RPATH="\$ORIGIN/lib" \
      -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON \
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

  BUILD_ENV=(
    env CCACHE_DEPEND=1 CCACHE_PCH_EXTSUM=1
    CCACHE_SLOPPINESS="pch_defines,time_macros,include_file_mtime,include_file_ctime"
  )
  BUILD_CMD=(cmake --build "$BUILD_DIR" --target Telegram -j"$(nproc)")
  if command -v systemd-run >/dev/null 2>&1 && systemctl --user status >/dev/null 2>&1; then
    systemd-run --user --scope --slice=caelestia-build.slice \
      -p MemoryMax="${BUDGET_MB}M" \
      -p MemorySwapMax=0 \
      -p ManagedOOMMemoryPressure=kill -- \
      "${BUILD_ENV[@]}" "${BUILD_CMD[@]}"
  else
    "${BUILD_ENV[@]}" "${BUILD_CMD[@]}"
  fi
fi

[ -x "$SRC_BIN" ] || {
  echo "Missing built binary: $SRC_BIN" >&2
  exit 1
}

for cmd in ldd readelf strip tar xz sha256sum; do
  command -v "$cmd" >/dev/null 2>&1 || {
    echo "Error: required packaging tool not found: $cmd" >&2
    exit 1
  }
done

find_qt6_plugins_dir() {
  local dir=""
  for qt_tool in qmake6 qtpaths6 qtpaths /usr/lib/qt6/bin/qtpaths; do
    if command -v "$qt_tool" >/dev/null 2>&1 || [ -x "$qt_tool" ]; then
      dir="$("$qt_tool" -query QT_INSTALL_PLUGINS 2>/dev/null || true)"
      if [ -n "$dir" ] && [ -d "$dir" ]; then
        printf '%s\n' "$dir"
        return 0
      fi
    fi
  done
  for candidate in /usr/lib/qt6/plugins /usr/lib/x86_64-linux-gnu/qt6/plugins /usr/lib64/qt6/plugins; do
    if [ -d "$candidate" ]; then
      printf '%s\n' "$candidate"
      return 0
    fi
  done
  return 1
}

is_excluded_lib() {
  case "$1" in
    linux-vdso.so*|ld-linux*.so*) return 0 ;;
    libc.so.*|libm.so.*|libmvec.so.*|libdl.so.*|librt.so.*|libpthread.so.*|libresolv.so.*|libanl.so.*|libutil.so.*|libnsl.so.*|libnss_*.so*|libBrokenLocale.so.*|libcrypt.so.*) return 0 ;;
    libgcc_s.so.*|libstdc++.so.*) return 0 ;;
    libGL.so*|libGLX.so*|libGLdispatch.so*|libGLESv2.so*|libOpenGL.so*|libEGL.so*|libEGL_*.so*|libvulkan.so*|libdrm.so*|libdrm_*.so*|libgbm.so*) return 0 ;;
    libva.so*|libva-*.so*|libvdpau.so*|libOpenCL.so*) return 0 ;;
    libwayland-*.so*) return 0 ;;
    libX11.so*|libX11-xcb.so*|libxcb.so*|libxcb-*.so*|libXau.so*|libXdmcp.so*|libXext.so*|libXfixes.so*) return 0 ;;
    libfontconfig.so*|libfreetype.so*) return 0 ;;
    libdbus-1.so*|libsystemd.so*|libudev.so*) return 0 ;;
    libpipewire-*.so*|libpulse.so*|libpulse-*.so*|libpulsecommon-*.so*|libasound.so*|libjack.so*) return 0 ;;
    libz.so.*|libuuid.so.*|libblkid.so.*|libmount.so.*) return 0 ;;
    *) return 1 ;;
  esac
}

rm -rf "$STAGE_DIR" "$ARCHIVE_XZ" "$ARCHIVE_ZST" "$APPIMAGE_OUT"
mkdir -p "$STAGE_DIR" "$ROOT/dist"

cp -f "$SRC_BIN" "$STAGE_DIR/caelestia-gram"
strip --strip-all "$STAGE_DIR/caelestia-gram"
chmod 0755 "$STAGE_DIR/caelestia-gram"

if LC_ALL=C readelf -d "$STAGE_DIR/caelestia-gram" 2>/dev/null | grep -q 'libQt6'; then
  mkdir -p "$STAGE_DIR/lib" "$STAGE_DIR/plugins"

  QT_PLUGINS_DIR="$(find_qt6_plugins_dir)" || {
    echo "Error: could not locate Qt6 plugins directory" >&2
    exit 1
  }

  shopt -s nullglob
  for sub in \
    platforms \
    wayland-shell-integration \
    wayland-decoration-client \
    wayland-graphics-integration-client \
    wayland-graphics-integration-server \
    xcbglintegrations \
    imageformats \
    iconengines \
    platforminputcontexts \
    tls \
    networkinformation; do
    if [ -d "$QT_PLUGINS_DIR/$sub" ]; then
      mkdir -p "$STAGE_DIR/plugins/$sub"
      for plugin in "$QT_PLUGINS_DIR/$sub"/*.so; do
        base="$(basename "$plugin")"
        if [ "$sub" = "imageformats" ] && [ "$base" = "libqpdf.so" ]; then
          continue
        fi
        if [ "$sub" = "platforms" ]; then
          case "$base" in
            libqwayland*.so|libqxcb*.so|libqoffscreen*.so|libqminimal.so) ;;
            *) continue ;;
          esac
        fi
        cp -L "$plugin" "$STAGE_DIR/plugins/$sub/$base"
        chmod 0755 "$STAGE_DIR/plugins/$sub/$base"
      done
    fi
  done
  if [ -f "$QT_PLUGINS_DIR/platformthemes/libqxdgdesktopportal.so" ]; then
    mkdir -p "$STAGE_DIR/plugins/platformthemes"
    cp -L "$QT_PLUGINS_DIR/platformthemes/libqxdgdesktopportal.so" "$STAGE_DIR/plugins/platformthemes/libqxdgdesktopportal.so"
    chmod 0755 "$STAGE_DIR/plugins/platformthemes/libqxdgdesktopportal.so"
  fi
  shopt -u nullglob

  cat > "$STAGE_DIR/qt.conf" <<'EOF'
[Paths]
Prefix = .
Plugins = plugins
EOF

  declare -A SEEN_LIBS=()
  QUEUE=("$STAGE_DIR/caelestia-gram")
  while IFS= read -r -d '' plugin_so; do
    QUEUE+=("$plugin_so")
  done < <(find "$STAGE_DIR/plugins" -type f -name '*.so*' -print0)

  idx=0
  while [ "$idx" -lt "${#QUEUE[@]}" ]; do
    bin="${QUEUE[$idx]}"
    idx=$((idx + 1))

    unset LDD_MAP
    declare -A LDD_MAP=()
    while IFS= read -r line; do
      case "$line" in
        *" => not found"*)
          missing="${line%% =>*}"
          missing="${missing#"${missing%%[![:space:]]*}"}"
          missing="${missing%"${missing##*[![:space:]]}"}"
          LDD_MAP["$(basename "$missing")"]="NOT_FOUND"
          ;;
        *" => /"*)
          lhs="${line%% =>*}"
          lhs="${lhs#"${lhs%%[![:space:]]*}"}"
          lhs="${lhs%"${lhs##*[![:space:]]}"}"
          rhs="${line#*=> }"
          rhs="${rhs% (0x*}"
          LDD_MAP["$(basename "$lhs")"]="$rhs"
          ;;
      esac
    done < <(LC_ALL=C ldd "$bin" 2>/dev/null || true)

    while IFS= read -r needed; do
      [ -z "$needed" ] && continue
      [ -n "${SEEN_LIBS[$needed]:-}" ] && continue
      SEEN_LIBS["$needed"]=1

      if is_excluded_lib "$needed"; then
        continue
      fi

      resolved="${LDD_MAP[$needed]:-}"
      if [ -z "$resolved" ] || [ "$resolved" = "NOT_FOUND" ] || [ ! -e "$resolved" ]; then
        echo "Error: missing shared library '$needed' required by '$bin'" >&2
        exit 1
      fi

      dest="$STAGE_DIR/lib/$needed"
      cp -L "$resolved" "$dest"
      chmod 0755 "$dest"
      QUEUE+=("$dest")
    done < <(LC_ALL=C readelf -d "$bin" 2>/dev/null | sed -n 's/.*(NEEDED).*Shared library: \[\(.*\)\].*/\1/p')
  done

  if command -v patchelf >/dev/null 2>&1; then
    patchelf --set-rpath '$ORIGIN/lib' "$STAGE_DIR/caelestia-gram"
    for so in "$STAGE_DIR"/lib/*.so*; do
      [ -f "$so" ] && patchelf --set-rpath '$ORIGIN' "$so" 2>/dev/null || true
    done
    while IFS= read -r -d '' plugin_so; do
      patchelf --set-rpath '$ORIGIN/../../lib' "$plugin_so" 2>/dev/null || true
    done < <(find "$STAGE_DIR/plugins" -type f -name '*.so*' -print0)
  else
    echo "Warning: patchelf not found; RPATH \$ORIGIN/lib was not injected via patchelf. Use caelestia-gram.sh or scripts/install.sh wrapper." >&2
  fi
else
  echo "Detected statically linked Qt6 binary; skipping shared Qt/library bundling."
fi

MISSING_STAGED="$(LD_LIBRARY_PATH="$STAGE_DIR/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LC_ALL=C ldd "$STAGE_DIR/caelestia-gram" 2>/dev/null | grep 'not found' || true)"
if [ -n "$MISSING_STAGED" ]; then
  echo "Error: unresolved shared libraries in staged binary:" >&2
  printf '%s\n' "$MISSING_STAGED" >&2
  exit 1
fi

cat > "$STAGE_DIR/caelestia-gram.sh" <<'EOF'
#!/usr/bin/env bash
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
if [ -d "${HERE}/lib" ]; then
  export LD_LIBRARY_PATH="${HERE}/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
if [ -d "${HERE}/plugins" ]; then
  export QT_PLUGIN_PATH="${HERE}/plugins"
fi
exec "${HERE}/caelestia-gram" "$@"
EOF
chmod 0755 "$STAGE_DIR/caelestia-gram.sh"

cp -f "$ROOT/branding/caelestiagram-mark-transparent.svg" "$STAGE_DIR/caelestiagram.svg"
cp -f "$ROOT/branding/caelestiagram-mark-transparent.png" "$STAGE_DIR/caelestiagram.png"
cp -f "$ROOT/packaging/caelestiagram.desktop" "$STAGE_DIR/caelestiagram.desktop"
cp -f "$ROOT/LICENSE" "$STAGE_DIR/LICENSE"
printf '%s\n' "$VERSION" > "$STAGE_DIR/VERSION"

ARTIFACTS=()

XZ_OPT="${XZ_OPT:--T0 -6}" tar -cJf "$ARCHIVE_XZ" -C "$ROOT/dist" "$PKG_NAME"
ARTIFACTS+=("$ARCHIVE_XZ")

if [ "$NO_ZST" != "1" ] && command -v zstd >/dev/null 2>&1; then
  tar --zstd -cf "$ARCHIVE_ZST" -C "$ROOT/dist" "$PKG_NAME"
  ARTIFACTS+=("$ARCHIVE_ZST")
fi

APPIMAGE_TOOL="${APPIMAGETOOL:-$(command -v appimagetool || command -v appimagetool-x86_64.AppImage || true)}"
if [ -n "$APPIMAGE_TOOL" ] && [ -x "$APPIMAGE_TOOL" ]; then
  APPIMAGETOOL="$APPIMAGE_TOOL" "$ROOT/scripts/make-appimage.sh" "$STAGE_DIR" "$APPIMAGE_OUT"
  ARTIFACTS+=("$APPIMAGE_OUT")
elif [ "$REQUIRE_APPIMAGE" = "1" ]; then
  echo "Error: --require-appimage specified, but appimagetool was not found" >&2
  exit 1
else
  echo "Note: appimagetool not found; skipping .AppImage generation."
fi

SUM_INPUTS=()
for art in "${ARTIFACTS[@]}"; do
  SUM_INPUTS+=("$(basename "$art")")
done
(cd "$ROOT/dist" && sha256sum "${SUM_INPUTS[@]}" > SHA256SUMS)

ls -lh "$STAGE_DIR/caelestia-gram" "${ARTIFACTS[@]}" "$ROOT/dist/SHA256SUMS"
if [ -d "$STAGE_DIR/lib" ]; then
  echo "Bundled libraries in lib/: $(find "$STAGE_DIR/lib" -maxdepth 1 -type f | wc -l)"
fi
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
    gh release upload "$TAG" --repo "$REPO" "${ARTIFACTS[@]}" "$ROOT/dist/SHA256SUMS" --clobber
  else
    gh release create "$TAG" --repo "$REPO" "${ARTIFACTS[@]}" "$ROOT/dist/SHA256SUMS" \
      --title "CaelestiaGram ${TAG}" \
      --generate-notes
  fi
fi
