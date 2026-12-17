#pragma once

// Bloom downsample pass: 13-tap filter with an optional soft-knee prefilter and
// 2x2-box Karis average on the first level. The chain feeds the matching tent
// upsample pass.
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

float3 prefilter(float3 color) {
    if (bloomParams.settings.w < 0.5)
        return color;
    const float brightness = max(color.r, max(color.g, color.b));
    if (brightness <= 0.0)
        return float3(0.0);
    const float threshold = max(bloomParams.settings.x, 0.0);
    const float knee = max(bloomParams.settings.y, 0.0);
    float soft = clamp(brightness - threshold + knee, 0.0, 2.0 * knee);
    soft = knee > 0.0 ? soft * soft / (4.0 * knee + 1.0e-5) : 0.0;
    const float contribution = max(soft, brightness - threshold) / max(brightness, 1.0e-5);
    return color * max(contribution, 0.0);
}

float3 sampleSource(float2 uv) {
    return prefilter(sourceTex.SampleLevel(sourceSampler, uv, 0.0).rgb);
}

float karisWeight(float3 color) {
    const float luminance = max(dot(color, float3(0.2126, 0.7152, 0.0722)), 0.0);
    return 1.0 / (1.0 + luminance);
}

[shader("fragment")]
float4 fsMain(VSOut input) : SV_Target {
    const float2 uv = input.uv;
    const float2 t = bloomParams.texel.xy;

    if (bloomParams.settings.w >= 0.5) {
        // Level 0: group the source into four 2x2 boxes (linear filtering
        // averages each 2x2 texel block in one sample) and Karis-average the
        // boxes so tiny very bright specular/emissive texels cannot dominate
        // the first downsample.
        const float2 halfTexel = t * 0.5;
        const float3 box0 = sampleSource(uv + float2(-halfTexel.x, -halfTexel.y));
        const float3 box1 = sampleSource(uv + float2(halfTexel.x, -halfTexel.y));
        const float3 box2 = sampleSource(uv + float2(-halfTexel.x, halfTexel.y));
        const float3 box3 = sampleSource(uv + float2(halfTexel.x, halfTexel.y));
        const float w0 = karisWeight(box0);
        const float w1 = karisWeight(box1);
        const float w2 = karisWeight(box2);
        const float w3 = karisWeight(box3);
        const float total = max(w0 + w1 + w2 + w3, 1.0e-5);
        const float3 color = (box0 * w0 + box1 * w1 + box2 * w2 + box3 * w3) / total;
        return float4(color, 0.0);
    }

    const float3 a = sampleSource(uv + t * float2(-2.0, -2.0));
    const float3 b = sampleSource(uv + t * float2(0.0, -2.0));
    const float3 c = sampleSource(uv + t * float2(2.0, -2.0));
    const float3 d = sampleSource(uv + t * float2(-2.0, 0.0));
    const float3 e = sampleSource(uv);
    const float3 f = sampleSource(uv + t * float2(2.0, 0.0));
    const float3 g = sampleSource(uv + t * float2(-2.0, 2.0));
    const float3 h = sampleSource(uv + t * float2(0.0, 2.0));
    const float3 i = sampleSource(uv + t * float2(2.0, 2.0));
    const float3 j = sampleSource(uv + t * float2(-1.0, -1.0));
    const float3 k = sampleSource(uv + t * float2(1.0, -1.0));
    const float3 l = sampleSource(uv + t * float2(-1.0, 1.0));
    const float3 m = sampleSource(uv + t * float2(1.0, 1.0));

    float3 color = e * 0.125;
    color += (a + c + g + i) * 0.03125;
    color += (b + d + f + h) * 0.0625;
    color += (j + k + l + m) * 0.125;
    return float4(color, 0.0);
}
