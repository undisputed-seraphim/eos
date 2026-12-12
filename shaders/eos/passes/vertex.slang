#pragma once

#include "eos/material_interface.slang"

// Shared vertex transform. Skinning and morph deformation hook in here so every
// pass uses the same deformed position and normal.
StandardVaryings transformVertex(
    float3 position,
    float3 normal,
    float4 tangent,
    float2 uv0,
    float2 uv1,
    uint instance) {
    ObjectData object = objects[instance];
    StandardVaryings out;
    const float4 world = mul(object.model, float4(position, 1.0));
    out.position = mul(pass.passViewProj, world);
    out.worldPosition = world.xyz;
    out.normal = normalize(mul(object.normalMatrix, float4(normal, 0.0)).xyz);
    out.tangent = tangent;
    out.uv0 = uv0;
    out.uv1 = uv1;
    out.spare0 = float4(0.0, 0.0, 0.0, 0.0);
    out.spare1 = float4(0.0, 0.0, 0.0, 0.0);
    return out;
}
