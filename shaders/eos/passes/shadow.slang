#pragma once

#include "eos/passes/vertex.slang"

struct ShadowVSOut {
    float4 position : SV_Position;
    float2 uv : UV;
};

#ifndef EOS_MATC_PROBE
[shader("vertex")] ShadowVSOut vsShadow<T : IMaterial>(
    [[vk::location(0)]] float3 position : POSITION,
    [[vk::location(3)]] float2 uv0 : TEXCOORD0,
    EOS_SKIN_INPUTS
    uint vertexIndex : SV_VertexID,
    uint instance : SV_InstanceID) {
    const DeformedVertex deformed = EOS_DEFORM(
        position, float3(0.0, 1.0, 0.0), float4(0.0, 0.0, 0.0, 1.0), float3(0.0, 0.0, 0.0), uv0, float2(0.0, 0.0), vertexIndex, instance);
    const ProjectedVertex projected = projectVertex(deformed, instance);
    ShadowVSOut out;
    out.position = projected.position;
    out.uv = projected.uv0;
    return out;
}

[shader("fragment")] void fsShadow<T : IMaterial>(ShadowVSOut input) {
    if (T.alpha(input.uv) < T.alphaCutoff())
        discard;
}
#endif
