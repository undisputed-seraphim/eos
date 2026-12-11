#!/usr/bin/env python3
"""M0.9 Slang go/no-go gate.

Compiles the shading-model spike with slangc, validates the WGSL with Tint,
checks that reflection describes the bind-group layout and that user attributes
survive, and emits a C++ header used by the native/web renderer.

Exit code 0 means the gate passed and gate.ok was written.
"""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
from textwrap import dedent


class GateError(Exception):
    pass


def run(cmd: list[str]) -> str:
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        raise GateError(
            f"command failed ({proc.returncode}): {' '.join(cmd)}\n"
            f"{proc.stdout}\n{proc.stderr}"
        )
    return proc.stdout


def require(condition: bool, message: str) -> None:
    if not condition:
        raise GateError(message)


def find_parameter(reflection: dict, name: str) -> dict:
    for parameter in reflection.get("parameters", []):
        if parameter.get("name") == name:
            return parameter
    raise GateError(f"reflection is missing parameter {name!r}")


def used_bindings(reflection: dict) -> dict[str, bool]:
    entry = reflection["entryPoints"][0]
    return {
        binding["name"]: bool(binding.get("binding", {}).get("used"))
        for binding in entry.get("bindings", [])
    }


def check_stage_usage(vertex_reflection: dict, fragment_reflection: dict) -> None:
    vertex = used_bindings(vertex_reflection)
    fragment = used_bindings(fragment_reflection)
    require(vertex.get("params") is True, "params is not used in the vertex stage")
    require(fragment.get("params") is True, "params is not used in the fragment stage")
    require(vertex.get("albedoTex") is not True, "albedoTex is used in the vertex stage")
    require(vertex.get("albedoSampler") is not True, "albedoSampler is used in the vertex stage")
    require(fragment.get("albedoTex") is True, "albedoTex is not used in the fragment stage")
    require(fragment.get("albedoSampler") is True, "albedoSampler is not used in the fragment stage")
    require(fragment.get("kGain") is True, "kGain is not used in the fragment stage")


def compile_specialized(
    slangc: str, tint: str, shader: str, out_dir: str, type_name: str
) -> str:
    path = os.path.join(out_dir, f"fsSpecialized_{type_name}.wgsl")
    run(
        [
            slangc,
            shader,
            "-target",
            "wgsl",
            "-entry",
            "fsSpecialized",
            "-stage",
            "fragment",
            "-specialize",
            type_name,
            "-DEOS_GATE_MODEL=0",
            "-o",
            path,
        ]
    )
    run([tint, path])
    with open(path, "r", encoding="utf-8") as handle:
        return handle.read()


def field_by_name(fields: list[dict], name: str) -> dict:
    for field in fields:
        if field.get("name") == name:
            return field
    raise GateError(f"structure is missing field {name!r}")


def compile_entry(
    slangc: str, tint: str, shader: str, out_dir: str, entry: str, stage: str, model: int
) -> tuple[str, dict, str]:
    stem = f"{entry}_{model}"
    wgsl_path = os.path.join(out_dir, f"{stem}.wgsl")
    reflection_path = os.path.join(out_dir, f"{stem}.json")
    run(
        [
            slangc,
            shader,
            "-target",
            "wgsl",
            "-entry",
            entry,
            "-stage",
            stage,
            "-o",
            wgsl_path,
            "-reflection-json",
            reflection_path,
            f"-DEOS_GATE_MODEL={model}",
        ]
    )
    # Tint is the same validator/front-end Chrome uses.
    run([tint, wgsl_path])
    with open(reflection_path, "r", encoding="utf-8") as handle:
        reflection = json.load(handle)
    with open(wgsl_path, "r", encoding="utf-8") as handle:
        wgsl = handle.read()
    return wgsl, reflection


def attribute(owner: dict, name: str) -> list | None:
    for attrib in owner.get("userAttribs", []):
        if attrib.get("name") == name:
            return attrib.get("arguments", [])
    return None


def extract_layout(fragment_reflection: dict) -> dict:
    entry = fragment_reflection["entryPoints"][0]
    require(entry.get("name") == "fsMain", "fragment entry point is not fsMain")
    require(
        attribute(entry, "eosMaterial") == [1, 4],
        "eosMaterial user attribute did not survive reflection",
    )

    params = find_parameter(fragment_reflection, "params")
    require(params["type"]["kind"] == "constantBuffer", "params is not a constant buffer")
    binding = params["binding"]
    require(binding.get("space") == 2, "params is not in bind group 2")
    require(binding.get("index") == 0, "params is not binding 0")

    params_type = params["type"]["elementType"]
    require(
        attribute(params_type, "eosPass") == [2000, 4, "opaque"],
        "eosPass user attribute did not survive on the Params struct",
    )

    fields = params_type["fields"]
    view_proj = field_by_name(fields, "viewProj")
    key = field_by_name(fields, "key")
    base_color = field_by_name(fields, "baseColor")
    resolution = field_by_name(fields, "resolution")
    time = field_by_name(fields, "time")
    mode = field_by_name(fields, "mode")

    require(view_proj["binding"]["offset"] == 0, "viewProj offset changed")
    require(view_proj["binding"]["size"] == 64, "viewProj is not 64 bytes")
    require(key["binding"]["offset"] == 64, "key offset changed")
    require(key["binding"]["size"] == 48, "key size changed")
    require(base_color["binding"]["offset"] == 112, "baseColor offset changed")
    require(resolution["binding"]["offset"] == 128, "resolution offset changed")
    require(time["binding"]["offset"] == 136, "time offset changed")
    require(mode["binding"]["offset"] == 140, "mode offset changed")

    key_fields = key["type"]["fields"]
    key_direction = field_by_name(key_fields, "direction")
    key_color = field_by_name(key_fields, "color")
    key_intensity = field_by_name(key_fields, "intensity")
    require(key_direction["binding"]["offset"] == 0, "key.direction offset changed")
    require(key_color["binding"]["offset"] == 16, "key.color offset changed")
    require(key_intensity["binding"]["offset"] == 28, "key.intensity offset changed")

    params_size = None
    for size in params_type.get("sizes", []):
        if size.get("kind") == "uniform":
            params_size = size.get("value")
    require(params_size == 144, f"Params size is {params_size}, expected 144")

    texture = find_parameter(fragment_reflection, "albedoTex")
    require(texture["binding"].get("space") == 2, "albedoTex is not in bind group 2")
    require(texture["binding"].get("index") == 1, "albedoTex is not binding 1")
    require(texture["type"]["kind"] == "resource", "albedoTex is not a resource")
    require(texture["type"].get("baseShape") == "texture2D", "albedoTex is not 2D")

    sampler = find_parameter(fragment_reflection, "albedoSampler")
    require(sampler["binding"].get("space") == 2, "albedoSampler is not in bind group 2")
    require(sampler["binding"].get("index") == 2, "albedoSampler is not binding 2")
    require(sampler["type"]["kind"] == "samplerState", "albedoSampler is not a sampler")

    gain = find_parameter(fragment_reflection, "kGain")
    require(gain["binding"]["kind"] == "specializationConstant", "kGain is not an override")
    require(gain["binding"]["index"] == 0, "kGain override id is not 0")

    return {
        "bind_group": 2,
        "params_binding": 0,
        "params_size": params_size,
        "view_proj_offset": 0,
        "key_offset": 64,
        "key_direction_offset": 64 + key_direction["binding"]["offset"],
        "key_color_offset": 64 + key_color["binding"]["offset"],
        "key_intensity_offset": 64 + key_intensity["binding"]["offset"],
        "base_color_offset": 112,
        "resolution_offset": 128,
        "time_offset": 136,
        "mode_offset": 140,
        "texture_binding": 1,
        "sampler_binding": 2,
        "gain_override_id": 0,
    }


def raw_string(text: str) -> str:
    delimiter = "EOSWGSL"
    if f"){delimiter}\"" in text:
        raise GateError("WGSL contains the raw-string delimiter")
    return f'R"{delimiter}({text}){delimiter}"'


def write_header(path: str, layout: dict, vertex: list[str], fragment: list[str]) -> None:
    arrays = []
    for name, shaders in (("kVertexWgsl", vertex), ("kFragmentWgsl", fragment)):
        arrays.append(f"inline constexpr std::array<std::string_view, 2> {name} = {{")
        arrays.extend(f"    {raw_string(shader)}," for shader in shaders)
        arrays.append("};")
    content = dedent(
        f"""\
        // Generated by tests/slang_gate/run_gate.py. Do not edit.
        #pragma once

        #include <array>
        #include <cstdint>
        #include <string_view>

        namespace eos::slang_gate {{

        inline constexpr uint32_t kBindGroup = {layout["bind_group"]};
        inline constexpr uint32_t kParamsBinding = {layout["params_binding"]};
        inline constexpr uint32_t kParamsSize = {layout["params_size"]};
        inline constexpr uint32_t kViewProjOffset = {layout["view_proj_offset"]};
        inline constexpr uint32_t kKeyOffset = {layout["key_offset"]};
        inline constexpr uint32_t kKeyDirectionOffset = {layout["key_direction_offset"]};
        inline constexpr uint32_t kKeyColorOffset = {layout["key_color_offset"]};
        inline constexpr uint32_t kKeyIntensityOffset = {layout["key_intensity_offset"]};
        inline constexpr uint32_t kBaseColorOffset = {layout["base_color_offset"]};
        inline constexpr uint32_t kResolutionOffset = {layout["resolution_offset"]};
        inline constexpr uint32_t kTimeOffset = {layout["time_offset"]};
        inline constexpr uint32_t kModeOffset = {layout["mode_offset"]};
        inline constexpr uint32_t kTextureBinding = {layout["texture_binding"]};
        inline constexpr uint32_t kSamplerBinding = {layout["sampler_binding"]};
        inline constexpr uint32_t kGainOverrideId = {layout["gain_override_id"]};

        {os.linesep.join(arrays)}

        }}  // namespace eos::slang_gate
        """
    )
    with open(path, "w", encoding="utf-8") as handle:
        handle.write(content)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--slangc", required=True)
    parser.add_argument("--tint", required=True)
    parser.add_argument("--shader", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    os.makedirs(args.out, exist_ok=True)
    gate_ok = os.path.join(args.out, "gate.ok")
    if os.path.exists(gate_ok):
        os.remove(gate_ok)

    try:
        vertex_wgsl: list[str] = []
        fragment_wgsl: list[str] = []
        layout = None

        for model in (0, 1):
            vs_wgsl, vs_reflection = compile_entry(
                args.slangc, args.tint, args.shader, args.out, "vsMain", "vertex", model
            )
            fs_wgsl, fs_reflection = compile_entry(
                args.slangc, args.tint, args.shader, args.out, "fsMain", "fragment", model
            )
            check_stage_usage(vs_reflection, fs_reflection)
            vertex_wgsl.append(vs_wgsl)
            fragment_wgsl.append(fs_wgsl)

            if model == 0:
                layout = extract_layout(fs_reflection)
            else:
                other = extract_layout(fs_reflection)
                require(other == layout, "variant 1 has a different reflected layout")

            for name, shader in (("vertex", vs_wgsl), ("fragment", fs_wgsl)):
                require("@group(2)" in shader, f"variant {model} {name} has no @group(2)")
            require(
                "texture_2d<f32>" in fs_wgsl and "sampler" in fs_wgsl,
                f"variant {model} fragment lost its texture/sampler bindings",
            )
            require(
                "@id(0) override kGain_0" in fs_wgsl,
                f"variant {model} did not emit the expected @id override constant",
            )

        require(
            fragment_wgsl[0] != fragment_wgsl[1],
            "the two models produced identical fragment code",
        )

        specialized_cel = compile_specialized(
            args.slangc, args.tint, args.shader, args.out, "SpecCel"
        )
        specialized_pbr = compile_specialized(
            args.slangc, args.tint, args.shader, args.out, "SpecPbr"
        )
        require(
            specialized_cel != specialized_pbr,
            "Slang -specialize produced identical WGSL for both models",
        )

        header_path = os.path.join(args.out, "slang_gate_generated.h")
        write_header(header_path, layout, vertex_wgsl, fragment_wgsl)

        report = {
            "layout": layout,
            "checks": "passed",
            "variants": 2,
            "specialized_variants": 2,
            "override_key": "0",
            "note": "Overrides with @id(N) are keyed by the decimal id in WebGPU.",
        }
        with open(os.path.join(args.out, "report.json"), "w", encoding="utf-8") as handle:
            json.dump(report, handle, indent=2)

        with open(gate_ok, "w", encoding="utf-8") as handle:
            handle.write("slang gate passed\n")

        print(
            "slang gate: PASS "
            f"(group {layout['bind_group']}, params {layout['params_size']} bytes, "
            "2 models, stage visibility, specialization, attributes + override verified)"
        )
        return 0
    except GateError as error:
        print(f"slang gate: FAIL\n{error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
