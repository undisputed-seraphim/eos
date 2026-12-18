#!/usr/bin/env python3
"""Compare a benchmark JSON report's cull CPU phase with a committed baseline.

Timing checks are deliberately not part of CTest. Run this manually on the same
machine class that produced the baseline after a perf-sensitive change.
"""

import argparse
import json
import sys


def load(path):
    with open(path, "r", encoding="utf-8") as file:
        return json.load(file)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("candidate", help="fresh benchmark JSON report")
    parser.add_argument("baseline", help="committed baseline JSON for the same machine")
    parser.add_argument(
        "--max-ratio",
        type=float,
        default=1.25,
        help="maximum allowed candidate/baseline median ratio (default: 1.25)",
    )
    args = parser.parse_args()
    candidate = load(args.candidate)
    baseline = load(args.baseline)

    for report, label in ((candidate, "candidate"), (baseline, "baseline")):
        for key in ("machine", "scene", "cpuMs"):
            if key not in report:
                print(f"{label} is missing {key}", file=sys.stderr)
                return 2
        if "cull" not in report["cpuMs"] or "median" not in report["cpuMs"]["cull"]:
            print(f"{label} is missing cpuMs.cull.median", file=sys.stderr)
            return 2
    if not candidate["machine"] or candidate["machine"] != baseline["machine"]:
        print(
            f"machine mismatch: candidate={candidate['machine']!r} baseline={baseline['machine']!r}",
            file=sys.stderr,
        )
        return 2
    if candidate["scene"] != baseline["scene"]:
        print(
            f"scene mismatch: candidate={candidate['scene']!r} baseline={baseline['scene']!r}",
            file=sys.stderr,
        )
        return 2
    base = float(baseline["cpuMs"]["cull"]["median"])
    cand = float(candidate["cpuMs"]["cull"]["median"])
    if base <= 0.0:
        print(f"invalid baseline cpuMs.cull.median={base}", file=sys.stderr)
        return 2
    ratio = cand / base
    print(
        f"{candidate['machine']} {candidate['scene']}: cpuMs.cull "
        f"{cand:.4f} vs baseline {base:.4f} ms ({ratio:.2f}x, limit {args.max_ratio:.2f}x)"
    )
    if ratio > args.max_ratio:
        print("cull CPU regression exceeds the allowed ratio", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
