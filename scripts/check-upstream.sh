#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

UPSTREAM_URL="https://github.com/telegramdesktop/tdesktop.git"
UPSTREAM_REPO_SLUG="telegramdesktop/tdesktop"
OFFLINE=0
BASE_OVERRIDE=""
TARGET_TAG=""
TIMEOUT_SEC=10

usage() {
  cat <<'EOF'
Usage: scripts/check-upstream.sh [OPTIONS]

Check for newer upstream Telegram Desktop (tdesktop) releases relative to
CaelestiaGram's base version in Telegram/build/version and report which
changed upstream files intersect with CaelestiaGram's upstream hook files.

Options:
  --offline          Do not access the network; use local tags/refs only.
  --base <ver>       Override base upstream version (e.g. 7.4.7 or v7.4.7).
  --target <tag>     Compare against a specific upstream tag (e.g. v7.5.0).
  --remote <url>     Override upstream Git URL (default: tdesktop on GitHub).
  --timeout <sec>    Network timeout in seconds (default: 10).
  -h, --help         Show this help message and exit.
EOF
}

while [ "$#" -gt 0 ]; do
  case "$1" in
    --offline)
      OFFLINE=1
      shift
      ;;
    --base)
      if [ "$#" -lt 2 ]; then
        echo "Error: --base requires a version argument." >&2
        exit 2
      fi
      BASE_OVERRIDE="$2"
      shift 2
      ;;
    --target)
      if [ "$#" -lt 2 ]; then
        echo "Error: --target requires a tag argument." >&2
        exit 2
      fi
      TARGET_TAG="$2"
      shift 2
      ;;
    --remote)
      if [ "$#" -lt 2 ]; then
        echo "Error: --remote requires a URL or remote name." >&2
        exit 2
      fi
      UPSTREAM_URL="$2"
      shift 2
      ;;
    --timeout)
      if [ "$#" -lt 2 ]; then
        echo "Error: --timeout requires a numeric argument." >&2
        exit 2
      fi
      TIMEOUT_SEC="$2"
      shift 2
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "Unknown option: $1" >&2
      usage >&2
      exit 2
      ;;
  esac
done

VERSION_FILE="$ROOT/Telegram/build/version"
if [ ! -f "$VERSION_FILE" ]; then
  echo "Error: $VERSION_FILE not found." >&2
  exit 1
fi

read_base_version() {
  awk '$1 == "AppVersionStr" { print $2; exit }' "$VERSION_FILE"
}

if [ -n "$BASE_OVERRIDE" ]; then
  BASE_VER="${BASE_OVERRIDE#v}"
else
  BASE_VER="$(read_base_version)"
fi

if [ -z "$BASE_VER" ]; then
  echo "Error: could not read AppVersionStr from $VERSION_FILE." >&2
  exit 1
fi

BASE_TAG="v${BASE_VER}"

if [ -n "$TARGET_TAG" ] && [[ "$TARGET_TAG" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
  TARGET_TAG="v${TARGET_TAG}"
fi

# Compare two X.Y.Z versions: returns 0 if $1 > $2, 1 otherwise.
version_gt() {
  local a="$1" b="$2"
  local a1 a2 a3 b1 b2 b3
  IFS='.' read -r a1 a2 a3 <<< "$a"
  IFS='.' read -r b1 b2 b3 <<< "$b"
  a1=$((10#${a1:-0})); a2=$((10#${a2:-0})); a3=$((10#${a3:-0}))
  b1=$((10#${b1:-0})); b2=$((10#${b2:-0})); b3=$((10#${b3:-0}))
  if [ "$a1" -ne "$b1" ]; then
    [ "$a1" -gt "$b1" ]
  elif [ "$a2" -ne "$b2" ]; then
    [ "$a2" -gt "$b2" ]
  else
    [ "$a3" -gt "$b3" ]
  fi
}

collect_hook_files() {
  python3 - "$ROOT" "$BASE_TAG" <<'PY'
import os
import re
import subprocess
import sys

root = sys.argv[1]
base_tag = sys.argv[2]

hooks = set()

# Embedded baseline of known CaelestiaGram upstream hook points.
embedded = [
    "Telegram/SourceFiles/core/application.cpp",
    "Telegram/SourceFiles/history/view/history_view_message.h",
    "Telegram/SourceFiles/history/view/history_view_message.cpp",
    "Telegram/SourceFiles/history/view/media/history_view_photo.cpp",
    "Telegram/SourceFiles/history/view/media/history_view_gif.cpp",
    "Telegram/SourceFiles/history/view/media/history_view_media_grouped.cpp",
    "Telegram/SourceFiles/dialogs/dialogs_widget.cpp",
    "Telegram/SourceFiles/data/components/sponsored_messages.cpp",
    "Telegram/SourceFiles/data/components/promo_suggestions.cpp",
    "Telegram/SourceFiles/data/data_chat_filters.h",
    "Telegram/SourceFiles/data/data_chat_filters.cpp",
    "Telegram/SourceFiles/boxes/filters/edit_filter_box.h",
    "Telegram/SourceFiles/boxes/filters/edit_filter_box.cpp",
    "Telegram/SourceFiles/settings/sections/settings_folders.cpp",
    "Telegram/SourceFiles/window/window_filters_menu.cpp",
    "Telegram/SourceFiles/api/api_peer_search.cpp",
    "Telegram/SourceFiles/ui/controls/compose_ai_button_factory.cpp",
    "Telegram/SourceFiles/lang/translate_provider.cpp",
    "Telegram/SourceFiles/lang/translate_url_provider.cpp",
    "Telegram/SourceFiles/settings/sections/settings_chat.cpp",
    "Telegram/SourceFiles/main/main_domain.h",
    "Telegram/SourceFiles/main/main_domain.cpp",
    "Telegram/SourceFiles/main/main_account.h",
    "Telegram/SourceFiles/main/main_account.cpp",
    "Telegram/SourceFiles/storage/storage_domain.h",
    "Telegram/SourceFiles/storage/storage_domain.cpp",
    "Telegram/SourceFiles/boxes/connection_box.h",
    "Telegram/SourceFiles/boxes/connection_box.cpp",
]
hooks.update(embedded)

# Parse Telegram/SourceFiles/caelestia/AGENTS.md hook points section.
agents_md = os.path.join(root, "Telegram", "SourceFiles", "caelestia", "AGENTS.md")
if os.path.isfile(agents_md):
    with open(agents_md, "r", encoding="utf-8", errors="ignore") as f:
        text = f.read()
    m = re.search(r"## Key upstream hook points(.*?)(?:\n## |\Z)", text, re.S)
    section = m.group(1) if m else text
    for token in re.findall(r"`([^`]+)`", section):
        if "/" not in token and "." not in token:
            continue
        if "(" in token or " " in token:
            continue
        # Expand simple {h,cpp} braces.
        bm = re.search(r"\{([^}]+)\}", token)
        expanded = []
        if bm:
            prefix = token[:bm.start()]
            suffix = token[bm.end():]
            for part in bm.group(1).split(","):
                expanded.append(prefix + part.strip() + suffix)
        else:
            expanded.append(token)
        for p in expanded:
            if not re.search(r"\.(h|hpp|cpp|cc|c|style|cmake|txt)$", p):
                continue
            if p.startswith("caelestia_"):
                continue
            if p.startswith("Telegram/"):
                full = p
            else:
                full = "Telegram/SourceFiles/" + p.lstrip("./")
            if not full.startswith("Telegram/SourceFiles/caelestia/"):
                hooks.add(full)

# Add actual modified upstream files relative to base_tag if present locally.
try:
    check = subprocess.run(
        ["git", "-C", root, "rev-parse", "--verify", "--quiet", f"{base_tag}^{{commit}}"],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    if check.returncode == 0:
        diff = subprocess.run(
            ["git", "-C", root, "diff", "--name-only", f"{base_tag}..HEAD"],
            capture_output=True,
            text=True,
            check=False,
        )
        ignore_prefixes = (
            "Telegram/SourceFiles/caelestia/",
            "docs/",
            "scripts/",
            "packaging/",
            ".agents/",
        )
        for line in diff.stdout.splitlines():
            path = line.strip()
            if not path:
                continue
            if path.startswith(ignore_prefixes) or path in ("README.md", "README.ru.md"):
                continue
            hooks.add(path)
except Exception:
    pass

for path in sorted(hooks):
    print(path)
PY
}

echo "CaelestiaGram upstream sync checker"
echo "  Base version : ${BASE_VER} (tag: ${BASE_TAG})"
echo "  Upstream URL : ${UPSTREAM_URL}"
if [ "$OFFLINE" -eq 1 ]; then
  echo "  Mode         : offline (local refs only)"
fi
echo ""

ALL_TAGS=()
TAG_SOURCE=""

if [ "$OFFLINE" -eq 0 ]; then
  if RAW_TAGS="$(timeout "$TIMEOUT_SEC" git ls-remote --tags --refs "$UPSTREAM_URL" 'v*' 2>/dev/null)"; then
    TAG_SOURCE="remote"
    while IFS= read -r tag; do
      [ -n "$tag" ] && ALL_TAGS+=("$tag")
    done < <(
      printf '%s\n' "$RAW_TAGS" \
        | awk '{print $2}' \
        | sed 's|^refs/tags/||' \
        | grep -E '^v[0-9]+\.[0-9]+\.[0-9]+$' \
        | sort -V -u
    )
  else
    echo "Warning: failed to query remote tags from ${UPSTREAM_URL} (timeout=${TIMEOUT_SEC}s); falling back to local tags."
  fi
fi

if [ "${#ALL_TAGS[@]}" -eq 0 ]; then
  TAG_SOURCE="local"
  while IFS= read -r tag; do
    [ -n "$tag" ] && ALL_TAGS+=("$tag")
  done < <(
    git tag -l 'v*' \
      | grep -E '^v[0-9]+\.[0-9]+\.[0-9]+$' \
      | sort -V -u
  )
fi

NEWER_TAGS=()
for tag in "${ALL_TAGS[@]}"; do
  ver="${tag#v}"
  if version_gt "$ver" "$BASE_VER"; then
    NEWER_TAGS+=("$tag")
  fi
done

if [ "${#NEWER_TAGS[@]}" -eq 0 ]; then
  echo "Newer upstream tags (${TAG_SOURCE}): none (base ${BASE_TAG} is current)."
else
  echo "Newer upstream tags (${TAG_SOURCE}, ${#NEWER_TAGS[@]} found):"
  for tag in "${NEWER_TAGS[@]}"; do
    echo "  - ${tag}"
  done
fi

if [ -z "$TARGET_TAG" ] && [ "${#NEWER_TAGS[@]}" -gt 0 ]; then
  TARGET_TAG="${NEWER_TAGS[$((${#NEWER_TAGS[@]} - 1))]}"
fi

HOOK_FILES=()
while IFS= read -r f; do
  [ -n "$f" ] && HOOK_FILES+=("$f")
done < <(collect_hook_files)

echo ""
echo "Tracked CaelestiaGram upstream hook/modified files: ${#HOOK_FILES[@]}"

if [ -z "$TARGET_TAG" ]; then
  echo "No target upstream tag newer than ${BASE_TAG} to diff against."
  exit 0
fi

echo ""
echo "Comparing upstream ${BASE_TAG} -> ${TARGET_TAG}..."

UPSTREAM_CHANGED=()
DIFF_SOURCE=""
TRUNCATED_WARN=0

if git rev-parse --verify --quiet "${BASE_TAG}^{commit}" >/dev/null 2>&1 \
  && git rev-parse --verify --quiet "${TARGET_TAG}^{commit}" >/dev/null 2>&1; then
  DIFF_SOURCE="local git diff"
  while IFS= read -r f; do
    [ -n "$f" ] && UPSTREAM_CHANGED+=("$f")
  done < <(git diff --name-only "${BASE_TAG}..${TARGET_TAG}")
elif [ "$OFFLINE" -eq 0 ] && command -v curl >/dev/null 2>&1; then
  API_URL="https://api.github.com/repos/${UPSTREAM_REPO_SLUG}/compare/${BASE_TAG}...${TARGET_TAG}"
  TMP_JSON="$(mktemp)"
  trap 'rm -f "$TMP_JSON"' EXIT
  HTTP_CODE="$(curl -sS -L --max-time "$TIMEOUT_SEC" \
    -H "Accept: application/vnd.github+json" \
    -H "User-Agent: CaelestiaGram-check-upstream" \
    -w '%{http_code}' -o "$TMP_JSON" "$API_URL" 2>/dev/null || echo "000")"
  if [ "$HTTP_CODE" = "200" ]; then
    DIFF_SOURCE="GitHub compare API"
    while IFS= read -r line; do
      if [ "$line" = "__TRUNCATED__" ]; then
        TRUNCATED_WARN=1
      elif [ -n "$line" ]; then
        UPSTREAM_CHANGED+=("$line")
      fi
    done < <(
      python3 - "$TMP_JSON" <<'PY'
import json
import sys

with open(sys.argv[1], "r", encoding="utf-8") as f:
    data = json.load(f)
files = data.get("files") or []
if len(files) >= 300:
    print("__TRUNCATED__")
for item in files:
    name = item.get("filename")
    if name:
        print(name)
PY
    )
  else
    echo "Warning: GitHub compare API returned HTTP ${HTTP_CODE} (rate-limited, unavailable, or tag missing)."
    echo "Hint: run 'git fetch upstream --tags' for full local diff without API limits."
    exit 0
  fi
else
  echo "Local refs for ${BASE_TAG} and/or ${TARGET_TAG} are not fetched locally (offline mode)."
  echo "Hint: run 'git fetch upstream --tags' to compare changed files offline."
  exit 0
fi

echo "  Diff source          : ${DIFF_SOURCE}"
echo "  Upstream files changed: ${#UPSTREAM_CHANGED[@]}"
if [ "$TRUNCATED_WARN" -eq 1 ]; then
  echo "  Note: GitHub compare API caps file lists at 300 files; run 'git fetch upstream --tags' for a complete diff."
fi

INTERSECTIONS=()
if [ "${#UPSTREAM_CHANGED[@]}" -gt 0 ] && [ "${#HOOK_FILES[@]}" -gt 0 ]; then
  while IFS= read -r f; do
    [ -n "$f" ] && INTERSECTIONS+=("$f")
  done < <(
    comm -12 \
      <(printf '%s\n' "${HOOK_FILES[@]}" | sort -u) \
      <(printf '%s\n' "${UPSTREAM_CHANGED[@]}" | sort -u)
  )
fi

echo ""
if [ "${#INTERSECTIONS[@]}" -eq 0 ]; then
  echo "Hook intersections: 0 (clean sync expected on tracked CaelestiaGram hook files)."
else
  echo "Hook intersections (${#INTERSECTIONS[@]} potential conflict files):"
  for f in "${INTERSECTIONS[@]}"; do
    echo "  [!] ${f}"
  done
fi
