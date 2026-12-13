#pragma once

#include "eos/attributes.slang"

// Screen-space edge post pass. It samples the non-MSAA prepass depth, normal
// and edge-group id targets, then blends a Sobel-style edge into the resolved
// HDR image. The edge group table lives in this pass' own bind group.
struct EdgeGroupParams {
    float4 color;
    // x: enabled, y: width in NDC units (same scale as screen outlines),
    // z: depth/normal threshold, w: unused.
    float4 settings;
};

struct EdgeParams {
    // x: width, y: height, z: 1/width, w: 1/height.
    float4 viewport;
    uint groupCount;
    uint3 pad;
};

[[vk::binding(0, 0)]] ConstantBuffer<EdgeParams> edgeParams;
[[vk::binding(1, 0)]] [eosDepthTexture] DepthTexture2D depthTex;
[[vk::binding(2, 0)]] Texture2D<float4> normalTex;
[[vk::binding(3, 0)]] Texture2D<uint> idTex;
// Growable group table; group 0 is reserved for "no edges".
[[vk::binding(4, 0)]] StructuredBuffer<EdgeGroupParams> edgeGroups;

struct VSOut {
    float4 position : SV_Position;
    float2 uv : UV;
};

[shader("vertex")]
VSOut vsMain(uint id : SV_VertexID) {
    float2 positions[3] = {
        float2(-1.0, -1.0),
        float2(3.0, -1.0),
        float2(-1.0, 3.0)
    };
    VSOut out;
    out.position = float4(positions[id], 0.0, 1.0);
    out.uv = positions[id] * float2(0.5, -0.5) + float2(0.5, 0.5);
    return out;
}

int2 clampPixel(int2 pixel) {
    const int width = int(edgeParams.viewport.x);
    const int height = int(edgeParams.viewport.y);
    return clamp(pixel, int2(0, 0), int2(width - 1, height - 1));
}

float depthAt(int2 pixel) {
    return depthTex.Load(int3(clampPixel(pixel), 0));
}

float3 normalAt(int2 pixel) {
    const float3 encoded = normalTex.Load(int3(clampPixel(pixel), 0)).xyz;
    return normalize(encoded * 2.0 - 1.0);
}

uint idAt(int2 pixel) {
    return idTex.Load(int3(clampPixel(pixel), 0));
}

float depthSobel(int2 center) {
    const float tl = depthAt(center + int2(-1, -1));
    const float tc = depthAt(center + int2(0, -1));
    const float tr = depthAt(center + int2(1, -1));
    const float ml = depthAt(center + int2(-1, 0));
    const float mr = depthAt(center + int2(1, 0));
    const float bl = depthAt(center + int2(-1, 1));
    const float bc = depthAt(center + int2(0, 1));
    const float br = depthAt(center + int2(1, 1));
    const float gx = -tl - 2.0 * ml - bl + tr + 2.0 * mr + br;
    const float gy = -tl - 2.0 * tc - tr + bl + 2.0 * bc + br;
    return sqrt(gx * gx + gy * gy) / max(abs(depthAt(center)), 1.0e-5);
}

float normalSobel(int2 center) {
    const float3 tl = normalAt(center + int2(-1, -1));
    const float3 tc = normalAt(center + int2(0, -1));
    const float3 tr = normalAt(center + int2(1, -1));
    const float3 ml = normalAt(center + int2(-1, 0));
    const float3 mr = normalAt(center + int2(1, 0));
    const float3 bl = normalAt(center + int2(-1, 1));
    const float3 bc = normalAt(center + int2(0, 1));
    const float3 br = normalAt(center + int2(1, 1));
    const float3 gx = -tl - 2.0 * ml - bl + tr + 2.0 * mr + br;
    const float3 gy = -tl - 2.0 * tc - tr + bl + 2.0 * bc + br;
    return sqrt(dot(gx, gx) + dot(gy, gy));
}

float edgeThreshold(uint group) {
    float threshold = 0.02;
    if (group > 0 && group <= edgeParams.groupCount)
        threshold = edgeGroups[group - 1].settings.z;
    return max(threshold, 1.0e-4);
}

// Chooses the group of the nearest surface around the sampled pixel. Reverse-Z
// depth makes the larger value the surface closer to the camera. At a boundary,
// the nearer side decides whether to draw the edge.
uint nearerGroup(int2 center, int radius) {
    const uint centerId = idAt(center);
    float nearestDepth = centerId != 0 ? depthAt(center) : 0.0;
    uint nearest = centerId;
    const int2 offsets[4] = {int2(radius, 0), int2(-radius, 0), int2(0, radius), int2(0, -radius)};
    [unroll]
    for (int index = 0; index < 4; ++index) {
        const uint id = idAt(center + offsets[index]);
        if (id == 0)
            continue;
        const float depth = depthAt(center + offsets[index]);
        if (depth > nearestDepth) {
            nearestDepth = depth;
            nearest = id;
        }
    }
    return nearest;
}

[shader("fragment")]
float4 fsMain(VSOut input) : SV_Target {
    const int2 center = clampPixel(int2(input.uv * edgeParams.viewport.xy));
    const uint centerId = idAt(center);
    if (centerId == 0 && idAt(center + int2(1, 0)) == 0 && idAt(center + int2(-1, 0)) == 0 &&
        idAt(center + int2(0, 1)) == 0 && idAt(center + int2(0, -1)) == 0) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    // Disabled groups are usually entire characters. Skip their interior before
    // paying for the Sobel taps; a different neighbouring group still falls
    // through so the nearest-side rule can decide the boundary.
    if (centerId > 0 && centerId <= edgeParams.groupCount && edgeGroups[centerId - 1].settings.x < 0.5) {
        const uint right = idAt(center + int2(1, 0));
        const uint left = idAt(center + int2(-1, 0));
        const uint top = idAt(center + int2(0, 1));
        const uint bottom = idAt(center + int2(0, -1));
        const bool unchanged = (right == centerId || right == 0) && (left == centerId || left == 0) &&
                               (top == centerId || top == 0) && (bottom == centerId || bottom == 0);
        if (unchanged)
            return float4(0.0, 0.0, 0.0, 0.0);
    }

    const bool idBoundary = centerId != idAt(center + int2(1, 0)) || centerId != idAt(center + int2(-1, 0)) ||
                            centerId != idAt(center + int2(0, 1)) || centerId != idAt(center + int2(0, -1));
    const uint group = nearerGroup(center, 1);
    if (group == 0 || group > edgeParams.groupCount)
        return float4(0.0, 0.0, 0.0, 0.0);
    const EdgeGroupParams params = edgeGroups[group - 1];
    if (params.settings.x < 0.5)
        return float4(0.0, 0.0, 0.0, 0.0);

    const float threshold = edgeThreshold(group);
    bool edge = idBoundary || max(depthSobel(center), normalSobel(center)) > threshold;

    // Width is a screen-height fraction in NDC units, like screen outlines. The
    // same dilation applies to silhouettes (id boundaries) and creases
    // (depth/normal discontinuities).
    const int width = clamp(int(edgeParams.viewport.y * 0.5 * params.settings.y + 0.5), 1, 16);
    for (int radius = 2; radius <= width && !edge; ++radius) {
        const int2 offsets[4] = {int2(radius, 0), int2(-radius, 0), int2(0, radius), int2(0, -radius)};
        [unroll]
        for (int index = 0; index < 4; ++index) {
            const int2 sample = center + offsets[index];
            edge = edge || idAt(sample) != centerId || max(depthSobel(sample), normalSobel(sample)) > threshold;
        }
    }
    if (!edge)
        return float4(0.0, 0.0, 0.0, 0.0);

    return float4(params.color.rgb, saturate(params.color.a));
}
