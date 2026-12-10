#pragma once

#include "eos/common.slang"
#include "eos/view.slang"
#include "eos/object.slang"
#include "eos/shading.slang"

// Shared PBCel/MToon material block. The first two fields deliberately match
// the engine prepass contract (baseColor at 0, alphaCutoff at 16), so a
// material can opt into either the shared prepass or its own prepass pass.
//
// Vector fields are float4 so every field lands on a std140 boundary. The
// unused w components carry no meaning.
struct ToonParams {
    float4 baseColor;             // 0
    float alphaCutoff;            // 16
    float shadingShift;           // 20
    float shadingToony;           // 24
    float specularIntensity;      // 28
    float4 shadeColor;            // 32
    float4 specularColor;         // 48
    float4 rimColor;              // 64
    float rimIntensity;           // 80
    float rimFresnelPower;        // 84
    float rimLift;                // 88
    float rimThreshold;           // 92
    float4 matcapColor;           // 96
    float matcapIntensity;        // 112
    float normalScale;            // 116
    float occlusionStrength;      // 120
    float nonPhysical;            // 124
    float4 emissive;              // 128
    float4 outlineColor;          // 144
    float outlineWidth;           // 160
    float rampMode;               // 164
    float rampSteps;              // 168
    float specularThreshold;      // 172
    float specularShininess;      // 176
    float hairIntensity;          // 180
    float hairShift;              // 184
    float pad0;                   // 188
    float4 hairColor;             // 192
    float keyLightNormalization;  // 208
    float receiveShadow;          // 212
    float selfShadow;             // 216
    float pad3;                   // 220
};

[[vk::binding(0, 2)]] ConstantBuffer<ToonParams> params;
[[vk::binding(1, 2)]] Texture2D<float4> albedoTex;
[[vk::binding(2, 2)]] SamplerState albedoSampler;
[[vk::binding(3, 2)]] Texture2D<float4> normalTex;
[[vk::binding(4, 2)]] SamplerState normalSampler;
[[vk::binding(5, 2)]] Texture2D<float4> emissiveTex;
[[vk::binding(6, 2)]] SamplerState emissiveSampler;
[[vk::binding(7, 2)]] Texture2D<float4> occlusionTex;
[[vk::binding(8, 2)]] SamplerState occlusionSampler;
// rampTex/rampSampler live in eos/shading.slang at bindings 9 and 10.
[[vk::binding(11, 2)]] Texture2D<float4> matcapTex;
[[vk::binding(12, 2)]] SamplerState matcapSampler;

struct ToonVSOut {
    float4 position : SV_Position;
    float3 normal : NORMAL;
    float2 uv : UV;
    float3 positionWS : POSITION_WS;
};

ToonVSOut toonVertex(
    float3 position : POSITION,
    float3 normal : NORMAL,
    float2 uv : UV,
    uint instance : SV_InstanceID) {
    ObjectData object = objects[instance];
    ToonVSOut out;
    const float4 world = mul(object.model, float4(position, 1.0));
    out.position = mul(view.viewProj, world);
    out.normal = normalize(mul(object.normalMatrix, float4(normal, 0.0)).xyz);
    out.uv = uv;
    out.positionWS = world.xyz;
    return out;
}

// Builds the world-space tangent basis from position/UV derivatives. This
// derives tangents for meshes that do not ship them while keeping the vertex
// stream unchanged.
void toonTangentBasis(ToonVSOut input, float3 normal, out float3 tangent, out float3 bitangent) {
    const float3 dp1 = ddx(input.positionWS);
    const float3 dp2 = ddy(input.positionWS);
    const float2 duv1 = ddx(input.uv);
    const float2 duv2 = ddy(input.uv);
    const float3 dp2perp = cross(dp2, normal);
    const float3 dp1perp = cross(normal, dp1);
    tangent = dp2perp * duv1.x + dp1perp * duv2.x;
    bitangent = dp2perp * duv1.y + dp1perp * duv2.y;
    const float invmax = rsqrt(max(max(dot(tangent, tangent), dot(bitangent, bitangent)), 1.0e-8));
    tangent *= invmax;
    bitangent *= invmax;
    if (dot(cross(normal, tangent), bitangent) < 0.0)
        bitangent = -bitangent;
}

SurfaceData toonSurface(ToonVSOut input, bool isFrontFace, out float alpha) {
    const float4 texel = albedoTex.Sample(albedoSampler, input.uv);
    alpha = texel.a * params.baseColor.a;

    float3 N = normalize(input.normal) * (isFrontFace ? 1.0 : -1.0);
    const float3 V = normalize(view.cameraPosExposure.xyz - input.positionWS);

    float3 T;
    float3 B;
    toonTangentBasis(input, N, T, B);

    float3 tangentNormal = normalTex.Sample(normalSampler, input.uv).xyz * 2.0 - 1.0;
    tangentNormal.xy *= params.normalScale;
    N = normalize(T * tangentNormal.x + B * tangentNormal.y + N * tangentNormal.z);

    float occlusion = occlusionTex.Sample(occlusionSampler, input.uv).r;
    occlusion = lerp(1.0, occlusion, saturate(params.occlusionStrength));

    // View-space normal drives the matcap lookup.
    const float3 viewNormal = normalize(mul(view.view, float4(N, 0.0)).xyz);
    const float2 matcapUv = viewNormal.xy * float2(0.5, -0.5) + 0.5;

    SurfaceData surface;
    surface.normal = N;
    surface.baseColor = texel.rgb * params.baseColor.rgb;
    surface.shadeColor = params.shadeColor.rgb;
    surface.uv = input.uv;
    surface.worldPosition = input.positionWS;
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
    surface.emissive = emissiveTex.Sample(emissiveSampler, input.uv).rgb * params.emissive.rgb;
    surface.occlusion = occlusion;
    surface.hairColor = params.hairColor.rgb;
    surface.hairIntensity = params.hairIntensity;
    surface.hairShift = params.hairShift;
    surface.nonPhysical = params.nonPhysical;
    surface.keyLightNormalization = params.keyLightNormalization;
    surface.receiveShadow = params.receiveShadow;
    surface.selfShadow = params.selfShadow;
    surface.rampMode = params.rampMode;
    surface.rampSteps = params.rampSteps;
    return surface;
}
