#pragma once

#include "eos/attributes.slang"
#include "eos/common.slang"
#include "eos/view.slang"

// Material ramp gradient. The material source owns the rest of group 2; the
// ramp lives here because PBCel samples it while evaluating the key light.
[[vk::binding(9, 2)]] [eosTexture("ramp")] Texture2D<float4> rampTex;
[[vk::binding(10, 2)]] SamplerState rampSampler;

// Group 0 shadow resources. The engine owns both; materials only sample them.
[[vk::binding(1, 0)]] DepthTexture2DArray shadowTex;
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

// Gradient-map ramp with an analytic multi-band fallback. mode 0 uses the
// analytic bands; mode 1 samples the material ramp texture on x.
float sampleToonRamp(float value, float mode, float steps) {
    const float clamped = saturate(value);
    if (mode > 0.5) {
        // SampleLevel keeps the ramp lookup legal in a branch selected by a
        // parameter rather than uniform control flow.
        return saturate(rampTex.SampleLevel(rampSampler, float2(clamped, 0.5), 0.0).r);
    }
    const float count = max(floor(steps + 0.5), 1.0);
    if (count <= 1.0)
        return step(0.5, clamped);
    return min(floor(clamped * count), count - 1.0) / (count - 1.0);
}


// Samples the CSM array for a lit mask. The comparison sampler returns 1 when
// the stored reverse-Z depth is below the receiver reference, which is exactly
// "nothing occludes this fragment".
float sampleShadow(float3 worldPosition, float3 geometricNormal, float receiveShadow) {
    if (receiveShadow < 0.5)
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
    float3 finish(Surface surface, float3 accum);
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

    float3 finish(SurfaceData, float3 accum) {
        return accum;
    }
};

struct PBCel : IShadingModel {
    typealias Surface = SurfaceData;

    float3 directLight(SurfaceData surface, LightSample light) {
        // The toon ramp selects the shade colour. Shading shift biases the
        // geometric term and toony blends the stepped ramp back toward smooth
        // NdotL. The shadow mask feeds the ramp input rather than darkening the
        // result afterward, so a shadowed region selects the shade band. A
        // positive shift can intentionally lighten a shadowed band; that is an
        // artist control rather than a receiver-bias bug.
        const float illuminance = light.illuminance;
        const float biased = saturate(light.ndl * light.shadow + surface.shadingShift);
        const float stepped = sampleToonRamp(biased, surface.rampMode, surface.rampSteps);
        const float ramp = lerp(biased, stepped, saturate(surface.toony));

        const bool nonPhysical = surface.nonPhysical > 0.5;
        const bool normalized = nonPhysical || surface.keyLightNormalization > 0.5;
        const float3 lightFactor = normalized
            ? light.color
            : light.color * (illuminance * light.attenuation / 3.141592653589793) * view.cameraPosExposure.w;

        const float3 toon = lerp(surface.shadeColor, surface.baseColor, ramp);
        float3 accum = toon * lightFactor;

        const float3 N = normalize(surface.normal);
        const float3 V = normalize(surface.viewDir);
        const float3 L = normalize(light.direction);
        const float3 H = normalize(V + L);

        // Threshold specular: a hard toon highlight rather than a broad
        // physical lobe. Shininess controls the highlight size; threshold
        // controls how much of the lobe survives.
        const float ndh = saturate(dot(N, H));
        const float specular = pow(ndh, max(surface.specularShininess, 1.0));
        const float specularMask =
            smoothstep(surface.specularThreshold - 0.04, surface.specularThreshold + 0.04, specular) *
            surface.specularIntensity;
        accum += surface.specularColor * specularMask * lightFactor;

        // Elongated hair highlight along the tangent.
        if (surface.hairIntensity > 0.0) {
            const float3 tangent = normalize(surface.tangent);
            const float dotTH = dot(tangent, H);
            const float sinTH = sqrt(max(1.0 - dotTH * dotTH, 0.0));
            const float hair = pow(sinTH, max(surface.hairShift, 0.1)) * surface.hairIntensity;
            accum += surface.hairColor * hair * lightFactor;
        }

        // Fresnel rim with a threshold and optional lift.
        const float fresnel = pow(1.0 - saturate(dot(N, V)), max(surface.rimFresnelPower, 0.001));
        const float rim = smoothstep(surface.rimThreshold, 1.0, fresnel) * surface.rimIntensity +
                          surface.rimLift * fresnel;
        accum += surface.rimColor * rim * lightFactor;
        return accum;
    }

    float3 indirect(SurfaceData surface, AmbientSample ambient) {
        // Non-physical materials use the artist toon colours directly, with no
        // extra ambient term. A normalized key light normalizes ambient too, so
        // the renderable does not change when scene illuminance changes.
        if (surface.nonPhysical > 0.5)
            return float3(0.0);
        if (surface.keyLightNormalization > 0.5) {
            const float3 irradiance = ambient.irradiance / max(ambient.illuminance, 1.0e-6);
            return surface.baseColor * irradiance * surface.occlusion;
        }
        return surface.baseColor * ambient.irradiance * view.cameraPosExposure.w / 3.141592653589793 *
               surface.occlusion;
    }

    float3 finish(SurfaceData surface, float3 accum) {
        // Emissive and matcap are unlit artist inputs; the output transform
        // still applies, but exposure does not.
        return accum + surface.emissive + surface.matcapColor * surface.matcapIntensity;
    }
};

float3 shade<T : IShadingModel>(T model, T.Surface surface, float3 normal, float shadow) {
    LightSample light;
    light.direction = normalize(view.lightDirIntensity.xyz);
    light.color = view.lightColor.rgb;
    light.ndl = saturate(dot(normalize(normal), light.direction));
    light.illuminance = view.lightDirIntensity.w;
    light.shadow = shadow;
    light.attenuation = 1.0;

    AmbientSample ambient;
    ambient.irradiance = view.ambient.rgb;
    ambient.illuminance = view.lightDirIntensity.w;

    return model.finish(surface, model.directLight(surface, light) + model.indirect(surface, ambient));
}

float3 shade<T : IShadingModel>(T model, T.Surface surface, float3 normal) {
    return shade(model, surface, normal, 1.0);
}
