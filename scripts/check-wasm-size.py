#!/usr/bin/env python3
"""Check release WASM build artifacts against the tracked size budget."""

from __future__ import annotations

import argparse
import pathlib
import sys

MIB = 1024 * 1024

# Per-artifact budgets include headroom for normal toolchain drift while still
# catching accidental debug/asset regressions in CI.
BUDGETS = {
    "samples/00_triangle/eos_triangle.wasm": int(1.5 * MIB),
    "samples/01_lit_cube/eos_lit_cube.wasm": int(3.5 * MIB),
    "samples/01_gltf_viewer/eos_gltf_viewer.wasm": int(4.0 * MIB),
    "samples/02_vrm_viewer/eos_vrm_viewer.wasm": int(4.0 * MIB),
    "tests/slang_gate/eos_slang_gate_web.wasm": int(0.75 * MIB),
}
TOTAL_BUDGET = int(14.0 * MIB)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--build-dir",
        default="build/wasm-release",
        type=pathlib.Path,
        help="WASM release build directory",
    )
    args = parser.parse_args()

    failed = False
    total = 0
    rows: list[tuple[str, int, int]] = []
    for relative, budget in BUDGETS.items():
        path = args.build_dir / relative
        if not path.exists():
            print(f"missing wasm artifact: {path}", file=sys.stderr)
            failed = True
            continue
        size = path.stat().st_size
        total += size
        rows.append((relative, size, budget))

    for relative, size, budget in rows:
        status = "ok" if size <= budget else "OVER BUDGET"
        print(
            f"{relative}: {size} bytes ({size / MIB:.2f} MiB) / "
            f"budget {budget} bytes ({budget / MIB:.2f} MiB) [{status}]"
        )
        if size > budget:
            failed = True

    total_status = "ok" if total <= TOTAL_BUDGET else "OVER BUDGET"
    print(
        f"total: {total} bytes ({total / MIB:.2f} MiB) / "
        f"budget {TOTAL_BUDGET} bytes ({TOTAL_BUDGET / MIB:.2f} MiB) [{total_status}]"
    )
    if total > TOTAL_BUDGET:
        failed = True
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
