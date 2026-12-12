#pragma once

#include "eos/passes/vertex.slang"

struct ShadowVSOut {
    float4 position : SV_Position;
    float2 uv : UV;
};

#ifndef EOS_MATC_PROBE
[shader("vertex")] ShadowVSOut vsShadow<T : IMaterial>(
    [[vk::location(0)]] float3 position : POSITION,
    [[vk::location(1)]] float3 normal : NORMAL,
    [[vk::location(2)]] float4 tangent : TANGENT,
    [[vk::location(3)]] float2 uv0 : TEXCOORD0,
    [[vk::location(4)]] float2 uv1 : TEXCOORD1,
    uint instance : SV_InstanceID) {
    ObjectData object = objects[instance];
    ShadowVSOut out;
    out.position = mul(pass.passViewProj, mul(object.model, float4(position, 1.0)));
    out.uv = uv0;
    return out;
}

[shader("fragment")] void fsShadow<T : IMaterial>(ShadowVSOut input) {
    if (T.alpha(input.uv) < T.alphaCutoff())
        discard;
}
#endif
