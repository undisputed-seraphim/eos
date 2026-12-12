#pragma once

#include "eos/attributes.slang"

// Screen-space edge post pass. It samples the non-MSAA prepass depth, normal
// and edge-group id targets, then blends a Sobel-style edge into the resolved
// HDR image. The edge group table lives in this pass' own bind group.
struct EdgeGroupParams {
    float4 color;
    // x: enabled, y: width in pixels, z: depth/normal threshold, w: unused.
    float4 settings;
};

struct EdgeParams {
    // x: width, y: height, z: 1/width, w: 1/height.
    float4 viewport;
    uint groupCount;
    uint3 pad;
    EdgeGroupParams groups[64];
};

[[vk::binding(0, 0)]] ConstantBuffer<EdgeParams> edgeParams;
[[vk::binding(1, 0)]] [eosDepthTexture] DepthTexture2D depthTex;
[[vk::binding(2, 0)]] Texture2D<float4> normalTex;
[[vk::binding(3, 0)]] Texture2D<uint> idTex;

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

float edgeThreshold(int2 center) {
    const uint id = idAt(center);
    float threshold = 0.02;
    if (id > 0 && id <= edgeParams.groupCount)
        threshold = edgeParams.groups[id - 1].settings.z;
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

    const bool idBoundary = centerId != idAt(center + int2(1, 0)) || centerId != idAt(center + int2(-1, 0)) ||
                            centerId != idAt(center + int2(0, 1)) || centerId != idAt(center + int2(0, -1));
    const float threshold = edgeThreshold(center);
    const float strength = max(depthSobel(center), normalSobel(center));
    bool edge = idBoundary || strength > threshold;
    const uint group = nearerGroup(center, 1);
    const uint widthGroup = group > 0 && group <= edgeParams.groupCount ? group - 1 : 0;

    // Widen the detectable band up to the requested pixel width. Sampling the
    // four cardinal neighbours at each radius grows the edge outward from the
    // nearer side instead of relying on a blur.
    const int width = clamp(int(edgeParams.groups[widthGroup].settings.y + 0.5), 1, 4);
    [unroll]
    for (int radius = 2; radius <= 4; ++radius) {
        if (radius > width)
            break;
        edge = edge || idAt(center + int2(radius, 0)) != centerId ||
               idAt(center + int2(-radius, 0)) != centerId || idAt(center + int2(0, radius)) != centerId ||
               idAt(center + int2(0, -radius)) != centerId;
    }
    if (!edge)
        return float4(0.0, 0.0, 0.0, 0.0);

    if (group == 0 || group > edgeParams.groupCount)
        return float4(0.0, 0.0, 0.0, 0.0);
    const EdgeGroupParams params = edgeParams.groups[group - 1];
    if (params.settings.x < 0.5)
        return float4(0.0, 0.0, 0.0, 0.0);

    return float4(params.color.rgb, saturate(params.color.a));
}
