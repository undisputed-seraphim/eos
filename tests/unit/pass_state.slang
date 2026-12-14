#include "eos/attributes.slang"
#include "eos/material_interface.slang"

// Test material for material-level pass declarations and pass-scoped render
// state overrides. The eyebrow pass authoring is what draws over hair using
// stencil in 6b.
struct PassStateParams {
    float4 baseColor;
    float alphaCutoff;
    float outlineWidth;
};

[eosMaterial("PassStateMaterial")] [eosPass("main", "forward")] [eosPass("outline", "outline")] [eosPass("eyebrow", "eyebrow")] [eosPassEnable("outline", "outlineWidth")]
    [eosPassState(
        "eyebrow",
        "queue=2500;cull=none;depthWrite=0;blend=alpha;stencil.front.compare=equal;stencil.reference=2;stencil.writeMask=0")]
        [[vk::binding(0, 2)]] ConstantBuffer<PassStateParams> params;

struct PassStateMaterial : IMaterial {
    typealias Model = Unlit;

    static Model.Surface surface(StandardVaryings input, bool isFrontFace, out float alpha) {
        alpha = params.baseColor.a;
        SurfaceData surface = {};
        surface.normal = normalize(input.normal);
        surface.geometricNormal = surface.normal;
        surface.baseColor = params.baseColor.rgb;
        surface.worldPosition = input.worldPosition;
        surface.viewDir = normalize(view.cameraPosExposure.xyz - input.worldPosition);
        surface.uv = input.uv0;
        surface.receiveShadow = 1.0;
        surface.selfShadow = 1.0;
        return surface;
    }
    static override float3 shadingNormal(Model.Surface surface) { return surface.normal; }
    static override float receiveShadow(Model.Surface surface) { return surface.receiveShadow; }
    static float alpha(float2 uv0, float2 uv1) { return params.baseColor.a; }
    static float alphaCutoff() { return params.alphaCutoff; }
};

#include "eos/passes.slang"
