#pragma once

#include "eos/shading.slang"

// PBCel lives in its own header so the ramp bindings only exist in materials
// that actually use the toon ramp. MToon owns bindings 9/10 for rim multiply.
[[vk::binding(9, 2)]] [eosTexture("ramp:linear")] Texture2D<float4> rampTex;
[[vk::binding(10, 2)]] SamplerState rampSampler;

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

    float3 receivedLighting(SurfaceData surface, LightSample light, AmbientSample ambient) {
        const float biased = saturate(light.ndl * light.shadow + surface.shadingShift);
        const float stepped = sampleToonRamp(biased, surface.rampMode, surface.rampSteps);
        const float ramp = lerp(biased, stepped, saturate(surface.toony));
        const bool normalized =
            surface.nonPhysical > 0.5 || surface.keyLightNormalization > 0.5;
        const float3 lightFactor = normalized
            ? light.color
            : light.color * (light.illuminance * light.attenuation / 3.141592653589793) *
                  view.cameraPosExposure.w;
        float3 indirect = float3(0.0);
        if (surface.nonPhysical <= 0.5) {
            indirect = surface.keyLightNormalization > 0.5
                ? ambient.irradiance / max(ambient.illuminance, 1.0e-6)
                : ambient.irradiance * view.cameraPosExposure.w / 3.141592653589793;
        }
        return ramp * lightFactor + indirect;
    }

    float3 finish(SurfaceData surface, float3 accum, float3 lighting) {
        const float3 N = normalize(surface.normal);
        const float3 V = normalize(surface.viewDir);
        const float fresnel = pow(1.0 - saturate(dot(N, V)), max(surface.rimFresnelPower, 0.001));
        const float rim = smoothstep(surface.rimThreshold, 1.0, fresnel) * surface.rimIntensity +
                          surface.rimLift * fresnel;
        // Emissive and matcap are unlit artist inputs; the output transform
        // still applies, but exposure does not.
        return accum + surface.emissive + surface.matcapColor * surface.matcapIntensity +
               surface.rimColor * rim * lighting;
    }
};
