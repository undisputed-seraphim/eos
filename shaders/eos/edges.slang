#pragma once

#include "eos/attributes.slang"

// Second edge pass: dilate the mask from the first pass and composite the
// nearest owner group. Reading one mask texel per sample keeps the cost O(width)
// instead of re-running the Sobel filters at every radius.
struct EdgeGroupParams {
    float4 color;
    // x: enabled, y: width in NDC units (same scale as screen outlines),
    // z: depth/normal threshold, w: unused.
    float4 settings;
};

struct EdgeParams {
    // x: width, y: height, z: maximum dilation width in pixels, w: 1/height.
    float4 viewport;
    uint groupCount;
    uint3 pad;
};

[[vk::binding(0, 0)]] ConstantBuffer<EdgeParams> edgeParams;
[[vk::binding(1, 0)]] Texture2D<uint> maskTex;
[[vk::binding(2, 0)]] StructuredBuffer<EdgeGroupParams> edgeGroups;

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

uint maskAt(int2 pixel) {
    return maskTex.Load(int3(clampPixel(pixel), 0));
}

int pixelRadius(const EdgeGroupParams params) {
    const int thickness = max(1, int(edgeParams.viewport.y * 0.5 * params.settings.y + 0.5));
    return clamp((thickness - 1) / 2, 0, 31);
}

[shader("fragment")]
float4 fsMain(VSOut input) : SV_Target {
    const int2 center = clampPixel(int2(input.uv * edgeParams.viewport.xy));
    const int maxRadius = clamp(int(edgeParams.viewport.z + 0.5), 0, 31);

    uint bestGroup = 0u;
    int bestDistance = maxRadius + 1;
    for (int radius = 0; radius <= maxRadius && radius < bestDistance; ++radius) {
        if (radius == 0) {
            const uint mask = maskAt(center);
            const uint group = mask & 0x7fffffffu;
            if ((mask & 0x80000000u) != 0u && group > 0u && group <= edgeParams.groupCount &&
                edgeGroups[group - 1].settings.x >= 0.5f && radius <= pixelRadius(edgeGroups[group - 1])) {
                bestGroup = group;
                bestDistance = radius;
            }
            continue;
        }
        const int2 offsets[4] = {int2(radius, 0), int2(-radius, 0), int2(0, radius), int2(0, -radius)};
        [unroll]
        for (int index = 0; index < 4; ++index) {
            const uint mask = maskAt(center + offsets[index]);
            const uint group = mask & 0x7fffffffu;
            if ((mask & 0x80000000u) == 0u || group == 0u || group > edgeParams.groupCount)
                continue;
            const EdgeGroupParams params = edgeGroups[group - 1];
            if (params.settings.x < 0.5f || radius > pixelRadius(params))
                continue;
            if (radius < bestDistance) {
                bestGroup = group;
                bestDistance = radius;
            }
        }
    }

    if (bestGroup == 0u)
        return float4(0.0, 0.0, 0.0, 0.0);
    const EdgeGroupParams params = edgeGroups[bestGroup - 1];
    return float4(params.color.rgb, saturate(params.color.a));
}
