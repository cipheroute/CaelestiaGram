#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-$ROOT_DIR/build-dev}"
OUT_FILE="$BUILD_DIR/compile_commands.json"
TMP_FILE="$OUT_FILE.tmp.$$"

if [[ ! -f "$BUILD_DIR/CMakeFiles/rules.ninja" ]]; then
  echo "error: missing $BUILD_DIR/CMakeFiles/rules.ninja" >&2
  exit 1
fi

mapfile -t RULES < <(
  awk '/^rule (CXX|C)_COMPILER__/ { print $2 }' "$BUILD_DIR/CMakeFiles/rules.ninja"
)

if [[ ${#RULES[@]} -eq 0 ]]; then
  echo "error: no C/CXX compiler rules found in rules.ninja" >&2
  exit 1
fi

ninja -C "$BUILD_DIR" -t compdb "${RULES[@]}" | python3 -c '
import json, os, re, sys

entries = json.load(sys.stdin)
src_exts = (".c", ".cc", ".cpp", ".cxx", ".m", ".mm")
ccache_re = re.compile(r"^\s*(?:/usr/bin/)?ccache\s+")
seen = set()
filtered = []

for entry in entries:
    cmd = entry.get("command") or ""
    f = entry.get("file") or ""
    if not cmd or not f.lower().endswith(src_exts):
        continue
    if not os.path.isabs(f):
        f_abs = os.path.normpath(os.path.join(entry.get("directory", ""), f))
    else:
        f_abs = f
    if not os.path.isfile(f_abs):
        continue
    key = (entry.get("directory", ""), f_abs, entry.get("output", ""))
    if key in seen:
        continue
    seen.add(key)
    cmd = ccache_re.sub("", cmd, count=1)
    filtered.append({
        "directory": entry["directory"],
        "command": cmd,
        "file": f,
        "output": entry.get("output", ""),
    })

json.dump(filtered, sys.stdout, indent=2)
sys.stdout.write("\n")
' > "$TMP_FILE"

mv "$TMP_FILE" "$OUT_FILE"
ln -sfn "${OUT_FILE#$ROOT_DIR/}" "$ROOT_DIR/compile_commands.json"

python3 -c '
import json, sys
d = json.load(open(sys.argv[1]))
print(f"Wrote {len(d)} entries to {sys.argv[1]}")
' "$OUT_FILE"
