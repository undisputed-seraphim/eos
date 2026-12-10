#pragma once

#include "eos/view.slang"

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
};

// User-programmable lighting loop. A material supplies a Surface type and the
// model implements the three stages. The current runtime ships Unlit and a
// minimal PBCel.
interface IShadingModel {
    associatedtype Surface;

    float3 directLight(Surface surface, LightSample light);
    float3 indirect(Surface surface, AmbientSample ambient);
    float3 finish(Surface surface, float3 accum);
};

struct SurfaceData {
    float3 normal;
    float3 baseColor;
    float2 uv;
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
        // Three-band ramp on the geometric term. The shadow mask is a ramp
        // input, not a post-ramp multiplier: a shadowed region selects the
        // shade band instead of darkening the lit colour. The light itself
        // stays physical: albedo / pi * illuminance * ramp, pre-exposed before
        // the fp16 store so bright scenes keep headroom.
        float ramp = floor(light.ndl * light.shadow * 3.0 + 0.5) / 3.0;
        float3 radiance = surface.baseColor * light.color *
                          (ramp * light.illuminance * light.attenuation / 3.141592653589793);
        return radiance * view.cameraPosExposure.w;
    }

    float3 indirect(SurfaceData surface, AmbientSample ambient) {
        // Physical ambient irradiance, pre-exposed like the direct term.
        return surface.baseColor * ambient.irradiance * view.cameraPosExposure.w / 3.141592653589793;
    }

    float3 finish(SurfaceData, float3 accum) {
        return accum;
    }
};

float3 shade<T : IShadingModel>(T model, T.Surface surface, float3 normal) {
    LightSample light;
    light.direction = normalize(view.lightDirIntensity.xyz);
    light.color = view.lightColor.rgb;
    light.ndl = saturate(dot(normalize(normal), light.direction));
    light.illuminance = view.lightDirIntensity.w;
    light.shadow = 1.0;
    light.attenuation = 1.0;

    AmbientSample ambient;
    ambient.irradiance = view.ambient.rgb;

    return model.finish(surface, model.directLight(surface, light) + model.indirect(surface, ambient));
}
