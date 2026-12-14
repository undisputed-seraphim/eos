#include "eos/attributes.slang"
#include "eos/material_interface.slang"

// A distinct material block: it keeps the prepass-compatible baseColor and
// alphaCutoff at the same offsets, then adds a tint parameter and a second
// texture/sampler pair. The forward pipeline uses the full layout; the shared
// prepass uses the compatible subset.
struct FlatParams {
    float4 baseColor;
    float alphaCutoff;
    float4 tint;
};

[eosMaterial("FlatMaterial")] [eosPass("main", "forward")] [eosShadow(1, 1, 1)] [[vk::binding(0, 2)]] ConstantBuffer<FlatParams> params;
[[vk::binding(1, 2)]] Texture2D<float4> albedoTex;
[[vk::binding(2, 2)]] SamplerState albedoSampler;
[[vk::binding(3, 2)]] Texture2D<float4> tintTex;
[[vk::binding(4, 2)]] SamplerState tintSampler;

// A deliberately simple second material definition. Flat is display-referred
// and reuses the Unlit model with a tinted base colour.
struct FlatMaterial : IMaterial {
    typealias Model = Unlit;

    static Model.Surface surface(StandardVaryings input, bool isFrontFace, out float alpha) {
        const float4 texel = albedoTex.Sample(albedoSampler, input.uv0);
        const float3 tint = tintTex.Sample(tintSampler, input.uv0).rgb * params.tint.rgb;
        alpha = texel.a * params.baseColor.a;

        SurfaceData surface = {};
        surface.normal = normalize(input.normal);
        surface.geometricNormal = surface.normal;
        surface.baseColor = texel.rgb * params.baseColor.rgb * tint;
        surface.worldPosition = input.worldPosition;
        surface.viewDir = normalize(view.cameraPosExposure.xyz - input.worldPosition);
        surface.uv = input.uv0;
        surface.receiveShadow = 1.0;
        surface.selfShadow = 1.0;
        return surface;
    }
    static float alpha(float2 uv0, float2 uv1) {
        const float4 texel = albedoTex.Sample(albedoSampler, uv0);
        return texel.a * params.baseColor.a;
    }
    static float alphaCutoff() { return params.alphaCutoff; }
    static override float3 shadingNormal(Model.Surface surface) { return surface.normal; }
    static override float receiveShadow(Model.Surface surface) { return surface.receiveShadow; }
};

#include "eos/passes.slang"
