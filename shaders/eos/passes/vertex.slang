#pragma once

#include "eos/material_interface.slang"

// Object-space vertex data after skinning and morphs. Every pass calls
// deformVertex() before projecting so prepass, shadow and outline cannot drift
// from the forward pass.
struct DeformedVertex {
    float3 position;
    float3 normal;
    float4 tangent;
    float3 outlineNormal;
    float2 uv0;
    float2 uv1;
};

DeformedVertex deformVertex(
    float3 position,
    float3 normal,
    float4 tangent,
    float3 outlineNormal,
    float2 uv0,
    float2 uv1,
    uint instance) {
    DeformedVertex out;
    out.position = position;
    out.normal = normal;
    out.tangent = tangent;
    out.outlineNormal = outlineNormal;
    out.uv0 = uv0;
    out.uv1 = uv1;
    return out;
}

// Projection result without varyings attributes. Prepass and shadow consume
// this directly; only actual entry-point outputs use StandardVaryings.
struct ProjectedVertex {
    float4 position;
    float3 worldPosition;
    float3 normal;
    float4 tangent;
    float2 uv0;
    float2 uv1;
};

ProjectedVertex projectVertex(DeformedVertex deformed, uint instance) {
    ObjectData object = objects[instance];
    const float4 world = mul(object.model, float4(deformed.position, 1.0));
    ProjectedVertex out;
    out.position = mul(pass.passViewProj, world);
    out.worldPosition = world.xyz;
    out.normal = normalize(mul(object.normalMatrix, float4(deformed.normal, 0.0)).xyz);
    out.tangent = deformed.tangent;
    out.uv0 = deformed.uv0;
    out.uv1 = deformed.uv1;
    return out;
}

StandardVaryings transformVertex(
    float3 position,
    float3 normal,
    float4 tangent,
    float2 uv0,
    float2 uv1,
    uint instance) {
    const ProjectedVertex projected = projectVertex(
        deformVertex(position, normal, tangent, float3(0.0, 0.0, 0.0), uv0, uv1, instance), instance);
    StandardVaryings out;
    out.position = projected.position;
    out.worldPosition = projected.worldPosition;
    out.normal = projected.normal;
    out.tangent = projected.tangent;
    out.uv0 = projected.uv0;
    out.uv1 = projected.uv1;
    out.spare0 = float4(0.0, 0.0, 0.0, 0.0);
    out.spare1 = float4(0.0, 0.0, 0.0, 0.0);
    return out;
}
