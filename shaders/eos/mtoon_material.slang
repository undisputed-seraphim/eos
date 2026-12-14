#pragma once

#include "eos/material_interface.slang"
#include "eos/mtoon_shading.slang"

// MToon 1.0 material block. The first two fields match the engine prepass and
// shadow fallback contracts (baseColor at 0, alphaCutoff at 16).
struct MToonParams {
    [eosDefault4(1.0, 1.0, 1.0, 1.0)] float4 baseColor; // 0
    [eosDefault(0.0)] float alphaCutoff;                // 16
    [eosDefault(0.0)] float shadingShift;               // 20
    [eosDefault(0.9)] float shadingToony;               // 24
    [eosDefault(0.0)] float giEqualization;             // 28
    [eosDefault4(0.0, 0.0, 0.0, 1.0)] float4 shadeColor; // 32
    [eosDefault4(0.0, 0.0, 0.0, 1.0)] float4 rimColor;   // 48
    [eosDefault(3.0)] float rimFresnelPower;             // 64
    [eosDefault(0.0)] float rimLift;                     // 68
    [eosDefault(0.0)] float rimLightingMix;              // 72
    [eosDefault(0.0)] float matcapIntensity;             // 76
    [eosDefault4(1.0, 1.0, 1.0, 1.0)] float4 matcapColor; // 80
    [eosDefault4(0.0, 0.0, 0.0, 1.0)] float4 emissive;    // 96
    [eosDefault(1.0)] float normalScale;                  // 112
    [eosDefault(1.0)] float occlusionStrength;            // 116
    [eosDefault(0.0)] float nonPhysical;                  // 120
    [eosDefault(0.0)] float keyLightNormalization;        // 124
    [eosDefault4(0.0, 0.0, 0.0, 1.0)] float4 outlineColor; // 128
    [eosDefault(0.0)] float outlineWidth;                  // 144
    [eosDefault(0.0)] float outlineLightingMix;            // 148
    [eosDefault(1.0)] float shadingShiftTextureScale;      // 152
    [eosDefault(1.0)] float receiveShadow;                 // 156
    [eosDefault(1.0)] float selfShadow;                    // 160
    [eosDefault(0.0)] float outlineWidthMode;              // 164
    [eosDefault(0.0)] float outlineNormalSource;           // 168
    float pad2;                                            // 172
    [eosDefault4(0.0, 0.0, 1.0, 1.0)] float4 albedoUv;     // 176
    [eosDefault4(0.0, 0.0, 0.0, 0.0)] float4 albedoUvRotSet; // 192
    [eosDefault4(0.0, 0.0, 1.0, 1.0)] float4 normalUv;     // 208
    [eosDefault4(0.0, 0.0, 0.0, 0.0)] float4 normalUvRotSet; // 224
    [eosDefault4(0.0, 0.0, 1.0, 1.0)] float4 shadeMultiplyUv; // 240
    [eosDefault4(0.0, 0.0, 0.0, 0.0)] float4 shadeMultiplyUvRotSet; // 256
    [eosDefault4(0.0, 0.0, 1.0, 1.0)] float4 shadingShiftUv; // 272
    [eosDefault4(0.0, 0.0, 0.0, 0.0)] float4 shadingShiftUvRotSet; // 288
    [eosDefault4(0.0, 0.0, 1.0, 1.0)] float4 rimMultiplyUv; // 304
    [eosDefault4(0.0, 0.0, 0.0, 0.0)] float4 rimMultiplyUvRotSet; // 320
    [eosDefault4(0.0, 0.0, 1.0, 1.0)] float4 matcapUv;     // 336
    [eosDefault4(0.0, 0.0, 0.0, 0.0)] float4 matcapUvRotSet; // 352
    [eosDefault4(0.0, 0.0, 1.0, 1.0)] float4 outlineWidthMultiplyUv; // 368
    [eosDefault4(0.0, 0.0, 0.0, 0.0)] float4 outlineWidthMultiplyUvRotSet; // 384
    [eosDefault4(0.0, 0.0, 1.0, 1.0)] float4 occlusionUv;  // 400
    [eosDefault4(0.0, 0.0, 0.0, 0.0)] float4 occlusionUvRotSet; // 416
    [eosDefault4(0.0, 0.0, 1.0, 1.0)] float4 emissiveUv;   // 432
    [eosDefault4(0.0, 0.0, 0.0, 0.0)] float4 emissiveUvRotSet; // 448
};

#ifndef EOS_MATERIAL_ATTRIBUTES
#define EOS_MATERIAL_ATTRIBUTES
#endif

EOS_MATERIAL_ATTRIBUTES [[vk::binding(0, 2)]] ConstantBuffer<MToonParams> params;
[[vk::binding(1, 2)]] [eosTexture("white")] Texture2D<float4> albedoTex;
[[vk::binding(2, 2)]] SamplerState albedoSampler;
[[vk::binding(3, 2)]] [eosTexture("flatNormal:linear")] Texture2D<float4> normalTex;
[[vk::binding(4, 2)]] SamplerState normalSampler;
[[vk::binding(5, 2)]] [eosTexture("white")] Texture2D<float4> shadeMultiplyTex;
[[vk::binding(6, 2)]] SamplerState shadeMultiplySampler;
[[vk::binding(7, 2)]] [eosTexture("black:linear")] Texture2D<float4> shadingShiftTex;
[[vk::binding(8, 2)]] SamplerState shadingShiftSampler;
[[vk::binding(9, 2)]] [eosTexture("white")] Texture2D<float4> rimMultiplyTex;
[[vk::binding(10, 2)]] SamplerState rimMultiplySampler;
[[vk::binding(11, 2)]] [eosTexture("white")] Texture2D<float4> matcapTex;
[[vk::binding(12, 2)]] SamplerState matcapSampler;
[[vk::binding(13, 2)]] [eosTexture("white:linear")] Texture2D<float4> outlineWidthMultiplyTex;
[[vk::binding(14, 2)]] SamplerState outlineWidthMultiplySampler;
[[vk::binding(15, 2)]] [eosTexture("white:linear")] Texture2D<float4> occlusionTex;
[[vk::binding(16, 2)]] SamplerState occlusionSampler;
[[vk::binding(17, 2)]] [eosTexture("black")] Texture2D<float4> emissiveTex;
[[vk::binding(18, 2)]] SamplerState emissiveSampler;

void mtoonTangentBasis(
    StandardVaryings input,
    float3 normal,
    out float3 tangent,
    out float3 bitangent) {
    // Derivatives must be evaluated in uniform control flow, before the
    // authored-tangent branch.
    const float3 dp1 = ddx(input.worldPosition);
    const float3 dp2 = ddy(input.worldPosition);
    const float2 normalUvDeriv = eosTransformUv(input.uv0, input.uv1, params.normalUv, params.normalUvRotSet);
    const float2 duv1 = ddx(normalUvDeriv);
    const float2 duv2 = ddy(normalUvDeriv);

    if (dot(input.tangent.xyz, input.tangent.xyz) > 1.0e-8) {
        tangent = normalize(input.tangent.xyz - normal * dot(input.tangent.xyz, normal));
        bitangent = normalize(cross(normal, tangent) * input.tangent.w);
        return;
    }

    const float3 dp2perp = cross(dp2, normal);
    const float3 dp1perp = cross(normal, dp1);
    tangent = dp2perp * duv1.x + dp1perp * duv2.x;
    bitangent = dp2perp * duv1.y + dp1perp * duv2.y;
    const float invmax = rsqrt(max(max(dot(tangent, tangent), dot(bitangent, bitangent)), 1.0e-8));
    tangent *= invmax;
    bitangent *= invmax;
}

float occlusionTexValue(float2 uv) {
    return occlusionTex.Sample(occlusionSampler, uv).r;
}

float mtoonAlpha(float2 uv0, float2 uv1) {
    const float2 uv = eosTransformUv(uv0, uv1, params.albedoUv, params.albedoUvRotSet);
    const float4 texel = albedoTex.Sample(albedoSampler, uv);
    return texel.a * params.baseColor.a;
}

MToonSurface mtoonSurface(StandardVaryings input, bool isFrontFace, out float alpha) {
    const float2 albedoUv = eosTransformUv(input.uv0, input.uv1, params.albedoUv, params.albedoUvRotSet);
    const float4 texel = albedoTex.Sample(albedoSampler, albedoUv);
    alpha = texel.a * params.baseColor.a;

    const float3 geometricNormal = normalize(input.normal) * (isFrontFace ? 1.0 : -1.0);
    float3 N = geometricNormal;
    const float3 V = normalize(view.cameraPosExposure.xyz - input.worldPosition);

    float3 T;
    float3 B;
    mtoonTangentBasis(input, N, T, B);

    const float2 normalUv = eosTransformUv(input.uv0, input.uv1, params.normalUv, params.normalUvRotSet);
    float3 tangentNormal = normalTex.Sample(normalSampler, normalUv).xyz * 2.0 - 1.0;
    tangentNormal.xy *= params.normalScale;
    N = normalize(T * tangentNormal.x + B * tangentNormal.y + N * tangentNormal.z);

    const float2 occlusionUv = eosTransformUv(input.uv0, input.uv1, params.occlusionUv, params.occlusionUvRotSet);
    float occlusion = occlusionTexValue(occlusionUv);

    MToonSurface surface;
    surface.normal = N;
    surface.geometricNormal = geometricNormal;
    surface.baseColor = texel.rgb * params.baseColor.rgb;
    const float2 shadeMultiplyUv = eosTransformUv(input.uv0, input.uv1, params.shadeMultiplyUv, params.shadeMultiplyUvRotSet);
    surface.shadeColor = params.shadeColor.rgb * shadeMultiplyTex.Sample(shadeMultiplySampler, shadeMultiplyUv).rgb;
    surface.rimColor = params.rimColor.rgb;
    const float2 rimMultiplyUv = eosTransformUv(input.uv0, input.uv1, params.rimMultiplyUv, params.rimMultiplyUvRotSet);
    surface.rimMultiply = rimMultiplyTex.Sample(rimMultiplySampler, rimMultiplyUv).rgb;
    surface.rimFresnelPower = params.rimFresnelPower;
    surface.rimLift = params.rimLift;
    surface.rimLightingMix = params.rimLightingMix;
    const float2 shadingShiftUv = eosTransformUv(input.uv0, input.uv1, params.shadingShiftUv, params.shadingShiftUvRotSet);
    surface.shadingShift = params.shadingShift +
                           shadingShiftTex.Sample(shadingShiftSampler, shadingShiftUv).r * params.shadingShiftTextureScale;
    surface.shadingToony = params.shadingToony;
    surface.giEqualization = params.giEqualization;
    surface.occlusion = lerp(1.0, occlusion, saturate(params.occlusionStrength));
    surface.viewDir = V;
    surface.worldPosition = input.worldPosition;

    const float3 viewNormal = normalize(mul(view.view, float4(N, 0.0)).xyz);
    const float3 viewDir = normalize(mul(view.view, float4(V, 0.0)).xyz);
    const float3 matcapX = normalize(float3(viewDir.z, 0.0, -viewDir.x));
    const float3 matcapY = cross(viewDir, matcapX);
    const float2 matcapUv = eosApplyUvTransform(
        0.5 + 0.5 * float2(dot(matcapX, viewNormal), -dot(matcapY, viewNormal)),
        params.matcapUv,
        params.matcapUvRotSet.x);
    surface.matcapColor = params.matcapColor.rgb * matcapTex.Sample(matcapSampler, matcapUv).rgb;
    surface.matcapIntensity = params.matcapIntensity;
    const float2 emissiveUv = eosTransformUv(input.uv0, input.uv1, params.emissiveUv, params.emissiveUvRotSet);
    surface.emissive = params.emissive.rgb * emissiveTex.Sample(emissiveSampler, emissiveUv).rgb;
    surface.nonPhysical = params.nonPhysical;
    surface.keyLightNormalization =
        max(params.keyLightNormalization, characterForIndex(input.characterIndex).settings.x);
    surface.receiveShadow = params.receiveShadow;
    surface.selfShadow = params.selfShadow;
    const float2 outlineWidthMultiplyUv = eosTransformUv(
        input.uv0, input.uv1, params.outlineWidthMultiplyUv, params.outlineWidthMultiplyUvRotSet);
    surface.outlineWidth = params.outlineWidth *
                           outlineWidthMultiplyTex.Sample(outlineWidthMultiplySampler, outlineWidthMultiplyUv).g;
    return surface;
}

struct MToonMaterial : IMaterial {
    typealias Model = MToon;

    static Model.Surface surface(StandardVaryings input, bool isFrontFace, out float alpha) {
        return mtoonSurface(input, isFrontFace, alpha);
    }
    static float alpha(float2 uv0, float2 uv1) { return mtoonAlpha(uv0, uv1); }
    static float alphaCutoff() { return params.alphaCutoff; }
    static override float3 shadingNormal(Model.Surface surface) { return surface.normal; }
    static override float receiveShadow(Model.Surface surface) { return surface.receiveShadow; }
    static override float outlineWidth(StandardVaryings input) {
        // Width multiply belongs to the vertex stage; an explicit LOD keeps the
        // sample legal outside fragment derivatives.
        const float2 uv = eosTransformUv(
            input.uv0, input.uv1, params.outlineWidthMultiplyUv, params.outlineWidthMultiplyUvRotSet);
        return params.outlineWidth *
               outlineWidthMultiplyTex.SampleLevel(outlineWidthMultiplySampler, uv, 0.0).g;
    }
    static override float outlineMode() { return params.outlineWidthMode; }
    static override float outlineNormalSource() { return params.outlineNormalSource; }
    static override float3 outlineColor(Model.Surface surface) { return params.outlineColor.rgb; }
    static override float outlineLightingMix(Model.Surface surface) { return params.outlineLightingMix; }
};
