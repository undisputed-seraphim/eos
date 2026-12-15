#pragma once

// Bloom upsample pass: 9-tap tent filter. The target is load-blended onto the
// previous downsample level (or the resolved HDR image for the final step).
struct BloomParams {
    // x: threshold, y: knee, z: final intensity, w: prefilter enabled.
    float4 settings;
    // xy: source texel size (1/width, 1/height).
    float4 texel;
};

[[vk::binding(0, 0)]] ConstantBuffer<BloomParams> bloomParams;
[[vk::binding(1, 0)]] Texture2D<float4> sourceTex;
[[vk::binding(2, 0)]] SamplerState sourceSampler;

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
    float2 p = positions[id];
    VSOut out;
    out.position = float4(p, 0.0, 1.0);
    out.uv = p * float2(0.5, -0.5) + float2(0.5, 0.5);
    return out;
}

float3 sampleSource(float2 uv) {
    return sourceTex.SampleLevel(sourceSampler, uv, 0.0).rgb;
}

[shader("fragment")]
float4 fsMain(VSOut input) : SV_Target {
    const float2 uv = input.uv;
    const float2 t = bloomParams.texel.xy;

    float3 color = sampleSource(uv) * 4.0;
    color += (sampleSource(uv + float2(-t.x, 0.0)) + sampleSource(uv + float2(t.x, 0.0)) +
              sampleSource(uv + float2(0.0, -t.y)) + sampleSource(uv + float2(0.0, t.y))) *
             2.0;
    color += sampleSource(uv + float2(-t.x, -t.y)) + sampleSource(uv + float2(t.x, -t.y)) +
             sampleSource(uv + float2(-t.x, t.y)) + sampleSource(uv + float2(t.x, t.y));
    color *= 1.0 / 16.0;
    return float4(color * max(bloomParams.settings.z, 0.0), 0.0);
}
