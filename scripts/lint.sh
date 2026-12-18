#!/usr/bin/env bash
# Formatting + the harness-side lint checks from the plan.
set -euo pipefail

cd "$(dirname "$0")/.."

files=$(find engine samples tests/slang_gate tools/eos-imgdiff -type f \( -name '*.h' -o -name '*.cpp' \))
clang-format --dry-run --Werror $files

# The web build must never block on WaitAny; native code should only use it
# behind an explicit platform guard.
if grep -RnE --include='*.cpp' --include='*.h' 'WaitAny[[:space:]]*\(' engine samples tests/slang_gate; then
  echo "WaitAny found outside a reviewed platform guard" >&2
  exit 1
fi

python3 -m py_compile tests/slang_gate/run_gate.py
python3 -m py_compile scripts/fetch-deps.py
python3 -m py_compile tools/eos-matc/eos_matc.py
python3 -m py_compile scripts/fetch-assets.py
python3 -m py_compile scripts/gen-srgb-tables.py
python3 -m py_compile scripts/check-wasm-size.py
python3 -m py_compile tests/bench/check_bench_regression.py
if compgen -G "third_party/prebuilt/manifest-*.cmake" >/dev/null; then
  python3 scripts/fetch-deps.py --check >/dev/null
fi
if [ "${EOS_TIDY:-0}" = 1 ]; then
  ./scripts/tidy.sh
fi
node --check web/server.mjs
node --check tests/web/run_triangle.mjs
node --check tests/web/run_lit_cube.mjs
node --check tests/web/run_gltf_viewer.mjs
node --check tests/web/run_vrm_viewer.mjs
node --check tests/web/run_bench.mjs
node --check tests/vrm_reference/capture.mjs
node --check tests/web/run_slang_gate.mjs
node --check tests/web/harness.mjs

echo "lint: ok"
