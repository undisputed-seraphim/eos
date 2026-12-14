#include "eos/attributes.slang"
#include "eos/material_interface.slang"

// Non-deforming material with an alpha-mask variant but no own prepass or
// shadow pass. The runtime must use mask 0 for the shared fallback passes while
// the forward pass selects the alpha-mask variant.
struct AlphaOnlyParams {
    float4 baseColor;
    float alphaCutoff;
};

#define EOS_ALPHA_ONLY_ATTRIBUTES                                                                                      \
    [eosMaterial("AlphaOnlyMaterial")] [eosPass("main", "forward")] [eosVariants("alphaMask")] [eosShadow(1, 1, 1)]

EOS_ALPHA_ONLY_ATTRIBUTES [[vk::binding(0, 2)]] ConstantBuffer<AlphaOnlyParams> params;
// Shared fallback prepass resources.
[[vk::binding(1, 2)]] [eosTexture("white")] Texture2D<float4> albedoTex;
[[vk::binding(2, 2)]] SamplerState albedoSampler;

struct AlphaOnlyMaterial : IMaterial {
    typealias Model = Unlit;

    static Model.Surface surface(StandardVaryings input, bool isFrontFace, out float alpha) {
        alpha = 1.0;
        SurfaceData surface = {};
        surface.normal = normalize(input.normal);
        surface.geometricNormal = surface.normal;
        surface.baseColor = albedoTex.Sample(albedoSampler, input.uv0).rgb * params.baseColor.rgb;
        surface.worldPosition = input.worldPosition;
        surface.viewDir = normalize(view.cameraPosExposure.xyz - input.worldPosition);
        surface.uv = input.uv0;
        surface.receiveShadow = 0.0;
        surface.selfShadow = 0.0;
        return surface;
    }
    static override float3 shadingNormal(Model.Surface surface) { return surface.normal; }
    static override float receiveShadow(Model.Surface surface) { return surface.receiveShadow; }
    static float alpha(float2 uv0, float2 uv1) { return 1.0; }
    static float alphaCutoff() { return params.alphaCutoff; }
};

#include "eos/passes.slang"
