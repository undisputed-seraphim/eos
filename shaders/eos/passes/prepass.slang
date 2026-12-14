#pragma once

#include "eos/passes/vertex.slang"

struct PrepassVSOut {
    float4 position : SV_Position;
    float3 normal : NORMAL;
    float2 uv : UV;
    float2 uv1 : UV1;
    nointerpolation uint id : ID;
};

struct PrepassPSOut {
    float4 normal : SV_Target0;
    uint id : SV_Target1;
};

#ifndef EOS_MATC_PROBE
[shader("vertex")] PrepassVSOut vsPrepass<T : IMaterial>(
    [[vk::location(0)]] float3 position : POSITION,
    [[vk::location(1)]] float3 normal : NORMAL,
    [[vk::location(3)]] float2 uv0 : TEXCOORD0,
    [[vk::location(4)]] float2 uv1 : TEXCOORD1,
    EOS_SKIN_INPUTS
    uint vertexIndex : SV_VertexID,
    uint instance : SV_InstanceID) {
    const DeformedVertex deformed = EOS_DEFORM(
        position, normal, float4(0.0, 0.0, 0.0, 1.0), float3(0.0, 0.0, 0.0), uv0, uv1, vertexIndex, instance);
    const ProjectedVertex projected = projectVertex(deformed, instance);
    PrepassVSOut out;
    out.position = projected.position;
    // View-space normals keep the prepass normal target independent of the
    // camera's world position.
    out.normal = normalize(mul(view.view, float4(projected.normal, 0.0)).xyz);
    out.uv = projected.uv0;
    out.uv1 = projected.uv1;
    out.id = objectForInstance(instance).edgeGroup;
    return out;
}

[shader("fragment")] PrepassPSOut fsPrepass<T : IMaterial>(
    PrepassVSOut input,
    bool isFrontFace : SV_IsFrontFace) {
    PrepassPSOut out;
    if (T.alpha(input.uv, input.uv1) < T.alphaCutoff()) {
        discard;
    }
    const float3 normal = input.normal * (isFrontFace ? 1.0 : -1.0);
    out.normal = float4(normal * 0.5 + 0.5, 1.0);
    out.id = input.id;
    return out;
}
#endif
