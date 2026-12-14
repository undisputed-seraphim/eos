#pragma once

#include "eos/attributes.slang"
#include "eos/common.slang"
#include "eos/view.slang"

// Group 0 shadow resources. The engine owns both; materials only sample them.
[[vk::binding(1, 0)]] [eosDepthTexture] DepthTexture2DArray shadowTex;
[[vk::binding(2, 0)]] SamplerComparisonState shadowSampler;

// Inputs supplied to a shading model for one light. The shadow mask is separate
// from the light so a toon ramp can use it as an input rather than a multiplier.
struct LightSample {
    float3 direction;
    float3 color;
    float ndl;
    float illuminance;
    float shadow;
    float attenuation;
};

struct AmbientSample {
    float3 irradiance;
    float illuminance;
};

// Everything a toon shading model needs. The material source samples textures
// and fills this in; the shading model only uses plain values so it can be
// shared by the default PBCel material and the MToon preset.
struct SurfaceData {
    float3 normal;
    float3 geometricNormal;
    float3 baseColor;
    float3 shadeColor;
    float2 uv;
    float3 worldPosition;
    float3 viewDir;
    float3 tangent;
    float3 bitangent;
    float shadingShift;
    float toony;
    float3 specularColor;
    float specularIntensity;
    float specularThreshold;
    float specularShininess;
    float3 rimColor;
    float rimIntensity;
    float rimFresnelPower;
    float rimLift;
    float rimThreshold;
    float3 matcapColor;
    float matcapIntensity;
    float3 emissive;
    float occlusion;
    float3 hairColor;
    float hairIntensity;
    float hairShift;
    float nonPhysical;
    float keyLightNormalization;
    float receiveShadow;
    float selfShadow;
    float rampMode;
    float rampSteps;
};

// Samples the CSM array for a lit mask. The comparison sampler returns 1 when
// the stored reverse-Z depth is below the receiver reference, which is exactly
// "nothing occludes this fragment".
float sampleShadow(float3 worldPosition, float3 geometricNormal, float receiveShadow) {
    if (receiveShadow < 0.5 || view.shadowParams.z < 0.5)
        return 1.0;

    const float viewDepth = -mul(view.view, float4(worldPosition, 1.0)).z;
    if (viewDepth > view.cascadeSplits.w)
        return 1.0;

    int cascade = 0;
    [unroll]
    for (int index = 0; index < 4; ++index) {
        if (viewDepth <= view.cascadeSplits[index]) {
            cascade = index;
            break;
        }
    }

    // Normal-offset bias uses the geometric normal so detail normal maps do not
    // make the offset swim. Both the offset and the depth bias widen at grazing
    // light angles, where the receiver's depth slope in the shadow map is
    // largest.
    const float receiverNdl = saturate(dot(geometricNormal, normalize(view.lightDirIntensity.xyz)));
    const float normalScale = 1.0 + (1.0 - receiverNdl);
    const float slopeScale = 1.0 + 2.0 * (1.0 - receiverNdl);
    const float3 offsetPosition =
        worldPosition + geometricNormal * (view.shadowParams.y * view.cascadeTexelSize[cascade] * normalScale);
    const float4 clip = mul(view.shadowMatrices[cascade], float4(offsetPosition, 1.0));
    if (clip.w <= 0.0)
        return 1.0;

    const float3 ndc = clip.xyz / clip.w;
    const float2 uv = ndc.xy * float2(0.5, -0.5) + 0.5;
    if (any(uv < 0.0) || any(uv > 1.0) || ndc.z < 0.0 || ndc.z > 1.0)
        return 1.0;

    const float reference = ndc.z + view.shadowParams.x * slopeScale * view.cascadeTexelSize[cascade] *
                                       view.cascadeDepthScale[cascade];
    const float texel = view.shadowParams.w;
    float lit = 0.0;
    [unroll]
    for (int y = -1; y <= 1; ++y) {
        [unroll]
        for (int x = -1; x <= 1; ++x) {
            lit += shadowTex.SampleCmpLevelZero(
                shadowSampler, float3(uv + float2(x, y) * texel, cascade), reference);
        }
    }
    lit = saturate(lit / 9.0);
    // Fade the mask out at the far cascade distance to avoid a hard cutoff.
    const float lastSplit = view.cascadeSplits.w;
    const float fade = smoothstep(lastSplit * 0.9, lastSplit, viewDepth);
    return lerp(lit, 1.0, fade);
}

// User-programmable lighting loop. A material supplies a Surface type and the
// model implements the three stages. The current runtime ships Unlit and a
// minimal PBCel.
interface IShadingModel {
    associatedtype Surface;

    float3 directLight(Surface surface, LightSample light);
    float3 indirect(Surface surface, AmbientSample ambient);
    // Received lighting before albedo: direct shading plus indirect GI.
    float3 receivedLighting(Surface surface, LightSample light, AmbientSample ambient);
    float3 finish(Surface surface, float3 accum, float3 lighting);
};

struct Unlit : IShadingModel {
    typealias Surface = SurfaceData;

    // Unlit is display-referred: the value reaches the output transform without
    // an exposure multiply, so it does not turn black at photographic EV100.
    float3 directLight(SurfaceData surface, LightSample) {
        return surface.baseColor;
    }

    float3 indirect(SurfaceData, AmbientSample) {
        return float3(0.0);
    }

    float3 receivedLighting(SurfaceData, LightSample, AmbientSample) {
        return float3(1.0);
    }

    float3 finish(SurfaceData, float3 accum, float3) {
        return accum;
    }
};


float3 shade<T : IShadingModel>(
    T model,
    T.Surface surface,
    float3 normal,
    float3 worldPosition,
    float3 geometricNormal,
    float receiveShadow,
    float4 lightDirIntensity,
    float4 lightColor) {
    const float shadow = sampleShadow(worldPosition, geometricNormal, receiveShadow);
    LightSample light;
    light.direction = normalize(lightDirIntensity.xyz);
    light.color = lightColor.rgb;
    light.ndl = saturate(dot(normalize(normal), light.direction));
    light.illuminance = lightDirIntensity.w;
    light.shadow = shadow;
    light.attenuation = 1.0;

    AmbientSample ambient;
    ambient.irradiance = view.ambient.rgb;
    ambient.illuminance = view.lightDirIntensity.w;

    const float3 direct = model.directLight(surface, light);
    const float3 indirect = model.indirect(surface, ambient);
    const float3 lighting = model.receivedLighting(surface, light, ambient);
    return model.finish(surface, direct + indirect, lighting);
}
