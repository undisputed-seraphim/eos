#pragma once

#include "eos/passes/vertex.slang"

struct PrepassVSOut {
    float4 position : SV_Position;
    float3 normal : NORMAL;
    float2 uv : UV;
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
    [[vk::location(2)]] float4 tangent : TANGENT,
    [[vk::location(3)]] float2 uv0 : TEXCOORD0,
    [[vk::location(4)]] float2 uv1 : TEXCOORD1,
    uint instance : SV_InstanceID) {
    ObjectData object = objects[instance];
    const float4 world = mul(object.model, float4(position, 1.0));
    const float3 worldNormal = normalize(mul(object.normalMatrix, float4(normal, 0.0)).xyz);
    PrepassVSOut out;
    out.position = mul(pass.passViewProj, world);
    // View-space normals keep the prepass normal target independent of the
    // camera's world position.
    out.normal = normalize(mul(view.view, float4(worldNormal, 0.0)).xyz);
    out.uv = uv0;
    out.id = object.edgeGroup;
    return out;
}

[shader("fragment")] PrepassPSOut fsPrepass<T : IMaterial>(
    PrepassVSOut input,
    bool isFrontFace : SV_IsFrontFace) {
    PrepassPSOut out;
    if (T.alpha(input.uv) < T.alphaCutoff()) {
        discard;
    }
    const float3 normal = input.normal * (isFrontFace ? 1.0 : -1.0);
    out.normal = float4(normal * 0.5 + 0.5, 1.0);
    out.id = input.id;
    return out;
}
#endif
