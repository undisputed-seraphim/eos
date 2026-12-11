#pragma once

#include "eos/attributes.slang"
#include "eos/common.slang"
#include "eos/view.slang"
#include "eos/object.slang"
#include "eos/shading.slang"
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
    float pad0;                                            // 164
    float pad1;                                            // 168
    float pad2;                                            // 172
};

struct MToonShadowView {
    float4x4 viewProj;
};

[[vk::binding(3, 0)]] ConstantBuffer<MToonShadowView> shadowView;
[[vk::binding(0, 2)]] ConstantBuffer<MToonParams> params;
[[vk::binding(1, 2)]] [eosTexture("white")] Texture2D<float4> albedoTex;
[[vk::binding(2, 2)]] SamplerState albedoSampler;
[[vk::binding(3, 2)]] [eosTexture("flatNormal")] Texture2D<float4> normalTex;
[[vk::binding(4, 2)]] SamplerState normalSampler;
[[vk::binding(5, 2)]] [eosTexture("white")] Texture2D<float4> shadeMultiplyTex;
[[vk::binding(6, 2)]] SamplerState shadeMultiplySampler;
[[vk::binding(7, 2)]] [eosTexture("black")] Texture2D<float4> shadingShiftTex;
[[vk::binding(8, 2)]] SamplerState shadingShiftSampler;
[[vk::binding(9, 2)]] [eosTexture("white")] Texture2D<float4> rimMultiplyTex;
[[vk::binding(10, 2)]] SamplerState rimMultiplySampler;
[[vk::binding(11, 2)]] [eosTexture("white")] Texture2D<float4> matcapTex;
[[vk::binding(12, 2)]] SamplerState matcapSampler;
[[vk::binding(13, 2)]] [eosTexture("white")] Texture2D<float4> outlineWidthMultiplyTex;
[[vk::binding(14, 2)]] SamplerState outlineWidthMultiplySampler;
[[vk::binding(15, 2)]] [eosTexture("white")] Texture2D<float4> occlusionTex;
[[vk::binding(16, 2)]] SamplerState occlusionSampler;
[[vk::binding(17, 2)]] [eosTexture("black")] Texture2D<float4> emissiveTex;
[[vk::binding(18, 2)]] SamplerState emissiveSampler;

struct MToonVSOut {
    float4 position : SV_Position;
    float3 normal : NORMAL;
    float2 uv : UV;
    float3 positionWS : POSITION_WS;
    float4 tangent : TANGENT;
};

MToonVSOut mtoonVertex(
    float3 position : POSITION,
    float3 normal : NORMAL,
    float2 uv : UV,
    float4 tangent : TANGENT,
    uint instance : SV_InstanceID) {
    ObjectData object = objects[instance];
    MToonVSOut out;
    const float4 world = mul(object.model, float4(position, 1.0));
    out.position = mul(view.viewProj, world);
    out.normal = normalize(mul(object.normalMatrix, float4(normal, 0.0)).xyz);
    out.uv = uv;
    out.positionWS = world.xyz;
    out.tangent = tangent;
    return out;
}

void mtoonTangentBasis(
    MToonVSOut input,
    float3 normal,
    out float3 tangent,
    out float3 bitangent) {
    // Derivatives must be evaluated in uniform control flow, before the
    // authored-tangent branch.
    const float3 dp1 = ddx(input.positionWS);
    const float3 dp2 = ddy(input.positionWS);
    const float2 duv1 = ddx(input.uv);
    const float2 duv2 = ddy(input.uv);

    if (dot(input.tangent.xyz, input.tangent.xyz) > 1.0e-8) {
        tangent = normalize(input.tangent.xyz);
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

MToonSurface mtoonSurface(MToonVSOut input, bool isFrontFace, out float alpha) {
    const float4 texel = albedoTex.Sample(albedoSampler, input.uv);
    alpha = texel.a * params.baseColor.a;

    const float3 geometricNormal = normalize(input.normal) * (isFrontFace ? 1.0 : -1.0);
    float3 N = geometricNormal;
    const float3 V = normalize(view.cameraPosExposure.xyz - input.positionWS);

    float3 T;
    float3 B;
    mtoonTangentBasis(input, N, T, B);

    float3 tangentNormal = normalTex.Sample(normalSampler, input.uv).xyz * 2.0 - 1.0;
    tangentNormal.xy *= params.normalScale;
    N = normalize(T * tangentNormal.x + B * tangentNormal.y + N * tangentNormal.z);

    float occlusion = occlusionTexValue(input.uv);

    MToonSurface surface;
    surface.normal = N;
    surface.geometricNormal = geometricNormal;
    surface.baseColor = texel.rgb * params.baseColor.rgb;
    surface.shadeColor = params.shadeColor.rgb * shadeMultiplyTex.Sample(shadeMultiplySampler, input.uv).rgb;
    surface.rimColor = params.rimColor.rgb * rimMultiplyTex.Sample(rimMultiplySampler, input.uv).rgb;
    surface.rimFresnelPower = params.rimFresnelPower;
    surface.rimLift = params.rimLift;
    surface.rimLightingMix = params.rimLightingMix;
    surface.shadingShift = params.shadingShift +
                           shadingShiftTex.Sample(shadingShiftSampler, input.uv).r * params.shadingShiftTextureScale;
    surface.shadingToony = params.shadingToony;
    surface.giEqualization = params.giEqualization;
    surface.occlusion = lerp(1.0, occlusion, saturate(params.occlusionStrength));
    surface.viewDir = V;
    surface.worldPosition = input.positionWS;

    const float3 viewNormal = normalize(mul(view.view, float4(N, 0.0)).xyz);
    const float3 viewDir = normalize(mul(view.view, float4(V, 0.0)).xyz);
    const float3 matcapX = normalize(float3(viewDir.z, 0.0, -viewDir.x));
    const float3 matcapY = cross(viewDir, matcapX);
    const float2 matcapUv = 0.5 + 0.5 * float2(dot(matcapX, viewNormal), -dot(matcapY, viewNormal));
    surface.matcapColor = params.matcapColor.rgb * matcapTex.Sample(matcapSampler, matcapUv).rgb;
    surface.matcapIntensity = params.matcapIntensity;
    surface.emissive = params.emissive.rgb * emissiveTex.Sample(emissiveSampler, input.uv).rgb;
    surface.nonPhysical = params.nonPhysical;
    surface.keyLightNormalization = params.keyLightNormalization;
    surface.receiveShadow = params.receiveShadow;
    surface.selfShadow = params.selfShadow;
    surface.outlineWidth = params.outlineWidth *
                           outlineWidthMultiplyTex.Sample(outlineWidthMultiplySampler, input.uv).g;
    return surface;
}
