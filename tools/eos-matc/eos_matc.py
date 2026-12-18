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


def compile_probe(args: argparse.Namespace, out_dir: Path) -> dict:
    """Compile the module without entry points to reflect the parameter block.

    Engine pass headers guard their [shader] entries with EOS_MATC_PROBE so the
    probe sees only the material's group-2 block and its attributes.
    """
    reflection_path = out_dir / f"{args.name}.probe.json"
    command = [
        args.slangc,
        args.source,
        "-target",
        "wgsl",
        "-reflection-json",
        str(reflection_path),
        "-DEOS_MATC_PROBE=1",
    ]
    for define in args.defines:
        name, _, value = define.partition("=")
        command.append(f"-D{name}={value or '1'}")
    for include in args.includes:
        command += ["-I", include]
    run(command)
    return json.loads(reflection_path.read_text(encoding="utf-8"))


def block_attributes(reflection: dict) -> list[dict]:
    for parameter in reflection.get("parameters", []):
        binding = parameter.get("binding", {})
        if (
            binding.get("kind") == "descriptorTableSlot"
            and int(binding.get("space", 0)) == 2
            and int(binding.get("index", 0)) == 0
        ):
            return parameter.get("userAttribs", [])
    return []


def attributes_named(attributes: list[dict], name: str) -> list[list]:
    result: list[list] = []
    for attrib in attributes:
        if attrib.get("name") == name:
            result.append(attrib.get("arguments", []))
    return result


def compile_stage(
    args: argparse.Namespace,
    pass_name: str,
    key: int,
    entry_name: str,
    entry_arg: str,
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
        entry_arg,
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
    if stage == "vertex":
        # Depth prepass and forward pipelines share this vertex stage. Mark the
        # clip position invariant so the two pipelines cannot disagree by an
        # ULP (which would break forward's Equal depth test).
        raw = raw.replace("@invariant @builtin(position)", "@builtin(position)")
        raw = re.sub(r"@builtin\(\s*position\s*\)", "@invariant @builtin(position)", raw)
        wgsl_path.write_text(raw, encoding="utf-8")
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
            # Slang reports depth textures as float resources, so depth sample
            # types are authored explicitly instead of inferred from WGSL names.
            depth = False
            semantic = None
            color_space = "srgb"
            for attrib in parameter.get("userAttribs", []):
                if attrib.get("name") == "eosDepthTexture":
                    depth = True
                if attrib.get("name") == "eosTexture":
                    arguments = attrib.get("arguments", [])
                    if arguments:
                        raw = str(arguments[0])
                        if ":" in raw:
                            semantic, _, color_space = raw.partition(":")
                        else:
                            semantic = raw
            if color_space not in ("srgb", "linear"):
                raise MatcError(f"unknown eosTexture colour space '{color_space}' on binding '{name}'")
            entry = {
                "name": name,
                "group": group,
                "binding": index,
                "kind": "texture",
                "sampleType": "depth" if depth else texture_sample_type(type_info.get("resultType", {})),
                "viewDimension": texture_view_dimension(shape, is_array),
                "colorSpace": color_space,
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
# Only material draw axes define preprocessor symbols. Skinning and morph are
# engine pre-deform compute-pipeline variants, so pass shaders never receive
# EOS_SKINNING/EOS_MORPH.
VARIANT_DEFINES = {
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


def declared_axes_from_attributes(attributes: list[dict]) -> list[str]:
    axes: list[str] = []
    for value in attributes_named(attributes, "eosVariants"):
        for name in str(value[0]).split(","):
            name = name.strip()
            if not name:
                continue
            if name not in VARIANT_BITS:
                raise MatcError(f"unknown eosVariants axis: {name}")
            if name not in axes:
                axes.append(name)
    axes.sort(key=lambda name: VARIANT_BITS[name])
    return axes


def default_render_state() -> dict:
    face = {
        "compare": "always",
        "failOp": "keep",
        "depthFailOp": "keep",
        "passOp": "keep",
    }
    return {
        "queue": 2000,
        "priority": 0,
        "cull": "back",
        "depthTest": True,
        "depthWrite": True,
        "blend": "opaque",
        "stencil": {
            "readMask": 255,
            "writeMask": 255,
            "reference": 0,
            "front": dict(face),
            "back": dict(face),
        },
    }


def parse_bool(value: str) -> bool:
    lowered = value.strip().lower()
    if lowered in ("1", "true", "yes", "on"):
        return True
    if lowered in ("0", "false", "no", "off"):
        return False
    raise MatcError(f"invalid boolean render-state value: {value}")


STATE_INTS = {
    "queue": ("queue", int),
    "priority": ("priority", int),
    "stencil.readMask": ("stencil", "readMask", int),
    "stencil.writeMask": ("stencil", "writeMask", int),
    "stencil.reference": ("stencil", "reference", int),
}
STATE_STRINGS = {
    "cull": ("cull",),
    "blend": ("blend",),
}
STATE_BOOLS = {
    "depthTest": ("depthTest",),
    "depthWrite": ("depthWrite",),
}


def apply_state_override(state: dict, key: str, value: str, context: str) -> None:
    if key in STATE_INTS:
        path = STATE_INTS[key]
        try:
            parsed = path[-1](value)
        except ValueError as error:
            raise MatcError(f"{context}: invalid {key} value '{value}'") from error
        target = state
        for part in path[:-2]:
            target = target.setdefault(part, {})
        target[path[-2]] = parsed
        return
    if key in STATE_STRINGS:
        path = STATE_STRINGS[key]
        state[path[0]] = value.strip().lower()
        return
    if key in STATE_BOOLS:
        path = STATE_BOOLS[key]
        state[path[0]] = parse_bool(value)
        return
    if key.startswith("stencil.front.") or key.startswith("stencil.back."):
        _, face_name, field = key.split(".", 2)
        if field not in ("compare", "failOp", "depthFailOp", "passOp"):
            raise MatcError(f"{context}: unknown stencil field '{field}'")
        state.setdefault("stencil", {}).setdefault(face_name, {})[field] = value.strip().lower()
        return
    raise MatcError(f"{context}: unknown render-state key '{key}'")


def apply_state_string(state: dict, text: str, context: str) -> None:
    for part in text.split(";"):
        part = part.strip()
        if not part:
            continue
        key, separator, value = part.partition("=")
        if not separator:
            raise MatcError(f"{context}: render-state override '{part}' is missing '='")
        apply_state_override(state, key.strip(), value.strip(), context)


def pass_enable_parameters(attributes: list[dict]) -> dict[str, str]:
    result: dict[str, str] = {}
    for arguments in attributes_named(attributes, "eosPassEnable"):
        if len(arguments) < 2:
            raise MatcError("eosPassEnable requires a pass name and a parameter name")
        pass_name = str(arguments[0])
        if pass_name in result:
            raise MatcError(f"duplicate eosPassEnable declaration for pass '{pass_name}'")
        result[pass_name] = str(arguments[1])
    return result


def pass_variant_axes(attributes: list[dict]) -> dict[str, list[str]]:
    result: dict[str, list[str]] = {}
    for arguments in attributes_named(attributes, "eosPassVariants"):
        if len(arguments) < 2:
            raise MatcError("eosPassVariants requires a pass name and an axis list")
        pass_name = str(arguments[0])
        for name in str(arguments[1]).split(","):
            name = name.strip()
            if not name:
                continue
            if name not in VARIANT_BITS:
                raise MatcError(f"unknown eosPassVariants axis: {name}")
            axes = result.setdefault(pass_name, [])
            if name not in axes:
                axes.append(name)
    return result


def pass_state_overrides(attributes: list[dict]) -> dict[str, dict]:
    result: dict[str, dict] = {}
    for arguments in attributes_named(attributes, "eosPassState"):
        if len(arguments) < 2:
            raise MatcError("eosPassState requires a pass name and a value")
        pass_name = str(arguments[0])
        overrides = result.setdefault(pass_name, {})
        apply_state_string(overrides, str(arguments[1]), f"eosPassState({pass_name})")
    return result


def kind_default_state(forward: dict, kind: str) -> dict:
    import copy

    state = copy.deepcopy(forward)
    if kind == "outline":
        state["cull"] = "front"
        state["queue"] = forward["queue"] + 450
    elif kind in ("overlay", "eyebrow"):
        state["queue"] = 2500
        state["cull"] = "none"
    elif kind in ("prepass", "shadow"):
        state["cull"] = forward["cull"]
    return state


def merge_state(target: dict, source: dict) -> None:
    for key, value in source.items():
        if isinstance(value, dict):
            merge_state(target.setdefault(key, {}), value)
        else:
            target[key] = value


def resolve_pass_state(forward: dict, kind: str, overrides: dict[str, dict], pass_name: str) -> dict:
    import copy

    state = kind_default_state(forward, kind)
    merge_state(state, overrides.get(pass_name, {}))
    return copy.deepcopy(state)


FIXED_PASS_ENTRIES = {
    "forward": ("vsForward", "fsForward"),
    "prepass": ("vsPrepass", "fsPrepass"),
    "shadow": ("vsShadow", "fsShadow"),
    "outline": ("vsOutline", "fsOutline"),
    "overlay": ("vsOverlay", "fsOverlay"),
    "eyebrow": ("vsEyebrow", "fsEyebrow"),
}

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
        if scalar in ("int8", "int16", "int32") and count in (2, 3, 4):
            return f"ivec{count}"
        if scalar in ("uint8", "uint16", "uint32") and count in (2, 3, 4):
            return f"uvec{count}"
    return "unknown"


def canonical_semantic(name: str, semantic: str, legacy: bool) -> str:
    lowered = name.lower()
    if legacy:
        if lowered.startswith("position"):
            return "POSITION"
        if lowered.startswith("normal"):
            return "NORMAL"
        if lowered.startswith("tangent"):
            return "TANGENT"
        if lowered.startswith("outlinenormal"):
            return "OUTLINE_NORMAL"
        if lowered in ("uv", "uv0", "texcoord0"):
            return "UV"
        if lowered in ("uv1", "texcoord1"):
            return "UV1"
        if lowered.startswith("color"):
            return "COLOR"
        return semantic

    upper = semantic.upper()
    if upper in ("POSITION", "POSITION0"):
        return "POSITION"
    if upper in ("NORMAL", "NORMAL0"):
        return "NORMAL"
    if upper in ("TANGENT", "TANGENT0"):
        return "TANGENT"
    if upper in ("OUTLINE_NORMAL", "OUTLINE_NORMAL0"):
        return "OUTLINE_NORMAL"
    if upper in ("COLOR", "COLOR0", "COLOR_0"):
        return "COLOR"
    if upper in ("TEXCOORD", "TEXCOORD0", "TEXCOORD_0", "UV", "UV0"):
        # Slang reports every UV set as TEXCOORD. The authored parameter name is
        # the only way to distinguish uv0 from uv1; reject anything else so a
        # name like normalMapUv cannot silently bind.
        if lowered in ("uv", "uv0", "texcoord0"):
            return "UV"
        if lowered in ("uv1", "texcoord1"):
            return "UV1"
        return upper
    return upper


def wgsl_vertex_locations(wgsl: str) -> dict[str, int]:
    match = re.search(r"struct\s+vertexInput_\d+\s*\{(.*?)\};", wgsl, re.S)
    if match is None:
        return {}
    locations: dict[str, int] = {}
    for line in match.group(1).splitlines():
        location = re.search(r"@location\((\d+)\)", line)
        name = re.search(r"@location\(\d+\)\s+([A-Za-z_]\w*?)(?:_\d+)?\s*:", line)
        if location and name:
            locations[name.group(1)] = int(location.group(1))
    return locations


def collect_vertex_inputs(vertex_reflection: dict, vertex_wgsl: str, legacy: bool) -> list[dict]:
    locations = wgsl_vertex_locations(vertex_wgsl)
    inputs: list[dict] = []
    for parameter in entry_point(vertex_reflection).get("parameters", []):
        binding = parameter.get("binding", {})
        if binding.get("kind") != "varyingInput":
            continue
        semantic = str(parameter.get("semanticName", ""))
        if semantic.startswith("SV_"):
            continue
        name = parameter.get("name", "")
        inputs.append(
            {
                "name": name,
                "semantic": canonical_semantic(name, semantic, legacy),
                # Slang's reflection locations can disagree with the emitted
                # WGSL when an entry has many varyings. Prefer the location the
                # WGSL actually declares.
                "location": locations.get(name, int(binding.get("index", 0))),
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
        for field in (
            "name",
            "kind",
            "sampleType",
            "viewDimension",
            "samplerType",
            "readOnly",
            "colorSpace",
            "semantic",
        ):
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
    chunks_variable = f"k{camel_case(name)}MaterialJsonChunks"
    # C++ only guarantees 65536-byte string literals. Keep each literal below
    # that and join the pack at runtime.
    chunks = [text[index : index + 60000] for index in range(0, len(text), 60000)] or [""]
    literals = "\n".join(f"    {json_raw_string(chunk)}," for chunk in chunks)
    content = (
        "// Generated by tools/eos-matc/eos_matc.py. Do not edit.\n"
        "#pragma once\n\n"
        "#include <string>\n"
        "#include <string_view>\n\n"
        "namespace eos::generated {\n"
        "namespace detail {\n\n"
        f"inline const std::string_view {chunks_variable}[] = {{\n{literals}\n}};\n\n"
        "}  // namespace detail\n\n"
        f"inline std::string_view {variable}() {{\n"
        "    static const std::string value = [] {\n"
        "        std::string joined;\n"
        f"        for (const std::string_view chunk : detail::{chunks_variable})\n"
        "            joined.append(chunk);\n"
        "        return joined;\n"
        "    }();\n"
        "    return value;\n"
        "}\n\n"
        "}  // namespace eos::generated\n"
    )
    write_atomic(path, content)


def write_params_header(path: Path, name: str, document: dict) -> None:
    material = document["materials"][0]
    lines = [
        "// Generated by tools/eos-matc/eos_matc.py. Do not edit.",
        "#pragma once",
        "",
        "#include <string_view>",
        "",
        f"namespace eos::builtin::{name} {{",
        f'inline constexpr std::string_view kDefinition = "{material["name"]}";',
        "namespace parameter {",
    ]
    for parameter in material.get("parameters", []):
        lines.append(f'    inline constexpr std::string_view {parameter["name"]} = "{parameter["name"]}";')
    lines.append("}  // namespace parameter")
    lines.append("namespace texture {")
    for binding in material.get("bindings", []):
        if binding.get("kind") != "texture":
            continue
        lines.append(f'    inline constexpr std::string_view {binding["name"]} = "{binding["name"]}";')
        semantic = binding.get("semantic", "")
        if semantic:
            lines.append(
                f'    inline constexpr std::string_view {binding["name"]}Default = "{semantic}";'
            )
        lines.append(
            f'    inline constexpr bool {binding["name"]}Srgb = '
            f'{"true" if binding.get("colorSpace", "srgb") == "srgb" else "false"};'
        )
    lines.append("}  // namespace texture")
    lines.append(f"}}  // namespace eos::builtin::{name}")
    lines.append("")
    write_atomic(path, "\n".join(lines))


PASS_KIND_ALIASES = {
    "main": "forward",
    "depth": "prepass",
}
PASS_KINDS = {"forward", "prepass", "shadow", "outline", "overlay", "eyebrow", "custom"}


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


def material_pass_specs(attributes: list[dict]) -> tuple[str | None, list[tuple[str, str, str, str]]]:
    material_type: str | None = None
    for arguments in attributes_named(attributes, "eosMaterial"):
        if arguments:
            material_type = str(arguments[0])

    specs: list[tuple[str, str, str, str]] = []
    for attrib in attributes:
        name = attrib.get("name")
        arguments = attrib.get("arguments", [])
        if name == "eosPass":
            if len(arguments) < 2:
                raise MatcError("eosPass requires a name and a kind")
            pass_name = str(arguments[0])
            kind = PASS_KIND_ALIASES.get(str(arguments[1]), str(arguments[1]))
            if kind not in PASS_KINDS:
                raise MatcError(f"unknown pass kind: {kind}")
            if kind not in FIXED_PASS_ENTRIES:
                raise MatcError(f"pass kind '{kind}' requires explicit entry names via eosPassEntry")
            vertex_entry, fragment_entry = FIXED_PASS_ENTRIES[kind]
            specs.append((pass_name, kind, vertex_entry, fragment_entry))
        elif name == "eosPassEntry":
            if len(arguments) < 4:
                raise MatcError("eosPassEntry requires a name, kind, vertex entry and fragment entry")
            pass_name = str(arguments[0])
            kind = PASS_KIND_ALIASES.get(str(arguments[1]), str(arguments[1]))
            if kind not in PASS_KINDS:
                raise MatcError(f"unknown pass kind: {kind}")
            specs.append((pass_name, kind, str(arguments[2]), str(arguments[3])))
    return material_type, specs


def shadow_flags_from_attributes(attributes: list[dict]) -> dict:
    for arguments in attributes_named(attributes, "eosShadow"):
        if len(arguments) >= 3:
            return {
                "cast": bool(int(arguments[0])),
                "receive": bool(int(arguments[1])),
                "self": bool(int(arguments[2])),
            }
    return {"cast": True, "receive": True, "self": True}


def compile_pack(args: argparse.Namespace) -> None:
    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)

    # Probe without entry points to reflect the group-2 parameter block and its
    # material-level attributes. Engine pass headers are guarded by
    # EOS_MATC_PROBE for this compile.
    block_user_attributes: list[dict] = []
    try:
        probe_reflection = compile_probe(args, out_dir)
        block_user_attributes = block_attributes(probe_reflection)
    except MatcError:
        if not args.legacy_pass_spec:
            raise
        block_user_attributes = []

    material_type, discovered_specs = material_pass_specs(block_user_attributes)
    if not discovered_specs and not args.legacy_pass_spec:
        raise MatcError("material pack has no eosPass attributes; use --legacy-pass-spec for engine packs")
    specs = discovered_specs if discovered_specs else pass_specs(args)
    enable_parameters = pass_enable_parameters(block_user_attributes)
    pass_names = {name for (name, _, _, _) in specs}
    for pass_name in enable_parameters:
        if pass_name not in pass_names:
            raise MatcError(f"eosPassEnable refers to unknown pass '{pass_name}'")
    axes = declared_axes_from_attributes(block_user_attributes)
    declared_feature_mask = sum(1 << VARIANT_BITS[axis] for axis in axes)
    state_overrides = pass_state_overrides(block_user_attributes)
    pass_axes_overrides = pass_variant_axes(block_user_attributes)
    for pass_name in pass_axes_overrides:
        if pass_name not in pass_names:
            raise MatcError(f"eosPassVariants refers to unknown pass '{pass_name}'")
    shadow_state = shadow_flags_from_attributes(block_user_attributes)

    forward_name = next((name for (name, kind, _, _) in specs if kind == "forward"), None)
    forward_state = default_render_state()
    if forward_name is not None:
        forward_state = resolve_pass_state(default_render_state(), "forward", state_overrides, forward_name)

    merged_bindings: dict[tuple[int, int], dict] = {}
    parameters: list[dict] = []
    overrides: list[dict] = []
    passes: list[dict] = []

    for pass_index, (pass_name, pass_kind, vertex_entry, fragment_entry) in enumerate(specs):
        variant_entries: list[dict] = []
        render_state: dict = {}

        vertex_arg = f"{vertex_entry}<{material_type}>" if material_type else vertex_entry
        fragment_arg = f"{fragment_entry}<{material_type}>" if material_type else fragment_entry

        # Skinning and morph select the engine pre-deform compute pipeline
        # variants, not material draw variants. Pass shaders compile one
        # projection path and only vary on material axes.
        draw_axes = [axis for axis in axes if axis not in ("skinning", "morph")]
        pass_axes = list(draw_axes) if pass_kind == "forward" else []
        for extra in pass_axes_overrides.get(pass_name, []):
            if extra not in axes:
                raise MatcError(
                    f"pass '{pass_name}' widens to undeclared axis '{extra}'"
                )
            if extra in ("skinning", "morph"):
                continue
            if extra not in pass_axes:
                pass_axes.append(extra)
        pass_axes.sort(key=lambda axis: VARIANT_BITS[axis])
        pass_variant_mask = sum(1 << VARIANT_BITS[axis] for axis in pass_axes)

        if args.variants > 1 and not pass_axes:
            raise MatcError(
                f"pass '{pass_name}' requests --variants {args.variants} without "
                "declaring [eosVariants(...)]"
            )
        combinations = variant_combinations(pass_axes)

        for key, defines in combinations:
            vertex_wgsl, vertex_reflection = compile_stage(
                args, pass_name, key, vertex_entry, vertex_arg, "vertex", out_dir, defines
            )
            fragment_wgsl, fragment_reflection = compile_stage(
                args, pass_name, key, fragment_entry, fragment_arg, "fragment", out_dir, defines
            )
            variant_entries.append(
                {
                    "key": key,
                    "vertexEntry": vertex_entry,
                    "fragmentEntry": fragment_entry,
                    "vertexWgsl": vertex_wgsl,
                    "fragmentWgsl": fragment_wgsl,
                    "inputs": collect_vertex_inputs(vertex_reflection, vertex_wgsl, args.legacy_pass_spec),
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
            if discovered_specs:
                variant_state = resolve_pass_state(forward_state, pass_kind, state_overrides, pass_name)
            else:
                variant_state = read_render_state(entry)
            if key == 0:
                render_state = variant_state
            elif variant_state != render_state:
                raise MatcError(f"pass '{pass_name}' render state differs across variants")

            if not discovered_specs and key == 0 and (pass_kind == "forward" or pass_index == 0):
                cast_shadow = attribute(entry, "eosCastShadow") or [1]
                receive_shadow = attribute(entry, "eosReceiveShadow") or [1]
                self_shadow = attribute(entry, "eosSelfShadow") or [1]
                shadow_state = {
                    "cast": bool(cast_shadow[0]),
                    "receive": bool(receive_shadow[0]),
                    "self": bool(self_shadow[0]),
                }

        pass_entry = {
            "name": pass_name,
            "kind": pass_kind,
            "variantMask": pass_variant_mask,
            "renderState": render_state,
            "variants": variant_entries,
        }
        if pass_name in enable_parameters:
            pass_entry["enableParameter"] = enable_parameters[pass_name]
        passes.append(pass_entry)

    for pass_name, parameter_name in enable_parameters.items():
        parameter = next((item for item in parameters if item["name"] == parameter_name), None)
        if parameter is None:
            raise MatcError(
                f"eosPassEnable for pass '{pass_name}' refers to unknown parameter '{parameter_name}'"
            )
        if parameter.get("type") != "float" or int(parameter.get("size", 0)) < 4:
            raise MatcError(
                f"eosPassEnable for pass '{pass_name}' requires a float parameter, '{parameter_name}' is "
                f"{parameter.get('type', 'unknown')}"
            )

    if declared_feature_mask & ((1 << VARIANT_BITS["skinning"]) | (1 << VARIANT_BITS["morph"])):
        kinds = {kind for (_, kind, _, _) in specs}
        if "prepass" not in kinds or "shadow" not in kinds:
            raise MatcError("deforming material must declare prepass and shadow passes")

    bindings = sorted(merged_bindings.values(), key=lambda item: (item["group"], item["binding"]))
    document = {
        "name": args.name,
        "materials": [
            {
                "name": args.name,
                "declaredFeatureMask": declared_feature_mask,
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
    params_path = out_dir / f"{args.name}_params.h"
    write_params_header(params_path, args.name, document)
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
    parser.add_argument("--legacy-pass-spec", action="store_true")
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
