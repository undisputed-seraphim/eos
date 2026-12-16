#!/usr/bin/env bash
# Builds and tests everything M0 covers on this host: Linux native + WASM, then
# runs the native, Slang-gate and headless-Chrome image tests.
set -euo pipefail

cd "$(dirname "$0")/.."

# Use the newest emsdk Node installation rather than a pinned version.
node_bin=$(python3 - "$HOME/emsdk/node" <<'PY'
import glob
import os
import re
import sys


def version_key(path):
    name = os.path.basename(os.path.dirname(path))
    return tuple(int(part) for part in re.findall(r"\d+", name))


bins = [
    path
    for path in glob.glob(os.path.join(sys.argv[1], "*/bin"))
    if os.path.exists(os.path.join(path, "node"))
]
print(max(bins, key=version_key) if bins else "")
PY
)
if [ -n "$node_bin" ]; then
    export PATH="$node_bin:$PATH"
fi

if ! python3 scripts/fetch-deps.py --check >/dev/null; then
  echo "installing prebuilt dependencies into third_party/prebuilt"
  python3 scripts/fetch-deps.py
fi

if ! python3 scripts/fetch-assets.py --check >/dev/null; then
  echo "installing test assets into tests/assets"
  python3 scripts/fetch-assets.py
fi

cmake --preset linux-debug
cmake --build --preset linux-debug

cmake --preset wasm-debug
cmake --build --preset wasm-debug
ctest --test-dir build/wasm-debug -L unit --output-on-failure

if [ ! -d tests/web/node_modules ]; then
  (cd tests/web && npm ci)
fi

ctest --preset linux-debug
