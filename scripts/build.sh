#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

MODE="fast"
GAMING=0
FORCE_CONFIGURE="${FORCE_CONFIGURE:-0}"
for arg in "$@"; do
    case "$arg" in
        --fast|--dev)
            MODE="fast"
            ;;
        --gaming)
            MODE="fast"
            GAMING=1
            ;;
        --release)
            MODE="release"
            ;;
        --configure)
            FORCE_CONFIGURE=1
            ;;
    esac
done

if [ "$MODE" = "fast" ]; then
    BUILD_DIR="$ROOT/build-dev"
    MB_PER_JOB=650
else
    BUILD_DIR="$ROOT/build"
    MB_PER_JOB=1600
fi

# Configure ccache for tdesktop precompiled headers
export CCACHE_DEPEND=1
export CCACHE_PCH_EXTSUM=1
export CCACHE_SLOPPINESS="pch_defines,time_macros,include_file_mtime,include_file_ctime"

for cmd in cmake ninja; do
    if ! command -v "$cmd" >/dev/null 2>&1; then
        echo "Error: required build tool not found: $cmd" >&2
        exit 1
    fi
done

if [ "$FORCE_CONFIGURE" = "1" ] || [ ! -f "$BUILD_DIR/build.ninja" ]; then
    MISSING_TOOLS=()
    for cmd in clang clang++ ccache; do
        command -v "$cmd" >/dev/null 2>&1 || MISSING_TOOLS+=("$cmd")
    done
    if ! command -v ld.mold >/dev/null 2>&1 && ! command -v mold >/dev/null 2>&1; then
        MISSING_TOOLS+=("mold")
    fi
    if [ "${#MISSING_TOOLS[@]}" -gt 0 ]; then
        echo "Error: missing build toolchain tools: ${MISSING_TOOLS[*]}" >&2
        echo "Install clang, ninja, mold, ccache, and cmake before configuring." >&2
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
        echo ".deps/ is excluded from git (.gitignore) and must be populated before building from source." >&2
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
        echo "Using custom TDESKTOP_API_ID from .env.local / environment"
        API_ARGS+=(
            "-DTDESKTOP_API_TEST=OFF"
            "-DTDESKTOP_API_ID=${TDESKTOP_API_ID}"
            "-DTDESKTOP_API_HASH=${TDESKTOP_API_HASH}"
        )
    else
        echo "No TDESKTOP_API_ID/TDESKTOP_API_HASH found; using TDESKTOP_API_TEST=ON"
        API_ARGS+=("-DTDESKTOP_API_TEST=ON")
    fi

    EXTRA_CMAKE_ARGS=()
    if [ "$MODE" = "fast" ]; then
        EXTRA_CMAKE_ARGS+=(
            "-DCMAKE_C_COMPILER=clang"
            "-DCMAKE_CXX_COMPILER=clang++"
            "-DCMAKE_BUILD_TYPE=RelWithDebInfo"
            "-DCMAKE_C_FLAGS_RELWITHDEBINFO=-O0 -g0 -DNDEBUG -Xclang -fno-pch-timestamp"
            "-DCMAKE_CXX_FLAGS_RELWITHDEBINFO=-O0 -g0 -DNDEBUG -Xclang -fno-pch-timestamp"
            "-DDESKTOP_APP_ENABLE_LTO=OFF"
        )
    else
        EXTRA_CMAKE_ARGS+=(
            "-DCMAKE_C_COMPILER=clang"
            "-DCMAKE_CXX_COMPILER=clang++"
            "-DCMAKE_BUILD_TYPE=Release"
            "-DDESKTOP_APP_ENABLE_LTO=OFF"
        )
    fi

    if [ -d "$ROOT/.deps/tg_owt-r500/usr/lib/cmake/tg_owt" ]; then
        EXTRA_CMAKE_ARGS+=("-Dtg_owt_DIR=$ROOT/.deps/tg_owt-r500/usr/lib/cmake/tg_owt")
    fi

    cmake -B "$BUILD_DIR" -S "$ROOT" -G Ninja \
        -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
        -DCMAKE_C_COMPILER_LAUNCHER=ccache \
        -DCMAKE_EXE_LINKER_FLAGS="-fuse-ld=mold" \
        -DCMAKE_SHARED_LINKER_FLAGS="-fuse-ld=mold" \
        -DDESKTOP_APP_DISABLE_AUTOUPDATE=ON \
        -DDESKTOP_APP_USE_PACKAGED_FONTS=ON \
        -Dtde2e_DIR="$ROOT/.deps/td/install/lib/cmake/tde2e" \
        -DCMAKE_PREFIX_PATH="$ROOT/.deps/wallet-engine-0.0.7/install" \
        "${EXTRA_CMAKE_ARGS[@]}" \
        "${API_ARGS[@]}"
fi

# Smart RAM-aware job & cgroup budget calculation
NPROC=$(nproc 2>/dev/null || echo 4)
if [ "$GAMING" = "1" ]; then
    RESERVE_MB="${RESERVE_MB:-6144}"
    DEFAULT_GAMING_JOBS=$((NPROC > 8 ? NPROC / 2 : 4))
    JOBS="${JOBS:-$DEFAULT_GAMING_JOBS}"
fi
AVAIL_KB=$(awk '/^MemAvailable:/ { print $2; exit }' /proc/meminfo 2>/dev/null || echo 8388608)
AVAIL_MB=$((AVAIL_KB / 1024))
RESERVE_MB="${RESERVE_MB:-5120}"
BUDGET_MB=$((AVAIL_MB - RESERVE_MB))
if [ "$BUDGET_MB" -lt 3072 ]; then
    BUDGET_MB=3072
fi

MAX_JOBS=$((NPROC - 2))
if [ "$MAX_JOBS" -lt 2 ]; then
    MAX_JOBS=2
fi
if [ "$MODE" = "fast" ]; then
    [ "$MAX_JOBS" -gt 12 ] && MAX_JOBS=12
else
    [ "$MAX_JOBS" -gt 10 ] && MAX_JOBS=10
fi

if [ -z "${JOBS:-}" ]; then
    JOBS=$((BUDGET_MB / MB_PER_JOB))
    if [ "$JOBS" -lt 2 ]; then
        JOBS=2
    fi
    if [ "$JOBS" -gt "$MAX_JOBS" ]; then
        JOBS="$MAX_JOBS"
    fi
fi

MEM_MAX_MB=$((BUDGET_MB + 2048))

echo "Smart build ($MODE, gaming=$GAMING): BuildDir=$BUILD_DIR | MemAvailable=${AVAIL_MB}MiB | JOBS=${JOBS} | MemoryMax=${MEM_MAX_MB}M | MemorySwapMax=0"

UNIT="caelestiagram-build"
BUILD_CMD=(cmake --build "$BUILD_DIR" --target Telegram -j"$JOBS")
if [ "$GAMING" = "1" ]; then
    if command -v chrt >/dev/null 2>&1; then
        PRIO_CMD=(chrt -i 0 ionice -c3)
    else
        PRIO_CMD=(nice -n 19 ionice -c3)
    fi
    GAMING_QUOTA="$((NPROC * 65))%"
    CGROUP_PROPS=(-p CPUWeight=5 -p IOWeight=5 -p "CPUQuota=${GAMING_QUOTA}")
else
    PRIO_CMD=(nice -n 15 ionice -c2 -n 7)
    CGROUP_PROPS=(-p CPUWeight=20 -p IOWeight=20)
fi

if command -v systemd-run >/dev/null 2>&1 && systemctl --user status >/dev/null 2>&1; then
    systemctl --user reset-failed "${UNIT}.scope" >/dev/null 2>&1 || true
    WATCHER_PID=""
    if [ "$GAMING" = "1" ]; then
        (
            last_mode=""
            while true; do
                sleep 5
                systemctl --user is-active "${UNIT}.scope" >/dev/null 2>&1 || break
                if pgrep -f "sober|roblox|gamescope" >/dev/null 2>&1; then
                    mode="game"
                    if [ "$last_mode" != "$mode" ]; then
                        systemctl --user set-property "${UNIT}.scope" "CPUQuota=${GAMING_QUOTA}" CPUWeight=5 IOWeight=5 >/dev/null 2>&1 || true
                        last_mode="$mode"
                    fi
                else
                    mode="idle"
                    if [ "$last_mode" != "$mode" ]; then
                        systemctl --user set-property "${UNIT}.scope" CPUQuota=infinity CPUWeight=80 IOWeight=80 >/dev/null 2>&1 || true
                        last_mode="$mode"
                    fi
                fi
            done
        ) &
        WATCHER_PID=$!
        trap 'if [ -n "$WATCHER_PID" ]; then kill "$WATCHER_PID" 2>/dev/null || true; fi' EXIT
    fi
    systemd-run --user --scope --unit="$UNIT" \
        -p "MemoryMax=${MEM_MAX_MB}M" \
        -p "MemorySwapMax=0" \
        "${CGROUP_PROPS[@]}" \
        "${PRIO_CMD[@]}" \
        "${BUILD_CMD[@]}"
else
    "${PRIO_CMD[@]}" "${BUILD_CMD[@]}"
fi
