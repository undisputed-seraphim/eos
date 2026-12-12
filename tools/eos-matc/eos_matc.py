#!/usr/bin/env python3
"""eos-matc: compile a Slang material to WGSL + reflection JSON.

This is the material compiler driver. It shells out to slangc and Tint instead
of linking libslang, and emits both loose dev files and a generated header that
embeds the JSON for native and wasm builds.
"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
import time
from itertools import product
from pathlib import Path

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
    args: argparse.Namespace,
    pass_name: str,
    key: int,
    entry: str,
    stage: str,
    out_dir: Path,
    defines: list[str],
) -> tuple[str, dict]:
    stem = f"{args.name}.{pass_name}.{key}.{stage}"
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
    ]
    merged_defines = {name: "0" for name in VARIANT_DEFINES.values()}
    for define in defines:
        name, _, value = define.partition("=")
        merged_defines[name] = value or "1"
    for define in args.defines:
        name, _, value = define.partition("=")
        merged_defines[name] = value or "1"
    for name, value in merged_defines.items():
        command.append(f"-D{name}={value}")
    for include in args.includes:
        command += ["-I", include]
    run(command)

    raw = wgsl_path.read_text(encoding="utf-8")
    # Keep @id(N): WebGPU keys a pipeline override by its decimal id, and the
    # runtime sets the constant with std::to_string(id).
    run([args.tint, str(wgsl_path)])
    reflection = json.loads(reflection_path.read_text(encoding="utf-8"))
    return raw, reflection


def uniform_size(type_info: dict) -> int:
    for size in type_info.get("elementType", {}).get("sizes", []):
        if size.get("kind") == "uniform":
            return int(size.get("value", 0))
    return 0


def scalar_type(type_info: dict) -> str | None:
    if type_info.get("kind") == "scalar":
        return type_info.get("scalarType")
    element = type_info.get("elementType", {})
    if element.get("kind") == "scalar":
        return element.get("scalarType")
    return element.get("elementType", {}).get("scalarType")


def texture_sample_type(result_type: dict) -> str:
    scalar = scalar_type(result_type)
    if scalar in ("uint8", "uint16", "uint32"):
        return "uint"
    if scalar in ("int8", "int16", "int32"):
        return "sint"
    return "float"


def texture_view_dimension(shape: str, is_array: bool) -> str:
    base = {
        "texture2D": "2d",
        "texture2DArray": "2dArray",
        "textureCube": "cube",
        "textureCubeArray": "cubeArray",
        "texture3D": "3d",
    }.get(shape, "2d")
    if is_array and base == "2d":
        return "2dArray"
    if is_array and base == "cube":
        return "cubeArray"
    return base


def collect_bindings(reflection: dict, stage_flag: int, wgsl: str) -> dict[tuple[int, int], dict]:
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
            name = parameter.get("name", "")
            if re.search(rf"\bvar<uniform>\s+{re.escape(name)}_\d+", wgsl) is None:
                continue
            entry = {
                "name": name,
                "group": group,
                "binding": index,
                "kind": "uniformBuffer",
                "minBindingSize": uniform_size(type_info),
            }
        elif kind == "samplerState":
            # Slang reflects comparison and filtering samplers identically. The
            # generated WGSL type is the reliable discriminator. Skip bindings
            # the stage does not actually emit (Slang also reflects file-scope
            # resources in the other stage).
            name = parameter.get("name", "")
            if re.search(rf"\bvar\s+{re.escape(name)}_\d+\s*:\s*sampler", wgsl) is None:
                continue
            comparison = (
                re.search(rf"\bvar\s+{re.escape(name)}_\d+\s*:\s*sampler_comparison\b", wgsl)
                is not None
            )
            entry = {
                "name": name,
                "group": group,
                "binding": index,
                "kind": "sampler",
                "samplerType": "comparison" if comparison else "filtering",
            }
        elif kind == "resource" and shape == "structuredBuffer":
            name = parameter.get("name", "")
            if re.search(rf"\bvar<storage[^>]*>\s+{re.escape(name)}_\d+", wgsl) is None:
                continue
            sizes = type_info.get("resultType", {}).get("sizes", [])
            min_size = next(
                (int(size.get("value", 0)) for size in sizes if size.get("kind") == "uniform"),
                0,
            )
            entry = {
                "name": name,
                "group": group,
                "binding": index,
                "kind": "storageBuffer",
                "readOnly": type_info.get("access") != "readWrite",
                "minBindingSize": min_size,
            }
        elif kind == "resource" and isinstance(shape, str) and shape.startswith("texture"):
            name = parameter.get("name", "")
            if re.search(rf"\bvar\s+{re.escape(name)}_\d+\s*:\s*texture", wgsl) is None:
                continue
            is_array = bool(type_info.get("array"))
            # DepthTexture2DArray reflects as a float resource; the WGSL type
            # carries the actual depth-texture contract.
            depth = (
                re.search(rf"\bvar\s+{re.escape(name)}_\d+\s*:\s*texture_depth\w*", wgsl)
                is not None
            )
            semantic = None
            for attrib in parameter.get("userAttribs", []):
                if attrib.get("name") == "eosTexture":
                    arguments = attrib.get("arguments", [])
                    if arguments:
                        semantic = str(arguments[0])
            entry = {
                "name": name,
                "group": group,
                "binding": index,
                "kind": "texture",
                "sampleType": "depth" if depth else texture_sample_type(type_info.get("resultType", {})),
                "viewDimension": texture_view_dimension(shape, is_array),
            }
            if semantic:
                entry["semantic"] = semantic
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



def read_render_state(entry: dict) -> dict:
    queue = attribute(entry, "eosQueue") or [2000]
    priority = attribute(entry, "eosPriority") or [0]
    cull = attribute(entry, "eosCull") or ["back"]
    cull_value = str(cull[0]).lower()
    if cull_value not in ("none", "front", "back"):
        raise MatcError(f"unknown eosCull value: {cull_value}")
    depth_test = attribute(entry, "eosDepthTest") or [1]
    depth_write = attribute(entry, "eosDepthWrite") or [1]
    blend = attribute(entry, "eosBlend") or ["opaque"]
    blend_value = str(blend[0]).lower()
    if blend_value not in ("opaque", "alpha", "additive", "premultiplied"):
        raise MatcError(f"unknown eosBlend value: {blend_value}")
    return {
        "queue": int(queue[0]),
        "priority": int(priority[0]),
        "cull": cull_value,
        "depthTest": bool(depth_test[0]),
        "depthWrite": bool(depth_write[0]),
        "blend": blend_value,
    }


# Feature axes are fixed by the runtime bitmask contract. Shading models are
# material definitions; these bits only describe mesh/material features.
VARIANT_BITS = {
    "skinning": 0,
    "morph": 1,
    "alphaMask": 2,
    "shadowReceive": 3,
}
VARIANT_DEFINES = {
    "skinning": "EOS_SKINNING",
    "morph": "EOS_MORPH",
    "alphaMask": "EOS_ALPHA_MASK",
    "shadowReceive": "EOS_SHADOW_RECEIVE",
}


def declared_axes(vertex_reflection: dict) -> list[str]:
    entry = entry_point(vertex_reflection)
    axes: list[str] = []
    for value in attribute(entry, "eosVariants") or []:
        for name in str(value).split(","):
            name = name.strip()
            if not name:
                continue
            if name not in VARIANT_BITS:
                raise MatcError(f"unknown eosVariants axis: {name}")
            if name not in axes:
                axes.append(name)
    axes.sort(key=lambda name: VARIANT_BITS[name])
    return axes


def variant_combinations(axes: list[str]) -> list[tuple[int, list[str]]]:
    if not axes:
        return [(0, [])]
    result: list[tuple[int, list[str]]] = []
    for values in product([0, 1], repeat=len(axes)):
        key = sum(
            1 << VARIANT_BITS[axis]
            for axis, value in zip(axes, values)
            if value
        )
        defines = [
            f"{VARIANT_DEFINES[axis]}={value}"
            for axis, value in zip(axes, values)
        ]
        result.append((key, defines))
    result.sort(key=lambda item: item[0])
    return result


def parameter_type(type_info: dict) -> str:
    kind = type_info.get("kind")
    if kind == "scalar":
        scalar = type_info.get("scalarType")
        return {
            "float16": "float",
            "float32": "float",
            "float64": "float",
            "int8": "int",
            "int16": "int",
            "int32": "int",
            "uint8": "uint",
            "uint16": "uint",
            "uint32": "uint",
            "bool": "bool",
        }.get(scalar, "unknown")
    if kind == "vector":
        count = int(type_info.get("elementCount", 0))
        scalar = type_info.get("elementType", {}).get("scalarType")
        if scalar in ("float16", "float32", "float64") and count in (2, 3, 4):
            return f"vec{count}"
    return "unknown"


def collect_vertex_inputs(vertex_reflection: dict) -> list[dict]:
    inputs: list[dict] = []
    for parameter in entry_point(vertex_reflection).get("parameters", []):
        binding = parameter.get("binding", {})
        if binding.get("kind") != "varyingInput":
            continue
        semantic = str(parameter.get("semanticName", ""))
        if semantic.startswith("SV_"):
            continue
        inputs.append(
            {
                "name": parameter.get("name", ""),
                "semantic": semantic,
                "location": int(binding.get("index", 0)),
                "type": parameter_type(parameter.get("type", {})),
            }
        )
    return inputs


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
            parameter = {
                "name": field.get("name", ""),
                "offset": int(field_binding.get("offset", 0)),
                "size": int(field_binding.get("size", 0)),
                "type": parameter_type(field.get("type", {})),
            }
            for attrib in field.get("userAttribs", []):
                attrib_name = attrib.get("name")
                arguments = attrib.get("arguments", [])
                if attrib_name == "eosDefault" and arguments:
                    parameter["default"] = float(arguments[0])
                elif attrib_name == "eosDefault4" and len(arguments) >= 4:
                    parameter["default"] = [float(value) for value in arguments[:4]]
            parameters.append(parameter)
    return parameters


def collect_overrides(reflection: dict, stage: str, wgsl: str) -> list[dict]:
    overrides: list[dict] = []
    for parameter in reflection.get("parameters", []):
        binding = parameter.get("binding", {})
        if binding.get("kind") != "specializationConstant":
            continue
        # Slang reflects file-scope constants in both stages even when a stage
        # does not use them. Only set the pipeline constant on stages whose WGSL
        # actually declares the override.
        override_id = int(binding.get("index", 0))
        if re.search(rf"@id\({override_id}\)\s+override\b", wgsl) is None:
            continue
        overrides.append(
            {
                "name": parameter.get("name", ""),
                "id": override_id,
                "stage": stage,
            }
        )
    return overrides


def merge_bindings(target: dict, source: dict) -> None:
    for key, entry in source.items():
        existing = target.get(key)
        if existing is None:
            target[key] = entry
            continue
        for field in ("name", "kind", "sampleType", "viewDimension", "samplerType", "readOnly"):
            if existing.get(field) != entry.get(field):
                raise MatcError(f"binding {key} differs between stages or variants ({field})")
        existing["visibility"] |= entry["visibility"]
        existing["minBindingSize"] = max(existing.get("minBindingSize", 0), entry.get("minBindingSize", 0))


def merge_parameters(target: list, source: list) -> None:
    for parameter in source:
        existing = next((item for item in target if item["name"] == parameter["name"]), None)
        if existing is None:
            target.append(parameter)
        elif (
            existing["offset"] != parameter["offset"]
            or existing["size"] != parameter["size"]
            or existing.get("type") != parameter.get("type")
        ):
            raise MatcError(f"parameter {parameter['name']} differs between stages")


def merge_overrides(target: list, source: list) -> None:
    for item in source:
        existing = next((entry for entry in target if entry["id"] == item["id"]), None)
        if existing is None:
            target.append(item)
        else:
            if existing["name"] != item["name"]:
                raise MatcError(f"override id {item['id']} has conflicting names")
            if existing["stage"] != item["stage"]:
                existing["stage"] = "both"


def camel_case(name: str) -> str:
    parts = [part for part in re.split(r"[^0-9a-zA-Z]+", name) if part]
    return "".join(part[0].upper() + part[1:] for part in parts)


def json_raw_string(text: str) -> str:
    if f"){RAW_DELIMITER}\"" in text:
        raise MatcError("JSON contains the raw string delimiter")
    return f'R"{RAW_DELIMITER}({text}){RAW_DELIMITER}"'


def write_atomic(path: Path, text: str) -> None:
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_text(text, encoding="utf-8")
    temporary.replace(path)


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
    write_atomic(path, content)


PASS_KIND_ALIASES = {
    "main": "forward",
    "depth": "prepass",
}
PASS_KINDS = {"forward", "prepass", "shadow", "outline", "overlay", "custom"}


def pass_specs(args: argparse.Namespace) -> list[tuple[str, str, str, str]]:
    specs = args.passes
    if not specs:
        specs = [
            f"{args.pass_name}:{args.pass_kind}:{args.vertex_entry}:{args.fragment_entry}"
        ]

    result: list[tuple[str, str, str, str]] = []
    for spec in specs:
        parts = [part.strip() for part in spec.split(":")]
        if len(parts) != 4 or not all(parts):
            raise MatcError(
                f"invalid pass spec '{spec}'; expected name:kind:vertex-entry:fragment-entry"
            )
        name, kind, vertex_entry, fragment_entry = parts
        kind = PASS_KIND_ALIASES.get(kind, kind)
        if kind not in PASS_KINDS:
            raise MatcError(f"unknown pass kind: {kind}")
        result.append((name, kind, vertex_entry, fragment_entry))
    return result


def compile_pack(args: argparse.Namespace) -> None:
    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)

    specs = pass_specs(args)
    merged_bindings: dict[tuple[int, int], dict] = {}
    parameters: list[dict] = []
    overrides: list[dict] = []
    shadow_state = {"cast": True, "receive": True, "self": True}
    skinned_state = False
    passes: list[dict] = []

    for pass_index, (pass_name, pass_kind, vertex_entry, fragment_entry) in enumerate(specs):
        variant_entries: list[dict] = []
        render_state: dict = {}

        # Probe both stages for declared feature axes. Slang currently reflects
        # custom user attributes on the fragment entry reliably; the vertex
        # entry is probed as well so either declaration works.
        probe_wgsl, probe_reflection = compile_stage(
            args, pass_name, 0, vertex_entry, "vertex", out_dir, []
        )
        probe_fragment_wgsl, probe_fragment_reflection = compile_stage(
            args, pass_name, 0, fragment_entry, "fragment", out_dir, []
        )
        axes = declared_axes(probe_reflection)
        for axis in declared_axes(probe_fragment_reflection):
            if axis not in axes:
                axes.append(axis)
        axes.sort(key=lambda name: VARIANT_BITS[name])
        if args.variants > 1 and not axes:
            raise MatcError(
                f"pass '{pass_name}' requests --variants {args.variants} without "
                "declaring [eosVariants(...)]"
            )
        combinations = variant_combinations(axes)

        for key, defines in combinations:
            if key == 0 and not axes:
                vertex_wgsl, vertex_reflection = probe_wgsl, probe_reflection
                fragment_wgsl, fragment_reflection = probe_fragment_wgsl, probe_fragment_reflection
            else:
                vertex_wgsl, vertex_reflection = compile_stage(
                    args, pass_name, key, vertex_entry, "vertex", out_dir, defines
                )
                fragment_wgsl, fragment_reflection = compile_stage(
                    args, pass_name, key, fragment_entry, "fragment", out_dir, defines
                )
            variant_entries.append(
                {
                    "key": key,
                    "vertexEntry": vertex_entry,
                    "fragmentEntry": fragment_entry,
                    "vertexWgsl": vertex_wgsl,
                    "fragmentWgsl": fragment_wgsl,
                    "inputs": collect_vertex_inputs(vertex_reflection),
                }
            )

            # Collect from both stages and every variant so a parameter or
            # binding used only in the vertex stage or a non-default variant is
            # not lost.
            merge_bindings(merged_bindings, collect_bindings(vertex_reflection, 1, vertex_wgsl))
            merge_bindings(merged_bindings, collect_bindings(fragment_reflection, 2, fragment_wgsl))
            merge_parameters(parameters, collect_parameters(vertex_reflection))
            merge_parameters(parameters, collect_parameters(fragment_reflection))

            # Overrides are scoped to the pass and variant that actually
            # declares them. The runtime filters by these fields when building
            # pipelines.
            pass_overrides: list[dict] = []
            merge_overrides(pass_overrides, collect_overrides(vertex_reflection, "vertex", vertex_wgsl))
            merge_overrides(pass_overrides, collect_overrides(fragment_reflection, "fragment", fragment_wgsl))
            for override in pass_overrides:
                override["pass"] = pass_index
                override["variant"] = key
                overrides.append(override)

            entry = entry_point(fragment_reflection)
            variant_state = read_render_state(entry)
            if key == 0:
                render_state = variant_state
            elif variant_state != render_state:
                raise MatcError(
                    f"pass '{pass_name}' render state differs across variants"
                )

            if pass_kind == "forward" and key == 0:
                vertex_reflection_entry = entry_point(vertex_reflection)
                skinned = attribute(vertex_reflection_entry, "eosSkinned") or [0]
                skinned_state = bool(skinned[0]) or ("skinning" in axes)

            if key == 0 and (pass_kind == "forward" or pass_index == 0):
                cast_shadow = attribute(entry, "eosCastShadow") or [1]
                receive_shadow = attribute(entry, "eosReceiveShadow") or [1]
                self_shadow = attribute(entry, "eosSelfShadow") or [1]
                shadow_state = {
                    "cast": bool(cast_shadow[0]),
                    "receive": bool(receive_shadow[0]),
                    "self": bool(self_shadow[0]),
                }

        passes.append(
            {
                "name": pass_name,
                "kind": pass_kind,
                "renderState": render_state,
                "variants": variant_entries,
            }
        )

    if skinned_state:
        kinds = {kind for (_, kind, _, _) in specs}
        if "prepass" not in kinds or "shadow" not in kinds:
            raise MatcError("skinned material must declare prepass and shadow passes")

    bindings = sorted(merged_bindings.values(), key=lambda item: (item["group"], item["binding"]))
    document = {
        "name": args.name,
        "materials": [
            {
                "name": args.name,
                "skinned": skinned_state,
                "shadow": shadow_state,
                "passes": passes,
                "bindings": bindings,
                "parameters": parameters,
                "overrides": overrides,
            }
        ],
    }

    json_path = out_dir / f"{args.name}.json"
    write_atomic(json_path, json.dumps(document, indent=2) + "\n")
    header_path = out_dir / f"{args.name}_material.h"
    write_header(header_path, args.name, document)
    variant_count = sum(len(pass_entry["variants"]) for pass_entry in passes)
    print(
        f"eos-matc: {args.name}: {variant_count} variant(s), {len(specs)} pass(es), "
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
    parser.add_argument("--pass-name", default="main")
    parser.add_argument("--pass-kind", default="forward")
    parser.add_argument(
        "--pass",
        dest="passes",
        action="append",
        default=[],
        help="pass spec NAME:KIND:VERTEX_ENTRY:FRAGMENT_ENTRY (repeatable)",
    )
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
