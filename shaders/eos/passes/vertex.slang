#pragma once

#include "eos/material_interface.slang"

#if EOS_SKINNING
[[vk::binding(1, 3)]] StructuredBuffer<float4x4> jointMatrices;

// Skinning inputs are compiled only into skinning variants. A static variant
// must not require stream 2, so the entry-point parameter list is assembled
// from these macros instead of always declaring JOINTS/WEIGHTS.
#define EOS_SKIN_INPUTS [[vk::location(6)]] uint4 joints : JOINTS, [[vk::location(7)]] float4 weights : WEIGHTS,
#define EOS_DEFORM(position, normal, tangent, outlineNormal, uv0, uv1, vertexIndex, instance)                         \
    deformVertex(position, normal, tangent, outlineNormal, uv0, uv1, vertexIndex, instance, joints, weights)
#define EOS_TRANSFORM(position, normal, tangent, uv0, uv1, vertexIndex, instance)                                     \
    transformVertex(position, normal, tangent, uv0, uv1, vertexIndex, instance, joints, weights)
#else
#define EOS_SKIN_INPUTS
#define EOS_DEFORM(position, normal, tangent, outlineNormal, uv0, uv1, vertexIndex, instance)                         \
    deformVertex(position, normal, tangent, outlineNormal, uv0, uv1, vertexIndex, instance)
#define EOS_TRANSFORM(position, normal, tangent, uv0, uv1, vertexIndex, instance)                                     \
    transformVertex(position, normal, tangent, uv0, uv1, vertexIndex, instance)
#endif

#if EOS_MORPH
// Morph deltas are target-major per mesh. The instance carries the delta base,
// weight base, vertex count and target count.
void applyMorphs(
    uint instance,
    uint vertexIndex,
    inout float3 position,
    inout float3 normal,
    inout float3 tangent) {
    const ObjectData object = objectForInstance(instance);
    for (uint target = 0; target < object.morphTargetCount; ++target) {
        const float weight = morphWeights[object.morphWeightOffset + target];
        if (weight == 0.0)
            continue;
        const MorphDelta delta =
            morphDeltas[object.morphOffset + target * object.morphVertexCount + vertexIndex];
        position += delta.position.xyz * weight;
        normal += delta.normal.xyz * weight;
        tangent += delta.tangent.xyz * weight;
    }
    const float normalLength = length(normal);
    if (normalLength > 1.0e-8)
        normal /= normalLength;
}
#endif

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
    uint vertexIndex,
    uint instance) {
#if EOS_MORPH
    applyMorphs(instance, vertexIndex, position, normal, tangent.xyz);
#endif
    DeformedVertex out;
    out.position = position;
    out.normal = normal;
    out.tangent = tangent;
    out.outlineNormal = outlineNormal;
    out.uv0 = uv0;
    out.uv1 = uv1;
    return out;
}

#if EOS_SKINNING
// A joint matrix already contains the inverse bind pose and puts the joint in
// scene space. The skinned model transform is therefore the identity; render
// items keep their transform for static meshes only.
DeformedVertex deformVertex(
    float3 position,
    float3 normal,
    float4 tangent,
    float3 outlineNormal,
    float2 uv0,
    float2 uv1,
    uint vertexIndex,
    uint instance,
    uint4 joints,
    float4 weights) {
#if EOS_MORPH
    applyMorphs(instance, vertexIndex, position, normal, tangent.xyz);
#endif
    const float weightSum = dot(weights, float4(1.0, 1.0, 1.0, 1.0));
    if (weightSum > 1.0e-8)
        weights /= weightSum;
    const uint offset = objectForInstance(instance).skinOffset;
    DeformedVertex out;
    if (offset == 0 || weightSum <= 1.0e-8) {
        // No usable palette: morphs already ran, so keep the bind pose rather
        // than reading another character's matrices.
        out.position = position;
        out.normal = normal;
        out.tangent = tangent;
        out.outlineNormal = outlineNormal;
        out.uv0 = uv0;
        out.uv1 = uv1;
        return out;
    }
    const float4x4 skin = jointMatrices[offset + joints.x] * weights.x +
                          jointMatrices[offset + joints.y] * weights.y +
                          jointMatrices[offset + joints.z] * weights.z +
                          jointMatrices[offset + joints.w] * weights.w;

    out.position = mul(skin, float4(position, 1.0)).xyz;
    out.normal = mul(skin, float4(normal, 0.0)).xyz;
    out.tangent = float4(mul(skin, float4(tangent.xyz, 0.0)).xyz, tangent.w);
    out.outlineNormal = mul(skin, float4(outlineNormal, 0.0)).xyz;
    out.uv0 = uv0;
    out.uv1 = uv1;
    return out;
}
#endif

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
    uint vertexIndex,
    uint instance) {
    const ProjectedVertex projected = projectVertex(
        deformVertex(position, normal, tangent, float3(0.0, 0.0, 0.0), uv0, uv1, vertexIndex, instance), instance);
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

#if EOS_SKINNING
StandardVaryings transformVertex(
    float3 position,
    float3 normal,
    float4 tangent,
    float2 uv0,
    float2 uv1,
    uint vertexIndex,
    uint instance,
    uint4 joints,
    float4 weights) {
    const ProjectedVertex projected = projectVertex(
        deformVertex(position, normal, tangent, float3(0.0, 0.0, 0.0), uv0, uv1, vertexIndex, instance, joints, weights),
        instance);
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
#endif
