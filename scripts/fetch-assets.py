#!/usr/bin/env python3
"""Fetch pinned test assets used by the image and conformance tests.

The assets are not committed.

- DamagedHelmet is published by the Khronos glTF Sample Assets repository
  under CC BY 4.0 / CC BY-NC 4.0; see the downloaded LICENSE.md.
- AlphaBlendModeTest is published by the Khronos glTF Sample Assets
  repository under CC BY 4.0; see the downloaded LICENSE.md.
- Seed-san is published by the VRM Consortium under the VRM Public License
  1.0; see the downloaded README.md and the license metadata inside the VRM.

Only the files required by the tests are fetched.
"""

from __future__ import annotations

import argparse
import hashlib
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEST = ROOT / "tests" / "assets"

GLTF_COMMIT = "e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea"
GLTF_BASE = f"https://raw.githubusercontent.com/KhronosGroup/glTF-Sample-Assets/{GLTF_COMMIT}/Models"
DAMAGED_HELMET_BASE = f"{GLTF_BASE}/DamagedHelmet"
ALPHA_BLEND_BASE = f"{GLTF_BASE}/AlphaBlendModeTest"
RIGGED_FIGURE_BASE = f"{GLTF_BASE}/RiggedFigure"
ANIMATED_MORPH_CUBE_BASE = f"{GLTF_BASE}/AnimatedMorphCube"

VRM_COMMIT = "94e82dd346fa6cf0337c4421728640e5252dd38e"
SEED_SAN_BASE = f"https://raw.githubusercontent.com/vrm-c/vrm-specification/{VRM_COMMIT}/samples/Seed-san"

ASSETS: dict[str, tuple[str, str]] = {
    "DamagedHelmet/DamagedHelmet.gltf": (
        f"{DAMAGED_HELMET_BASE}/glTF/DamagedHelmet.gltf",
        "efe99dfac198094a30c71dc02a4d3421f0eef6bf335aeb695daa4d62134cd93f",
    ),
    "DamagedHelmet/DamagedHelmet.bin": (
        f"{DAMAGED_HELMET_BASE}/glTF/DamagedHelmet.bin",
        "61b33ead6aa3de23f39f02aaf0965bc3988575716a768f45b15d5ea3fb783fdf",
    ),
    "DamagedHelmet/Default_albedo.jpg": (
        f"{DAMAGED_HELMET_BASE}/glTF/Default_albedo.jpg",
        "2dc95e87aeb0cd7c8a65ef0eb8b23212388da0534ca379811427a9a8780511f5",
    ),
    "DamagedHelmet/Default_normal.jpg": (
        f"{DAMAGED_HELMET_BASE}/glTF/Default_normal.jpg",
        "f253ba09a90a86ffd8a807dc45d7953111f8b3421e15d7a21d1e915b01dd33c1",
    ),
    "DamagedHelmet/Default_metalRoughness.jpg": (
        f"{DAMAGED_HELMET_BASE}/glTF/Default_metalRoughness.jpg",
        "0f05e7ffbeaa974f7d2c83436b04109969966d64ab188cbc3a19a265a0a69ae0",
    ),
    "DamagedHelmet/Default_AO.jpg": (
        f"{DAMAGED_HELMET_BASE}/glTF/Default_AO.jpg",
        "7024051b65ed2ead8d24ebc9bd5ea61d4c21639a57b15dab29870668bcc6b90f",
    ),
    "DamagedHelmet/Default_emissive.jpg": (
        f"{DAMAGED_HELMET_BASE}/glTF/Default_emissive.jpg",
        "dd0057989f22f93a4ab796d06ebf85a7c12fbfae1d59a86ae8b0c54770dc1159",
    ),
    "DamagedHelmet/LICENSE.md": (
        f"{DAMAGED_HELMET_BASE}/LICENSE.md",
        "9ee9b071d55c4529173af454db46811b631de2f37182e58106e21865366cf865",
    ),
    "AlphaBlendModeTest/AlphaBlendModeTest.gltf": (
        f"{ALPHA_BLEND_BASE}/glTF/AlphaBlendModeTest.gltf",
        "49e06672900df95593040d35bbc7a2ee5921ae8d46edc44b64ccf2df65e64849",
    ),
    "AlphaBlendModeTest/AlphaBlendModeTest.bin": (
        f"{ALPHA_BLEND_BASE}/glTF/AlphaBlendModeTest.bin",
        "bb89ab8d9ac0cfbc168e5d552e3ec2fe1285fd01bacb65c863d838b3db025c85",
    ),
    "AlphaBlendModeTest/MatBed_normal.jpg": (
        f"{ALPHA_BLEND_BASE}/glTF/MatBed_normal.jpg",
        "d8891a9c08e375507ac8f1fb260577bda5e90506e79db92ebbfb5caa9216be49",
    ),
    "AlphaBlendModeTest/MatBed_occlusionRoughnessMetallic.jpg": (
        f"{ALPHA_BLEND_BASE}/glTF/MatBed_occlusionRoughnessMetallic.jpg",
        "e1472454ad6be574c3a418985f06a8ba36877108a94f61590f01e118804379b4",
    ),
    "AlphaBlendModeTest/MatBed_baseColor.jpg": (
        f"{ALPHA_BLEND_BASE}/glTF/MatBed_baseColor.jpg",
        "71571cce0d86c7c5ed4ac73d852ec34e72e7234a2f905f2758e118519c950bcf",
    ),
    "AlphaBlendModeTest/AlphaBlendLabels.png": (
        f"{ALPHA_BLEND_BASE}/glTF/AlphaBlendLabels.png",
        "19c705f7e207384ca1ab01e0665601c051ca33c5848c03ce4fffad625b416b53",
    ),
    "AlphaBlendModeTest/LICENSE.md": (
        f"{ALPHA_BLEND_BASE}/LICENSE.md",
        "9f7fca74f2c1da063520099e41854e237cd0874a7a0bcfb5b93f1d0e6d9ce268",
    ),
    "RiggedFigure/RiggedFigure.gltf": (
        f"{RIGGED_FIGURE_BASE}/glTF/RiggedFigure.gltf",
        "ca84ebbf6084d755ff7ac81b3b7c8bc388da68c8aa4b2cf236503b07d3858cc6",
    ),
    "RiggedFigure/RiggedFigure0.bin": (
        f"{RIGGED_FIGURE_BASE}/glTF/RiggedFigure0.bin",
        "28baa193dbc2f8bfad9cb8c13ae16191c592725ea3b2b22b7f05ab701618ce27",
    ),
    "RiggedFigure/README.md": (
        f"{RIGGED_FIGURE_BASE}/README.md",
        "fdac90fe042c2cbd4f4e988a473990f249da8466bae57746f871dbd5eeac8de7",
    ),
    "AnimatedMorphCube/AnimatedMorphCube.gltf": (
        f"{ANIMATED_MORPH_CUBE_BASE}/glTF/AnimatedMorphCube.gltf",
        "0b910ed4b52fd9fbb565911fc7f9f285edb0f30fa4913a93143466d439d1092e",
    ),
    "AnimatedMorphCube/AnimatedMorphCube.bin": (
        f"{ANIMATED_MORPH_CUBE_BASE}/glTF/AnimatedMorphCube.bin",
        "4aba93918adba56c1cc688a38c527bc647e26f2c386802e119b4d01b7250dd23",
    ),
    "AnimatedMorphCube/README.md": (
        f"{ANIMATED_MORPH_CUBE_BASE}/README.md",
        "b872b016a274f02a0060117976150b1180f4090aa5042e1b5861d5d178d0971d",
    ),
    "Seed-san/vrm/Seed-san.vrm": (
        f"{SEED_SAN_BASE}/vrm/Seed-san.vrm",
        "624d0d554bc205bbdc33e22a68a2c3c20edebb3e573011ead8878a65e5329b23",
    ),
    "Seed-san/README.md": (
        f"{SEED_SAN_BASE}/README.md",
        "f0fdc21cf26437d9becd90a64d350bc0307fcfa172e1caea5aa39c52a5b3b9b6",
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
