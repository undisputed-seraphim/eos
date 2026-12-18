#include "eos/attributes.slang"
#include "eos/material_interface.slang"

// Synthetic integration fixture for H2. It declares a skinning axis so one
// material has distinct variants for a static mesh and a joint-bearing mesh.
// The fragment colour changes per variant, which lets the test prove that the
// renderer selected and bound the right pipeline for each draw.
struct FeatureVariantParams {
    float4 baseColor;
    float alphaCutoff;
    [eosDefault(0.0)] float outlineWidth;
};

#define EOS_FEATURE_MATERIAL_ATTRIBUTES                                                                                \
    [eosMaterial("FeatureVariantMaterial")] [eosPass("main", "forward")] [eosPass("prepass", "prepass")]                \
        [eosPass("shadow", "shadow")] [eosPass("outline", "outline")]                                                \
            [eosPassEnable("outline", "outlineWidth")] [eosVariants("skinning,morph")] [eosShadow(1, 1, 1)]

EOS_FEATURE_MATERIAL_ATTRIBUTES [[vk::binding(0, 2)]] ConstantBuffer<FeatureVariantParams> params;

struct FeatureVariantMaterial : IMaterial {
    typealias Model = Unlit;

    static Model.Surface surface(StandardVaryings input, bool isFrontFace, out float alpha) {
        alpha = 1.0;
        SurfaceData surface = {};
        surface.normal = normalize(input.normal);
        surface.geometricNormal = surface.normal;
        // Deformation selects a pre-deform compute variant; the draw shader
        // has one projection path for static and deforming meshes.
        surface.baseColor = float3(0.05, 0.05, 0.9);
        surface.worldPosition = input.worldPosition;
        surface.viewDir = normalize(view.cameraPosExposure.xyz - input.worldPosition);
        surface.uv = input.uv0;
        surface.receiveShadow = 1.0;
        surface.selfShadow = 1.0;
        return surface;
    }
    static override float3 shadingNormal(Model.Surface surface) { return surface.normal; }
    static override float receiveShadow(Model.Surface surface) { return surface.receiveShadow; }
    static float alpha(float2 uv0, float2 uv1) { return 1.0; }
    static float alphaCutoff() { return params.alphaCutoff; }
};

#include "eos/passes.slang"
