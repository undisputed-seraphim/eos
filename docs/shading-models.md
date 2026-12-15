# IShadingModel reference

Shading models live in Slang headers under `shaders/eos/` and are selected by a
material's `IMaterial::Model` associated type. The engine owns the lighting
loop, shadow sampling, exposure and engine-owned generic entry points; the
model owns the per-model lighting equations.

## `IShadingModel` interface

Defined in `shaders/eos/shading.slang`:

```slang
interface IShadingModel {
    associatedtype Surface;
    float3 directLight(Surface surface, LightSample light);
    float3 indirect(Surface surface, AmbientSample ambient);
    float3 receivedLighting(Surface surface, LightSample light, AmbientSample ambient);
    float3 finish(Surface surface, float3 accum, float3 lighting);
};
```

`shade<T>()` constructs `LightSample` and `AmbientSample`, samples the CSM
shadow mask once (`sampleShadow`), and composes:

```slang
direct + indirect -> finish(accum, lighting)
```

- `directLight` receives normalized `light.direction`, `light.color`, `ndl`
  (clamped N·L), `illuminance`, `shadow` mask and `attenuation`.
- `indirect` receives `ambient.irradiance` and the scene illuminance.
- `receivedLighting` returns the direct + indirect lighting colour without
  albedo; it feeds rim/lighting-mix effects that should follow received light.
- `finish` adds emissive, matcap, rim and material post effects. The PBCel
  example multiplies the result by the `kGain` override in `IMaterial::finish`
  instead, so the override affects all paths uniformly.

The `Surface` type is model-specific. `SurfaceData` in `shading.slang` is the
shared PBCel/Unlit surface with base/shade colour, normals, tangent frame, UV,
view/world position, ramp controls, specular/rim/matcap/hair/emissive terms,
occlusion and shadow flags. `MToonSurface` in `mtoon_shading.slang` is the
MToon 1.0 subset.

## Built-in models

- `Unlit` (`shaders/eos/shading.slang`): returns `surface.baseColor` directly;
  display-referred and unaffected by exposure.
- `PBCel` (`shaders/eos/toon_shading.slang`): analytic or ramp-textured cel
  shading, stepped/hard specular threshold, tangent hair highlight, non-physical
  toon colours and key-light normalization.
- `MToon` (`shaders/eos/mtoon_shading.slang`): MToon 1.0 shading width
  operator with signed N·L, shift and shadow multiply, parametric rim, matcap
  and rim lighting mix anchored to three-vrm 3.6.1.

## `IMaterial` interface

Defined in `shaders/eos/material_interface.slang`. A material supplies:

```slang
interface IMaterial {
    associatedtype Model : IShadingModel;
    static Model.Surface surface(StandardVaryings input, bool isFrontFace, out float alpha);
    static float alpha(float2 uv0, float2 uv1);
    static float alphaCutoff();
    static float3 shadingNormal(Model.Surface surface);
    static float receiveShadow(Model.Surface surface);
    // Optional hooks with defaults:
    static float outlineWidth(StandardVaryings input) { return 0.0; }
    static float outlineMode() { return 0.0; }
    static float outlineNormalSource() { return 0.0; }
    static float3 outlineColor(Model.Surface surface) { return float3(0.0); }
    static float outlineLightingMix(Model.Surface surface) { return 0.0; }
    static float eyebrowDepthPush() { return 0.0; }
    static float3 finish(Model.Surface surface, float3 color) { return color; }
};
```

`shadingNormal` and `receiveShadow` are required overrides because the engine
needs them outside the shading model (normal maps/prepass and shadow receive).
The outline hooks are split by stage: width is vertex-stage, colour/lighting mix
are fragment-stage. Default entries are provided by `eos/passes.slang` and
specialized by matc (`fsForward<MyMaterial>`), while emitting the conventional
entry names (`fsForward`, etc.).

`StandardVaryings` carries clip position, world position, normal, tangent, two
UV sets, two spare `float4`s and the character index. Material sources sample
their textures/parameters in `surface()` and fill the model's surface struct.
Vertex-stream semantics are declared in `IMaterial` only indirectly through the
engine entry points; unsupported semantics fail at pack validation.

## Adding a model

1. Define the surface struct and model implementing `IShadingModel` in a header
   under `shaders/eos/`.
2. Define a material implementation of `IMaterial` with
   `typealias Model = YourModel` and the required static overrides.
3. Declare passes and attributes on the group-2 parameter-block global, then
   include `eos/passes.slang`.
4. Add the Slang source under `materials/` and register it with
   `eos_add_shader_pack`.
5. Add unit/reference tests for the CPU equation where possible and native +
   Chrome goldens or differential tests for the renderer wiring.

Keep lighting math in the model, binding/texture sampling in the material, and
engine-owned state (`view`, `pass`, `object` buffers, shadows, exposure) out of
model headers.
