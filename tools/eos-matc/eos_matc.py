#!/usr/bin/env python3
"""eos-matc: compile a Slang material to WGSL + reflection JSON.

This is the M1 driver. It shells out to slangc and Tint instead of linking
libslang, and emits both loose dev files and a generated header that embeds the
JSON for native and wasm builds.
"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
import time
from pathlib import Path

FORMAT_VERSION = "1.0.0"
RAW_DELIMITER = "EOSMATERIALJSON"


class MatcError(Exception):
    pass


def run(cmd: list[str]) -> str:
    process = subprocess.run(cmd, capture_output=True, text=True)
    if process.returncode != 0:
        raise MatcError(
            f"command failed ({process.returncode}): {' '.join(cmd)}\n"
            f"{process.stdout}\n{process.stderr}"
        )
    return process.stdout


def strip_override_ids(wgsl: str) -> str:
    # Slang emits @id(N) for Vulkan specialization constants. Dawn and Chrome
    # resolve pipeline constants by name, so remove the attribute.
    return re.sub(r"@id\(\d+\)\s+", "", wgsl)


def attribute(entry: dict, name: str) -> list | None:
    for attrib in entry.get("userAttribs", []):
        if attrib.get("name") == name:
            return attrib.get("arguments", [])
    return None


def entry_point(reflection: dict) -> dict:
    points = reflection.get("entryPoints", [])
    if not points:
        raise MatcError("reflection has no entry points")
    return points[0]


def compile_stage(
    args: argparse.Namespace, variant: int, entry: str, stage: str, out_dir: Path
) -> tuple[str, dict]:
    stem = f"{args.name}.{variant}.{stage}"
    wgsl_path = out_dir / f"{stem}.wgsl"
    reflection_path = out_dir / f"{stem}.json"
    command = [
        args.slangc,
        args.source,
        "-target",
        "wgsl",
        "-entry",
        entry,
        "-stage",
        stage,
        "-o",
        str(wgsl_path),
        "-reflection-json",
        str(reflection_path),
        f"-DEOS_MODEL={variant}",
    ]
    for include in args.includes:
        command += ["-I", include]
    for define in args.defines:
        command.append(f"-D{define}")
    run(command)

    raw = wgsl_path.read_text(encoding="utf-8")
    sanitized = strip_override_ids(raw)
    wgsl_path.write_text(sanitized, encoding="utf-8")
    run([args.tint, str(wgsl_path)])
    reflection = json.loads(reflection_path.read_text(encoding="utf-8"))
    return sanitized, reflection


def uniform_size(type_info: dict) -> int:
    for size in type_info.get("elementType", {}).get("sizes", []):
        if size.get("kind") == "uniform":
            return int(size.get("value", 0))
    return 0


def collect_bindings(reflection: dict, stage_flag: int) -> dict[tuple[int, int], dict]:
    result: dict[tuple[int, int], dict] = {}
    for parameter in reflection.get("parameters", []):
        binding = parameter.get("binding", {})
        if binding.get("kind") != "descriptorTableSlot":
            continue
        group = int(binding.get("space", 0))
        index = int(binding.get("index", 0))
        type_info = parameter.get("type", {})
        kind = type_info.get("kind")
        shape = type_info.get("baseShape")

        if kind == "constantBuffer":
            entry = {
                "group": group,
                "binding": index,
                "kind": "uniformBuffer",
                "minBindingSize": uniform_size(type_info),
            }
        elif kind == "samplerState":
            entry = {"group": group, "binding": index, "kind": "sampler"}
        elif kind == "resource" and shape == "structuredBuffer":
            entry = {"group": group, "binding": index, "kind": "storageBuffer", "readOnly": True}
        elif kind == "resource" and isinstance(shape, str) and shape.startswith("texture"):
            entry = {"group": group, "binding": index, "kind": "texture"}
        else:
            continue

        key = (group, index)
        existing = result.get(key)
        if existing is None:
            entry["visibility"] = stage_flag
            result[key] = entry
        else:
            existing["visibility"] |= stage_flag
    return result


def collect_parameters(reflection: dict) -> list[dict]:
    parameters: list[dict] = []
    for parameter in reflection.get("parameters", []):
        binding = parameter.get("binding", {})
        if binding.get("kind") != "descriptorTableSlot":
            continue
        if int(binding.get("space", 0)) != 2 or int(binding.get("index", 0)) != 0:
            continue
        type_info = parameter.get("type", {})
        if type_info.get("kind") != "constantBuffer":
            continue
        for field in type_info.get("elementType", {}).get("fields", []):
            field_binding = field.get("binding", {})
            parameters.append(
                {
                    "name": field.get("name", ""),
                    "offset": int(field_binding.get("offset", 0)),
                    "size": int(field_binding.get("size", 0)),
                }
            )
    return parameters


def collect_overrides(reflection: dict) -> list[dict]:
    overrides: list[dict] = []
    for parameter in reflection.get("parameters", []):
        binding = parameter.get("binding", {})
        if binding.get("kind") != "specializationConstant":
            continue
        overrides.append(
            {
                "name": parameter.get("name", ""),
                "id": int(binding.get("index", 0)),
            }
        )
    return overrides


def camel_case(name: str) -> str:
    parts = [part for part in re.split(r"[^0-9a-zA-Z]+", name) if part]
    return "".join(part[0].upper() + part[1:] for part in parts)


def json_raw_string(text: str) -> str:
    if f"){RAW_DELIMITER}\"" in text:
        raise MatcError("JSON contains the raw string delimiter")
    return f'R"{RAW_DELIMITER}({text}){RAW_DELIMITER}"'


def write_header(path: Path, name: str, document: dict) -> None:
    text = json.dumps(document, indent=2)
    variable = f"k{camel_case(name)}MaterialJson"
    content = (
        "// Generated by tools/eos-matc/eos_matc.py. Do not edit.\n"
        "#pragma once\n\n"
        "#include <string_view>\n\n"
        "namespace eos::generated {\n\n"
        f"inline constexpr std::string_view {variable} = {json_raw_string(text)};\n\n"
        "}  // namespace eos::generated\n"
    )
    path.write_text(content, encoding="utf-8")


def model_count(args: argparse.Namespace, out_dir: Path) -> int:
    if args.variants > 0:
        return args.variants
    _, reflection = compile_stage(args, 0, args.fragment_entry, "fragment", out_dir)
    models = attribute(entry_point(reflection), "eosModels")
    if not models:
        return 1
    return max(1, int(models[0]))


def compile_pack(args: argparse.Namespace) -> None:
    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)

    variants = model_count(args, out_dir)
    variant_entries: list[dict] = []
    merged_bindings: dict[tuple[int, int], dict] = {}
    parameters: list[dict] = []
    overrides: list[dict] = []
    render_state: dict = {}

    for variant in range(variants):
        vertex_wgsl, vertex_reflection = compile_stage(
            args, variant, args.vertex_entry, "vertex", out_dir
        )
        fragment_wgsl, fragment_reflection = compile_stage(
            args, variant, args.fragment_entry, "fragment", out_dir
        )
        variant_entries.append(
            {
                "key": variant,
                "vertexEntry": args.vertex_entry,
                "fragmentEntry": args.fragment_entry,
                "vertexWgsl": vertex_wgsl,
                "fragmentWgsl": fragment_wgsl,
            }
        )

        if variant == 0:
            merged_bindings = collect_bindings(vertex_reflection, 1)
            for key, entry in collect_bindings(fragment_reflection, 2).items():
                if key in merged_bindings:
                    merged_bindings[key]["visibility"] |= entry["visibility"]
                else:
                    merged_bindings[key] = entry
            parameters = collect_parameters(fragment_reflection)
            overrides = collect_overrides(fragment_reflection)

            entry = entry_point(fragment_reflection)
            models = attribute(entry, "eosModels") or [variants]
            queue = attribute(entry, "eosQueue") or [0]
            cull = attribute(entry, "eosCull") or [2]
            depth_test = attribute(entry, "eosDepthTest") or [1]
            depth_write = attribute(entry, "eosDepthWrite") or [1]
            render_state = {
                "queue": int(queue[0]),
                "cull": int(cull[0]),
                "depthTest": bool(depth_test[0]),
                "depthWrite": bool(depth_write[0]),
                "models": int(models[0]),
            }

    bindings = sorted(merged_bindings.values(), key=lambda item: (item["group"], item["binding"]))
    document = {
        "formatVersion": FORMAT_VERSION,
        "name": args.name,
        "materials": [
            {
                "name": args.name,
                "renderState": render_state,
                "variants": variant_entries,
                "bindings": bindings,
                "parameters": parameters,
                "overrides": overrides,
            }
        ],
    }

    json_path = out_dir / f"{args.name}.json"
    json_path.write_text(json.dumps(document, indent=2) + "\n", encoding="utf-8")
    header_path = out_dir / f"{args.name}_material.h"
    write_header(header_path, args.name, document)
    print(
        f"eos-matc: {args.name}: {variants} variant(s), "
        f"{len(bindings)} bindings, {len(parameters)} parameters -> {out_dir}"
    )


def watch(args: argparse.Namespace) -> None:
    roots = [Path(args.source)] + [Path(path) for path in args.includes]
    last: dict[str, float] = {}

    while True:
        current: dict[str, float] = {}
        for root in roots:
            candidates = [root] if root.is_file() else list(root.rglob("*.slang"))
            for path in candidates:
                if path.is_file():
                    current[str(path)] = path.stat().st_mtime
        if current != last:
            try:
                compile_pack(args)
            except MatcError as error:
                print(f"eos-matc: {error}", file=sys.stderr)
            last = current
        time.sleep(0.5)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--slangc", required=True)
    parser.add_argument("--tint", required=True)
    parser.add_argument("--source", required=True)
    parser.add_argument("--name", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--variants", type=int, default=1)
    parser.add_argument("--vertex-entry", default="vsMain")
    parser.add_argument("--fragment-entry", default="fsMain")
    parser.add_argument("--include", dest="includes", action="append", default=[])
    parser.add_argument("--define", dest="defines", action="append", default=[])
    parser.add_argument("--watch", action="store_true")
    args = parser.parse_args()

    try:
        compile_pack(args)
        if args.watch:
            watch(args)
    except MatcError as error:
        print(f"eos-matc: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
