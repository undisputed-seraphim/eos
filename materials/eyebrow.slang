#pragma once

#include "eos/attributes.slang"
#include "eos/material_interface.slang"

// Synthetic eyebrow layer for the stencil golden. The forward draw is depth
// tested normally (the quad sits behind the hair). The eyebrow pass keeps the
// depth test, pushes a few centimetres toward the camera, and draws only where
// the hair forward pass wrote the same stencil reference.
struct EyebrowParams {
    [eosDefault4(0.95, 0.75, 0.20, 1.0)] float4 baseColor;
    [eosDefault(0.0)] float alphaCutoff;
    [eosDefault(0.05)] float eyebrowDepthPush;
};

#define EOS_MATERIAL_ATTRIBUTES                                                                                        \
    [eosMaterial("EyebrowMaterial")] [eosPass("main", "forward")] [eosPass("eyebrow", "eyebrow")]                      \
        [eosPassState(                                                                                                 \
            "eyebrow",                                                                                                 \
            "queue=2500;cull=none;depthWrite=0;blend=alpha;stencil.front.compare=equal;"                    \
            "stencil.back.compare=equal;stencil.reference=2;stencil.writeMask=0")] [eosShadow(0, 0, 0)]

EOS_MATERIAL_ATTRIBUTES [[vk::binding(0, 2)]] ConstantBuffer<EyebrowParams> params;
// The shared prepass contract requires these two fallback resources.
[[vk::binding(1, 2)]] [eosTexture("white")] Texture2D<float4> albedoTex;
[[vk::binding(2, 2)]] SamplerState albedoSampler;

struct EyebrowMaterial : IMaterial {
    typealias Model = Unlit;

    static Model.Surface surface(StandardVaryings input, bool isFrontFace, out float alpha) {
        const float4 texel = albedoTex.Sample(albedoSampler, input.uv0);
        alpha = texel.a * params.baseColor.a;
        SurfaceData surface = {};
        surface.normal = normalize(input.normal);
        surface.geometricNormal = surface.normal;
        surface.baseColor = texel.rgb * params.baseColor.rgb;
        surface.worldPosition = input.worldPosition;
        surface.viewDir = normalize(view.cameraPosExposure.xyz - input.worldPosition);
        surface.uv = input.uv0;
        surface.receiveShadow = 1.0;
        surface.selfShadow = 1.0;
        return surface;
    }
    static override float3 shadingNormal(Model.Surface surface) { return surface.normal; }
    static override float receiveShadow(Model.Surface surface) { return surface.receiveShadow; }
    static override float eyebrowDepthPush() { return params.eyebrowDepthPush; }
    static float alpha(float2 uv0, float2 uv1) { return albedoTex.Sample(albedoSampler, uv0).a * params.baseColor.a; }
    static float alphaCutoff() { return params.alphaCutoff; }
};

#include "eos/passes.slang"
