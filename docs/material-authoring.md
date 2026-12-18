# Material authoring guide

Materials are Slang sources under `materials/` compiled by
`tools/eos-matc/eos_matc.py` into a JSON material pack plus an embedded C++
header. The pack format is intentionally unversioned through M2; incompatible
changes are allowed until M3.

## Build integration

Use `eos_add_shader_pack` from `cmake/EosMaterial.cmake`:

```cmake
eos_add_shader_pack(lit_pbcel
  SOURCE "${CMAKE_SOURCE_DIR}/materials/default.slang"
  VARIANTS 1
  INCLUDES "${CMAKE_SOURCE_DIR}/shaders")
```

The target emits into `${EOS_SHADER_<name>_OUT_DIR}`:

- `<name>.json`: the material pack loaded by `RendererConfig`.
- `<name>_material.h`: the embedded pack JSON (`k<Name>MaterialJson()`).
- `<name>_params.h`: generated parameter/texture name constants.
- loose WGSL/reflection files for debugging.

Built-in packs are registered in `engine/builtin_materials/` and loaded by
every `Renderer`. Custom packs are supplied through
`RendererConfig::materialPacks`:

```cpp
eos::render::RendererConfig config;
config.materialPacks.push_back({"my_pack", eos::generated::kMyPackMaterialJson()});
```

`eos_matc.py --watch` recompiles on source changes; the windowed samples poll
the generated JSON and call `Renderer::reloadMaterialPackFromFile`.

## Source layout

A normal material source includes the shared interfaces and pass entries:

```slang
#include "eos/attributes.slang"
#include "eos/material_interface.slang"

struct MyParams {
    float4 baseColor;
    float alphaCutoff;
    [eosDefault(0.5)] float rimMix;
};

#define EOS_MY_ATTRIBUTES                                                              \
    [eosMaterial("MyMaterial")]                                                        \
    [eosPass("main", "forward")]                                                       \
    [eosPass("prepass", "prepass")]                                                    \
    [eosPass("shadow", "shadow")]                                                      \
    [eosShadow(1, 1, 1)]

EOS_MY_ATTRIBUTES [[vk::binding(0, 2)]] ConstantBuffer<MyParams> params;
[[vk::binding(1, 2)]] [eosTexture("white")] Texture2D<float4> albedoTex;
[[vk::binding(2, 2)]] SamplerState albedoSampler;

struct MyMaterial : IMaterial {
    typealias Model = PBCel;
    // surface / alpha / alphaCutoff / shadingNormal / receiveShadow ...
};

#include "eos/passes.slang"
```

Material-level attributes live on the group-2 parameter-block global. Slang
does not reflect attributes on structs or ordinary functions, so matc probes
that global to discover the material type and pass list.

## Attributes

| Attribute | Meaning |
|---|---|
| `eosMaterial("Type")` | Material type specialized into the engine entry points. |
| `eosPass("name", "kind")` | Declares a pass. Kinds: `forward`, `prepass`, `shadow`, `outline`, `overlay`, `eyebrow`, `custom`. Entry names are fixed per kind. |
| `eosPassEntry("name", "kind", "vsEntry", "fsEntry")` | Explicit entry names for `custom` or overridden entries. |
| `eosPassState("pass", "key=value;...")` | Overrides resolved render state for that pass. |
| `eosPassEnable("pass", "parameter")` | Makes a pass conditional on a float parameter (`outlineWidth` for outlines). |
| `eosPassVariants("pass", "axis,...")` | Widens a non-forward pass with additional material axes (`alphaMask`, `shadowReceive`). |
| `eosVariants("skinning,morph")` | Declares that the definition supports deforming meshes. Skinning/morph select engine pre-deform compute variants, not draw variants. |
| `eosShadow(cast, receive, self)` | Material-level shadow flags. |

Optional parameter defaults use `[eosDefault(value)]` for scalars and
`[eosDefault4(x, y, z, w)]` for vectors. Parameters keep their reflected type
(`float`, `int`, `uint`, `bool`, `vec2`, `vec3`, `vec4`); runtime setters
reject type mismatches instead of reinterpreting bytes. `float4` fields keep
std140 alignment simple.

Texture bindings accept `[eosTexture("white")]`, `[eosTexture("black")]`,
`[eosTexture("flatNormal:linear")]`, `[eosTexture("ramp:linear")]` or a custom
registered texture binding. `[eosDepthTexture]` marks a sampled depth texture.
Override constants use `[[vk::constant_id(N)]]`; the runtime keys WebGPU
pipeline constants by the decimal id string.

## Bind groups and layouts

- Group 0 — engine view/shadow block (`ViewParams`, CSM array, comparison
  sampler). Materials may use any subset.
- Group 1 — engine per-pass `PassParams` UBO with dynamic offsets.
- Group 2 — material-owned layout: at most one uniform buffer, plus textures
  and samplers. Group-2 storage buffers are rejected.
- Group 3 — engine `ObjectData`, per-frame instance-index map and
  `CharacterData` storage buffers (bind groups v3). Materials may use any
  subset. Deformation resources live in the pre-deform compute bind group.

Every binding declared by a material is checked against the engine layout for
groups 0/1/3 (kind, visibility, type, view dimension and minimum size). Missing
engine bindings are allowed. Semantic texture fallbacks are resolved by the
runtime. Samplers are descriptor-cached; the same descriptor shares one object.

The shared fallback prepass and shadow passes require a prepass-compatible
group-2 subset: `baseColor` at offset 0, `alphaCutoff` at offset 16, a
`filtering` float texture at binding 1 and a sampler at binding 2. Definitions
with deformation axes still declare their own prepass and shadow passes; all
pass shaders compile one projection path because deformation runs in the
pre-deform compute pass. Every stage's total declared storage bindings must stay
at or below eight (the WebGPU Core limit); the parser names the offending
bindings when a pack exceeds it.

## Pass kinds and render state

Render state is resolved by matc and stored per pass. Defaults:

| State | Default |
|---|---|
| queue / priority | `2000` / `0` |
| cull | `back` |
| depthTest / depthWrite | `true` / `true` |
| blend | `opaque` |
| stencil | read/write mask `0xFF`, reference `0`, compare `always`, ops `keep` |

Kind defaults:

- `forward`: the material state above.
- `prepass` / `shadow`: inherit forward cull.
- `outline`: `cull=front`, queue = forward queue + `450`.
- `overlay` / `eyebrow`: queue `2500`, `cull=none`.

`eosPassState` accepts `queue`, `priority`, `cull`, `depthTest`, `depthWrite`,
`blend` (`opaque`, `alpha`, `additive`, `premultiplied`), `stencil.readMask`,
`stencil.writeMask`, `stencil.reference` and `stencil.front|back.
{compare,failOp,depthFailOp,passOp}`.

Outline, overlay and eyebrow draw inside the forward render pass and share its
MSAA colour/depth-stencil attachments. Stencil is forward-only; prepass and
shadow ignore stencil state. `outlineWidth` is a scene-space width in metres
(mode 0) or NDC units (mode 1); `outlineNormalSource=1` uses the regular vertex
normal instead of the welded outline normal (VRM conformance).

## Variants

Feature axes are fixed bits: skinning (`0x1`), morph (`0x2`), alpha mask
(`0x4`, reserved for pass specialization) and shadow receive (`0x8`, reserved).
The model is chosen by the material definition, not a variant: `lit_pbcel`,
`lit_unlit`, `lit_mtoon`, etc. are separate definitions.

matc emits only the draw combinations of the non-deformation axes declared on
the definition (`alphaMask`, `shadowReceive`). `skinning` and `morph` remain
support-check bits for deforming meshes but are compiled as engine compute
variants; pass shaders never branch on `EOS_SKINNING`/`EOS_MORPH` and the
draw-variant count per definition drops accordingly. Compute variants are
reported separately. Keep each pass at or below 16 variants; the runtime rejects
definitions beyond 4096, passes beyond 16 and variants per pass beyond 16.
Missing combinations are reported with material, pass, mesh and feature-mask
context rather than silently falling back.

All vertex entries use the shared `transformVertex`/`projectVertex` path over
pre-deformed vertex streams. Deformed positions and normal/tangent/outline
normals arrive through the arena; UV8, UV1 and colour stay on the mesh streams.
Outline normals are stream 3 and fall back to shading normals when absent.

## Hot reload

`Renderer::reloadMaterialPack` rebuilds one pack transactionally. Names and
definition counts must stay the same, group-2 binding/parameter layouts must
stay compatible (otherwise restart the renderer), and rebuilt definitions must
still satisfy the prepared scene's active pass/variant requirements. On success
old definition pipelines are erased, generations are bumped, instances are
rebound, and the prepared requirements are refreshed. On failure the previous
definitions, bindings and prepared scene remain usable.

## Validation checklist

- Pass `eos_matc` and Tint; the Slang gate covers attribute/reflection survival.
- Keep shader math in the shading model header, not the material surface.
- Confirm `std::span`/pack names match the `MaterialPackSource::name`.
- Test with both native and Chrome goldens or a feature integration test.
