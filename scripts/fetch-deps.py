#!/usr/bin/env python3
"""Fetch the pinned binary dependencies into the repository tree.

The tree is intentionally outside CMake's configure step: run this script once
(or from CI), then configure with CMake. CMake only reads the generated
manifest and fails with this script's name if the tree is missing.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import platform
import shutil
import sys
import tarfile
import urllib.request
import zipfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_ROOT = REPO_ROOT / "third_party" / "prebuilt"
LOCK_FILE = Path(__file__).with_name("deps.lock.json")
USER_AGENT = "eos-fetch-deps/1"


class FetchError(Exception):
    pass


def platform_tag() -> str:
    system = platform.system().lower()
    machine = platform.machine().lower()
    if machine in {"x86_64", "amd64"}:
        machine = "x86_64"
    elif machine in {"aarch64", "arm64"}:
        machine = "aarch64"
    return f"{system}-{machine}"


def load_lock() -> dict:
    with LOCK_FILE.open("r", encoding="utf-8") as handle:
        return json.load(handle)


def asset_for(lock: dict, package_name: str, platform_name: str) -> dict:
    package = lock["packages"].get(package_name)
    if package is None:
        raise FetchError(f"unknown package in lock file: {package_name}")
    assets = package.get("assets", {})
    asset = assets.get(platform_name) or assets.get("any")
    if asset is None:
        available = ", ".join(sorted(assets)) or "(none)"
        raise FetchError(
            f"{package_name} has no asset for {platform_name} (available: {available})"
        )
    return {**asset, "version": package["version"]}


def packages_for(lock: dict, platform_name: str) -> list[str]:
    platforms = lock.get("platforms")
    if platforms and platform_name in platforms:
        return platforms[platform_name]
    return list(lock["packages"])


def sha256_of(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def download(url: str, sha256: str, cache_dir: Path, offline: bool) -> Path:
    cache_dir.mkdir(parents=True, exist_ok=True)
    name = Path(url).name
    destination = cache_dir / f"{sha256}-{name}"

    if destination.exists():
        if sha256_of(destination) == sha256:
            print(f"  cached {name}")
            return destination
        destination.unlink()

    if offline:
        raise FetchError(f"{name} is not cached and --offline was requested")

    print(f"  downloading {url}")
    partial = destination.with_suffix(destination.suffix + ".part")
    digest = hashlib.sha256()
    try:
        request = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
        with urllib.request.urlopen(request, timeout=120) as response, partial.open("wb") as out:
            while True:
                chunk = response.read(1024 * 1024)
                if not chunk:
                    break
                digest.update(chunk)
                out.write(chunk)
    except Exception as error:  # urllib raises a variety of exceptions
        partial.unlink(missing_ok=True)
        raise FetchError(f"download failed for {url}: {error}") from error

    actual = digest.hexdigest()
    if actual != sha256:
        partial.unlink(missing_ok=True)
        raise FetchError(
            f"sha256 mismatch for {name}\n  expected {sha256}\n  got      {actual}"
        )
    os.replace(partial, destination)
    print(f"  cached {name} ({destination.stat().st_size} bytes)")
    return destination


def safe_extract(archive: Path, kind: str, destination: Path) -> None:
    destination.mkdir(parents=True, exist_ok=True)
    if kind == "zip":
        with zipfile.ZipFile(archive) as handle:
            for info in handle.infolist():
                path = Path(info.filename)
                if path.is_absolute() or ".." in path.parts:
                    raise FetchError(f"unsafe zip member: {info.filename}")
            handle.extractall(destination)
        return

    if kind in {"tar.gz", "tgz", "tar"}:
        with tarfile.open(archive, "r:*") as handle:
            members = handle.getmembers()
            root = destination.resolve()
            for member in members:
                path = Path(member.name)
                if path.is_absolute() or ".." in path.parts:
                    raise FetchError(f"unsafe tar member: {member.name}")
                if member.issym() or member.islnk():
                    target = Path(member.linkname)
                    if target.is_absolute():
                        raise FetchError(f"unsafe link target in {member.name}: {member.linkname}")
                    if member.issym():
                        resolved = (destination / path.parent / target).resolve()
                    else:
                        resolved = (destination / target).resolve()
                    if resolved != root and root not in resolved.parents:
                        raise FetchError(f"link escapes extraction root: {member.name}")
            if sys.version_info >= (3, 12):
                handle.extractall(destination, filter="data")
            else:
                handle.extractall(destination)
        return

    raise FetchError(f"unsupported archive type: {kind}")


def copy_entry(source: Path, destination: Path, kind: str) -> None:
    if kind == "dir":
        destination.mkdir(parents=True, exist_ok=True)
        shutil.copytree(source, destination, symlinks=True, dirs_exist_ok=True)
        return
    if kind == "file":
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, destination, follow_symlinks=False)
        return
    raise FetchError(f"unknown install entry type: {kind}")


def install_asset(
    package_name: str,
    asset: dict,
    archive: Path,
    root: Path,
    platform_name: str,
    force: bool,
) -> Path:
    relative = Path(package_name) / asset["version"] / platform_name
    final = root / relative
    required = [final / item for item in asset["required"]]

    if final.exists() and not force and all(path.exists() for path in required):
        print(f"{package_name}: already installed at {relative}")
        return relative

    print(f"{package_name}: installing into {relative}")
    staging = root / ".staging" / f"{package_name}-{os.getpid()}"
    if staging.exists():
        shutil.rmtree(staging)
    extracted = staging / "extracted"
    installed = staging / "installed"
    try:
        safe_extract(archive, asset["archive"], extracted)
        source_root = extracted / asset["root"] if asset["root"] else extracted
        if not source_root.is_dir():
            raise FetchError(f"{package_name}: archive root {asset['root']!r} is missing")

        installed.mkdir(parents=True)
        for entry in asset["install"]:
            source = source_root / entry["from"]
            destination = installed / entry["to"]
            if not source.exists():
                if entry.get("optional"):
                    continue
                raise FetchError(f"{package_name}: missing {entry['from']} in archive")
            copy_entry(source, destination, entry["type"])
            if "mode" in entry:
                os.chmod(destination, int(entry["mode"], 8))

        for item in asset["required"]:
            if not (installed / item).exists():
                raise FetchError(f"{package_name}: install is missing {item}")

        if final.exists():
            shutil.rmtree(final)
        final.parent.mkdir(parents=True, exist_ok=True)
        os.replace(installed, final)
    finally:
        shutil.rmtree(staging, ignore_errors=True)

    print(f"{package_name}: installed")
    return relative


def manifest_path(root: Path, platform_name: str) -> Path:
    return root / f"manifest-{platform_name}.cmake"


def write_manifest(root: Path, platform_name: str, relative: dict[str, Path]) -> None:
    variable_names = {
        "dawn": "DAWN",
        "dawn-headers": "DAWN_HEADERS",
        "slang": "SLANG",
        "emdawnwebgpu": "EMDAWNWEBGPU",
    }
    lock = load_lock()
    lines = [
        "# Generated by scripts/fetch-deps.py. Do not edit.",
        f'set(EOS_PREBUILT_VERSION "2")',
        f'set(EOS_PREBUILT_PLATFORM "{platform_name}")',
    ]
    for package_name in relative:
        variable = variable_names[package_name]
        lines.append(f'set(EOS_{variable}_REL "{relative[package_name].as_posix()}")')
        version = lock["packages"][package_name]["version"]
        lines.append(f'set(EOS_{variable}_VERSION "{version}")')
    lines.append("")

    destination = manifest_path(root, platform_name)
    destination.parent.mkdir(parents=True, exist_ok=True)
    temporary = destination.with_suffix(".cmake.tmp")
    temporary.write_text("\n".join(lines), encoding="utf-8")
    os.replace(temporary, destination)


def check(root: Path, platform_name: str) -> int:
    lock = load_lock()
    manifest = manifest_path(root, platform_name)
    if not manifest.exists() and (root / "manifest.cmake").exists():
        manifest = root / "manifest.cmake"
    failures = 0
    if not manifest.exists():
        print(f"missing {manifest}; run python3 scripts/fetch-deps.py", file=sys.stderr)
        failures += 1

    for package_name in packages_for(lock, platform_name):
        asset = asset_for(lock, package_name, platform_name)
        final = root / package_name / asset["version"] / platform_name
        missing = [item for item in asset["required"] if not (final / item).exists()]
        if missing:
            failures += 1
            print(f"{package_name}: missing {', '.join(missing)}", file=sys.stderr)
        else:
            print(f"{package_name}: ok ({final.relative_to(root)})")
    return 0 if failures == 0 else 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=DEFAULT_ROOT,
                        help=f"installation root (default: {DEFAULT_ROOT})")
    parser.add_argument("--platform", default=platform_tag(),
                        help="asset platform key (default: host)")
    parser.add_argument("--force", action="store_true", help="reinstall packages")
    parser.add_argument("--offline", action="store_true",
                        help="use only the archive cache")
    parser.add_argument("--check", action="store_true",
                        help="verify the installed tree and exit")
    parser.add_argument("--clean", action="store_true",
                        help="delete the installation root and exit")
    args = parser.parse_args()

    root = args.root.resolve()
    if args.clean:
        shutil.rmtree(root, ignore_errors=True)
        print(f"removed {root}")
        return 0
    if args.check:
        return check(root, args.platform)

    lock = load_lock()
    cache_dir = root / ".cache"
    relative: dict[str, Path] = {}

    for package_name in packages_for(lock, args.platform):
        asset = asset_for(lock, package_name, args.platform)
        archive = download(asset["url"], asset["sha256"], cache_dir, args.offline)
        relative[package_name] = install_asset(
            package_name, asset, archive, root, args.platform, args.force
        )

    write_manifest(root, args.platform, relative)
    print(f"manifest: {manifest_path(root, args.platform)}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except FetchError as error:
        print(f"fetch-deps: {error}", file=sys.stderr)
        sys.exit(1)
