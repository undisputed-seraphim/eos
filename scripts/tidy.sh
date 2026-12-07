#!/usr/bin/env bash
# Runs clang-tidy against the configured compile database. Warnings are reported
# but do not fail the run; compile errors do.
set -euo pipefail

cd "$(dirname "$0")/.."

build="${1:-build/linux-debug}"
if [ ! -f "$build/compile_commands.json" ]; then
  echo "missing $build/compile_commands.json; configure a build first" >&2
  exit 1
fi

files=()
while IFS= read -r file; do
  files+=("$file")
done < <(find engine samples tests/slang_gate tools/eos-imgdiff -type f -name '*.cpp' ! -path 'tests/slang_gate/main_web.cpp' | sort)
clang-tidy --quiet -p "$build" "${files[@]}"
