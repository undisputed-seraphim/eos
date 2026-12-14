#pragma once

#include "eos/shading.slang"

// MToon 1.0 surface. The material source fills in texture-modulated values;
// the model implements the spec equations without knowledge of bindings.
struct MToonSurface {
    float3 normal;
    float3 geometricNormal;
    float3 baseColor;
    float3 shadeColor;
    float3 viewDir;
    float3 worldPosition;
    float3 rimColor;
    float rimFresnelPower;
    float rimLift;
    float rimLightingMix;
    float3 matcapColor;
    float matcapIntensity;
    float3 emissive;
    float shadingShift;
    float shadingToony;
    float giEqualization;
    float occlusion;
    float nonPhysical;
    float keyLightNormalization;
    float receiveShadow;
    float selfShadow;
    float outlineWidth;
    float4 lightDirIntensity;
    float4 lightColor;
};

float mtoonLinearStep(float a, float b, float t) {
    const float denominator = b - a;
    if (abs(denominator) < 1.0e-5)
        return step(a, t);
    return saturate((t - a) / denominator);
}

struct MToon : IShadingModel {
    typealias Surface = MToonSurface;

    float4 lightDirectionIntensity(MToonSurface surface) { return surface.lightDirIntensity; }
    float4 lightColor(MToonSurface surface) { return surface.lightColor; }

    float3 directLight(MToonSurface surface, LightSample light) {
        const float3 N = normalize(surface.normal);
        const float3 L = normalize(light.direction);
        const float3 V = normalize(surface.viewDir);

        // MToon keeps signed N.L and applies the shift before the width
        // operator. The shadow mask multiplies the width result, matching
        // three-vrm's getShading(), so a cast shadow reaches the full shade
        // colour at every toony value.
        const float ndl = dot(N, L);
        const float toony = saturate(surface.shadingToony);
        const float shifted = ndl + surface.shadingShift;
        const float shading = mtoonLinearStep(-1.0 + toony, 1.0 - toony, shifted) * light.shadow;
        const float3 toon = lerp(surface.shadeColor, surface.baseColor, shading);

        const bool nonPhysical = surface.nonPhysical > 0.5;
        const bool normalized = nonPhysical || surface.keyLightNormalization > 0.5;
        const float3 lightFactor = normalized
            ? light.color
            : light.color * (light.illuminance * light.attenuation / 3.141592653589793) *
                  view.cameraPosExposure.w;

        return toon * lightFactor;
    }

    float3 indirect(MToonSurface surface, AmbientSample ambient) {
        if (surface.nonPhysical > 0.5)
            return float3(0.0);
        if (surface.keyLightNormalization > 0.5) {
            const float3 irradiance = ambient.irradiance / max(ambient.illuminance, 1.0e-6);
            return surface.baseColor * irradiance * surface.occlusion;
        }
        // giEqualization has no visible effect while the engine ambient is a
        // constant; it stays in the parameter block for the M2.8 harness.
        return surface.baseColor * ambient.irradiance * view.cameraPosExposure.w /
               3.141592653589793 * surface.occlusion;
    }

    float3 finish(MToonSurface surface, float3 accum) {
        const bool normalized = surface.nonPhysical > 0.5 || surface.keyLightNormalization > 0.5;
        const float3 lightFactor = normalized
            ? surface.lightColor.rgb
            : surface.lightColor.rgb * (surface.lightDirIntensity.w / 3.141592653589793) *
                  view.cameraPosExposure.w;
        const float3 N = normalize(surface.normal);
        const float3 V = normalize(surface.viewDir);
        const float ndv = saturate(dot(N, V));
        const float parametricRim =
            pow(saturate(1.0 - ndv + surface.rimLift), max(surface.rimFresnelPower, 1.0e-3));
        // The rim multiply texture is already folded into rimColor by the
        // material surface. Matcap stays outside the rim lighting mix.
        const float3 rim = surface.rimColor * parametricRim;
        const float3 rimMix = lerp(float3(1.0), lightFactor, saturate(surface.rimLightingMix));
        return accum + surface.emissive + surface.matcapColor * surface.matcapIntensity + rim * rimMix;
    }
};
