#pragma once

#include "eos/material_interface.slang"

// Object-space vertex data. Deformation (skinning and sparse morphs) already
// ran in the pre-deform compute pass and arrives through the vertex streams;
// every pass therefore shares one projection path.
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
    float2 uv1) {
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
    ObjectData object = objectForInstance(instance);
    const float4 world = mul(object.model, float4(deformed.position, 1.0));
    ProjectedVertex out;
    out.position = mul(pass.passViewProj, world);
    out.worldPosition = world.xyz;
    out.normal = normalize(mul(object.normalMatrix, float4(deformed.normal, 0.0)).xyz);
    out.tangent = float4(mul(object.model, float4(deformed.tangent.xyz, 0.0)).xyz, deformed.tangent.w);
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
    const ProjectedVertex projected =
        projectVertex(deformVertex(position, normal, tangent, float3(0.0, 0.0, 0.0), uv0, uv1), instance);
    StandardVaryings out;
    out.position = projected.position;
    out.worldPosition = projected.worldPosition;
    out.normal = projected.normal;
    out.tangent = projected.tangent;
    out.uv0 = projected.uv0;
    out.uv1 = projected.uv1;
    out.spare0 = float4(0.0, 0.0, 0.0, 0.0);
    out.spare1 = float4(0.0, 0.0, 0.0, 0.0);
    out.characterIndex = objectForInstance(instance).characterIndex;
    return out;
}
