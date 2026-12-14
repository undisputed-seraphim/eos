#pragma once

#include "eos/material_interface.slang"
#include "eos/toon_shading.slang"

// Override constant used by the override golden. The runtime keys it by @id(0).
[[vk::constant_id(0)]] const float kGain = 1.0;

// Shared PBCel/Unlit material block. The first two fields deliberately match
// the engine prepass contract (baseColor at 0, alphaCutoff at 16), so a
// material can opt into either the shared prepass or its own prepass pass.
//
// Vector fields are float4 so every field lands on a std140 boundary. The
// unused w components carry no meaning.
struct ToonParams {
    [eosDefault4(1.0, 1.0, 1.0, 1.0)] float4 baseColor; // 0
    [eosDefault(0.0)] float alphaCutoff; // 16
    [eosDefault(0.0)] float shadingShift; // 20
    [eosDefault(1.0)] float shadingToony; // 24
    [eosDefault(0.0)] float specularIntensity; // 28
    [eosDefault4(0.0, 0.0, 0.0, 1.0)] float4 shadeColor; // 32
    [eosDefault4(0.0, 0.0, 0.0, 1.0)] float4 specularColor; // 48
    [eosDefault4(0.0, 0.0, 0.0, 1.0)] float4 rimColor; // 64
    [eosDefault(0.0)] float rimIntensity; // 80
    [eosDefault(3.0)] float rimFresnelPower; // 84
    [eosDefault(0.0)] float rimLift; // 88
    [eosDefault(0.2)] float rimThreshold; // 92
    [eosDefault4(1.0, 1.0, 1.0, 1.0)] float4 matcapColor; // 96
    [eosDefault(0.0)] float matcapIntensity; // 112
    [eosDefault(1.0)] float normalScale; // 116
    [eosDefault(1.0)] float occlusionStrength; // 120
    [eosDefault(0.0)] float nonPhysical; // 124
    [eosDefault4(0.0, 0.0, 0.0, 1.0)] float4 emissive; // 128
    [eosDefault4(0.0, 0.0, 0.0, 1.0)] float4 outlineColor; // 144
    [eosDefault(0.0)] float outlineWidth; // 160
    [eosDefault(0.0)] float rampMode; // 164
    [eosDefault(3.0)] float rampSteps; // 168
    [eosDefault(0.5)] float specularThreshold; // 172
    [eosDefault(32.0)] float specularShininess; // 176
    [eosDefault(0.0)] float hairIntensity; // 180
    [eosDefault(8.0)] float hairShift; // 184
    [eosDefault(0.0)] float outlineWidthMode; // 188
    [eosDefault4(0.0, 0.0, 0.0, 1.0)] float4 hairColor; // 192
    [eosDefault(0.0)] float keyLightNormalization; // 208
    [eosDefault(1.0)] float receiveShadow; // 212
    [eosDefault(1.0)] float selfShadow; // 216
    [eosDefault(0.0)] float outlineLightingMix; // 220
    [eosDefault4(0.0, 0.0, 1.0, 1.0)] float4 albedoUv; // 224
    [eosDefault4(0.0, 0.0, 0.0, 0.0)] float4 albedoUvRotSet; // 240
    [eosDefault4(0.0, 0.0, 1.0, 1.0)] float4 normalUv; // 256
    [eosDefault4(0.0, 0.0, 0.0, 0.0)] float4 normalUvRotSet; // 272
    [eosDefault4(0.0, 0.0, 1.0, 1.0)] float4 emissiveUv; // 288
    [eosDefault4(0.0, 0.0, 0.0, 0.0)] float4 emissiveUvRotSet; // 304
    [eosDefault4(0.0, 0.0, 1.0, 1.0)] float4 occlusionUv; // 320
    [eosDefault4(0.0, 0.0, 0.0, 0.0)] float4 occlusionUvRotSet; // 336
};

// The material source defines EOS_MATERIAL_ATTRIBUTES before including this
// header so matc discovers the material type and pass list here.
#ifndef EOS_MATERIAL_ATTRIBUTES
#define EOS_MATERIAL_ATTRIBUTES
#endif

EOS_MATERIAL_ATTRIBUTES [[vk::binding(0, 2)]] ConstantBuffer<ToonParams> params;
[[vk::binding(1, 2)]] [eosTexture("white")] Texture2D<float4> albedoTex;
[[vk::binding(2, 2)]] SamplerState albedoSampler;
[[vk::binding(3, 2)]] [eosTexture("flatNormal:linear")] Texture2D<float4> normalTex;
[[vk::binding(4, 2)]] SamplerState normalSampler;
[[vk::binding(5, 2)]] [eosTexture("black")] Texture2D<float4> emissiveTex;
[[vk::binding(6, 2)]] SamplerState emissiveSampler;
[[vk::binding(7, 2)]] [eosTexture("white:linear")] Texture2D<float4> occlusionTex;
[[vk::binding(8, 2)]] SamplerState occlusionSampler;
// rampTex/rampSampler live in eos/toon_shading.slang at bindings 9 and 10.
[[vk::binding(11, 2)]] [eosTexture("white")] Texture2D<float4> matcapTex;
[[vk::binding(12, 2)]] SamplerState matcapSampler;

float toonAlpha(float2 uv0, float2 uv1) {
    const float2 uv = eosTransformUv(uv0, uv1, params.albedoUv, params.albedoUvRotSet);
    const float4 texel = albedoTex.Sample(albedoSampler, uv);
    return texel.a * params.baseColor.a;
}

// Builds the world-space tangent basis from position/UV derivatives. This
// derives tangents for meshes that do not ship them while keeping the vertex
// stream unchanged.
void toonTangentBasis(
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

SurfaceData toonSurface(StandardVaryings input, bool isFrontFace, out float alpha) {
    const float2 albedoUv = eosTransformUv(input.uv0, input.uv1, params.albedoUv, params.albedoUvRotSet);
    const float4 texel = albedoTex.Sample(albedoSampler, albedoUv);
    alpha = texel.a * params.baseColor.a;

    const float3 geometricNormal = normalize(input.normal) * (isFrontFace ? 1.0 : -1.0);
    float3 N = geometricNormal;
    const float3 V = normalize(view.cameraPosExposure.xyz - input.worldPosition);

    float3 T;
    float3 B;
    toonTangentBasis(input, N, T, B);

    const float2 normalUv = eosTransformUv(input.uv0, input.uv1, params.normalUv, params.normalUvRotSet);
    float3 tangentNormal = normalTex.Sample(normalSampler, normalUv).xyz * 2.0 - 1.0;
    tangentNormal.xy *= params.normalScale;
    N = normalize(T * tangentNormal.x + B * tangentNormal.y + N * tangentNormal.z);

    const float2 occlusionUv = eosTransformUv(input.uv0, input.uv1, params.occlusionUv, params.occlusionUvRotSet);
    float occlusion = occlusionTex.Sample(occlusionSampler, occlusionUv).r;
    occlusion = lerp(1.0, occlusion, saturate(params.occlusionStrength));

    // View-space normal drives the matcap lookup.
    const float3 viewNormal = normalize(mul(view.view, float4(N, 0.0)).xyz);
    const float2 matcapUv = viewNormal.xy * float2(0.5, -0.5) + 0.5;

    SurfaceData surface;
    surface.normal = N;
    surface.geometricNormal = geometricNormal;
    surface.baseColor = texel.rgb * params.baseColor.rgb;
    surface.shadeColor = params.shadeColor.rgb;
    surface.uv = input.uv0;
    surface.worldPosition = input.worldPosition;
    surface.viewDir = V;
    surface.tangent = T;
    surface.bitangent = B;
    surface.shadingShift = params.shadingShift;
    surface.toony = params.shadingToony;
    surface.specularColor = params.specularColor.rgb;
    surface.specularIntensity = params.specularIntensity;
    surface.specularThreshold = params.specularThreshold;
    surface.specularShininess = params.specularShininess;
    surface.rimColor = params.rimColor.rgb;
    surface.rimIntensity = params.rimIntensity;
    surface.rimFresnelPower = params.rimFresnelPower;
    surface.rimLift = params.rimLift;
    surface.rimThreshold = params.rimThreshold;
    surface.matcapColor = matcapTex.Sample(matcapSampler, matcapUv).rgb * params.matcapColor.rgb;
    surface.matcapIntensity = params.matcapIntensity;
    const float2 emissiveUv = eosTransformUv(input.uv0, input.uv1, params.emissiveUv, params.emissiveUvRotSet);
    surface.emissive = emissiveTex.Sample(emissiveSampler, emissiveUv).rgb * params.emissive.rgb;
    surface.occlusion = occlusion;
    surface.hairColor = params.hairColor.rgb;
    surface.hairIntensity = params.hairIntensity;
    surface.hairShift = params.hairShift;
    surface.nonPhysical = params.nonPhysical;
    surface.receiveShadow = params.receiveShadow;
    surface.selfShadow = params.selfShadow;
    surface.rampMode = params.rampMode;
    surface.rampSteps = params.rampSteps;
    surface.keyLightNormalization =
        max(params.keyLightNormalization, characterForIndex(input.characterIndex).settings.x);
    return surface;
}

// PBCel material. The material type name is the specialization argument matc
// uses for the engine-owned pass entries.
struct PBCelMaterial : IMaterial {
    typealias Model = PBCel;

    static Model.Surface surface(StandardVaryings input, bool isFrontFace, out float alpha) {
        return toonSurface(input, isFrontFace, alpha);
    }
    static float alpha(float2 uv0, float2 uv1) { return toonAlpha(uv0, uv1); }
    static float alphaCutoff() { return params.alphaCutoff; }
    static override float3 shadingNormal(Model.Surface surface) { return surface.normal; }
    static override float receiveShadow(Model.Surface surface) { return surface.receiveShadow; }
    static override float outlineWidth(StandardVaryings input) { return params.outlineWidth; }
    static override float outlineMode() { return params.outlineWidthMode; }
    static override float3 outlineColor(Model.Surface surface) { return params.outlineColor.rgb; }
    static override float outlineLightingMix(Model.Surface surface) { return params.outlineLightingMix; }
    static override float3 finish(Model.Surface surface, float3 color) { return color * kGain; }
};

struct UnlitMaterial : IMaterial {
    typealias Model = Unlit;

    static Model.Surface surface(StandardVaryings input, bool isFrontFace, out float alpha) {
        return toonSurface(input, isFrontFace, alpha);
    }
    static float alpha(float2 uv0, float2 uv1) { return toonAlpha(uv0, uv1); }
    static float alphaCutoff() { return params.alphaCutoff; }
    static override float3 shadingNormal(Model.Surface surface) { return surface.normal; }
    static override float receiveShadow(Model.Surface surface) { return surface.receiveShadow; }
    static override float outlineWidth(StandardVaryings input) { return params.outlineWidth; }
    static override float outlineMode() { return params.outlineWidthMode; }
    static override float3 outlineColor(Model.Surface surface) { return params.outlineColor.rgb; }
    static override float outlineLightingMix(Model.Surface surface) { return params.outlineLightingMix; }
    static override float3 finish(Model.Surface surface, float3 color) { return color * kGain; }
};
