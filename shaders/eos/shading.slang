#pragma once

#include "eos/view.slang"

// User-programmable lighting loop. A material supplies a Surface type and the
// model implements the three stages. M1 ships Unlit and a minimal PBCel.
interface IShadingModel {
    associatedtype Surface;

    float3 directLight(Surface surface);
    float3 indirect(Surface surface);
    float3 finish(Surface surface, float3 accum);
};

struct SurfaceData {
    float3 normal;
    float3 baseColor;
    float2 uv;
};

struct Unlit : IShadingModel {
    typealias Surface = SurfaceData;

    float3 directLight(SurfaceData surface) {
        return surface.baseColor;
    }

    float3 indirect(SurfaceData) {
        return float3(0.0);
    }

    float3 finish(SurfaceData, float3 accum) {
        return accum;
    }
};

struct PBCel : IShadingModel {
    typealias Surface = SurfaceData;

    float3 directLight(SurfaceData surface) {
        float3 n = normalize(surface.normal);
        float3 l = normalize(view.lightDirIntensity.xyz);
        float ndl = saturate(dot(n, l));

        // Three-band ramp on the geometric term. The light itself stays
        // physical: albedo / pi * illuminance * ramp.
        float ramp = floor(ndl * 3.0 + 0.5) / 3.0;
        return surface.baseColor * (ramp * view.lightDirIntensity.w / 3.141592653589793);
    }

    float3 indirect(SurfaceData surface) {
        // Small stylized fill so unlit faces keep their albedo readable.
        return surface.baseColor * 0.08;
    }

    float3 finish(SurfaceData, float3 accum) {
        return accum;
    }
};

float3 shade<T : IShadingModel>(T model, T.Surface surface) {
    return model.finish(surface, model.directLight(surface) + model.indirect(surface));
}
