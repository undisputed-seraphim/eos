// Engine-owned pre-deform compute pass. One thread per (instance, vertex)
// produces the instance's position, normal/tangent and optional outline-normal
// arena streams. A companion bounds pass reduces each instance's deformed
// position AABB without float atomics.
//
// EOS_SKINNING and EOS_MORPH select the compute-pipeline variant; they are no
// longer draw-pipeline variants.

struct DeformSourceVertex {
    float4 position;
    float4 normal;
    float4 tangent;
    float4 outlineNormal;
    uint4 joints;
    float4 weights;
};

struct MorphTargetRun {
    uint deltaStart;
    uint deltaCount;
};

struct SparseMorphDelta {
    uint vertex;
    uint positionXY;
    uint positionZ;
    uint normalXY;
    uint normalZ;
    uint tangentXY;
    uint tangentZ;
    uint pad;
};

struct DeformInstance {
    uint sourceBase;
    uint positionBase;
    uint normalBase;
    uint outlineBase;
    uint vertexCount;
    uint paletteBase;
    uint activeMorphOffset;
    uint activeMorphCount;
    uint flags;
    uint pad0;
    uint pad1;
    uint pad2;
};

struct ActiveMorphTarget {
    uint runIndex;
    float weight;
    uint pad0;
    uint pad1;
};

struct DeformDispatchParams {
    uint instanceOffset;
    uint pad0;
    uint pad1;
    uint pad2;
};

[[vk::binding(0, 0)]] StructuredBuffer<DeformSourceVertex> sourceVertices;
[[vk::binding(1, 0)]] StructuredBuffer<MorphTargetRun> targetRuns;
[[vk::binding(2, 0)]] StructuredBuffer<SparseMorphDelta> sparseDeltas;
[[vk::binding(3, 0)]] StructuredBuffer<DeformInstance> deformInstances;
[[vk::binding(4, 0)]] StructuredBuffer<ActiveMorphTarget> activeMorphs;
[[vk::binding(5, 0)]] StructuredBuffer<float4x4> jointMatrices;
[[vk::binding(6, 0)]] RWStructuredBuffer<float> arena;
[[vk::binding(7, 0)]] RWStructuredBuffer<uint> bounds;
[[vk::binding(8, 0)]] ConstantBuffer<DeformDispatchParams> dispatch;

groupshared float sharedMin[192];
groupshared float sharedMax[192];

float halfBitsToFloat(uint bits) {
    const uint sign = (bits & 0x8000u) << 16u;
    const uint exponent = (bits >> 10u) & 0x1Fu;
    const uint mantissa = bits & 0x3FFu;
    uint result = sign;
    if (exponent == 0u) {
        if (mantissa != 0u) {
            uint normalized = mantissa;
            uint shift = 0u;
            while ((normalized & 0x400u) == 0u) {
                normalized <<= 1u;
                ++shift;
            }
            normalized &= 0x3FFu;
            const uint floatExponent = 127u - 15u - shift + 1u;
            result |= (floatExponent << 23u) | (normalized << 13u);
        }
    } else if (exponent == 0x1Fu) {
        result |= 0x7F800000u | (mantissa << 13u);
    } else {
        const uint floatExponent = exponent - 15u + 127u;
        result |= (floatExponent << 23u) | (mantissa << 13u);
    }
    return asfloat(result);
}

float3 unpackHalf3(uint xy, uint z) {
    return float3(
        halfBitsToFloat(xy & 0xFFFFu),
        halfBitsToFloat((xy >> 16u) & 0xFFFFu),
        halfBitsToFloat(z & 0xFFFFu));
}

bool findSparseDelta(uint runIndex, uint vertex, out SparseMorphDelta delta) {
    const MorphTargetRun run = targetRuns[runIndex];
    uint begin = run.deltaStart;
    uint end = run.deltaStart + run.deltaCount;
    while (begin < end) {
        const uint middle = (begin + end) >> 1u;
        const SparseMorphDelta candidate = sparseDeltas[middle];
        if (candidate.vertex == vertex) {
            delta = candidate;
            return true;
        }
        if (candidate.vertex < vertex)
            begin = middle + 1u;
        else
            end = middle;
    }
    delta = sparseDeltas[0];
    return false;
}

uint orderedFloat(float value) {
    const uint bits = asuint(value);
    const uint mask = ((bits & 0x80000000u) != 0u) ? 0xFFFFFFFFu : 0x80000000u;
    return bits ^ mask;
}

[shader("compute")]
[numthreads(64, 1, 1)]
void csDeform(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID) {
    const uint instanceIndex = dispatch.instanceOffset + groupId.y;
    const DeformInstance instance = deformInstances[instanceIndex];
    const uint vertex = groupId.x * 64u + threadId.x;
    if (vertex >= instance.vertexCount)
        return;

    const DeformSourceVertex source = sourceVertices[instance.sourceBase + vertex];
    float3 position = source.position.xyz;
    float3 normal = source.normal.xyz;
    float4 tangent = source.tangent;
    float3 outlineNormal = source.outlineNormal.xyz;

#if EOS_MORPH
    for (uint active = 0u; active < instance.activeMorphCount; ++active) {
        const ActiveMorphTarget target = activeMorphs[instance.activeMorphOffset + active];
        SparseMorphDelta delta;
        if (findSparseDelta(target.runIndex, vertex, delta)) {
            const float weight = target.weight;
            position += unpackHalf3(delta.positionXY, delta.positionZ) * weight;
            normal += unpackHalf3(delta.normalXY, delta.normalZ) * weight;
            tangent.xyz += unpackHalf3(delta.tangentXY, delta.tangentZ) * weight;
        }
    }
    const float normalLength = length(normal);
    if (normalLength > 1.0e-8)
        normal /= normalLength;
#endif

#if EOS_SKINNING
    const float weightSum = source.weights.x + source.weights.y + source.weights.z + source.weights.w;
    if (instance.paletteBase != 0u && weightSum > 1.0e-8) {
        const float4 weights = source.weights / weightSum;
        const uint palette = instance.paletteBase;
        const float4x4 skin =
            jointMatrices[palette + source.joints.x] * weights.x +
            jointMatrices[palette + source.joints.y] * weights.y +
            jointMatrices[palette + source.joints.z] * weights.z +
            jointMatrices[palette + source.joints.w] * weights.w;
        position = mul(skin, float4(position, 1.0)).xyz;
        normal = mul(skin, float4(normal, 0.0)).xyz;
        tangent = float4(mul(skin, float4(tangent.xyz, 0.0)).xyz, tangent.w);
        outlineNormal = mul(skin, float4(outlineNormal, 0.0)).xyz;
    }
#endif

    const uint positionIndex = instance.positionBase + vertex * 3u;
    arena[positionIndex + 0u] = position.x;
    arena[positionIndex + 1u] = position.y;
    arena[positionIndex + 2u] = position.z;

    const uint normalIndex = instance.normalBase + vertex * 7u;
    arena[normalIndex + 0u] = normal.x;
    arena[normalIndex + 1u] = normal.y;
    arena[normalIndex + 2u] = normal.z;
    arena[normalIndex + 3u] = tangent.x;
    arena[normalIndex + 4u] = tangent.y;
    arena[normalIndex + 5u] = tangent.z;
    arena[normalIndex + 6u] = tangent.w;

    if ((instance.flags & 4u) != 0u) {
        const uint outlineIndex = instance.outlineBase + vertex * 3u;
        arena[outlineIndex + 0u] = outlineNormal.x;
        arena[outlineIndex + 1u] = outlineNormal.y;
        arena[outlineIndex + 2u] = outlineNormal.z;
    }
}

[shader("compute")]
[numthreads(64, 1, 1)]
void csBounds(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID) {
    const uint instanceIndex = groupId.x;
    const DeformInstance instance = deformInstances[instanceIndex];
    float3 minimum = float3(1.0e30, 1.0e30, 1.0e30);
    float3 maximum = float3(-1.0e30, -1.0e30, -1.0e30);
    for (uint vertex = threadId.x; vertex < instance.vertexCount; vertex += 64u) {
        const uint positionIndex = instance.positionBase + vertex * 3u;
        const float3 position = float3(
            arena[positionIndex + 0u],
            arena[positionIndex + 1u],
            arena[positionIndex + 2u]);
        minimum = min(minimum, position);
        maximum = max(maximum, position);
    }
    const uint lane = threadId.x;
    sharedMin[lane * 3u + 0u] = minimum.x;
    sharedMin[lane * 3u + 1u] = minimum.y;
    sharedMin[lane * 3u + 2u] = minimum.z;
    sharedMax[lane * 3u + 0u] = maximum.x;
    sharedMax[lane * 3u + 1u] = maximum.y;
    sharedMax[lane * 3u + 2u] = maximum.z;
    GroupMemoryBarrierWithGroupSync();
    if (lane == 0u) {
        float3 reducedMin = minimum;
        float3 reducedMax = maximum;
        for (uint other = 1u; other < 64u; ++other) {
            reducedMin = min(
                reducedMin,
                float3(sharedMin[other * 3u + 0u], sharedMin[other * 3u + 1u], sharedMin[other * 3u + 2u]));
            reducedMax = max(
                reducedMax,
                float3(sharedMax[other * 3u + 0u], sharedMax[other * 3u + 1u], sharedMax[other * 3u + 2u]));
        }
        const uint base = instanceIndex * 6u;
        bounds[base + 0u] = orderedFloat(reducedMin.x);
        bounds[base + 1u] = orderedFloat(reducedMin.y);
        bounds[base + 2u] = orderedFloat(reducedMin.z);
        bounds[base + 3u] = orderedFloat(reducedMax.x);
        bounds[base + 4u] = orderedFloat(reducedMax.y);
        bounds[base + 5u] = orderedFloat(reducedMax.z);
    }
}
