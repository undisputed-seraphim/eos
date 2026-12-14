#pragma once

#include "eos/passes/vertex.slang"

struct ShadowVSOut {
    float4 position : SV_Position;
    float2 uv : UV;
    float2 uv1 : UV1;
};

#ifndef EOS_MATC_PROBE
[shader("vertex")] ShadowVSOut vsShadow<T : IMaterial>(
    [[vk::location(0)]] float3 position : POSITION,
    [[vk::location(3)]] float2 uv0 : TEXCOORD0,
    [[vk::location(4)]] float2 uv1 : TEXCOORD1,
    EOS_SKIN_INPUTS
    uint vertexIndex : SV_VertexID,
    uint instance : SV_InstanceID) {
    const DeformedVertex deformed = EOS_DEFORM(
        position, float3(0.0, 1.0, 0.0), float4(0.0, 0.0, 0.0, 1.0), float3(0.0, 0.0, 0.0), uv0, uv1, vertexIndex, instance);
    const ProjectedVertex projected = projectVertex(deformed, instance);
    ShadowVSOut out;
    out.position = projected.position;
    out.uv = projected.uv0;
    out.uv1 = projected.uv1;
    return out;
}

[shader("fragment")] void fsShadow<T : IMaterial>(ShadowVSOut input) {
    if (T.alpha(input.uv, input.uv1) < T.alphaCutoff())
        discard;
}
#endif
