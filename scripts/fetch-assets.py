#!/usr/bin/env python3
"""Fetch pinned test assets used by the image tests.

The assets are not committed. The DamagedHelmet model is published by the
Khronos glTF Sample Assets repository under CC BY 4.0 / CC BY-NC 4.0; see the
downloaded LICENSE.md. Only the files required by the viewer test are fetched.
"""

from __future__ import annotations

import argparse
import hashlib
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEST = ROOT / "tests" / "assets"

COMMIT = "e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea"
BASE = f"https://raw.githubusercontent.com/KhronosGroup/glTF-Sample-Assets/{COMMIT}/Models/DamagedHelmet"

ASSETS: dict[str, tuple[str, str]] = {
    "DamagedHelmet/DamagedHelmet.gltf": (
        f"{BASE}/glTF/DamagedHelmet.gltf",
        "efe99dfac198094a30c71dc02a4d3421f0eef6bf335aeb695daa4d62134cd93f",
    ),
    "DamagedHelmet/DamagedHelmet.bin": (
        f"{BASE}/glTF/DamagedHelmet.bin",
        "61b33ead6aa3de23f39f02aaf0965bc3988575716a768f45b15d5ea3fb783fdf",
    ),
    "DamagedHelmet/Default_albedo.jpg": (
        f"{BASE}/glTF/Default_albedo.jpg",
        "2dc95e87aeb0cd7c8a65ef0eb8b23212388da0534ca379811427a9a8780511f5",
    ),
    "DamagedHelmet/Default_normal.jpg": (
        f"{BASE}/glTF/Default_normal.jpg",
        "f253ba09a90a86ffd8a807dc45d7953111f8b3421e15d7a21d1e915b01dd33c1",
    ),
    "DamagedHelmet/Default_metalRoughness.jpg": (
        f"{BASE}/glTF/Default_metalRoughness.jpg",
        "0f05e7ffbeaa974f7d2c83436b04109969966d64ab188cbc3a19a265a0a69ae0",
    ),
    "DamagedHelmet/Default_AO.jpg": (
        f"{BASE}/glTF/Default_AO.jpg",
        "7024051b65ed2ead8d24ebc9bd5ea61d4c21639a57b15dab29870668bcc6b90f",
    ),
    "DamagedHelmet/Default_emissive.jpg": (
        f"{BASE}/glTF/Default_emissive.jpg",
        "dd0057989f22f93a4ab796d06ebf85a7c12fbfae1d59a86ae8b0c54770dc1159",
    ),
    "DamagedHelmet/LICENSE.md": (
        f"{BASE}/LICENSE.md",
        "9ee9b071d55c4529173af454db46811b631de2f37182e58106e21865366cf865",
    ),
}


def sha256_of(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def download(url: str, destination: Path) -> None:
    request = urllib.request.Request(url, headers={"User-Agent": "eos-fetch-assets"})
    with urllib.request.urlopen(request, timeout=60) as response:
        data = response.read()
    destination.write_bytes(data)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true", help="verify installed assets")
    parser.add_argument("--force", action="store_true", help="re-download installed assets")
    args = parser.parse_args()

    failures = 0
    for relative, (url, expected) in ASSETS.items():
        path = DEST / relative
        if path.exists():
            actual = sha256_of(path)
            if actual == expected:
                if not args.force or args.check:
                    print(f"{relative}: ok")
                    continue
            elif args.check:
                print(f"{relative}: hash mismatch", file=sys.stderr)
                failures += 1
                continue
            elif not args.force:
                print(f"{relative}: hash mismatch; use --force to replace", file=sys.stderr)
                failures += 1
                continue
        elif args.check:
            print(f"{relative}: missing", file=sys.stderr)
            failures += 1
            continue

        print(f"{relative}: downloading")
        path.parent.mkdir(parents=True, exist_ok=True)
        temporary = path.with_name(path.name + ".part")
        try:
            download(url, temporary)
            actual = sha256_of(temporary)
            if actual != expected:
                print(f"{relative}: downloaded hash mismatch", file=sys.stderr)
                temporary.unlink(missing_ok=True)
                failures += 1
                continue
            temporary.replace(path)
        except OSError as error:
            print(f"{relative}: {error}", file=sys.stderr)
            temporary.unlink(missing_ok=True)
            failures += 1

    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
